#include "application/ArtifactStore.hpp"
#include "http/HttpApi.hpp"

#include <exception>
#include <iostream>

int main() {
    try {
        ArtifactStore store(HttpApi::environment("DB_PATH", "store.db"),
                            HttpApi::environment("STORAGE_PATH", "artifacts"));
        httplib::Server server;
        HttpApi::configureStore(server, store);
        HttpApi::run(server, HttpApi::environmentPort("PORT", 8084));
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Store: " << error.what() << '\n';
        return 1;
    }
}
