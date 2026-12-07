#include "application/ArtifactStore.hpp"
#include "application/AppError.hpp"
#include "application/BuildLimits.hpp"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <random>
#include <sstream>
#include <system_error>

namespace {

void validateId(const std::string& value) {
    if (value.empty() || value.size() > 128 ||
        !std::all_of(value.begin(), value.end(), [](unsigned char symbol) {
            return std::isalnum(symbol) != 0 || symbol == '_' || symbol == '-';
        })) {
        throw AppError(400, "Identifier must contain 1 to 128 letters, digits, underscores or hyphens");
    }
}

void validateFilename(const std::string& filename) {
    if (filename.empty() || filename.size() > 200 || filename == "." || filename == ".." ||
        std::any_of(filename.begin(), filename.end(), [](unsigned char symbol) {
            return symbol == '/' || symbol == '\\' || std::iscntrl(symbol) != 0;
        })) {
        throw AppError(400, "Filename must be a plain name of 1 to 200 characters");
    }
}

std::string makeId() {
    std::random_device random;
    const std::string symbols = "0123456789abcdef";
    std::string result;
    for (int i = 0; i < 32; ++i) {
        result += symbols[random() % symbols.size()];
    }
    return result;
}

std::string utcNow() {
    const std::time_t now = std::time(nullptr);
    std::tm time{};
    gmtime_r(&now, &time);
    std::ostringstream result;
    result << std::put_time(&time, "%Y-%m-%dT%H:%M:%SZ");
    return result.str();
}

}

ArtifactStore::ArtifactStore(const std::string& dbPath, const std::string& dataDirectory)
    : database_(dbPath), dataDirectory_(dataDirectory) {
    if (dataDirectory_.empty()) {
        throw AppError(400, "Artifact directory cannot be empty");
    }
    std::filesystem::create_directories(dataDirectory_);
    database_.execute("CREATE TABLE IF NOT EXISTS artifacts ("
                      "id TEXT PRIMARY KEY, student_id TEXT NOT NULL, assignment_id TEXT NOT NULL, "
                      "filename TEXT NOT NULL, size INTEGER NOT NULL CHECK(size >= 0), created_at TEXT NOT NULL)");
}

nlohmann::json ArtifactStore::save(const std::string& studentId,
                                   const std::string& assignmentId,
                                   const std::string& filename,
                                   const std::string& content) {
    validateId(studentId);
    validateId(assignmentId);
    validateFilename(filename);
    if (content.size() > MaxArtifactSize) {
        throw AppError(413, "Artifact exceeds the 1 MiB limit");
    }
    const std::lock_guard<std::mutex> lock(mutex_);
    std::string id;
    std::filesystem::path destination;
    do {
        id = makeId();
        destination = std::filesystem::path(dataDirectory_) / (id + ".source");
    } while (std::filesystem::exists(destination));
    const auto temporary = std::filesystem::path(dataDirectory_) / (id + ".tmp");
    const std::string createdAt = utcNow();
    const nlohmann::json result{{"id", id}, {"student_id", studentId},
                                {"assignment_id", assignmentId}, {"filename", filename},
                                {"size", content.size()}, {"created_at", createdAt}};
    Transaction transaction(database_);
    try {
        std::ofstream output(temporary, std::ios::binary);
        if (!output) {
            throw AppError(500, "Cannot create artifact file");
        }
        output.write(content.data(), static_cast<std::streamsize>(content.size()));
        output.close();
        if (!output) {
            throw AppError(500, "Cannot write artifact file");
        }
        std::filesystem::rename(temporary, destination);
        auto statement = database_.prepare("INSERT INTO artifacts(id,student_id,assignment_id,filename,size,created_at) "
                                           "VALUES(?,?,?,?,?,?)");
        statement.bind(1, id);
        statement.bind(2, studentId);
        statement.bind(3, assignmentId);
        statement.bind(4, filename);
        statement.bind(5, static_cast<std::int64_t>(content.size()));
        statement.bind(6, createdAt);
        (void)statement.step();
        transaction.commit();
    } catch (...) {
        std::error_code error;
        std::filesystem::remove(temporary, error);
        std::filesystem::remove(destination, error);
        throw;
    }
    return result;
}

nlohmann::json ArtifactStore::metadataLocked(const std::string& id) const {
    auto statement = database_.prepare("SELECT id,student_id,assignment_id,filename,size,created_at "
                                       "FROM artifacts WHERE id=?");
    statement.bind(1, id);
    if (!statement.step()) {
        throw AppError(404, "Artifact not found");
    }
    return {{"id", statement.text(0)}, {"student_id", statement.text(1)},
            {"assignment_id", statement.text(2)}, {"filename", statement.text(3)},
            {"size", statement.integer(4)}, {"created_at", statement.text(5)}};
}

nlohmann::json ArtifactStore::metadata(const std::string& id) const {
    validateId(id);
    const std::lock_guard<std::mutex> lock(mutex_);
    return metadataLocked(id);
}

std::string ArtifactStore::read(const std::string& id) const {
    validateId(id);
    const std::lock_guard<std::mutex> lock(mutex_);
    const auto artifact = metadataLocked(id);
    const auto size = artifact["size"].get<std::size_t>();
    if (size > MaxArtifactSize) {
        throw AppError(500, "Stored artifact has an invalid size");
    }
    const auto path = std::filesystem::path(dataDirectory_) / (id + ".source");
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw AppError(500, "Stored artifact file is unavailable");
    }
    std::string content(size, '\0');
    input.read(content.data(), static_cast<std::streamsize>(size));
    if (input.gcount() != static_cast<std::streamsize>(size) || input.peek() != std::char_traits<char>::eof()) {
        throw AppError(500, "Stored artifact file has an unexpected size");
    }
    return content;
}
