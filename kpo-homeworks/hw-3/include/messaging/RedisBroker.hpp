#ifndef REDISBROKER_HPP
#define REDISBROKER_HPP

#include <hiredis.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

struct BrokerMessage {
    std::string id;
    std::string body;
};

class RedisBroker {
public:
    RedisBroker(std::string host, int port);
    ~RedisBroker();

    RedisBroker(const RedisBroker&) = delete;
    RedisBroker& operator=(const RedisBroker&) = delete;

    void ensureGroup(const std::string& stream, const std::string& group);
    void publish(const std::string& stream, const std::string& body);
    [[nodiscard]] std::optional<BrokerMessage> read(const std::string& stream,
                                                   const std::string& group,
                                                   const std::string& consumer);
    void acknowledge(const std::string& stream, const std::string& group,
                     const std::string& messageId);
    void reset() noexcept;

private:
    using Reply = std::unique_ptr<redisReply, decltype(&freeReplyObject)>;

    void connect();
    Reply command(const std::vector<std::string>& arguments);
    std::optional<BrokerMessage> readMessages(const std::string& stream,
                                             const std::string& group,
                                             const std::string& consumer,
                                             const std::string& id, bool block);

    std::string host_;
    int port_;
    redisContext* context_ = nullptr;
};

#endif
