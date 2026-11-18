#include "domain/Evaluation.hpp"
#include "domain/Rubric.hpp"

#include <stdexcept>
#include <utility>

Evaluation::Evaluation(std::string criterionId, Score score, std::string comment)
    : criterionId_(std::move(criterionId)), score_(score), comment_(std::move(comment)) {}

const std::string& Evaluation::criterionId() const noexcept { return criterionId_; }
const Score& Evaluation::score() const noexcept { return score_; }
const std::string& Evaluation::comment() const noexcept { return comment_; }

Evaluation EvaluationFactory::create(const Rubric& rubric, const std::string& criterionId,
                                     double score, std::string comment) const {
    const auto& criterion = rubric.criterion(criterionId);
    const Score checkedScore(score);
    if (checkedScore.value() > criterion.maxScore()) {
        throw std::invalid_argument("Score exceeds maximum for criterion: " + criterionId);
    }
    return Evaluation(criterionId, checkedScore, std::move(comment));
}
