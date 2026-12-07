#include "messaging/MessageWorker.hpp"

#include <chrono>
#include <iostream>
#include <thread>
#include <utility>

MessageWorker::MessageWorker(IMessageStore& store, std::string redisHost, int redisPort,
                             std::string outgoingStream, std::string incomingStream,
                             std::string group, std::string consumer)
    : store_(store), broker_(std::move(redisHost), redisPort),
      outgoingStream_(std::move(outgoingStream)), incomingStream_(std::move(incomingStream)),
      group_(std::move(group)), consumer_(std::move(consumer)) {}

void MessageWorker::run(const std::atomic<bool>& running) {
    while (running.load()) {
        try {
            broker_.ensureGroup(incomingStream_, group_);
            for (const OutboxMessage& message : store_.pendingMessages()) {
                if (!running.load()) {
                    return;
                }
                broker_.publish(outgoingStream_, message.payload.dump());
                store_.markPublished(message.id);
            }
            if (!running.load()) {
                return;
            }
            const auto message = broker_.read(incomingStream_, group_, consumer_);
            if (message) {
                store_.handleEvent(nlohmann::json::parse(message->body));
                broker_.acknowledge(incomingStream_, group_, message->id);
            }
        } catch (const std::exception& error) {
            std::cerr << "Message worker: " << error.what() << '\n';
            broker_.reset();
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }
    }
}
