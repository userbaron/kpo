#include "application/PaymentsService.hpp"
#include "application/AppError.hpp"

#include <algorithm>
#include <cctype>

namespace {

void validateId(const std::string& value) {
    if (value.empty() || value.size() > 128 ||
        std::all_of(value.begin(), value.end(), [](unsigned char symbol) { return std::isspace(symbol); })) {
        throw AppError(400, "Identifier must contain 1 to 128 characters");
    }
}

void validateAmount(std::int64_t amount) {
    if (amount <= 0 || amount > MaxMoney) {
        throw AppError(400, "Amount must be between 1 and " + std::to_string(MaxMoney));
    }
}

void validateRequest(const nlohmann::json& event) {
    if (!event.is_object() || event.value("type", "") != "payment.requested" ||
        !event.contains("event_id") || !event["event_id"].is_string() ||
        !event.contains("order_id") || !event["order_id"].is_string() ||
        !event.contains("user_id") || !event["user_id"].is_string() ||
        !event.contains("amount") || !event["amount"].is_number_integer()) {
        throw AppError(400, "Invalid payment request");
    }
    validateId(event["event_id"].get<std::string>());
    validateId(event["order_id"].get<std::string>());
    validateId(event["user_id"].get<std::string>());
    if (event["amount"] <= 0 || event["amount"] > MaxMoney) {
        throw AppError(400, "Invalid payment amount");
    }
}

}

PaymentsService::PaymentsService(const std::string& dbPath) : database_(dbPath) {
    database_.execute("CREATE TABLE IF NOT EXISTS accounts ("
                      "user_id TEXT PRIMARY KEY, balance INTEGER NOT NULL DEFAULT 0 CHECK(balance >= 0 AND balance <= 1000000000000))");
    database_.execute("CREATE TABLE IF NOT EXISTS inbox ("
                      "event_id TEXT PRIMARY KEY, payload TEXT NOT NULL)");
    database_.execute("CREATE TABLE IF NOT EXISTS payments ("
                      "order_id TEXT PRIMARY KEY, user_id TEXT NOT NULL, amount INTEGER NOT NULL CHECK(amount > 0), "
                      "success INTEGER NOT NULL, reason TEXT NOT NULL)");
    database_.execute("CREATE TABLE IF NOT EXISTS outbox ("
                      "event_id TEXT PRIMARY KEY, payload TEXT NOT NULL, published INTEGER NOT NULL DEFAULT 0)");
}

nlohmann::json PaymentsService::createAccount(const std::string& userId) {
    validateId(userId);
    const std::lock_guard<std::mutex> lock(mutex_);
    Transaction transaction(database_);
    auto existing = database_.prepare("SELECT user_id FROM accounts WHERE user_id=?");
    existing.bind(1, userId);
    if (existing.step()) {
        throw AppError(409, "Account already exists");
    }
    auto statement = database_.prepare("INSERT INTO accounts(user_id,balance) VALUES(?,0)");
    statement.bind(1, userId);
    (void)statement.step();
    transaction.commit();
    return {{"user_id", userId}, {"balance", 0}};
}

nlohmann::json PaymentsService::topUp(const std::string& userId, std::int64_t amount) {
    validateId(userId);
    validateAmount(amount);
    const std::lock_guard<std::mutex> lock(mutex_);
    Transaction transaction(database_);
    auto existing = database_.prepare("SELECT balance FROM accounts WHERE user_id=?");
    existing.bind(1, userId);
    if (!existing.step()) {
        throw AppError(404, "Account not found");
    }
    const std::int64_t balance = existing.integer(0);
    if (balance > MaxMoney - amount) {
        throw AppError(400, "Balance limit exceeded");
    }
    auto update = database_.prepare("UPDATE accounts SET balance=balance+? WHERE user_id=? AND balance<=?");
    update.bind(1, amount);
    update.bind(2, userId);
    update.bind(3, MaxMoney - amount);
    (void)update.step();
    if (database_.changes() != 1) {
        throw AppError(409, "Balance changed, retry the operation");
    }
    transaction.commit();
    return {{"user_id", userId}, {"balance", balance + amount}};
}

