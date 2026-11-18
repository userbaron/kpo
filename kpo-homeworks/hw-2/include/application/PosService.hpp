#ifndef POSSERVICE_HPP
#define POSSERVICE_HPP

#include "application/ports/IResultExporter.hpp"
#include "application/ports/IRubricRepository.hpp"
#include "application/ports/IStudentRepository.hpp"
#include "domain/FinalScoreService.hpp"

#include <string>
#include <vector>

class PosService {
public:
    PosService(IStudentRepository& students, IRubricRepository& rubric,
               const FinalScoreService& finalScores, const IResultExporter& exporter);

    void addStudent(std::string id, std::string name);
    void addCriterion(std::string id, std::string name, double maxScore, double weight);
    void evaluate(const std::string& studentId, const std::string& criterionId,
                  double score, std::string comment = "");
    void cancelEvaluation(const std::string& studentId, const std::string& criterionId);

    [[nodiscard]] std::vector<Student> students() const;
    [[nodiscard]] Student student(const std::string& id) const;
    [[nodiscard]] Rubric rubric() const;
    [[nodiscard]] double finalScore(const std::string& studentId) const;
    [[nodiscard]] std::vector<StudentResult> results() const;
    void exportResults(const std::string& path) const;

private:
    IStudentRepository& students_;
    IRubricRepository& rubric_;
    const FinalScoreService& finalScores_;
    const IResultExporter& exporter_;
};

#endif
