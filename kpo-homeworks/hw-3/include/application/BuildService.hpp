#ifndef BUILDSERVICE_HPP
#define BUILDSERVICE_HPP

#include "domain/BuildChecker.hpp"
#include "storage/Database.hpp"

#include <nlohmann/json.hpp>

#include <mutex>
#include <string>

class BuildService {
public:
    explicit BuildService(const std::string& dbPath);

    [[nodiscard]] nlohmann::json analyze(const nlohmann::json& artifactMetadata,
                                         const std::string& content);
    [[nodiscard]] nlohmann::json report(const std::string& id) const;
    [[nodiscard]] nlohmann::json reports(const std::string& assignmentId) const;

private:
    Database database_;
    BuildChecker checker_;
    mutable std::mutex mutex_;
};

#endif
