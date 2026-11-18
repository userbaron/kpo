#include "app/DemoScenario.hpp"

#include "app/AppContainer.hpp"
#include "domain/FinalScoreService.hpp"
#include "domain/ScoreLimits.hpp"

#include <ostream>
#include <stdexcept>

void runDemoScenario(std::ostream& out, const std::string& exportPath) {
    AppContainer container;
    auto& service = container.resolve<PosService>();

    out << "=== POS DEMO SCENARIOS ===\n";
    out << "\n[1] Register students and criteria.\n";
    service.addStudent("S-1", "Anna Ivanova");
    service.addStudent("S-2", "Ivan Petrov");
    service.addCriterion("HW", "Homework", 10.0, 0.4);
    service.addCriterion("EXAM", "Exam", 20.0, 0.6);
    for (const auto& student : service.students()) {
        out << student.id() << " | " << student.name() << '\n';
    }
    const auto rubric = service.rubric();
    for (const auto& criterion : rubric.criteria()) {
        out << criterion.id() << " | " << criterion.name()
            << " | max: " << criterion.maxScore()
            << " | weight: " << criterion.weight() << '\n';
    }

    out << "\n[2] Evaluate, correct, cancel and restore.\n";
    service.evaluate("S-1", "HW", 7.0, "First attempt");
    service.evaluate("S-1", "HW", 8.0, "Corrected score");
    service.evaluate("S-1", "EXAM", 18.0);
    service.cancelEvaluation("S-1", "EXAM");
    out << "S-1 after cancelling exam: " << service.finalScore("S-1")
        << '/' << ScoreLimits::MaxFinalScore << '\n';
    service.evaluate("S-1", "EXAM", 18.0, "Restored after cancellation");
    service.evaluate("S-2", "HW", 6.0);
    out << "S-1: homework corrected from 7 to 8; exam restored to 18.\n"
           "S-2: homework 6, exam missing and counted as zero.\n";

    out << "\n[3] Invalid evaluations are rejected.\n";
    try {
        service.evaluate("S-1", "HW", 12.0);
    } catch (const std::invalid_argument& error) {
        out << "Expected score error: " << error.what() << '\n';
    }
    try {
        service.evaluate("S-1", "UNKNOWN", 5.0);
    } catch (const std::invalid_argument& error) {
        out << "Expected rubric error: " << error.what() << '\n';
    }

    out << "\n[4] Calculate current final scores.\n";
    for (const auto& result : service.results()) {
        out << result.studentId << " | " << result.studentName
            << " | final: " << result.finalScore << '/' << ScoreLimits::MaxFinalScore << '\n';
    }
    EqualWeightScoreStrategy equalWeights;
    FinalScoreService equalCalculator(equalWeights);
    out << "S-1 with equal weights (alternative strategy): "
        << equalCalculator.calculate(service.student("S-1"), service.rubric())
        << '/' << ScoreLimits::MaxFinalScore << '\n';

    out << "\n[5] Export final scores.\n";
    service.exportResults(exportPath);
    out << "CSV written to " << exportPath << '\n';
    out << "DEMO SUMMARY: 2 students, 2 criteria; weighted finals 8.6 and 2.4.\n";
}
