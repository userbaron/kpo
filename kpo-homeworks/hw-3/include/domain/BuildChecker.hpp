#ifndef BUILDCHECKER_HPP
#define BUILDCHECKER_HPP

#include <nlohmann/json.hpp>

#include <string>

class BuildChecker {
public:
    [[nodiscard]] nlohmann::json check(const std::string& filename,
                                       const std::string& content) const;
};

#endif
