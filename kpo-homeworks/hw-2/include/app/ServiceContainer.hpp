#ifndef SERVICECONTAINER_HPP
#define SERVICECONTAINER_HPP

#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <typeindex>
#include <utility>

class ServiceContainer {
public:
    ServiceContainer() = default;
    ServiceContainer(const ServiceContainer&) = delete;
    ServiceContainer& operator=(const ServiceContainer&) = delete;

    template <typename T>
    void registerFactory(std::function<std::shared_ptr<T>(ServiceContainer&)> factory) {
        const std::type_index key(typeid(T));
        if (!factory) {
            throw std::invalid_argument("Service factory is empty");
        }
        if (entries_.find(key) != entries_.end()) {
            throw std::invalid_argument("Service is already registered");
        }
        Entry entry;
        entry.factory = [factory = std::move(factory)](ServiceContainer& container) {
            return std::shared_ptr<void>(factory(container));
        };
        entries_.emplace(key, std::move(entry));
    }

    template <typename T>
    [[nodiscard]] T& resolve() {
        const auto it = entries_.find(std::type_index(typeid(T)));
        if (it == entries_.end()) {
            throw std::logic_error("Service is not registered");
        }
        Entry& entry = it->second;
        if (!entry.instance) {
            if (entry.creating) {
                throw std::logic_error("Circular service dependency");
            }
            entry.creating = true;
            try {
                entry.instance = entry.factory(*this);
            } catch (...) {
                entry.creating = false;
                throw;
            }
            entry.creating = false;
            if (!entry.instance) {
                throw std::logic_error("Service factory returned null");
            }
        }
        return *std::static_pointer_cast<T>(entry.instance);
    }

private:
    struct Entry {
        std::function<std::shared_ptr<void>(ServiceContainer&)> factory;
        std::shared_ptr<void> instance;
        bool creating = false;
    };

    std::map<std::type_index, Entry> entries_;
};

#endif
