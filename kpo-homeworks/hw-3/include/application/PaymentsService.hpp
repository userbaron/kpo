#ifndef PAYMENTSSERVICE_HPP
#define PAYMENTSSERVICE_HPP

#include "application/IMessageStore.hpp"
#include "storage/Database.hpp"

#include <mutex>

class PaymentsService final : public IMessageStore {
public:
    explicit PaymentsService(const std::string& dbPath);

    [[nodiscard]] nlohmann::json createAccount(const std::string& userId);
    [[nodiscard]] nlohmann::json topUp(const std::string& userId, std::int64_t amount);
    [[nodiscard]] nlohmann::json balance(const std::string& userId) const;
    [[nodiscard]] std::vector<OutboxMessage> pendingMessages() const override;
    void markPublished(const std::string& id) override;
    void handleEvent(const nlohmann::json& event) override;

private:
    Database database_;
    mutable std::mutex mutex_;
};

#endif
