#include "application/PosService.hpp"
#include "application/ports/IResultExporter.hpp"
#include "app/ConsoleApp.hpp"
#include "domain/Evaluation.hpp"
#include "domain/FinalScoreService.hpp"
#include "domain/Rubric.hpp"
#include "domain/Score.hpp"
#include "domain/ScoreLimits.hpp"
#include "domain/Student.hpp"
#include "infrastructure/CsvResultExporter.hpp"
#include "infrastructure/InMemoryRepositories.hpp"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

void fail(const std::string& message, int line) {
    throw std::runtime_error("line " + std::to_string(line) + ": " + message);
}

#define CHECK(expr) do { if (!(expr)) fail("Check failed: " #expr, __LINE__); } while (false)
#define CHECK_EQ(a, b) do { if (!((a) == (b))) fail("Not equal: " #a " and " #b, __LINE__); } while (false)
#define CHECK_NEAR(a, b) do { if (!std::isfinite(a) || std::fabs((a) - (b)) > 1e-9) fail("Not close: " #a " and " #b, __LINE__); } while (false)

template<class Function>
void expectInvalidArgument(const Function& function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("Expected invalid_argument, but none was thrown");
}

void addCriterion(Rubric& rubric, Criterion criterion) {
    RubricBuilder builder(rubric);
    builder.addCriterion(std::move(criterion));
    rubric = builder.build();
}

struct Runner {
    int passed = 0;
    int failed = 0;

    void test(const std::string& name, const std::function<void()>& body) {
        try {
            body();
            ++passed;
            std::cout << "[OK]   " << name << '\n';
        } catch (const std::exception& error) {
            ++failed;
            std::cerr << "[FAIL] " << name << " -> " << error.what() << '\n';
        }
    }
};

struct FakeExporter final : IResultExporter {
    mutable int calls = 0;
    mutable std::string lastPath;
    mutable std::vector<StudentResult> lastResults;

    void exportResults(const std::vector<StudentResult>& results,
                       const std::string& path) const override {
        ++calls;
        lastPath = path;
        lastResults = results;
    }
};

struct TestApp {
    InMemoryStudentRepository students;
    InMemoryRubricRepository rubric;
    WeightedScoreStrategy strategy;
    FinalScoreService scores{strategy};
    FakeExporter exporter;
    PosService service{students, rubric, scores, exporter};
};

struct FixedScoreStrategy final : IScoreStrategy {
    explicit FixedScoreStrategy(double value) : value_(value) {}

    double calculate(const Student&, const Rubric&) const override {
        return value_;
    }

    double value_;
};

struct TemporaryFile {
    TemporaryFile() {
        const auto id = std::chrono::steady_clock::now().time_since_epoch().count();
        path = std::filesystem::temp_directory_path() /
               ("pos-results-" + std::to_string(id) + ".csv");
    }

    ~TemporaryFile() {
        std::error_code error;
        std::filesystem::remove(path, error);
    }

    std::filesystem::path path;
};

