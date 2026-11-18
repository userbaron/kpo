#ifndef INMEMORYREPOSITORIES_HPP
#define INMEMORYREPOSITORIES_HPP

#include "application/ports/IRubricRepository.hpp"
#include "application/ports/IStudentRepository.hpp"

class InMemoryStudentRepository final : public IStudentRepository {
public:
    [[nodiscard]] bool contains(const std::string& id) const override;
    [[nodiscard]] Student get(const std::string& id) const override;
    [[nodiscard]] std::vector<Student> list() const override;
    void save(const Student& student) override;

private:
    std::vector<Student> students_;
};

class InMemoryRubricRepository final : public IRubricRepository {
public:
    [[nodiscard]] Rubric get() const override;
    void save(const Rubric& rubric) override;

private:
    Rubric rubric_;
};

#endif
