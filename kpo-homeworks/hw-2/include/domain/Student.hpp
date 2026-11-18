#ifndef STUDENT_HPP
#define STUDENT_HPP

#include "domain/Evaluation.hpp"

#include <string>
#include <vector>

class Rubric;

class Student {
public:
    Student(std::string id, std::string name);
    [[nodiscard]] const std::string& id() const noexcept;
    [[nodiscard]] const std::string& name() const noexcept;
    [[nodiscard]] const std::vector<Evaluation>& evaluations() const noexcept;

    void evaluate(const Rubric& rubric, const std::string& criterionId,
                  double score, std::string comment = "");
    void cancelEvaluation(const std::string& criterionId);

private:
    std::string id_;
    std::string name_;
    std::vector<Evaluation> evaluations_;
};

#endif