int main() {
    Runner runner;

    runner.test("Score accepts zero and rejects negative or non-finite values", [] {
        CHECK_NEAR(Score(ScoreLimits::MinScore).value(), ScoreLimits::MinScore);
        CHECK_NEAR(Score(12.5).value(), 12.5);
        expectInvalidArgument([] { Score score(ScoreLimits::MinScore - 0.1); });
        expectInvalidArgument([] { Score score(std::numeric_limits<double>::infinity()); });
        expectInvalidArgument([] { Score score(std::numeric_limits<double>::quiet_NaN()); });
    });

    runner.test("Criterion requires identifiers and positive finite maximum and weight", [] {
        Criterion criterion("code", "Code quality", 20, 0.25);
        expectInvalidArgument([] { Criterion criterion("", "Name", 10, 1); });
        expectInvalidArgument([] { Criterion criterion(" \t", "Name", 10, 1); });
        expectInvalidArgument([] { Criterion criterion("code", "  ", 10, 1); });
        for (double value : {0.0, -1.0, std::numeric_limits<double>::infinity(),
                             std::numeric_limits<double>::quiet_NaN()}) {
            expectInvalidArgument([&] { Criterion criterion("code", "Name", value, 1); });
            expectInvalidArgument([&] { Criterion criterion("code", "Name", 10, value); });
        }
    });

    runner.test("Rubric rejects duplicate and unknown criterion IDs", [] {
        Rubric rubric;
        addCriterion(rubric, Criterion("code", "Code", 10, 1));
        expectInvalidArgument([&] {
            addCriterion(rubric, Criterion("code", "Other code", 5, 2));
        });
        expectInvalidArgument([&] { (void)rubric.criterion("missing"); });
        CHECK_EQ(rubric.criteria().size(), 1u);
    });

    runner.test("Builder creates a rubric in batches and failed builds preserve the source", [] {
        Rubric source;
        addCriterion(source, Criterion("code", "Code", 10, 1));
        RubricBuilder builder(source);
        builder.addCriterion(Criterion("report", "Report", 5, 2))
               .addCriterion(Criterion("tests", "Tests", 20, 1));
        const Rubric complete = builder.build();
        CHECK_EQ(complete.criteria().size(), 3u);
        CHECK_EQ(source.criteria().size(), 1u);
        CHECK_EQ(complete.criterion("report").name(), "Report");

        builder.addCriterion(Criterion("code", "Duplicate", 10, 1));
        expectInvalidArgument([&] { (void)builder.build(); });
        CHECK_EQ(source.criteria().size(), 1u);
        CHECK_EQ(source.criterion("code").name(), "Code");
        CHECK_EQ(complete.criteria().size(), 3u);

        RubricBuilder overflowing(source);
        overflowing.addCriterion(Criterion("large1", "Large 1", 10,
                                           std::numeric_limits<double>::max()))
                   .addCriterion(Criterion("large2", "Large 2", 10,
                                           std::numeric_limits<double>::max()));
        expectInvalidArgument([&] { (void)overflowing.build(); });
        CHECK_EQ(source.criteria().size(), 1u);
    });

    runner.test("Factory links an evaluation to its criterion and checks the maximum", [] {
        Rubric rubric;
        addCriterion(rubric, Criterion("code", "Code", 20, 1));
        const double maxScore = rubric.criterion("code").maxScore();
        EvaluationFactory factory;
        const auto evaluation = factory.create(rubric, "code", maxScore, "Complete solution");
        CHECK_EQ(evaluation.criterionId(), "code");
        CHECK_NEAR(evaluation.score().value(), maxScore);
        CHECK_EQ(evaluation.comment(), "Complete solution");
        expectInvalidArgument([&] { (void)factory.create(rubric, "code", maxScore + 0.01); });
        expectInvalidArgument([&] { (void)factory.create(rubric, "missing", 1); });
    });

    runner.test("Student requires nonblank ID and name", [] {
        Student student("s1", "Anna");
        CHECK_EQ(student.id(), "s1");
        CHECK_EQ(student.name(), "Anna");
        expectInvalidArgument([] { Student student("", "Anna"); });
        expectInvalidArgument([] { Student student(" \t", "Anna"); });
        expectInvalidArgument([] { Student student("s1", "  "); });
    });

    runner.test("Repeated grading replaces one grade and its comment", [] {
        Rubric rubric;
        addCriterion(rubric, Criterion("code", "Code", 10, 1));
        Student student("s1", "Anna");
        student.evaluate(rubric, "code", 3, "First attempt");
        student.evaluate(rubric, "code", 8, "Fixed");
        CHECK_EQ(student.evaluations().size(), 1u);
        CHECK_NEAR(student.evaluations().front().score().value(), 8);
        CHECK_EQ(student.evaluations().front().comment(), "Fixed");
    });

    runner.test("Invalid replacement preserves the previous grade", [] {
        Rubric rubric;
        addCriterion(rubric, Criterion("code", "Code", 10, 1));
        Student student("s1", "Anna");
        student.evaluate(rubric, "code", 7, "Keep this");
        expectInvalidArgument([&] {
            student.evaluate(rubric, "code", rubric.criterion("code").maxScore() + 1, "Invalid");
        });
        expectInvalidArgument([&] { student.evaluate(rubric, "missing", 5); });
        CHECK_EQ(student.evaluations().size(), 1u);
        CHECK_NEAR(student.evaluations().front().score().value(), 7);
        CHECK_EQ(student.evaluations().front().comment(), "Keep this");
    });

    runner.test("Cancellation removes only the selected evaluation", [] {
        Rubric rubric;
        addCriterion(rubric, Criterion("code", "Code", 10, 1));
        addCriterion(rubric, Criterion("report", "Report", 10, 1));
        Student student("s1", "Anna");
        student.evaluate(rubric, "code", 7);
        student.evaluate(rubric, "report", 9);
        student.cancelEvaluation("code");
        CHECK_EQ(student.evaluations().size(), 1u);
        CHECK_EQ(student.evaluations().front().criterionId(), "report");
        student.cancelEvaluation("report");
        CHECK(student.evaluations().empty());
    });

    runner.test("Weighted strategy normalizes different maxima and relative weights", [] {
        Rubric rubric;
        addCriterion(rubric, Criterion("code", "Code", 20, 3));
        addCriterion(rubric, Criterion("report", "Report", 5, 1));
        Student student("s1", "Anna");
        student.evaluate(rubric, "code", 10);
        student.evaluate(rubric, "report", 5);
        WeightedScoreStrategy strategy;
        FinalScoreService service(strategy);
        CHECK_NEAR(service.calculate(student, rubric), 6.25);
    });

    runner.test("Replacing the strategy changes the result without changing grades", [] {
        Rubric rubric;
        addCriterion(rubric, Criterion("code", "Code", 20, 3));
        addCriterion(rubric, Criterion("report", "Report", 5, 1));
        Student student("s1", "Anna");
        student.evaluate(rubric, "code", 10);
        student.evaluate(rubric, "report", 5);
        WeightedScoreStrategy weighted;
        EqualWeightScoreStrategy equal;
        FinalScoreService weightedService(weighted);
        FinalScoreService equalService(equal);
        CHECK_NEAR(weightedService.calculate(student, rubric), 6.25);
        CHECK_NEAR(equalService.calculate(student, rubric), 7.5);
        CHECK_EQ(student.evaluations().size(), 2u);
    });

    runner.test("Missing grades contribute zero and stay in the denominator", [] {
        Rubric rubric;
        addCriterion(rubric, Criterion("code", "Code", 20, 3));
        addCriterion(rubric, Criterion("report", "Report", 5, 1));
        Student student("s1", "Anna");
        WeightedScoreStrategy weighted;
        EqualWeightScoreStrategy equal;
        FinalScoreService weightedService(weighted);
        FinalScoreService equalService(equal);
        CHECK_NEAR(weightedService.calculate(student, rubric), ScoreLimits::MinScore);
        student.evaluate(rubric, "code", 20);
        CHECK_NEAR(weightedService.calculate(student, rubric), 7.5);
        CHECK_NEAR(equalService.calculate(student, rubric), 5);
    });

    runner.test("Empty rubric produces zero for both strategies", [] {
        Student student("s1", "Anna");
        Rubric rubric;
        WeightedScoreStrategy weighted;
        EqualWeightScoreStrategy equal;
        FinalScoreService weightedService(weighted);
        FinalScoreService equalService(equal);
        CHECK_NEAR(weightedService.calculate(student, rubric), ScoreLimits::MinScore);
        CHECK_NEAR(equalService.calculate(student, rubric), ScoreLimits::MinScore);
    });

    runner.test("Domain service checks the final-score limits of a replacement strategy", [] {
        const Student student("s1", "Anna");
        const Rubric rubric;
        for (double value : {ScoreLimits::MinScore, ScoreLimits::MaxFinalScore}) {
            FixedScoreStrategy strategy(value);
            FinalScoreService service(strategy);
            CHECK_NEAR(service.calculate(student, rubric), value);
        }
        for (double value : {ScoreLimits::MinScore - 0.1, ScoreLimits::MaxFinalScore + 0.1,
                             std::numeric_limits<double>::infinity(),
                             std::numeric_limits<double>::quiet_NaN()}) {
            FixedScoreStrategy strategy(value);
            FinalScoreService service(strategy);
            bool rejected = false;
            try {
                (void)service.calculate(student, rubric);
            } catch (const std::logic_error&) {
                rejected = true;
            }
            CHECK(rejected);
        }
    });

    runner.test("New rubric criterion is included when an old result is recalculated", [] {
        Rubric rubric;
        addCriterion(rubric, Criterion("code", "Code", 10, 1));
        Student student("s1", "Anna");
        student.evaluate(rubric, "code", 10);
        WeightedScoreStrategy strategy;
        FinalScoreService service(strategy);
        CHECK_NEAR(service.calculate(student, rubric), ScoreLimits::MaxFinalScore);
        addCriterion(rubric, Criterion("report", "Report", 10, 1));
        CHECK_NEAR(service.calculate(student, rubric), 5);
        student.evaluate(rubric, "report", 10);
        CHECK_NEAR(service.calculate(student, rubric), ScoreLimits::MaxFinalScore);
    });

    runner.test("Application registers, grades and calculates a result", [] {
        TestApp app;
        app.service.addStudent("s1", "Anna");
        app.service.addCriterion("code", "Code", 20, 3);
        app.service.addCriterion("report", "Report", 5, 1);
        app.service.evaluate("s1", "code", 10, "Works");
        app.service.evaluate("s1", "report", 5);
        CHECK_EQ(app.service.students().size(), 1u);
        CHECK_EQ(app.service.rubric().criteria().size(), 2u);
        CHECK_NEAR(app.service.finalScore("s1"), 6.25);
        CHECK_EQ(app.service.student("s1").evaluations().size(), 2u);
    });

    runner.test("Duplicate IDs cannot overwrite existing students or criteria", [] {
        TestApp app;
        app.service.addStudent("s1", "Anna");
        app.service.addCriterion("code", "Code", 10, 1);
        expectInvalidArgument([&] { app.service.addStudent("s1", "Other name"); });
        expectInvalidArgument([&] { app.service.addCriterion("code", "Other code", 20, 2); });
        CHECK_EQ(app.service.students().size(), 1u);
        CHECK_EQ(app.service.student("s1").name(), "Anna");
        CHECK_EQ(app.service.rubric().criteria().size(), 1u);
        app.service.evaluate("s1", "code", 10);
        CHECK_NEAR(app.service.finalScore("s1"), 10);
    });

    runner.test("Unknown IDs and invalid grades leave saved student state intact", [] {
        TestApp app;
        app.service.addStudent("s1", "Anna");
        app.service.addCriterion("code", "Code", 10, 1);
        app.service.evaluate("s1", "code", 7, "Original");
        expectInvalidArgument([&] { (void)app.service.student("missing"); });
        expectInvalidArgument([&] { (void)app.service.finalScore("missing"); });
        expectInvalidArgument([&] { app.service.evaluate("missing", "code", 5); });
        expectInvalidArgument([&] { app.service.evaluate("s1", "missing", 5); });
        expectInvalidArgument([&] { app.service.evaluate("s1", "code", ScoreLimits::MinScore - 1); });
        expectInvalidArgument([&] {
            const double maxScore = app.service.rubric().criterion("code").maxScore();
            app.service.evaluate("s1", "code", maxScore + 1);
        });
        CHECK_EQ(app.service.students().size(), 1u);
        CHECK_NEAR(app.service.finalScore("s1"), 7);
        CHECK_EQ(app.service.student("s1").evaluations().front().comment(), "Original");
    });

    runner.test("Application cancellation is reflected in the final result", [] {
        TestApp app;
        app.service.addStudent("s1", "Anna");
        app.service.addCriterion("code", "Code", 10, 1);
        app.service.addCriterion("report", "Report", 10, 1);
        app.service.evaluate("s1", "code", 10);
        app.service.evaluate("s1", "report", 6);
        CHECK_NEAR(app.service.finalScore("s1"), 8);
        app.service.cancelEvaluation("s1", "code");
        CHECK_NEAR(app.service.finalScore("s1"), 3);
        CHECK_EQ(app.service.student("s1").evaluations().size(), 1u);
    });

    runner.test("Returned values cannot modify the repositories by accident", [] {
        TestApp app;
        app.service.addStudent("s1", "Anna");
        app.service.addCriterion("code", "Code", 10, 1);
        auto student = app.service.student("s1");
        auto rubric = app.service.rubric();
        student.evaluate(rubric, "code", 10);
        addCriterion(rubric, Criterion("report", "Report", 10, 1));
        CHECK(app.service.student("s1").evaluations().empty());
        CHECK_EQ(app.service.rubric().criteria().size(), 1u);
        CHECK_NEAR(app.service.finalScore("s1"), 0);
    });

    runner.test("Application exports through its port with calculated results", [] {
        TestApp app;
        app.service.addStudent("s1", "Anna");
        app.service.addCriterion("code", "Code", 10, 1);
        app.service.evaluate("s1", "code", 8);
        app.service.exportResults("chosen-file.csv");
        CHECK_EQ(app.exporter.calls, 1);
        CHECK_EQ(app.exporter.lastPath, "chosen-file.csv");
        CHECK_EQ(app.exporter.lastResults.size(), 1u);
        CHECK_EQ(app.exporter.lastResults.front().studentId, "s1");
        CHECK_EQ(app.exporter.lastResults.front().studentName, "Anna");
        CHECK_NEAR(app.exporter.lastResults.front().finalScore, 8);
    });

    runner.test("CSV adapter escapes quotes, separators and line breaks", [] {
        TemporaryFile file;
        CsvResultExporter exporter;
        const std::vector<StudentResult> results{{"s1", "Anna, \"A\";\nNext line", 7.5}};
        exporter.exportResults(results, file.path.string());
        std::ifstream input(file.path, std::ios::binary);
        CHECK(input.is_open());
        const std::string csv((std::istreambuf_iterator<char>(input)),
                              std::istreambuf_iterator<char>());
        CHECK(csv.find("s1") != std::string::npos);
        CHECK(csv.find("\"Anna, \"\"A\"\";\nNext line\"") != std::string::npos);
        CHECK(csv.find("7.5") != std::string::npos);
    });

    runner.test("Console handles malformed menu input and interrupted input", [] {
        TestApp app;
        ConsoleApp console(app.service);
        std::istringstream input("abc\n12abc\n999\n");
        std::ostringstream output;
        console.run(input, output);
        CHECK(!output.str().empty());
        CHECK(app.service.students().empty());
        CHECK(app.service.rubric().criteria().empty());
        std::istringstream interruptedInput("1\ns1\n");
        console.run(interruptedInput, output);
        CHECK(app.service.students().empty());
    });

    runner.test("Console registers, corrects and cancels a grade", [] {
        TestApp app;
        ConsoleApp console(app.service);
        std::istringstream input(
            "1\ns1\nAnna\n"
            "3\ncode\nCode\n20\n1\n"
            "3\nreport\nReport\n10\n1\n"
            "5\ns1\ncode\n12\nFirst attempt\n"
            "5\ns1\ncode\n16\nFixed\n"
            "5\ns1\nreport\n10\n\n"
            "7\ns1\nreport\n"
            "8\ns1\n9\n0\n");
        std::ostringstream output;
        console.run(input, output);
        CHECK_EQ(app.service.students().size(), 1u);
        CHECK_EQ(app.service.rubric().criteria().size(), 2u);
        CHECK_EQ(app.service.student("s1").evaluations().size(), 1u);
        CHECK_EQ(app.service.student("s1").evaluations().front().comment(), "Fixed");
        CHECK_NEAR(app.service.finalScore("s1"), 4);
    });

    std::cout << "\nRESULT: " << runner.passed << " passed, " << runner.failed << " failed\n";
    return runner.failed == 0 ? 0 : 1;
}
