#include "application/AppError.hpp"
#include "application/OrdersService.hpp"
#include "application/PaymentsService.hpp"

#include <sqlite3.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <functional>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using nlohmann::json;

#define CHECK(expression) do { if (!(expression)) throw std::runtime_error("Check failed: " #expression); } while (false)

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

template <typename Function>
void expectError(int status, const Function& function) {
    try {
        function();
    } catch (const AppError& error) {
        CHECK(error.status() == status);
        return;
    }
    throw std::runtime_error("Expected application error");
}

template <typename Function>
void expectException(const Function& function) {
    try {
        function();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error("Expected exception");
}

struct TemporaryDirectory {
    TemporaryDirectory() {
        static std::atomic<int> next{0};
        const auto time = std::chrono::steady_clock::now().time_since_epoch().count();
        path = std::filesystem::temp_directory_path() /
               ("market-tests-" + std::to_string(time) + "-" + std::to_string(next++));
        std::filesystem::create_directory(path);
    }

    ~TemporaryDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }

    std::string ordersPath() const { return (path / "orders.db").string(); }
    std::string paymentsPath() const { return (path / "payments.db").string(); }

    std::filesystem::path path;
};

struct TestSystem {
    TemporaryDirectory files;
    OrdersService orders{files.ordersPath()};
    PaymentsService payments{files.paymentsPath()};
};

json paymentRequest(const std::string& orderId, std::int64_t amount,
                    const std::string& userId = "u1", const std::string& eventId = "") {
    return {{"event_id", eventId.empty() ? "pay:" + orderId : eventId},
            {"type", "payment.requested"}, {"order_id", orderId},
            {"user_id", userId}, {"amount", amount}};
}

void parallel(int count, const std::function<void(int)>& action) {
    std::atomic<bool> start{false};
    std::vector<std::exception_ptr> errors(count);
    std::vector<std::thread> threads;
    for (int i = 0; i < count; ++i) {
        threads.emplace_back([&, i] {
            while (!start.load()) {
                std::this_thread::yield();
            }
            try {
                action(i);
            } catch (...) {
                errors[i] = std::current_exception();
            }
        });
    }
    start.store(true);
    for (std::thread& thread : threads) {
        thread.join();
    }
    for (const std::exception_ptr& error : errors) {
        if (error) {
            std::rethrow_exception(error);
        }
    }
}

void executeSql(const std::string& path, const std::string& sql) {
    sqlite3* raw = nullptr;
    const int opened = sqlite3_open(path.c_str(), &raw);
    const std::unique_ptr<sqlite3, decltype(&sqlite3_close)> database(raw, &sqlite3_close);
    if (opened != SQLITE_OK) {
        throw std::runtime_error("Cannot open test database");
    }
    char* message = nullptr;
    if (sqlite3_exec(database.get(), sql.c_str(), nullptr, nullptr, &message) != SQLITE_OK) {
        const std::string error = message == nullptr ? "SQL failed" : message;
        sqlite3_free(message);
        throw std::runtime_error(error);
    }
}

