#include "application/PaymentsService.hpp"
#include "http/HttpApi.hpp"
#include "messaging/MessageWorker.hpp"

#include <exception>
#include <iostream>

int main() {
    try {
        PaymentsService service(HttpApi::environment("DB_PATH", "payments.db"));
        MessageWorker worker(service, HttpApi::environment("REDIS_HOST", "127.0.0.1"),
                             HttpApi::environmentPort("REDIS_PORT", 6379),
                             "payment-results", "payments", "payments", "payments-worker");
        httplib::Server server;
        HttpApi::configurePayments(server, service);
        HttpApi::runServer(server, worker, HttpApi::environmentPort("PORT", 8082));
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Payments service: " << error.what() << '\n';
        return 1;
    }
}