nlohmann::json PaymentsService::balance(const std::string& userId) const {
    validateId(userId);
    const std::lock_guard<std::mutex> lock(mutex_);
    auto statement = database_.prepare("SELECT balance FROM accounts WHERE user_id=?");
    statement.bind(1, userId);
    if (!statement.step()) {
        throw AppError(404, "Account not found");
    }
    return {{"user_id", userId}, {"balance", statement.integer(0)}};
}

std::vector<OutboxMessage> PaymentsService::pendingMessages() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    auto statement = database_.prepare("SELECT event_id,payload FROM outbox WHERE published=0 ORDER BY rowid LIMIT 20");
    std::vector<OutboxMessage> result;
    while (statement.step()) {
        result.push_back({statement.text(0), nlohmann::json::parse(statement.text(1))});
    }
    return result;
}

void PaymentsService::markPublished(const std::string& id) {
    const std::lock_guard<std::mutex> lock(mutex_);
    auto statement = database_.prepare("UPDATE outbox SET published=1 WHERE event_id=?");
    statement.bind(1, id);
    (void)statement.step();
}

void PaymentsService::handleEvent(const nlohmann::json& event) {
    validateRequest(event);
    const std::string eventId = event["event_id"];
    const std::string orderId = event["order_id"];
    const std::string userId = event["user_id"];
    const std::int64_t amount = event["amount"];
    const std::lock_guard<std::mutex> lock(mutex_);
    Transaction transaction(database_);
    auto inbox = database_.prepare("SELECT payload FROM inbox WHERE event_id=?");
    inbox.bind(1, eventId);
    if (inbox.step()) {
        if (nlohmann::json::parse(inbox.text(0)) != event) {
            throw AppError(409, "Event id belongs to another payment");
        }
        transaction.commit();
        return;
    }
    auto payment = database_.prepare("SELECT user_id,amount FROM payments WHERE order_id=?");
    payment.bind(1, orderId);
    const bool exists = payment.step();
    if (exists && (payment.text(0) != userId || payment.integer(1) != amount)) {
        throw AppError(409, "Order already has another payment request");
    }
    auto saveInbox = database_.prepare("INSERT INTO inbox(event_id,payload) VALUES(?,?)");
    saveInbox.bind(1, eventId);
    saveInbox.bind(2, event.dump());
    (void)saveInbox.step();
    if (exists) {
        transaction.commit();
        return;
    }

    bool success = false;
    std::string reason = "ACCOUNT_NOT_FOUND";
    auto account = database_.prepare("SELECT balance FROM accounts WHERE user_id=?");
    account.bind(1, userId);
    if (account.step()) {
        reason = "INSUFFICIENT_FUNDS";
        auto debit = database_.prepare("UPDATE accounts SET balance=balance-? WHERE user_id=? AND balance>=?");
        debit.bind(1, amount);
        debit.bind(2, userId);
        debit.bind(3, amount);
        (void)debit.step();
        success = database_.changes() == 1;
        if (success) {
            reason = "PAID";
        }
    }
    auto savePayment = database_.prepare("INSERT INTO payments(order_id,user_id,amount,success,reason) VALUES(?,?,?,?,?)");
    savePayment.bind(1, orderId);
    savePayment.bind(2, userId);
    savePayment.bind(3, amount);
    savePayment.bind(4, static_cast<std::int64_t>(success));
    savePayment.bind(5, reason);
    (void)savePayment.step();
    const std::string resultId = "result:" + orderId;
    const nlohmann::json result{{"event_id", resultId}, {"type", "payment.completed"},
                               {"order_id", orderId}, {"user_id", userId}, {"amount", amount},
                               {"success", success}, {"reason", reason}};
    auto outbox = database_.prepare("INSERT INTO outbox(event_id,payload) VALUES(?,?)");
    outbox.bind(1, resultId);
    outbox.bind(2, result.dump());
    (void)outbox.step();
    transaction.commit();
}
