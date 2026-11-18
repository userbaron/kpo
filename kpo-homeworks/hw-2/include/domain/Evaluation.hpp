#ifndef EVALUATION_HPP
#define EVALUATION_HPP

#include "domain/Score.hpp"

#include <string>

class Rubric;
class EvaluationFactory;

class Evaluation {
public:
    [[nodiscard]] const std::string& criterionId() const noexcept;
    [[nodiscard]] const Score& score() const noexcept;
    [[nodiscard]] const std::string& comment() const noexcept;

private:
    friend class EvaluationFactory;
    Evaluation(std::string criterionId, Score score, std::string comment);

    std::string criterionId_;
    Score score_;
    std::string comment_;
};

class EvaluationFactory {
public:
    [[nodiscard]] Evaluation create(const Rubric& rubric, const std::string& criterionId,
                                    double score, std::string comment = "") const;
};

#endif
