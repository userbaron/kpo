#ifndef RUBRIC_HPP
#define RUBRIC_HPP

#include <string>
#include <vector>

class Criterion {
public:
    Criterion(std::string id, std::string name, double maxScore, double weight);
    [[nodiscard]] const std::string& id() const noexcept;
    [[nodiscard]] const std::string& name() const noexcept;
    [[nodiscard]] double maxScore() const noexcept;
    [[nodiscard]] double weight() const noexcept;

private:
    std::string id_;
    std::string name_;
    double maxScore_;
    double weight_;
};

class Rubric {
public:
    Rubric() = default;
    [[nodiscard]] const Criterion& criterion(const std::string& id) const;
    [[nodiscard]] const std::vector<Criterion>& criteria() const noexcept;

private:
    friend class RubricBuilder;
    explicit Rubric(std::vector<Criterion> criteria);

    std::vector<Criterion> criteria_;
};

class RubricBuilder {
public:
    explicit RubricBuilder(const Rubric& initial = Rubric{});
    RubricBuilder& addCriterion(Criterion criterion);
    [[nodiscard]] Rubric build() const;

private:
    std::vector<Criterion> draft_;
};

#endif
