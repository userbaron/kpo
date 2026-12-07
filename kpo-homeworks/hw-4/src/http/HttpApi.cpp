#include "http/HttpApi.hpp"

#include "application/AppError.hpp"
#include "application/IMessageStore.hpp"
#include "application/OrdersService.hpp"
#include "application/PaymentsService.hpp"
#include "messaging/MessageWorker.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <stdexcept>
#include <thread>
#include <utility>

namespace {

constexpr std::size_t MaxUserIdLength = 128;
constexpr std::size_t MaxDescriptionLength = 1000;
constexpr std::size_t MaxBodyLength = 64 * 1024;
static_assert(std::atomic<bool>::is_always_lock_free, "Signal flag must be lock-free");
std::atomic<bool> stopRequested{false};

bool blank(const std::string& value) {
    return std::all_of(value.begin(), value.end(), [](unsigned char symbol) {
        return std::isspace(symbol) != 0;
    });
}

void writeJson(httplib::Response& response, const nlohmann::json& body, int status = 200) {
    response.status = status;
    response.set_content(body.dump(), "application/json; charset=utf-8");
}

void writeError(httplib::Response& response, int status, const std::string& message) {
    writeJson(response, {{"error", message}}, status);
}

std::string userId(const httplib::Request& request) {
    const std::string value = request.get_header_value("X-User-Id");
    if (blank(value) || value.size() > MaxUserIdLength) {
        throw AppError(400, "X-User-Id must contain 1 to 128 characters");
    }
    return value;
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

std::int64_t amount(const nlohmann::json& body) {
    if (!body.contains("amount") || !body["amount"].is_number_integer()) {
        throw AppError(400, "amount must be an integer number of kopecks");
    }
    if (body["amount"].is_number_unsigned()) {
        const auto value = body["amount"].get<std::uint64_t>();
        if (value == 0 || value > static_cast<std::uint64_t>(MaxMoney)) {
            throw AppError(400, "amount must be between 1 and " + std::to_string(MaxMoney));
        }
        return static_cast<std::int64_t>(value);
    }
    const auto value = body["amount"].get<std::int64_t>();
    if (value <= 0 || value > MaxMoney) {
        throw AppError(400, "amount must be between 1 and " + std::to_string(MaxMoney));
    }
    return value;
}

std::string description(const nlohmann::json& body) {
    if (!body.contains("description")) {
        return "";
    }
    if (!body["description"].is_string()) {
        throw AppError(400, "description must be a string");
    }
    const auto value = body["description"].get<std::string>();
    if (value.size() > MaxDescriptionLength) {
        throw AppError(400, "description must not exceed 1000 characters");
    }
    return value;
}

template <typename Handler>
auto handle(Handler handler) {
    return [handler = std::move(handler)](const httplib::Request& request,
                                         httplib::Response& response) {
        try {
            handler(request, response);
        } catch (const AppError& error) {
            writeError(response, error.status(), error.what());
        } catch (const nlohmann::json::exception&) {
            writeError(response, 400, "Invalid JSON value");
        } catch (const std::exception&) {
            writeError(response, 500, "Internal server error");
        }
    };
}

void configureServer(httplib::Server& server) {
    server.set_payload_max_length(MaxBodyLength);
    server.set_read_timeout(5, 0);
    server.set_write_timeout(5, 0);
    server.set_error_handler([](const httplib::Request&, httplib::Response& response) {
        if (response.body.empty()) {
            const std::string message = response.status == 404
                ? "Endpoint not found" : "HTTP request rejected";
            writeError(response, response.status, message);
        }
    });
    server.Get("/health", [](const httplib::Request&, httplib::Response& response) {
        writeJson(response, {{"status", "ok"}});
    });
}

void requestStop(int) {
    stopRequested.store(true, std::memory_order_relaxed);
}

}

void HttpApi::configureOrders(httplib::Server& server, OrdersService& service) {
    configureServer(server);
    server.Post("/orders", handle([&service](const httplib::Request& request,
                                            httplib::Response& response) {
        const auto owner = userId(request);
        const auto body = readObject(request);
        const auto orderAmount = amount(body);
        const auto orderDescription = description(body);
        writeJson(response, service.createOrder(owner, orderAmount, orderDescription), 202);
    }));
    server.Get("/orders", handle([&service](const httplib::Request& request,
                                           httplib::Response& response) {
        writeJson(response, service.listOrders(userId(request)));
    }));
    server.Get(R"(/orders/([^/]+))", handle([&service](const httplib::Request& request,
                                                     httplib::Response& response) {
        const auto owner = userId(request);
        writeJson(response, service.getOrder(owner, request.matches[1].str()));
    }));
}

void HttpApi::configurePayments(httplib::Server& server, PaymentsService& service) {
    configureServer(server);
    server.Post("/accounts", handle([&service](const httplib::Request& request,
                                              httplib::Response& response) {
        const auto owner = userId(request);
        if (!request.body.empty()) {
            (void)readObject(request);
        }
        writeJson(response, service.createAccount(owner), 201);
    }));
    server.Post("/accounts/top-up", handle([&service](const httplib::Request& request,
                                                     httplib::Response& response) {
        const auto owner = userId(request);
        const auto body = readObject(request);
        writeJson(response, service.topUp(owner, amount(body)));
    }));
    server.Get("/accounts/balance", handle([&service](const httplib::Request& request,
                                                     httplib::Response& response) {
        writeJson(response, service.balance(userId(request)));
    }));
}

std::string HttpApi::environment(const char* name, const std::string& fallback) {
    const char* value = std::getenv(name);
    if (value == nullptr) {
        return fallback;
    }
    const std::string result(value);
    if (blank(result)) {
        throw std::invalid_argument(std::string(name) + " cannot be empty");
    }
    return result;
}

int HttpApi::environmentPort(const char* name, int fallback) {
    const std::string value = environment(name, std::to_string(fallback));
    if (!std::all_of(value.begin(), value.end(), [](unsigned char symbol) {
            return std::isdigit(symbol) != 0;
        })) {
        throw std::invalid_argument(std::string(name) + " must be a port number");
    }
    try {
        const auto result = std::stoul(value);
        if (result > 0 && result <= 65535) {
            return static_cast<int>(result);
        }
    } catch (const std::exception&) {
    }
    throw std::invalid_argument(std::string(name) + " must be between 1 and 65535");
}

void HttpApi::runServer(httplib::Server& server, MessageWorker& worker, int port) {
    stopRequested.store(false, std::memory_order_relaxed);
    std::signal(SIGPIPE, SIG_IGN);
    std::signal(SIGINT, requestStop);
    std::signal(SIGTERM, requestStop);
    std::atomic<bool> running{true};
    std::atomic<bool> listenerFinished{false};
    std::exception_ptr workerError;
    std::thread workerThread;
    std::thread stopThread;
    try {
        workerThread = std::thread([&] {
            try {
                worker.run(running);
            } catch (...) {
                workerError = std::current_exception();
                running.store(false);
            }
        });
        stopThread = std::thread([&] {
            while (!listenerFinished.load()) {
                if (stopRequested.load(std::memory_order_relaxed) || !running.load()) {
                    running.store(false);
                    server.stop();
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
            }
        });
        const bool listening = server.listen("0.0.0.0", port);
        running.store(false);
        listenerFinished.store(true);
        server.stop();
        workerThread.join();
        stopThread.join();
        if (workerError) {
            std::rethrow_exception(workerError);
        }
        if (!listening) {
            throw std::runtime_error("Cannot listen on port " + std::to_string(port));
        }
    } catch (...) {
        running.store(false);
        listenerFinished.store(true);
        server.stop();
        if (workerThread.joinable()) {
            workerThread.join();
        }
        if (stopThread.joinable()) {
            stopThread.join();
        }
        throw;
    }
}
