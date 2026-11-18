#include "application/PosService.hpp"

#include <stdexcept>
#include <utility>

PosService::PosService(IStudentRepository& students, IRubricRepository& rubric,
                       const FinalScoreService& finalScores, const IResultExporter& exporter)
    : students_(students), rubric_(rubric), finalScores_(finalScores), exporter_(exporter) {}

void PosService::addStudent(std::string id, std::string name) {
    if (students_.contains(id)) {
        throw std::invalid_argument("Duplicate student id: " + id);
    }
    students_.save(Student(std::move(id), std::move(name)));
}

void PosService::addCriterion(std::string id, std::string name, double maxScore, double weight) {
    RubricBuilder builder(rubric_.get());
    builder.addCriterion(Criterion(std::move(id), std::move(name), maxScore, weight));
    rubric_.save(builder.build());
}

void PosService::evaluate(const std::string& studentId, const std::string& criterionId,
                          double score, std::string comment) {
    Student current = students_.get(studentId);
    current.evaluate(rubric_.get(), criterionId, score, std::move(comment));
    students_.save(current);
}

void PosService::cancelEvaluation(const std::string& studentId, const std::string& criterionId) {
    Student current = students_.get(studentId);
    (void)rubric_.get().criterion(criterionId);
    current.cancelEvaluation(criterionId);
    students_.save(current);
}

std::vector<Student> PosService::students() const {
    return students_.list();
}

Student PosService::student(const std::string& id) const {
    return students_.get(id);
}

Rubric PosService::rubric() const {
    return rubric_.get();
}

double PosService::finalScore(const std::string& studentId) const {
    return finalScores_.calculate(students_.get(studentId), rubric_.get());
}

std::vector<StudentResult> PosService::results() const {
    std::vector<StudentResult> result;
    const Rubric currentRubric = rubric_.get();
    for (const Student& current : students_.list()) {
        result.push_back({current.id(), current.name(), finalScores_.calculate(current, currentRubric)});
    }
    return result;
}

void PosService::exportResults(const std::string& path) const {
    exporter_.exportResults(results(), path);
}
