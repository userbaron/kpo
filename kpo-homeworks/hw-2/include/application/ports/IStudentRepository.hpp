#ifndef ISTUDENTREPOSITORY_HPP
#define ISTUDENTREPOSITORY_HPP

#include "domain/Student.hpp"

#include <string>
#include <vector>

class IStudentRepository {
public:
    virtual ~IStudentRepository() = default;

    [[nodiscard]] virtual bool contains(const std::string& id) const = 0;
    [[nodiscard]] virtual Student get(const std::string& id) const = 0;
    [[nodiscard]] virtual std::vector<Student> list() const = 0;
    virtual void save(const Student& student) = 0;
};

#endif
