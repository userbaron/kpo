#include "domain/FinalScoreService.hpp"
#include "domain/Rubric.hpp"
#include "domain/ScoreLimits.hpp"
#include "domain/Student.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace {
void validateEvaluations(const Student& student, const Rubric& rubric) {
    for (const auto& evaluation : student.evaluations()) {
        const auto& criterion = rubric.criterion(evaluation.criterionId());
        if (evaluation.score().value() > criterion.maxScore()) {
            throw std::invalid_argument("Evaluation does not match the current rubric");
        }
    }
}

double scoreFor(const Student& student, const std::string& criterionId) {
    for (const auto& evaluation : student.evaluations()) {
        if (evaluation.criterionId() == criterionId) {
            return evaluation.score().value();
        }
    }
    return ScoreLimits::MissingScore;
}
}

double WeightedScoreStrategy::calculate(const Student& student, const Rubric& rubric) const {
    if (rubric.criteria().empty()) {
        return ScoreLimits::MinScore;
    }
    double totalWeight = 0.0;
    for (const auto& criterion : rubric.criteria()) {
        totalWeight += criterion.weight();
    }
    double result = 0.0;
    for (const auto& criterion : rubric.criteria()) {
        const double fraction = scoreFor(student, criterion.id()) / criterion.maxScore();
        result += fraction * (criterion.weight() / totalWeight);
    }
    return std::min(ScoreLimits::MaxFinalScore, result * ScoreLimits::MaxFinalScore);
}

double EqualWeightScoreStrategy::calculate(const Student& student, const Rubric& rubric) const {
    if (rubric.criteria().empty()) {
        return ScoreLimits::MinScore;
    }
    double result = 0.0;
    for (const auto& criterion : rubric.criteria()) {
        result += scoreFor(student, criterion.id()) / criterion.maxScore();
    }
    return std::min(ScoreLimits::MaxFinalScore,
                    result / static_cast<double>(rubric.criteria().size()) * ScoreLimits::MaxFinalScore);
}

FinalScoreService::FinalScoreService(const IScoreStrategy& strategy) : strategy_(strategy) {}

double FinalScoreService::calculate(const Student& student, const Rubric& rubric) const {
    validateEvaluations(student, rubric);
    const double result = strategy_.calculate(student, rubric);
    if (!std::isfinite(result) || result < ScoreLimits::MinScore || result > ScoreLimits::MaxFinalScore) {
        throw std::logic_error("Final score is outside the allowed range");
    }
    return result;
}
