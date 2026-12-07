#include "application/OrdersService.hpp"
#include "http/HttpApi.hpp"
#include "messaging/MessageWorker.hpp"

#include <exception>
#include <iostream>

int main() {
    try {
        OrdersService service(HttpApi::environment("DB_PATH", "orders.db"));
        MessageWorker worker(service, HttpApi::environment("REDIS_HOST", "127.0.0.1"),
                             HttpApi::environmentPort("REDIS_PORT", 6379),
                             "payments", "payment-results", "orders", "orders-worker");
        httplib::Server server;
        HttpApi::configureOrders(server, service);
        HttpApi::runServer(server, worker, HttpApi::environmentPort("PORT", 8081));
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Orders service: " << error.what() << '\n';
        return 1;
    }
}
