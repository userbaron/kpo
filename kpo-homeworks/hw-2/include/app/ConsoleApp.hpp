#ifndef CONSOLEAPP_HPP
#define CONSOLEAPP_HPP

#include "application/PosService.hpp"

#include <iosfwd>
#include <string>

class ConsoleApp final {
public:
    explicit ConsoleApp(PosService& service);
    void run(std::istream& in, std::ostream& out);

private:
    static std::string ask(std::istream& in, std::ostream& out, const std::string& question);
    static int askInt(std::istream& in, std::ostream& out, const std::string& question);
    static double askDouble(std::istream& in, std::ostream& out, const std::string& question);

    void addStudent(std::istream& in, std::ostream& out);
    void addCriterion(std::istream& in, std::ostream& out);
    void evaluate(std::istream& in, std::ostream& out);
    void showStudents(std::ostream& out) const;
    void showRubric(std::ostream& out) const;
    void showEvaluations(std::istream& in, std::ostream& out) const;
    void showResults(std::ostream& out) const;

    PosService& service_;
};

#endif
