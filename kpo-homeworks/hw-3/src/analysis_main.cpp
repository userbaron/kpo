#include "application/BuildService.hpp"
#include "http/HttpApi.hpp"

#include <exception>
#include <iostream>

int main() {
    try {
        BuildService service(HttpApi::environment("DB_PATH", "build.db"));
        httplib::Server server;
        HttpApi::configureAnalysis(server, service,
                                  HttpApi::environment("STORE_URL", "http://127.0.0.1:8084"));
        HttpApi::run(server, HttpApi::environmentPort("PORT", 8085));
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Analysis: " << error.what() << '\n';
        return 1;
    }
}
