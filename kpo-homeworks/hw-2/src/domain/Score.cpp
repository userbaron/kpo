#include "domain/Score.hpp"
#include "domain/ScoreLimits.hpp"

#include <cmath>
#include <stdexcept>

Score::Score(double value) : value_(value) {
    if (!std::isfinite(value_) || value_ < ScoreLimits::MinScore) {
        throw std::invalid_argument("Score must be finite and non-negative");
    }
}

double Score::value() const noexcept { return value_; }
