#include "http/HttpApi.hpp"

#include <exception>
#include <iostream>

int main() {
    try {
        httplib::Server server;
        HttpApi::configureGateway(server,
                                 HttpApi::environment("STORE_URL", "http://127.0.0.1:8084"),
                                 HttpApi::environment("ANALYSIS_URL", "http://127.0.0.1:8085"));
        HttpApi::run(server, HttpApi::environmentPort("PORT", 8083));
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Gateway: " << error.what() << '\n';
        return 1;
    }
}
