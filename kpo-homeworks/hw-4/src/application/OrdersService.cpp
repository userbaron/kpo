#include "application/OrdersService.hpp"
#include "application/AppError.hpp"

#include <algorithm>
#include <cctype>
#include <random>

namespace {

void validateId(const std::string& value) {
    if (value.empty() || value.size() > 128 ||
        std::all_of(value.begin(), value.end(), [](unsigned char symbol) { return std::isspace(symbol); })) {
        throw AppError(400, "Identifier must contain 1 to 128 characters");
    }
}

std::string makeId() {
    std::random_device random;
    const std::string symbols = "0123456789abcdef";
    std::string result;
    for (int i = 0; i < 32; ++i) {
        result += symbols[random() % symbols.size()];
    }
    return result;
}

nlohmann::json readOrder(const Statement& statement) {
    return {{"id", statement.text(0)}, {"user_id", statement.text(1)},
            {"amount", statement.integer(2)}, {"description", statement.text(3)},
            {"status", statement.text(4)}};
}

void validateResult(const nlohmann::json& event) {
    if (!event.is_object() || event.value("type", "") != "payment.completed" ||
        !event.contains("event_id") || !event["event_id"].is_string() ||
        !event.contains("order_id") || !event["order_id"].is_string() ||
        !event.contains("user_id") || !event["user_id"].is_string() ||
        !event.contains("amount") || !event["amount"].is_number_integer() ||
        !event.contains("success") || !event["success"].is_boolean() ||
        !event.contains("reason") || !event["reason"].is_string()) {
        throw AppError(400, "Invalid payment result");
    }
    validateId(event["event_id"].get<std::string>());
    validateId(event["order_id"].get<std::string>());
    validateId(event["user_id"].get<std::string>());
    if (event["amount"] <= 0 || event["amount"] > MaxMoney) {
        throw AppError(400, "Invalid payment amount");
    }
}

}

OrdersService::OrdersService(const std::string& dbPath) : database_(dbPath) {
    database_.execute("CREATE TABLE IF NOT EXISTS orders ("
                      "id TEXT PRIMARY KEY, user_id TEXT NOT NULL, amount INTEGER NOT NULL CHECK(amount > 0), "
                      "description TEXT NOT NULL, status TEXT NOT NULL CHECK(status IN ('NEW','FINISHED','CANCELLED')))");
    database_.execute("CREATE TABLE IF NOT EXISTS outbox ("
                      "event_id TEXT PRIMARY KEY, payload TEXT NOT NULL, published INTEGER NOT NULL DEFAULT 0)");
    database_.execute("CREATE TABLE IF NOT EXISTS inbox ("
                      "event_id TEXT PRIMARY KEY, payload TEXT NOT NULL)");
    database_.execute("CREATE INDEX IF NOT EXISTS orders_user ON orders(user_id)");
}

nlohmann::json OrdersService::createOrder(const std::string& userId, std::int64_t amount,
                                         const std::string& description) {
    validateId(userId);
    if (amount <= 0 || amount > MaxMoney) {
        throw AppError(400, "Amount must be between 1 and " + std::to_string(MaxMoney));
    }
    if (description.size() > 1000) {
        throw AppError(400, "Description must not exceed 1000 characters");
    }
    const std::lock_guard<std::mutex> lock(mutex_);
    const std::string id = makeId();
    const std::string eventId = "pay:" + id;
    const nlohmann::json event{{"event_id", eventId}, {"type", "payment.requested"},
                              {"order_id", id}, {"user_id", userId}, {"amount", amount}};
    Transaction transaction(database_);
    auto order = database_.prepare("INSERT INTO orders(id,user_id,amount,description,status) VALUES(?,?,?,?,'NEW')");
    order.bind(1, id);
    order.bind(2, userId);
    order.bind(3, amount);
    order.bind(4, description);
    (void)order.step();
    auto outbox = database_.prepare("INSERT INTO outbox(event_id,payload) VALUES(?,?)");
    outbox.bind(1, eventId);
    outbox.bind(2, event.dump());
    (void)outbox.step();
    transaction.commit();
    return {{"id", id}, {"user_id", userId}, {"amount", amount},
            {"description", description}, {"status", "NEW"}};
}

nlohmann::json OrdersService::listOrders(const std::string& userId) const {
    validateId(userId);
    const std::lock_guard<std::mutex> lock(mutex_);
    auto statement = database_.prepare("SELECT id,user_id,amount,description,status FROM orders WHERE user_id=? ORDER BY rowid");
    statement.bind(1, userId);
    nlohmann::json result = nlohmann::json::array();
    while (statement.step()) {
        result.push_back(readOrder(statement));
    }
    return result;
}

nlohmann::json OrdersService::getOrder(const std::string& userId, const std::string& orderId) const {
    validateId(userId);
    validateId(orderId);
    const std::lock_guard<std::mutex> lock(mutex_);
    auto statement = database_.prepare("SELECT id,user_id,amount,description,status FROM orders WHERE id=? AND user_id=?");
    statement.bind(1, orderId);
    statement.bind(2, userId);
    if (!statement.step()) {
        throw AppError(404, "Order not found");
    }
    return readOrder(statement);
}

std::vector<OutboxMessage> OrdersService::pendingMessages() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    auto statement = database_.prepare("SELECT event_id,payload FROM outbox WHERE published=0 ORDER BY rowid LIMIT 20");
    std::vector<OutboxMessage> result;
    while (statement.step()) {
        result.push_back({statement.text(0), nlohmann::json::parse(statement.text(1))});
    }
    return result;
}

void OrdersService::markPublished(const std::string& id) {
    const std::lock_guard<std::mutex> lock(mutex_);
    auto statement = database_.prepare("UPDATE outbox SET published=1 WHERE event_id=?");
    statement.bind(1, id);
    (void)statement.step();
}

void OrdersService::handleEvent(const nlohmann::json& event) {
    validateResult(event);
    const std::string eventId = event["event_id"];
    const std::string orderId = event["order_id"];
    const std::string userId = event["user_id"];
    const std::int64_t amount = event["amount"];
    const std::string status = event["success"].get<bool>() ? "FINISHED" : "CANCELLED";
    const std::lock_guard<std::mutex> lock(mutex_);
    Transaction transaction(database_);
    auto inbox = database_.prepare("SELECT payload FROM inbox WHERE event_id=?");
    inbox.bind(1, eventId);
    if (inbox.step()) {
        if (nlohmann::json::parse(inbox.text(0)) != event) {
            throw AppError(409, "Event id belongs to another result");
        }
        transaction.commit();
        return;
    }
    auto order = database_.prepare("SELECT user_id,amount,status FROM orders WHERE id=?");
    order.bind(1, orderId);
    if (!order.step()) {
        throw AppError(404, "Order not found");
    }
    if (order.text(0) != userId || order.integer(1) != amount) {
        throw AppError(409, "Payment result does not match the order");
    }
    if (order.text(2) != "NEW" && order.text(2) != status) {
        throw AppError(409, "Order already has a different payment result");
    }
    auto update = database_.prepare("UPDATE orders SET status=? WHERE id=? AND status='NEW'");
    update.bind(1, status);
    update.bind(2, orderId);
    (void)update.step();
    auto save = database_.prepare("INSERT INTO inbox(event_id,payload) VALUES(?,?)");
    save.bind(1, eventId);
    save.bind(2, event.dump());
    (void)save.step();
    transaction.commit();
}
