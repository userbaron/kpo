#ifndef SCORE_HPP
#define SCORE_HPP

class Score {
public:
    explicit Score(double value);
    [[nodiscard]] double value() const noexcept;

private:
    double value_;
};

#endif
