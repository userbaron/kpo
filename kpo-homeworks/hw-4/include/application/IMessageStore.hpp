#ifndef IMESSAGESTORE_HPP
#define IMESSAGESTORE_HPP

#include <nlohmann/json.hpp>

#include <cstdint>
#include <string>
#include <vector>

inline constexpr std::int64_t MaxMoney = 1'000'000'000'000;

struct OutboxMessage {
    std::string id;
    nlohmann::json payload;
};

class IMessageStore {
public:
    virtual ~IMessageStore() = default;
    [[nodiscard]] virtual std::vector<OutboxMessage> pendingMessages() const = 0;
    virtual void markPublished(const std::string& id) = 0;
    virtual void handleEvent(const nlohmann::json& event) = 0;
};

#endif
