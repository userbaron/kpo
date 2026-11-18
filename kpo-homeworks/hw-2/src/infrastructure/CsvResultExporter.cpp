#include "infrastructure/CsvResultExporter.hpp"

#include <fstream>
#include <iomanip>
#include <locale>
#include <stdexcept>

namespace {

std::string csvField(const std::string& text) {
    std::string result = "\"";
    for (char symbol : text) {
        if (symbol == '"') {
            result += '"';
        }
        result += symbol;
    }
    result += '"';
    return result;
}

}

void CsvResultExporter::exportResults(const std::vector<StudentResult>& results,
                                      const std::string& path) const {
    if (path.empty()) {
        throw std::invalid_argument("Export path is empty");
    }
    std::ofstream output(path);
    if (!output) {
        throw std::runtime_error("Cannot open export file: " + path);
    }
    output.imbue(std::locale::classic());
    output << "student_id,student_name,final_score\n";
    output << std::fixed << std::setprecision(6);
    for (const StudentResult& result : results) {
        output << csvField(result.studentId) << ',' << csvField(result.studentName)
               << ',' << result.finalScore << '\n';
    }
    output.close();
    if (!output) {
        throw std::runtime_error("Cannot write export file: " + path);
    }
}
