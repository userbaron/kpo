#ifndef ARTIFACTSTORE_HPP
#define ARTIFACTSTORE_HPP

#include "storage/Database.hpp"

#include <nlohmann/json.hpp>

#include <mutex>
#include <string>

class ArtifactStore {
public:
    ArtifactStore(const std::string& dbPath, const std::string& dataDirectory);

    [[nodiscard]] nlohmann::json save(const std::string& studentId,
                                      const std::string& assignmentId,
                                      const std::string& filename,
                                      const std::string& content);
    [[nodiscard]] nlohmann::json metadata(const std::string& id) const;
    [[nodiscard]] std::string read(const std::string& id) const;

private:
    [[nodiscard]] nlohmann::json metadataLocked(const std::string& id) const;

    Database database_;
    std::string dataDirectory_;
    mutable std::mutex mutex_;
};

#endif
