#ifndef ORDERSSERVICE_HPP
#define ORDERSSERVICE_HPP

#include "application/IMessageStore.hpp"
#include "storage/Database.hpp"

#include <mutex>

class OrdersService final : public IMessageStore {
public:
    explicit OrdersService(const std::string& dbPath);

    [[nodiscard]] nlohmann::json createOrder(const std::string& userId, std::int64_t amount,
                                             const std::string& description);
    [[nodiscard]] nlohmann::json listOrders(const std::string& userId) const;
    [[nodiscard]] nlohmann::json getOrder(const std::string& userId, const std::string& orderId) const;
    [[nodiscard]] std::vector<OutboxMessage> pendingMessages() const override;
    void markPublished(const std::string& id) override;
    void handleEvent(const nlohmann::json& event) override;

private:
    Database database_;
    mutable std::mutex mutex_;
};

#endif
