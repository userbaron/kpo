#ifndef IRUBRICREPOSITORY_HPP
#define IRUBRICREPOSITORY_HPP

#include "domain/Rubric.hpp"

class IRubricRepository {
public:
    virtual ~IRubricRepository() = default;

    [[nodiscard]] virtual Rubric get() const = 0;
    virtual void save(const Rubric& rubric) = 0;
};

#endif
