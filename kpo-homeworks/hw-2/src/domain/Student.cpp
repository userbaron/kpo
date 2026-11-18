#include "domain/Student.hpp"

#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <utility>

namespace {
bool blank(const std::string& value) {
    return std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return std::isspace(c) != 0;
    });
}
}

Student::Student(std::string id, std::string name)
    : id_(std::move(id)), name_(std::move(name)) {
    if (blank(id_)) {
        throw std::invalid_argument("Student id cannot be empty");
    }
    if (blank(name_)) {
        throw std::invalid_argument("Student name cannot be empty");
    }
}

const std::string& Student::id() const noexcept { return id_; }
const std::string& Student::name() const noexcept { return name_; }
const std::vector<Evaluation>& Student::evaluations() const noexcept { return evaluations_; }

void Student::evaluate(const Rubric& rubric, const std::string& criterionId,
                       double score, std::string comment) {
    const EvaluationFactory factory;
    auto evaluation = factory.create(rubric, criterionId, score, std::move(comment));
    for (auto& item : evaluations_) {
        if (item.criterionId() == criterionId) {
            item = std::move(evaluation);
            return;
        }
    }
    evaluations_.push_back(std::move(evaluation));
}

void Student::cancelEvaluation(const std::string& criterionId) {
    for (auto it = evaluations_.begin(); it != evaluations_.end(); ++it) {
        if (it->criterionId() == criterionId) {
            evaluations_.erase(it);
            return;
        }
    }
    throw std::invalid_argument("No evaluation for criterion: " + criterionId);
}