int main() {
    Runner runner;

    runner.test("Accounts are unique per user and balances are separate", [] {
        TestSystem system;
        CHECK(system.payments.createAccount("u1").at("balance") == 0);
        CHECK(system.payments.createAccount("u2").at("balance") == 0);
        expectError(409, [&] { (void)system.payments.createAccount("u1"); });
        expectError(400, [&] { (void)system.payments.createAccount(""); });
        (void)system.payments.topUp("u1", 250);
        CHECK(system.payments.balance("u1").at("balance") == 250);
        CHECK(system.payments.balance("u2").at("balance") == 0);
        expectError(404, [&] { (void)system.payments.balance("missing"); });
    });

    runner.test("Invalid top-ups cannot change a balance", [] {
        TestSystem system;
        (void)system.payments.createAccount("u1");
        (void)system.payments.topUp("u1", 500);
        for (const std::int64_t amount : {std::int64_t{0}, std::int64_t{-1},
                                         std::numeric_limits<std::int64_t>::max()}) {
            expectError(400, [&] { (void)system.payments.topUp("u1", amount); });
        }
        expectError(404, [&] { (void)system.payments.topUp("missing", 100); });
        CHECK(system.payments.balance("u1").at("balance") == 500);
    });

    runner.test("The balance cannot overflow its allowed maximum", [] {
        TestSystem system;
        (void)system.payments.createAccount("u1");
        (void)system.payments.topUp("u1", 1'000'000'000'000);
        expectError(400, [&] { (void)system.payments.topUp("u1", 1); });
        CHECK(system.payments.balance("u1").at("balance") == 1'000'000'000'000);
    });

    runner.test("Order creation stores NEW order and its payment request", [] {
        TestSystem system;
        const json order = system.orders.createOrder("u1", 300, "A notebook");
        const std::string id = order.at("id");
        CHECK(order.at("status") == "NEW");
        CHECK(order.at("user_id") == "u1");
        CHECK(order.at("description") == "A notebook");
        CHECK(system.orders.getOrder("u1", id) == order);
        CHECK(system.orders.listOrders("u1").size() == 1);
        CHECK(system.orders.listOrders("u2").empty());
        const auto messages = system.orders.pendingMessages();
        CHECK(messages.size() == 1);
        CHECK(messages.front().payload.at("order_id") == id);
        CHECK(messages.front().payload.at("amount") == 300);
        CHECK(messages.front().payload.at("type") == "payment.requested");
        expectError(404, [&] { (void)system.orders.getOrder("u2", id); });
        expectError(404, [&] { (void)system.orders.getOrder("u1", "missing"); });
    });

    runner.test("Rejected order creation leaves neither order nor outbox entry", [] {
        TestSystem system;
        expectError(400, [&] { (void)system.orders.createOrder("", 100, "Item"); });
        expectError(400, [&] { (void)system.orders.createOrder("u1", 0, "Item"); });
        expectError(400, [&] { (void)system.orders.createOrder("u1", -1, "Item"); });
        expectError(400, [&] {
            (void)system.orders.createOrder("u1", std::numeric_limits<std::int64_t>::max(), "Item");
        });
        CHECK(system.orders.listOrders("u1").empty());
        CHECK(system.orders.pendingMessages().empty());
    });

    runner.test("Successful payment finishes the order and debits its amount", [] {
        TestSystem system;
        (void)system.payments.createAccount("u1");
        (void)system.payments.topUp("u1", 1000);
        const json order = system.orders.createOrder("u1", 300, "Book");
        system.payments.handleEvent(system.orders.pendingMessages().front().payload);
        const json result = system.payments.pendingMessages().front().payload;
        CHECK(result.at("success") == true);
        system.orders.handleEvent(result);
        CHECK(system.orders.getOrder("u1", order.at("id")).at("status") == "FINISHED");
        CHECK(system.payments.balance("u1").at("balance") == 700);
    });

    runner.test("Insufficient funds cancel the order without a debit", [] {
        TestSystem system;
        (void)system.payments.createAccount("u1");
        (void)system.payments.topUp("u1", 100);
        const json order = system.orders.createOrder("u1", 300, "Book");
        system.payments.handleEvent(system.orders.pendingMessages().front().payload);
        const json result = system.payments.pendingMessages().front().payload;
        CHECK(result.at("success") == false);
        system.orders.handleEvent(result);
        CHECK(system.orders.getOrder("u1", order.at("id")).at("status") == "CANCELLED");
        CHECK(system.payments.balance("u1").at("balance") == 100);
    });

    runner.test("An order without an account receives a failure result", [] {
        TestSystem system;
        const json order = system.orders.createOrder("u1", 300, "Book");
        system.payments.handleEvent(system.orders.pendingMessages().front().payload);
        const json result = system.payments.pendingMessages().front().payload;
        CHECK(result.at("success") == false);
        system.orders.handleEvent(result);
        CHECK(system.orders.getOrder("u1", order.at("id")).at("status") == "CANCELLED");
    });

    runner.test("Replaying the same event cannot debit twice", [] {
        TestSystem system;
        (void)system.payments.createAccount("u1");
        (void)system.payments.topUp("u1", 1000);
        const json request = paymentRequest("order-1", 300);
        system.payments.handleEvent(request);
        system.payments.handleEvent(request);
        CHECK(system.payments.balance("u1").at("balance") == 700);
        CHECK(system.payments.pendingMessages().size() == 1);
    });

    runner.test("A different event ID for an already paid order cannot debit again", [] {
        TestSystem system;
        (void)system.payments.createAccount("u1");
        (void)system.payments.topUp("u1", 1000);
        system.payments.handleEvent(paymentRequest("order-1", 300));
        system.payments.handleEvent(paymentRequest("order-1", 300, "u1", "duplicate-event"));
        CHECK(system.payments.balance("u1").at("balance") == 700);
        CHECK(system.payments.pendingMessages().size() == 1);
    });

    runner.test("A failed order remains failed after a later top-up and replay", [] {
        TestSystem system;
        (void)system.payments.createAccount("u1");
        system.payments.handleEvent(paymentRequest("order-1", 300));
        (void)system.payments.topUp("u1", 1000);
        system.payments.handleEvent(paymentRequest("order-1", 300));
        system.payments.handleEvent(paymentRequest("order-1", 300, "u1", "another-event"));
        CHECK(system.payments.balance("u1").at("balance") == 1000);
        CHECK(system.payments.pendingMessages().size() == 1);
        CHECK(system.payments.pendingMessages().front().payload.at("success") == false);
    });

    runner.test("Duplicate completion is harmless and foreign order access is rejected", [] {
        TestSystem system;
        (void)system.payments.createAccount("u1");
        (void)system.payments.topUp("u1", 1000);
        const json order = system.orders.createOrder("u1", 300, "Book");
        system.payments.handleEvent(system.orders.pendingMessages().front().payload);
        const json result = system.payments.pendingMessages().front().payload;
        system.orders.handleEvent(result);
        system.orders.handleEvent(result);
        CHECK(system.orders.getOrder("u1", order.at("id")).at("status") == "FINISHED");
        CHECK(system.orders.listOrders("u2").empty());
        expectError(404, [&] { (void)system.orders.getOrder("u2", order.at("id")); });
    });

    runner.test("Order and outbox survive reopening and publication is recorded", [] {
        TemporaryDirectory files;
        std::string orderId;
        std::string messageId;
        {
            OrdersService orders(files.ordersPath());
            orderId = orders.createOrder("u1", 300, "Book").at("id");
            messageId = orders.pendingMessages().front().id;
        }
        {
            OrdersService orders(files.ordersPath());
            CHECK(orders.getOrder("u1", orderId).at("status") == "NEW");
            CHECK(orders.pendingMessages().size() == 1);
            CHECK(orders.pendingMessages().front().id == messageId);
            orders.markPublished(messageId);
        }
        OrdersService reopened(files.ordersPath());
        CHECK(reopened.pendingMessages().empty());
        CHECK(reopened.listOrders("u1").size() == 1);
    });

    runner.test("Debit, inbox and result outbox survive reopening", [] {
        TemporaryDirectory files;
        const json request = paymentRequest("order-1", 300);
        std::string resultId;
        {
            PaymentsService payments(files.paymentsPath());
            (void)payments.createAccount("u1");
            (void)payments.topUp("u1", 1000);
            payments.handleEvent(request);
            resultId = payments.pendingMessages().front().id;
        }
        {
            PaymentsService payments(files.paymentsPath());
            payments.handleEvent(request);
            CHECK(payments.balance("u1").at("balance") == 700);
            CHECK(payments.pendingMessages().size() == 1);
            CHECK(payments.pendingMessages().front().id == resultId);
            payments.markPublished(resultId);
        }
        PaymentsService reopened(files.paymentsPath());
        CHECK(reopened.pendingMessages().empty());
        CHECK(reopened.balance("u1").at("balance") == 700);
    });

    runner.test("Failure while storing a payment result rolls back the debit and inbox", [] {
        TestSystem system;
        (void)system.payments.createAccount("u1");
        (void)system.payments.topUp("u1", 1000);
        executeSql(system.files.paymentsPath(),
            "CREATE TRIGGER reject_result BEFORE INSERT ON outbox "
            "BEGIN SELECT RAISE(ABORT, 'forced outbox failure'); END;");
        const json request = paymentRequest("order-1", 300);
        expectException([&] { system.payments.handleEvent(request); });
        CHECK(system.payments.balance("u1").at("balance") == 1000);
        CHECK(system.payments.pendingMessages().empty());
        executeSql(system.files.paymentsPath(), "DROP TRIGGER reject_result;");
        system.payments.handleEvent(request);
        CHECK(system.payments.balance("u1").at("balance") == 700);
        CHECK(system.payments.pendingMessages().size() == 1);
    });

    runner.test("Concurrent top-ups through separate connections do not lose money", [] {
        TemporaryDirectory files;
        PaymentsService first(files.paymentsPath());
        PaymentsService second(files.paymentsPath());
        (void)first.createAccount("u1");
        parallel(12, [&](int index) {
            PaymentsService& payments = index % 2 == 0 ? first : second;
            for (int i = 0; i < 10; ++i) {
                (void)payments.topUp("u1", 5);
            }
        });
        CHECK(first.balance("u1").at("balance") == 600);
    });

    runner.test("Concurrent payments cannot overspend one account", [] {
        TemporaryDirectory files;
        PaymentsService first(files.paymentsPath());
        PaymentsService second(files.paymentsPath());
        (void)first.createAccount("u1");
        (void)first.topUp("u1", 1000);
        parallel(20, [&](int index) {
            PaymentsService& payments = index % 2 == 0 ? first : second;
            payments.handleEvent(paymentRequest("order-" + std::to_string(index), 100));
        });
        CHECK(first.balance("u1").at("balance") == 0);
        const auto results = first.pendingMessages();
        CHECK(results.size() == 20);
        int successful = 0;
        for (const auto& result : results) {
            if (result.payload.at("success").get<bool>()) {
                ++successful;
            }
        }
        CHECK(successful == 10);
    });

    runner.test("Parallel duplicates with different event IDs cause only one debit", [] {
        TemporaryDirectory files;
        PaymentsService first(files.paymentsPath());
        PaymentsService second(files.paymentsPath());
        (void)first.createAccount("u1");
        (void)first.topUp("u1", 1000);
        parallel(12, [&](int index) {
            PaymentsService& payments = index % 2 == 0 ? first : second;
            payments.handleEvent(paymentRequest("same-order", 300, "u1",
                                                "event-" + std::to_string(index)));
        });
        CHECK(first.balance("u1").at("balance") == 700);
        CHECK(first.pendingMessages().size() == 1);
    });

    std::cout << "\nRESULT: " << runner.passed << " passed, " << runner.failed << " failed\n";
    return runner.failed == 0 ? 0 : 1;
}
