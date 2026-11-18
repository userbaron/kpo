#include "domain/Rubric.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace {
bool blank(const std::string& value) {
    return std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return std::isspace(c) != 0;
    });
}
}

Criterion::Criterion(std::string id, std::string name, double maxScore, double weight)
    : id_(std::move(id)), name_(std::move(name)), maxScore_(maxScore), weight_(weight) {
    if (blank(id_)) {
        throw std::invalid_argument("Criterion id cannot be empty");
    }
    if (blank(name_)) {
        throw std::invalid_argument("Criterion name cannot be empty");
    }
    if (!std::isfinite(maxScore_) || maxScore_ <= 0.0) {
        throw std::invalid_argument("Maximum score must be finite and positive");
    }
    if (!std::isfinite(weight_) || weight_ <= 0.0) {
        throw std::invalid_argument("Weight must be finite and positive");
    }
}

const std::string& Criterion::id() const noexcept { return id_; }
const std::string& Criterion::name() const noexcept { return name_; }
double Criterion::maxScore() const noexcept { return maxScore_; }
double Criterion::weight() const noexcept { return weight_; }

Rubric::Rubric(std::vector<Criterion> criteria) : criteria_(std::move(criteria)) {
    double totalWeight = 0.0;
    for (std::size_t i = 0; i < criteria_.size(); ++i) {
        for (std::size_t j = 0; j < i; ++j) {
            if (criteria_[i].id() == criteria_[j].id()) {
                throw std::invalid_argument("Duplicate criterion id: " + criteria_[i].id());
            }
        }
        totalWeight += criteria_[i].weight();
    }
    if (!std::isfinite(totalWeight)) {
        throw std::invalid_argument("Total weight is too large");
    }
}

const Criterion& Rubric::criterion(const std::string& id) const {
    for (const auto& item : criteria_) {
        if (item.id() == id) {
            return item;
        }
    }
    throw std::invalid_argument("Unknown criterion: " + id);
}

const std::vector<Criterion>& Rubric::criteria() const noexcept { return criteria_; }

RubricBuilder::RubricBuilder(const Rubric& initial) : draft_(initial.criteria()) {}

RubricBuilder& RubricBuilder::addCriterion(Criterion criterion) {
    draft_.push_back(std::move(criterion));
    return *this;
}

Rubric RubricBuilder::build() const {
    return Rubric(draft_);
}
