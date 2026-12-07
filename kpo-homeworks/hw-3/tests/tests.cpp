#include "application/AppError.hpp"
#include "application/ArtifactStore.hpp"
#include "application/BuildLimits.hpp"
#include "application/BuildService.hpp"
#include "domain/BuildChecker.hpp"

#include <chrono>
#include <filesystem>
#include <functional>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>

using nlohmann::json;

#define CHECK(expression) do { if (!(expression)) throw std::runtime_error("Check failed: " #expression); } while (false)

namespace {

const std::string GoodSource = "int main() { return 0; }\n";
const std::string MissingId(32, '0');

struct TemporaryDirectory {
    TemporaryDirectory() {
        const auto time = std::chrono::steady_clock::now().time_since_epoch().count();
        path = std::filesystem::temp_directory_path() /
               ("vyshbuild-tests-" + std::to_string(time) + "-" + std::to_string(std::random_device{}()));
        std::filesystem::create_directories(path);
    }

    ~TemporaryDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }

    std::string file(const std::string& name) const { return (path / name).string(); }
    std::filesystem::path path;
};

template <typename Function>
void expectError(const Function& function, int status = 0) {
    try {
        function();
    } catch (const AppError& error) {
        CHECK(status == 0 || error.status() == status);
        return;
    }
    throw std::runtime_error("Expected a controlled application error");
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

}

