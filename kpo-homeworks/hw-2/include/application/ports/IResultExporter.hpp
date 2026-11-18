#ifndef IRESULTEXPORTER_HPP
#define IRESULTEXPORTER_HPP

#include "application/StudentResult.hpp"

#include <string>
#include <vector>

class IResultExporter {
public:
    virtual ~IResultExporter() = default;

    virtual void exportResults(const std::vector<StudentResult>& results,
                               const std::string& path) const = 0;
};

#endif
