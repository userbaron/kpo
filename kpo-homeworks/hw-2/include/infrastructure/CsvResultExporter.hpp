#ifndef CSVRESULTEXPORTER_HPP
#define CSVRESULTEXPORTER_HPP

#include "application/ports/IResultExporter.hpp"

class CsvResultExporter final : public IResultExporter {
public:
    void exportResults(const std::vector<StudentResult>& results,
                       const std::string& path) const override;
};

#endif
