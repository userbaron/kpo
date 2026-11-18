#include "infrastructure/InMemoryRepositories.hpp"

#include <stdexcept>

bool InMemoryStudentRepository::contains(const std::string& id) const {
    for (const Student& student : students_) {
        if (student.id() == id) {
            return true;
        }
    }
    return false;
}

Student InMemoryStudentRepository::get(const std::string& id) const {
    for (const Student& student : students_) {
        if (student.id() == id) {
            return student;
        }
    }
    throw std::invalid_argument("Unknown student id: " + id);
}

std::vector<Student> InMemoryStudentRepository::list() const {
    return students_;
}

void InMemoryStudentRepository::save(const Student& student) {
    for (Student& current : students_) {
        if (current.id() == student.id()) {
            current = student;
            return;
        }
    }
    students_.push_back(student);
}

Rubric InMemoryRubricRepository::get() const {
    return rubric_;
}

void InMemoryRubricRepository::save(const Rubric& rubric) {
    rubric_ = rubric;
}