int main() {
    Runner runner;

    runner.test("Artifact contents and submission metadata are preserved", [] {
        TemporaryDirectory directory;
        ArtifactStore store(directory.file("store.db"), directory.file("files"));
        const auto artifact = store.save("student-1", "hw-1", "main.cpp", GoodSource);
        CHECK(artifact.at("id").get<std::string>().size() == 32);
        CHECK(artifact.at("student_id") == "student-1");
        CHECK(artifact.at("assignment_id") == "hw-1");
        CHECK(artifact.at("filename") == "main.cpp");
        CHECK(artifact.at("size") == GoodSource.size());
        CHECK(artifact.contains("created_at"));
        CHECK(store.metadata(artifact.at("id")) == artifact);
        CHECK(store.read(artifact.at("id")) == GoodSource);
    });

    runner.test("Empty and binary artifacts can be stored without changing their bytes", [] {
        TemporaryDirectory directory;
        ArtifactStore store(directory.file("store.db"), directory.file("files"));
        const auto empty = store.save("student", "hw", "empty.cpp", "");
        CHECK(empty.at("size") == 0);
        CHECK(store.read(empty.at("id")).empty());
        const std::string binary("first\0second", 12);
        const auto artifact = store.save("student", "hw", "binary.cpp", binary);
        CHECK(store.read(artifact.at("id")) == binary);
    });

    runner.test("Invalid student and assignment identifiers are rejected", [] {
        TemporaryDirectory directory;
        ArtifactStore store(directory.file("store.db"), directory.file("files"));
        for (const std::string& value : {std::string{}, std::string("bad id"), std::string("../student")}) {
            expectError([&] { (void)store.save(value, "hw", "main.cpp", GoodSource); }, 400);
            expectError([&] { (void)store.save("student", value, "main.cpp", GoodSource); }, 400);
        }
        CHECK(store.save("student_1", "hw-1", "main.cpp", GoodSource).at("size") == GoodSource.size());
    });

    runner.test("Filenames cannot introduce filesystem paths or control characters", [] {
        TemporaryDirectory directory;
        ArtifactStore store(directory.file("store.db"), directory.file("files"));
        for (const std::string& name : {std::string{}, std::string("../main.cpp"),
                                        std::string("folder\\main.cpp"), std::string("main\n.cpp")}) {
            expectError([&] { (void)store.save("student", "hw", name, GoodSource); }, 400);
        }
        expectError([&] { (void)store.save("student", "hw", std::string(201, 'x'), GoodSource); }, 400);
    });

    runner.test("The artifact size limit is enforced before a file is accepted", [] {
        TemporaryDirectory directory;
        ArtifactStore store(directory.file("store.db"), directory.file("files"));
        const std::size_t limit = MaxArtifactSize;
        const std::string content(limit, 'x');
        const auto artifact = store.save("student", "hw", "large.cpp", content);
        CHECK(store.read(artifact.at("id")).size() == limit);
        expectError([&] { (void)store.save("student", "hw", "too-large.cpp", content + "x"); });
        CHECK(store.read(artifact.at("id")) == content);
    });

    runner.test("Artifacts survive reopening the store", [] {
        TemporaryDirectory directory;
        json artifact;
        {
            ArtifactStore store(directory.file("store.db"), directory.file("files"));
            artifact = store.save("student", "hw", "main.cpp", GoodSource);
        }
        ArtifactStore reopened(directory.file("store.db"), directory.file("files"));
        CHECK(reopened.metadata(artifact.at("id")) == artifact);
        CHECK(reopened.read(artifact.at("id")) == GoodSource);
        expectError([&] { (void)reopened.metadata(MissingId); }, 404);
        expectError([&] { (void)reopened.read(MissingId); }, 404);
    });

    runner.test("Ordinary C++ entry points pass the heuristic", [] {
        BuildChecker checker;
        for (const std::string& filename : {std::string("main.cpp"), std::string("main.cc"), std::string("main.cxx")}) {
            const auto report = checker.check(filename, GoodSource);
            CHECK(report.at("status") == "PASSED");
            CHECK(report.at("success") == true);
            CHECK(!report.at("checks").empty());
        }
    });

    runner.test("Empty source and unsupported file types produce failed reports", [] {
        BuildChecker checker;
        CHECK(checker.check("empty.cpp", "").at("success") == false);
        CHECK(checker.check("README.txt", "Project description").at("status") == "FAILED");
        CHECK(checker.check("archive.zip", GoodSource).at("success") == false);
    });

    runner.test("A main signature inside a comment or string is not an entry point", [] {
        BuildChecker checker;
        const std::string source = "/* int main() { return 0; } */\n"
                                   "const char* text = \"int main() {}\";\nint helper() { return 1; }\n";
        CHECK(checker.check("helper.cpp", source).at("success") == false);
    });

    runner.test("Braces inside strings and comments do not break a valid main", [] {
        BuildChecker checker;
        const std::string source = "int main() { const char* text = \"} {\"; "
                                   "char brace = '}'; /* } */ return 0; }\n";
        CHECK(checker.check("main.cpp", source).at("success") == true);
    });

    runner.test("Unbalanced braces and binary contents fail the heuristic", [] {
        BuildChecker checker;
        CHECK(checker.check("main.cpp", "int main() { return 0; ").at("success") == false);
        CHECK(checker.check("main.cpp", "int main() { return 0; }}").at("success") == false);
        std::string binary = GoodSource;
        binary.push_back('\0');
        CHECK(checker.check("main.cpp", binary).at("success") == false);
    });

    runner.test("Analyzing an artifact creates a report with its submission metadata", [] {
        TemporaryDirectory directory;
        ArtifactStore store(directory.file("store.db"), directory.file("files"));
        BuildService analysis(directory.file("analysis.db"));
        const auto artifact = store.save("student", "hw-1", "main.cpp", GoodSource);
        const auto report = analysis.analyze(artifact, GoodSource);
        CHECK(report.at("id") == artifact.at("id"));
        CHECK(report.at("artifact_id") == artifact.at("id"));
        CHECK(report.at("student_id") == "student");
        CHECK(report.at("assignment_id") == "hw-1");
        CHECK(report.at("success") == true);
        CHECK(analysis.report(report.at("id")) == report);
    });

    runner.test("Assignment summaries count passed and failed submissions separately", [] {
        TemporaryDirectory directory;
        ArtifactStore store(directory.file("store.db"), directory.file("files"));
        BuildService analysis(directory.file("analysis.db"));
        const auto good = store.save("first", "hw-1", "main.cpp", GoodSource);
        const auto bad = store.save("second", "hw-1", "helper.cpp", "int helper() { return 1; }");
        const auto other = store.save("third", "hw-2", "main.cpp", GoodSource);
        (void)analysis.analyze(good, GoodSource);
        (void)analysis.analyze(bad, store.read(bad.at("id")));
        (void)analysis.analyze(other, GoodSource);
        const auto report = analysis.reports("hw-1");
        CHECK(report.at("assignment_id") == "hw-1");
        CHECK(report.at("summary").at("total") == 2);
        CHECK(report.at("summary").at("passed") == 1);
        CHECK(report.at("summary").at("failed") == 1);
        CHECK(report.at("reports").size() == 2);
        CHECK(analysis.reports("missing").at("summary").at("total") == 0);
    });

    runner.test("Repeated analysis returns the saved report instead of overwriting it", [] {
        TemporaryDirectory directory;
        ArtifactStore store(directory.file("store.db"), directory.file("files"));
        BuildService analysis(directory.file("analysis.db"));
        const auto artifact = store.save("student", "hw", "main.cpp", GoodSource);
        const auto first = analysis.analyze(artifact, GoodSource);
        const std::string replacement(GoodSource.size(), 'x');
        CHECK(analysis.analyze(artifact, replacement) == first);
        expectError([&] { (void)analysis.analyze(artifact, GoodSource + "x"); }, 400);
        CHECK(analysis.reports("hw").at("summary").at("total") == 1);
    });

    runner.test("Reports persist in their own database independently of the store", [] {
        TemporaryDirectory directory;
        json artifact;
        json report;
        {
            ArtifactStore store(directory.file("store.db"), directory.file("files"));
            BuildService analysis(directory.file("analysis.db"));
            artifact = store.save("student", "hw", "main.cpp", GoodSource);
            report = analysis.analyze(artifact, GoodSource);
        }
        BuildService analysis(directory.file("analysis.db"));
        CHECK(analysis.report(report.at("id")) == report);
        CHECK(analysis.reports("hw").at("summary").at("passed") == 1);
        expectError([&] { (void)analysis.report(MissingId); }, 404);
        ArtifactStore store(directory.file("store.db"), directory.file("files"));
        CHECK(store.metadata(artifact.at("id")) == artifact);
        CHECK(store.read(artifact.at("id")) == GoodSource);
    });

    std::cout << "\nRESULT: " << runner.passed << " passed, " << runner.failed << " failed\n";
    return runner.failed == 0 ? 0 : 1;
}
