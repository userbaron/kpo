#include "http/HttpApi.hpp"

#include "application/AppError.hpp"
#include "application/ArtifactStore.hpp"
#include "application/BuildLimits.hpp"
#include "application/BuildService.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <csignal>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <utility>

namespace {

static_assert(std::atomic<bool>::is_always_lock_free, "Signal flag must be lock-free");
std::atomic<bool> stopRequested{false};

class BackendError : public AppError {
public:
    BackendError(int status, std::string service, const std::string& message)
        : AppError(status, message), service_(std::move(service)) {}

    [[nodiscard]] const std::string& service() const noexcept { return service_; }

private:
    std::string service_;
};

struct Upload {
    std::string studentId;
    std::string assignmentId;
    std::string filename;
    std::string content;
};

void writeJson(httplib::Response& response, const nlohmann::json& body, int status = 200) {
    response.status = status;
    response.set_content(body.dump(), "application/json; charset=utf-8");
}

template <typename Handler>
auto handle(Handler handler) {
    return [handler = std::move(handler)](const httplib::Request& request,
                                         httplib::Response& response) {
        try {
            handler(request, response);
        } catch (const BackendError& error) {
            writeJson(response, {{"error", error.what()}, {"service", error.service()}}, error.status());
        } catch (const AppError& error) {
            writeJson(response, {{"error", error.what()}}, error.status());
        } catch (const nlohmann::json::exception&) {
            writeJson(response, {{"error", "Invalid JSON value"}}, 400);
        } catch (const std::exception& error) {
            std::cerr << "HTTP handler: " << error.what() << '\n';
            writeJson(response, {{"error", "Internal server error"}}, 500);
        }
    };
}

void configureServer(httplib::Server& server) {
    server.set_payload_max_length(MaxArtifactSize + 64 * 1024);
    server.set_read_timeout(5, 0);
    server.set_write_timeout(5, 0);
    server.set_error_handler([](const httplib::Request&, httplib::Response& response) {
        if (response.body.empty()) {
            writeJson(response, {{"error", response.status == 404
                ? "Endpoint not found" : "HTTP request rejected"}}, response.status);
        }
    });
    server.Get("/health", [](const httplib::Request&, httplib::Response& response) {
        writeJson(response, {{"status", "ok"}});
    });
}

bool validIdentifier(const std::string& value) {
    return !value.empty() && value.size() <= 128 &&
        std::all_of(value.begin(), value.end(), [](unsigned char symbol) {
            return (symbol >= 'a' && symbol <= 'z') || (symbol >= 'A' && symbol <= 'Z') ||
                   (symbol >= '0' && symbol <= '9') || symbol == '-' || symbol == '_';
        });
}

Upload readUpload(const httplib::Request& request) {
    if (!request.is_multipart_form_data() || request.get_file_values("file").size() != 1 ||
        request.get_file_values("student_id").size() != 1 ||
        request.get_file_values("assignment_id").size() != 1) {
        throw AppError(400, "Use multipart fields student_id, assignment_id and file");
    }
    const auto file = request.get_file_value("file");
    Upload upload{request.get_file_value("student_id").content,
                  request.get_file_value("assignment_id").content, file.filename, file.content};
    if (!validIdentifier(upload.studentId) || !validIdentifier(upload.assignmentId)) {
        throw AppError(400, "Identifiers must contain 1 to 128 letters, digits, hyphens or underscores");
    }
    if (upload.filename.empty() || upload.filename.size() > 200 || upload.filename == "." ||
        upload.filename == ".." ||
        std::any_of(upload.filename.begin(), upload.filename.end(), [](unsigned char symbol) {
            return symbol < 32 || symbol == 127 || symbol == '/' || symbol == '\\';
        })) {
        throw AppError(400, "Invalid filename");
    }
    if (upload.content.size() > MaxArtifactSize) {
        throw AppError(413, "File exceeds the 1 MiB limit");
    }
    return upload;
}

nlohmann::json readObject(const httplib::Request& request) {
    try {
        auto value = nlohmann::json::parse(request.body);
        if (!value.is_object()) {
            throw AppError(400, "Request body must be a JSON object");
        }
        return value;
    } catch (const nlohmann::json::exception&) {
        throw AppError(400, "Request body contains invalid JSON");
    }
}

void configureClient(httplib::Client& client) {
    client.set_connection_timeout(1, 0);
    client.set_read_timeout(3, 0);
    client.set_write_timeout(3, 0);
}

const httplib::Response& checkedResponse(const httplib::Result& result, const std::string& service) {
    if (!result) {
        throw BackendError(503, service, service + " service is unavailable or timed out");
    }
    if (result->status >= 400) {
        std::string message = service + " service rejected the request";
        try {
            const auto body = nlohmann::json::parse(result->body);
            if (body.contains("error") && body["error"].is_string()) {
                message = body["error"].get<std::string>();
            }
        } catch (const nlohmann::json::exception&) {
        }
        throw BackendError(result->status >= 500 ? 503 : result->status, service, message);
    }
    return *result;
}

nlohmann::json backendJson(const httplib::Result& result, const std::string& service) {
    const auto& response = checkedResponse(result, service);
    try {
        return nlohmann::json::parse(response.body);
    } catch (const nlohmann::json::exception&) {
        throw BackendError(502, service, service + " service returned invalid JSON");
    }
}

nlohmann::json getJson(const std::string& baseUrl, const std::string& service,
                        const std::string& path) {
    httplib::Client client(baseUrl);
    configureClient(client);
    return backendJson(client.Get(path), service);
}

nlohmann::json requestAnalysis(const std::string& analysisUrl, const std::string& artifactId) {
    httplib::Client client(analysisUrl);
    configureClient(client);
    const nlohmann::json body{{"artifact_id", artifactId}};
    return backendJson(client.Post("/reports", body.dump(), "application/json"), "analysis");
}

std::string artifactId(const nlohmann::json& metadata) {
    try {
        const auto id = metadata.at("id").get<std::string>();
        if (id.size() == 32 && std::all_of(id.begin(), id.end(), [](unsigned char symbol) {
                return (symbol >= '0' && symbol <= '9') || (symbol >= 'a' && symbol <= 'f');
            })) {
            return id;
        }
    } catch (const nlohmann::json::exception&) {
    }
    throw BackendError(502, "store", "Store service returned invalid artifact metadata");
}

std::string htmlEscape(const std::string& value) {
    std::string result;
    for (char symbol : value) {
        if (symbol == '&') {
            result += "&amp;";
        } else if (symbol == '<') {
            result += "&lt;";
        } else if (symbol == '>') {
            result += "&gt;";
        } else if (symbol == '"') {
            result += "&quot;";
        } else if (symbol == '\'') {
            result += "&#39;";
        } else {
            result += symbol;
        }
    }
    return result;
}

std::string renderReport(const nlohmann::json& report) {
    try {
        const bool passed = report.at("success").get<bool>();
        std::string html = "<!doctype html><html lang=\"en\"><meta charset=\"utf-8\">"
            "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
            "<title>VyshBuild report</title><style>body{font:18px system-ui;max-width:800px;"
            "margin:40px auto;padding:0 20px;background:#f5f5f5}main{background:white;padding:28px;"
            "border-radius:12px}h1{margin-top:0}.passed{color:#17723b}.failed{color:#b52626}"
            "li{margin:12px 0}code{overflow-wrap:anywhere}</style><main><h1>VyshBuild: ";
        html += passed ? "<span class=\"passed\">PASSED</span>" : "<span class=\"failed\">FAILED</span>";
        html += "</h1><p>Student: " + htmlEscape(report.at("student_id").get<std::string>());
        html += "</p><p>Assignment: " + htmlEscape(report.at("assignment_id").get<std::string>());
        html += "</p><p>File: " + htmlEscape(report.at("filename").get<std::string>());
        html += "</p><p>Report: <code>" + htmlEscape(report.at("id").get<std::string>()) + "</code></p><ul>";
        for (const auto& check : report.at("checks")) {
            html += check.at("success").get<bool>() ? "<li class=\"passed\">" : "<li class=\"failed\">";
            html += htmlEscape(check.at("name").get<std::string>()) + ": ";
            html += htmlEscape(check.at("message").get<std::string>()) + "</li>";
        }
        html += "</ul><p>This is a structural heuristic, not a compiler run.</p></main></html>";
        return html;
    } catch (const nlohmann::json::exception&) {
        throw BackendError(502, "analysis", "Analysis service returned an invalid report");
    }
}

void writeStoredError(httplib::Response& response, const BackendError& error,
                       const std::string& id) {
    writeJson(response, {{"error", error.what()}, {"service", error.service()}, {"stored", true},
                         {"artifact_id", id}, {"retry_url", "/submissions/" + id + "/analyze"}},
              error.status());
}

void requestStop(int) {
    stopRequested.store(true, std::memory_order_relaxed);
}

}

