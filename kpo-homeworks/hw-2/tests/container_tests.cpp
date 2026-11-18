#include "app/AppContainer.hpp"
#include "app/ServiceContainer.hpp"

#include <functional>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

#define CHECK(expr) do { if (!(expr)) throw std::runtime_error("Check failed: " #expr); } while (false)

template <typename Exception, typename Function>
void expectException(const Function& function) {
    try {
        function();
    } catch (const Exception&) {
        return;
    }
    throw std::runtime_error("Expected exception was not thrown");
}

struct IValue {
    virtual ~IValue() = default;
    [[nodiscard]] virtual int value() const = 0;
};

struct Value final : IValue {
    [[nodiscard]] int value() const override { return 7; }
};

struct Dependent {
    explicit Dependent(IValue& value) : value_(value) {}
    IValue& value_;
};

int main() {
    int passed = 0;
    int failed = 0;
    const auto test = [&](const std::string& name, const std::function<void()>& body) {
        try {
            body();
            ++passed;
            std::cout << "[OK]   " << name << '\n';
        } catch (const std::exception& error) {
            ++failed;
            std::cerr << "[FAIL] " << name << " -> " << error.what() << '\n';
        }
    };

    test("Factory is lazy and creates only one instance per container", [] {
        int created = 0;
        ServiceContainer container;
        container.registerFactory<Value>([&](ServiceContainer&) {
            ++created;
            return std::make_shared<Value>();
        });
        CHECK(created == 0);
        Value& first = container.resolve<Value>();
        CHECK(created == 1);
        CHECK(&first == &container.resolve<Value>());
        CHECK(created == 1);
    });

    test("Factories resolve interface dependencies", [] {
        ServiceContainer container;
        container.registerFactory<IValue>([](ServiceContainer&) {
            return std::make_shared<Value>();
        });
        container.registerFactory<Dependent>([](ServiceContainer& services) {
            return std::make_shared<Dependent>(services.resolve<IValue>());
        });
        Dependent& dependent = container.resolve<Dependent>();
        CHECK(dependent.value_.value() == 7);
        CHECK(&dependent.value_ == &container.resolve<IValue>());
    });

    test("Missing, duplicate and empty registrations are rejected", [] {
        ServiceContainer container;
        expectException<std::logic_error>([&] { (void)container.resolve<Value>(); });
        expectException<std::invalid_argument>([&] { container.registerFactory<Value>({}); });
        container.registerFactory<Value>([](ServiceContainer&) {
            return std::make_shared<Value>();
        });
        expectException<std::invalid_argument>([&] {
            container.registerFactory<Value>([](ServiceContainer&) {
                return std::make_shared<Value>();
            });
        });
        CHECK(container.resolve<Value>().value() == 7);
    });

    test("Null result is rejected and a failed factory can be retried", [] {
        ServiceContainer container;
        int calls = 0;
        container.registerFactory<Value>([&](ServiceContainer&) {
            ++calls;
            return calls == 1 ? std::shared_ptr<Value>{} : std::make_shared<Value>();
        });
        expectException<std::logic_error>([&] { (void)container.resolve<Value>(); });
        CHECK(container.resolve<Value>().value() == 7);
        CHECK(calls == 2);
    });

    test("Circular dependencies are rejected without leaving the container stuck", [] {
        ServiceContainer container;
        bool createCycle = true;
        container.registerFactory<Value>([&](ServiceContainer& services) {
            if (createCycle) {
                (void)services.resolve<Value>();
            }
            return std::make_shared<Value>();
        });
        expectException<std::logic_error>([&] { (void)container.resolve<Value>(); });
        createCycle = false;
        CHECK(container.resolve<Value>().value() == 7);
    });

    test("Application factories wire services and keep containers isolated", [] {
        AppContainer first;
        AppContainer second;
        PosService& service = first.resolve<PosService>();
        service.addStudent("s1", "Anna");
        service.addCriterion("hw", "Homework", 20, 1);
        service.evaluate("s1", "hw", 16);
        CHECK(service.finalScore("s1") == 8);
        CHECK(first.resolve<IStudentRepository>().contains("s1"));
        CHECK(&service == &first.resolve<PosService>());
        CHECK(second.resolve<PosService>().students().empty());
    });

    std::cout << "\nCONTAINER RESULT: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
