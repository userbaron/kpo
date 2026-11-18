#ifndef FINALSCORESERVICE_HPP
#define FINALSCORESERVICE_HPP

class Student;
class Rubric;

class IScoreStrategy {
public:
    virtual ~IScoreStrategy() = default;
    [[nodiscard]] virtual double calculate(const Student& student, const Rubric& rubric) const = 0;
};

class WeightedScoreStrategy : public IScoreStrategy {
public:
    [[nodiscard]] double calculate(const Student& student, const Rubric& rubric) const override;
};

class EqualWeightScoreStrategy : public IScoreStrategy {
public:
    [[nodiscard]] double calculate(const Student& student, const Rubric& rubric) const override;
};

class FinalScoreService {
public:
    explicit FinalScoreService(const IScoreStrategy& strategy);
    [[nodiscard]] double calculate(const Student& student, const Rubric& rubric) const;

private:
    const IScoreStrategy& strategy_;
};

#endif
