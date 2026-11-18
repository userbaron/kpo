#include "app/ConsoleApp.hpp"

#include "app/DemoScenario.hpp"
#include "domain/ScoreLimits.hpp"

#include <exception>
#include <istream>
#include <locale>
#include <ostream>
#include <sstream>
#include <stdexcept>

namespace {
struct EndOfInput : std::exception {};

template <typename T>
T parseNumber(const std::string& text) {
    std::istringstream input(text);
    input.imbue(std::locale::classic());
    T value{};
    input >> value;
    if (!input) {
        throw std::invalid_argument("Enter a valid number (use a dot for decimals)");
    }
    input >> std::ws;
    if (!input.eof()) {
        throw std::invalid_argument("Unexpected characters after the number");
    }
    return value;
}
}

ConsoleApp::ConsoleApp(PosService& service) : service_(service) {}

std::string ConsoleApp::ask(std::istream& in, std::ostream& out, const std::string& question) {
    out << question << ": ";
    std::string answer;
    if (!std::getline(in, answer)) {
        throw EndOfInput{};
    }
    return answer;
}

int ConsoleApp::askInt(std::istream& in, std::ostream& out, const std::string& question) {
    return parseNumber<int>(ask(in, out, question));
}

double ConsoleApp::askDouble(std::istream& in, std::ostream& out, const std::string& question) {
    return parseNumber<double>(ask(in, out, question));
}

void ConsoleApp::addStudent(std::istream& in, std::ostream& out) {
    const auto id = ask(in, out, "Student ID");
    const auto name = ask(in, out, "Student name");
    service_.addStudent(id, name);
    out << "Student added.\n";
}

void ConsoleApp::addCriterion(std::istream& in, std::ostream& out) {
    const auto id = ask(in, out, "Criterion ID");
    const auto name = ask(in, out, "Criterion name");
    const auto maxScore = askDouble(in, out, "Maximum score");
    const auto weight = askDouble(in, out, "Weight (positive number)");
    service_.addCriterion(id, name, maxScore, weight);
    out << "Criterion added.\n";
}

void ConsoleApp::evaluate(std::istream& in, std::ostream& out) {
    const auto studentId = ask(in, out, "Student ID");
    const auto criterionId = ask(in, out, "Criterion ID");
    const auto score = askDouble(in, out, "Score");
    const auto comment = ask(in, out, "Comment (may be empty)");
    service_.evaluate(studentId, criterionId, score, comment);
    out << "Evaluation saved (previous score for this criterion is replaced).\n";
}

void ConsoleApp::showStudents(std::ostream& out) const {
    const auto students = service_.students();
    if (students.empty()) {
        out << "No students yet.\n";
        return;
    }
    for (const auto& student : students) {
        out << student.id() << " | " << student.name() << '\n';
    }
}

void ConsoleApp::showRubric(std::ostream& out) const {
    const auto rubric = service_.rubric();
    if (rubric.criteria().empty()) {
        out << "No criteria yet.\n";
        return;
    }
    for (const auto& criterion : rubric.criteria()) {
        out << criterion.id() << " | " << criterion.name()
            << " | max: " << criterion.maxScore()
            << " | weight: " << criterion.weight() << '\n';
    }
}

void ConsoleApp::showEvaluations(std::istream& in, std::ostream& out) const {
    const auto id = ask(in, out, "Student ID");
    const auto student = service_.student(id);
    const auto rubric = service_.rubric();
    out << student.id() << " | " << student.name() << '\n';
    if (student.evaluations().empty()) {
        out << "No evaluations yet.\n";
        return;
    }
    for (const auto& evaluation : student.evaluations()) {
        const auto& criterion = rubric.criterion(evaluation.criterionId());
        out << criterion.id() << " | " << criterion.name() << " | "
            << evaluation.score().value() << '/' << criterion.maxScore();
        if (!evaluation.comment().empty()) {
            out << " | " << evaluation.comment();
        }
        out << '\n';
    }
}

void ConsoleApp::showResults(std::ostream& out) const {
    const auto results = service_.results();
    if (results.empty()) {
        out << "No students yet.\n";
        return;
    }
    for (const auto& result : results) {
        out << result.studentId << " | " << result.studentName
            << " | final: " << result.finalScore << '/' << ScoreLimits::MaxFinalScore << '\n';
    }
}

void ConsoleApp::run(std::istream& in, std::ostream& out) {
    out << "Welcome to POS! Final scores use criterion weights, on a "
        << ScoreLimits::MinScore << '-' << ScoreLimits::MaxFinalScore << " scale.\n"
        << "Missing evaluations count as " << ScoreLimits::MissingScore << ".\n";
    while (true) {
        out << "\n1. Add student\n2. List students\n"
               "3. Add criterion\n4. Show rubric\n"
               "5. Set or correct evaluation\n6. Show student evaluations\n"
               "7. Cancel evaluation\n8. Student final score\n"
               "9. All final scores\n10. Export final scores to CSV\n"
               "11. Run demo scenarios\n0. Exit\n";
        try {
            const int choice = askInt(in, out, "Menu option");
            if (choice == 0) {
                out << "Goodbye!\n";
                return;
            }
            if (choice == 1) {
                addStudent(in, out);
            } else if (choice == 2) {
                showStudents(out);
            } else if (choice == 3) {
                addCriterion(in, out);
            } else if (choice == 4) {
                showRubric(out);
            } else if (choice == 5) {
                evaluate(in, out);
            } else if (choice == 6) {
                showEvaluations(in, out);
            } else if (choice == 7) {
                const auto studentId = ask(in, out, "Student ID");
                const auto criterionId = ask(in, out, "Criterion ID");
                service_.cancelEvaluation(studentId, criterionId);
                out << "Evaluation cancelled.\n";
            } else if (choice == 8) {
                const auto studentId = ask(in, out, "Student ID");
                const double score = service_.finalScore(studentId);
                out << "Final score: " << score << '/' << ScoreLimits::MaxFinalScore << '\n';
            } else if (choice == 9) {
                showResults(out);
            } else if (choice == 10) {
                const auto path = ask(in, out, "CSV file path");
                service_.exportResults(path);
                out << "Final scores exported to " << path << '\n';
            } else if (choice == 11) {
                runDemoScenario(out, "pos-demo.csv");
            } else {
                out << "Unknown menu option.\n";
            }
        } catch (const EndOfInput&) {
            out << "\nInput ended. Goodbye!\n";
            return;
        } catch (const std::exception& error) {
            out << "Error: " << error.what() << '\n';
        }
    }
}
