#ifndef MESSAGEWORKER_HPP
#define MESSAGEWORKER_HPP

#include "application/IMessageStore.hpp"
#include "messaging/RedisBroker.hpp"

#include <atomic>
#include <string>

class MessageWorker {
public:
    MessageWorker(IMessageStore& store, std::string redisHost, int redisPort,
                  std::string outgoingStream, std::string incomingStream,
                  std::string group, std::string consumer);

    void run(const std::atomic<bool>& running);

private:
    IMessageStore& store_;
    RedisBroker broker_;
    std::string outgoingStream_;
    std::string incomingStream_;
    std::string group_;
    std::string consumer_;
};

#endif