void HttpApi::configureStore(httplib::Server& server, ArtifactStore& store) {
    configureServer(server);
    server.Post("/artifacts", handle([&store](const httplib::Request& request,
                                            httplib::Response& response) {
        const auto upload = readUpload(request);
        writeJson(response, store.save(upload.studentId, upload.assignmentId,
                                       upload.filename, upload.content), 201);
    }));
    server.Get(R"(/artifacts/([a-f0-9]{32}))", handle([&store](const httplib::Request& request,
                                                            httplib::Response& response) {
        writeJson(response, store.metadata(request.matches[1].str()));
    }));
    server.Get(R"(/artifacts/([a-f0-9]{32})/file)", handle([&store](const httplib::Request& request,
                                                                 httplib::Response& response) {
        const auto id = request.matches[1].str();
        std::string filename = store.metadata(id).at("filename").get<std::string>();
        std::replace(filename.begin(), filename.end(), '"', '_');
        response.set_header("Content-Disposition", "attachment; filename=\"" + filename + "\"");
        response.set_content(store.read(id), "application/octet-stream");
    }));
}

void HttpApi::configureAnalysis(httplib::Server& server, BuildService& service,
                                 const std::string& storeUrl) {
    configureServer(server);
    server.Post("/reports", handle([&service, storeUrl](const httplib::Request& request,
                                                       httplib::Response& response) {
        const auto body = readObject(request);
        if (!body.contains("artifact_id") || !body["artifact_id"].is_string()) {
            throw AppError(400, "artifact_id is required");
        }
        const std::string id = body["artifact_id"];
        if (id.size() != 32 || !std::all_of(id.begin(), id.end(), [](unsigned char symbol) {
                return (symbol >= '0' && symbol <= '9') || (symbol >= 'a' && symbol <= 'f');
            })) {
            throw AppError(400, "Invalid artifact_id");
        }
        try {
            writeJson(response, service.report(id));
            return;
        } catch (const AppError& error) {
            if (error.status() != 404) {
                throw;
            }
        }
        const auto metadata = getJson(storeUrl, "store", "/artifacts/" + id);
        httplib::Client client(storeUrl);
        configureClient(client);
        const auto file = client.Get("/artifacts/" + id + "/file");
        const auto& artifact = checkedResponse(file, "store");
        if (artifact.body.size() > MaxArtifactSize) {
            throw BackendError(502, "store", "Stored artifact exceeds the file limit");
        }
        writeJson(response, service.analyze(metadata, artifact.body), 201);
    }));
    server.Get(R"(/reports/([a-f0-9]{32}))", handle([&service](const httplib::Request& request,
                                                            httplib::Response& response) {
        writeJson(response, service.report(request.matches[1].str()));
    }));
    server.Get(R"(/assignments/([A-Za-z0-9_-]+)/reports)",
        handle([&service](const httplib::Request& request, httplib::Response& response) {
            writeJson(response, service.reports(request.matches[1].str()));
        }));
}

