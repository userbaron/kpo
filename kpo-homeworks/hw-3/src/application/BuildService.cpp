#include "application/BuildService.hpp"
#include "application/AppError.hpp"
#include "application/BuildLimits.hpp"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <iomanip>
#include <sstream>

namespace {

void validateId(const std::string& value) {
    if (value.empty() || value.size() > 128 ||
        !std::all_of(value.begin(), value.end(), [](unsigned char symbol) {
            return std::isalnum(symbol) != 0 || symbol == '_' || symbol == '-';
        })) {
        throw AppError(400, "Identifier must contain 1 to 128 letters, digits, underscores or hyphens");
    }
}

std::string utcNow() {
    const std::time_t now = std::time(nullptr);
    std::tm time{};
    gmtime_r(&now, &time);
    std::ostringstream result;
    result << std::put_time(&time, "%Y-%m-%dT%H:%M:%SZ");
    return result.str();
}

void validateArtifact(const nlohmann::json& artifact, const std::string& content) {
    if (!artifact.is_object()) {
        throw AppError(400, "Artifact metadata must be an object");
    }
    for (const std::string field : {"id", "student_id", "assignment_id", "filename"}) {
        if (!artifact.contains(field) || !artifact[field].is_string()) {
            throw AppError(400, "Artifact metadata is missing " + field);
        }
    }
    validateId(artifact["id"].get<std::string>());
    validateId(artifact["student_id"].get<std::string>());
    validateId(artifact["assignment_id"].get<std::string>());
    if (!artifact.contains("size") || !artifact["size"].is_number_integer() ||
        artifact["size"] < 0 || artifact["size"] > MaxArtifactSize ||
        artifact["size"].get<std::size_t>() != content.size()) {
        throw AppError(400, "Artifact size does not match its content");
    }
    if (artifact["filename"].get<std::string>().empty()) {
        throw AppError(400, "Artifact filename cannot be empty");
    }
}

}

BuildService::BuildService(const std::string& dbPath) : database_(dbPath) {
    database_.execute("CREATE TABLE IF NOT EXISTS reports ("
                      "artifact_id TEXT PRIMARY KEY, assignment_id TEXT NOT NULL, "
                      "student_id TEXT NOT NULL, report TEXT NOT NULL)");
    database_.execute("CREATE INDEX IF NOT EXISTS reports_assignment ON reports(assignment_id)");
}

nlohmann::json BuildService::analyze(const nlohmann::json& artifactMetadata,
                                    const std::string& content) {
    validateArtifact(artifactMetadata, content);
    const std::string id = artifactMetadata["id"];
    const std::lock_guard<std::mutex> lock(mutex_);
    Transaction transaction(database_);
    auto existing = database_.prepare("SELECT report FROM reports WHERE artifact_id=?");
    existing.bind(1, id);
    if (existing.step()) {
        const auto result = nlohmann::json::parse(existing.text(0));
        transaction.commit();
        return result;
    }
    nlohmann::json result = checker_.check(artifactMetadata["filename"], content);
    result["id"] = id;
    result["artifact_id"] = id;
    result["student_id"] = artifactMetadata["student_id"];
    result["assignment_id"] = artifactMetadata["assignment_id"];
    result["filename"] = artifactMetadata["filename"];
    result["created_at"] = utcNow();
    auto statement = database_.prepare("INSERT INTO reports(artifact_id,assignment_id,student_id,report) VALUES(?,?,?,?)");
    statement.bind(1, id);
    statement.bind(2, artifactMetadata["assignment_id"].get<std::string>());
    statement.bind(3, artifactMetadata["student_id"].get<std::string>());
    statement.bind(4, result.dump());
    (void)statement.step();
    transaction.commit();
    return result;
}

nlohmann::json BuildService::report(const std::string& id) const {
    validateId(id);
    const std::lock_guard<std::mutex> lock(mutex_);
    auto statement = database_.prepare("SELECT report FROM reports WHERE artifact_id=?");
    statement.bind(1, id);
    if (!statement.step()) {
        throw AppError(404, "Build report not found");
    }
    return nlohmann::json::parse(statement.text(0));
}

nlohmann::json BuildService::reports(const std::string& assignmentId) const {
    validateId(assignmentId);
    const std::lock_guard<std::mutex> lock(mutex_);
    auto statement = database_.prepare("SELECT report FROM reports WHERE assignment_id=? ORDER BY rowid");
    statement.bind(1, assignmentId);
    nlohmann::json reports = nlohmann::json::array();
    std::size_t passed = 0;
    while (statement.step()) {
        auto current = nlohmann::json::parse(statement.text(0));
        if (current["success"].get<bool>()) {
            ++passed;
        }
        reports.push_back(std::move(current));
    }
    return {{"assignment_id", assignmentId},
            {"summary", {{"total", reports.size()}, {"passed", passed}, {"failed", reports.size() - passed}}},
            {"reports", reports}};
}
