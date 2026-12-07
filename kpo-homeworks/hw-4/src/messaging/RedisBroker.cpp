#include "messaging/RedisBroker.hpp"

#include <stdexcept>
#include <utility>

namespace {

std::string replyText(const redisReply& reply) {
    return reply.str == nullptr ? std::string{} : std::string(reply.str, reply.len);
}

void requireType(const redisReply& reply, int type) {
    if (reply.type == REDIS_REPLY_ERROR) {
        throw std::runtime_error("Redis: " + replyText(reply));
    }
    if (reply.type != type) {
        throw std::runtime_error("Unexpected Redis response");
    }
}

std::optional<BrokerMessage> parseMessages(const redisReply& reply) {
    if (reply.type == REDIS_REPLY_NIL) {
        return std::nullopt;
    }
    requireType(reply, REDIS_REPLY_ARRAY);
    if (reply.elements == 0) {
        return std::nullopt;
    }
    const redisReply& stream = *reply.element[0];
    requireType(stream, REDIS_REPLY_ARRAY);
    if (stream.elements != 2) {
        throw std::runtime_error("Invalid Redis stream response");
    }
    const redisReply& entries = *stream.element[1];
    requireType(entries, REDIS_REPLY_ARRAY);
    if (entries.elements == 0) {
        return std::nullopt;
    }
    const redisReply& entry = *entries.element[0];
    requireType(entry, REDIS_REPLY_ARRAY);
    if (entry.elements != 2) {
        throw std::runtime_error("Invalid Redis stream entry");
    }
    requireType(*entry.element[0], REDIS_REPLY_STRING);
    const redisReply& fields = *entry.element[1];
    requireType(fields, REDIS_REPLY_ARRAY);
    if (fields.elements % 2 != 0) {
        throw std::runtime_error("Invalid Redis stream fields");
    }
    for (std::size_t i = 0; i < fields.elements; i += 2) {
        requireType(*fields.element[i], REDIS_REPLY_STRING);
        requireType(*fields.element[i + 1], REDIS_REPLY_STRING);
        if (replyText(*fields.element[i]) == "body") {
            return BrokerMessage{replyText(*entry.element[0]), replyText(*fields.element[i + 1])};
        }
    }
    throw std::runtime_error("Redis stream entry has no body");
}

}

RedisBroker::RedisBroker(std::string host, int port) : host_(std::move(host)), port_(port) {
    if (host_.empty() || port_ < 1 || port_ > 65535) {
        throw std::invalid_argument("Invalid Redis address");
    }
}

RedisBroker::~RedisBroker() {
    reset();
}

void RedisBroker::reset() noexcept {
    if (context_ != nullptr) {
        redisFree(context_);
        context_ = nullptr;
    }
}

void RedisBroker::connect() {
    const timeval timeout{2, 0};
    context_ = redisConnectWithTimeout(host_.c_str(), port_, timeout);
    if (context_ == nullptr) {
        throw std::runtime_error("Cannot allocate Redis connection");
    }
    if (context_->err != 0) {
        const std::string error = context_->errstr;
        reset();
        throw std::runtime_error("Cannot connect to Redis: " + error);
    }
    if (redisSetTimeout(context_, timeout) != REDIS_OK) {
        reset();
        throw std::runtime_error("Cannot set Redis timeout");
    }
}

RedisBroker::Reply RedisBroker::command(const std::vector<std::string>& arguments) {
    if (context_ == nullptr) {
        connect();
    }
    std::vector<const char*> values;
    std::vector<std::size_t> lengths;
    for (const std::string& argument : arguments) {
        values.push_back(argument.data());
        lengths.push_back(argument.size());
    }
    auto* raw = static_cast<redisReply*>(redisCommandArgv(context_,
        static_cast<int>(values.size()), values.data(), lengths.data()));
    if (raw == nullptr) {
        const std::string error = context_->errstr;
        reset();
        throw std::runtime_error("Redis command failed: " + error);
    }
    return Reply(raw, &freeReplyObject);
}

void RedisBroker::ensureGroup(const std::string& stream, const std::string& group) {
    const auto reply = command({"XGROUP", "CREATE", stream, group, "0", "MKSTREAM"});
    if (reply->type == REDIS_REPLY_ERROR && replyText(*reply).find("BUSYGROUP") == 0) {
        return;
    }
    requireType(*reply, REDIS_REPLY_STATUS);
    if (replyText(*reply) != "OK") {
        throw std::runtime_error("Cannot create Redis consumer group");
    }
}

void RedisBroker::publish(const std::string& stream, const std::string& body) {
    const auto reply = command({"XADD", stream, "*", "body", body});
    requireType(*reply, REDIS_REPLY_STRING);
    if (replyText(*reply).empty()) {
        throw std::runtime_error("Redis did not confirm publication");
    }
}

std::optional<BrokerMessage> RedisBroker::readMessages(const std::string& stream,
                                                      const std::string& group,
                                                      const std::string& consumer,
                                                      const std::string& id, bool block) {
    std::vector<std::string> arguments{"XREADGROUP", "GROUP", group, consumer, "COUNT", "1"};
    if (block) {
        arguments.push_back("BLOCK");
        arguments.push_back("500");
    }
    arguments.insert(arguments.end(), {"STREAMS", stream, id});
    const auto reply = command(arguments);
    return parseMessages(*reply);
}

std::optional<BrokerMessage> RedisBroker::read(const std::string& stream,
                                              const std::string& group,
                                              const std::string& consumer) {
    auto pending = readMessages(stream, group, consumer, "0", false);
    if (pending) {
        return pending;
    }
    return readMessages(stream, group, consumer, ">", true);
}

void RedisBroker::acknowledge(const std::string& stream, const std::string& group,
                              const std::string& messageId) {
    const auto reply = command({"XACK", stream, group, messageId});
    requireType(*reply, REDIS_REPLY_INTEGER);
}