void HttpApi::configureGateway(httplib::Server& server, const std::string& storeUrl,
                                const std::string& analysisUrl) {
    configureServer(server);
    server.Post("/submissions", handle([storeUrl, analysisUrl](const httplib::Request& request,
                                                               httplib::Response& response) {
        const auto upload = readUpload(request);
        nlohmann::json metadata;
        try {
            httplib::Client client(storeUrl);
            configureClient(client);
            const httplib::MultipartFormDataItems fields{
                {"student_id", upload.studentId, "", ""},
                {"assignment_id", upload.assignmentId, "", ""},
                {"file", upload.content, upload.filename, "application/octet-stream"}
            };
            metadata = backendJson(client.Post("/artifacts", fields), "store");
        } catch (const BackendError& error) {
            writeJson(response, {{"error", error.what()}, {"service", error.service()},
                                 {"stored", false}}, error.status());
            return;
        }
        const auto id = artifactId(metadata);
        try {
            const auto report = requestAnalysis(analysisUrl, id);
            writeJson(response, {{"submission_id", id}, {"artifact", metadata}, {"report", report}}, 201);
        } catch (const BackendError& error) {
            writeStoredError(response, error, id);
        }
    }));
    server.Post(R"(/submissions/([a-f0-9]{32})/analyze)",
        handle([storeUrl, analysisUrl](const httplib::Request& request, httplib::Response& response) {
            const auto id = request.matches[1].str();
            const auto metadata = getJson(storeUrl, "store", "/artifacts/" + id);
            try {
                const auto report = requestAnalysis(analysisUrl, id);
                writeJson(response, {{"submission_id", id}, {"artifact", metadata}, {"report", report}});
            } catch (const BackendError& error) {
                writeStoredError(response, error, id);
            }
        }));
    server.Get(R"(/artifacts/([a-f0-9]{32}))",
        handle([storeUrl](const httplib::Request& request, httplib::Response& response) {
            writeJson(response, getJson(storeUrl, "store", "/artifacts/" + request.matches[1].str()));
        }));
    server.Get(R"(/artifacts/([a-f0-9]{32})/file)",
        handle([storeUrl](const httplib::Request& request, httplib::Response& response) {
            httplib::Client client(storeUrl);
            configureClient(client);
            const auto result = client.Get("/artifacts/" + request.matches[1].str() + "/file");
            const auto& source = checkedResponse(result, "store");
            if (source.has_header("Content-Disposition")) {
                response.set_header("Content-Disposition", source.get_header_value("Content-Disposition"));
            }
            response.set_content(source.body, "application/octet-stream");
        }));
    server.Get(R"(/reports/([a-f0-9]{32}))",
        handle([analysisUrl](const httplib::Request& request, httplib::Response& response) {
            writeJson(response, getJson(analysisUrl, "analysis", "/reports/" + request.matches[1].str()));
        }));
    server.Get(R"(/assignments/([A-Za-z0-9_-]+)/reports)",
        handle([analysisUrl](const httplib::Request& request, httplib::Response& response) {
            writeJson(response, getJson(analysisUrl, "analysis",
                                        "/assignments/" + request.matches[1].str() + "/reports"));
        }));
    server.Get(R"(/reports/([a-f0-9]{32})/view)",
        handle([analysisUrl](const httplib::Request& request, httplib::Response& response) {
            const auto report = getJson(analysisUrl, "analysis", "/reports/" + request.matches[1].str());
            response.set_content(renderReport(report), "text/html; charset=utf-8");
        }));
}

std::string HttpApi::environment(const char* name, const std::string& fallback) {
    const char* value = std::getenv(name);
    const std::string result = value == nullptr ? fallback : value;
    if (result.empty() || std::all_of(result.begin(), result.end(), [](unsigned char symbol) {
            return std::isspace(symbol) != 0;
        })) {
        throw std::invalid_argument(std::string(name) + " cannot be empty");
    }
    return result;
}

int HttpApi::environmentPort(const char* name, int fallback) {
    const auto value = environment(name, std::to_string(fallback));
    if (std::all_of(value.begin(), value.end(), [](unsigned char symbol) {
            return std::isdigit(symbol) != 0;
        })) {
        try {
            const auto port = std::stoul(value);
            if (port > 0 && port <= 65535) {
                return static_cast<int>(port);
            }
        } catch (const std::exception&) {
        }
    }
    throw std::invalid_argument(std::string(name) + " must be between 1 and 65535");
}

void HttpApi::run(httplib::Server& server, int port) {
    stopRequested.store(false, std::memory_order_relaxed);
    std::signal(SIGPIPE, SIG_IGN);
    std::signal(SIGINT, requestStop);
    std::signal(SIGTERM, requestStop);
    std::atomic<bool> finished{false};
    std::thread stopThread([&] {
        while (!finished.load()) {
            if (stopRequested.load(std::memory_order_relaxed)) {
                server.stop();
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    });
    bool listening = false;
    try {
        listening = server.listen("0.0.0.0", port);
    } catch (...) {
        finished.store(true);
        server.stop();
        stopThread.join();
        throw;
    }
    finished.store(true);
    server.stop();
    stopThread.join();
    if (!listening) {
        throw std::runtime_error("Cannot listen on port " + std::to_string(port));
    }
}
