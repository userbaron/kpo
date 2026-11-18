#include "app/AppContainer.hpp"
#include "app/ConsoleApp.hpp"
#include "app/DemoScenario.hpp"

#include <exception>
#include <iostream>
#include <string>

int main(int argc, char* argv[]) {
    try {
        if ((argc == 2 || argc == 3) && std::string(argv[1]) == "--demo") {
            const std::string path = argc == 3 ? argv[2] : "pos-demo.csv";
            runDemoScenario(std::cout, path);
            return 0;
        }
        if (argc != 1) {
            std::cerr << "Usage: pos [--demo [export.csv]]\n";
            return 1;
        }
        AppContainer container;
        ConsoleApp app(container.resolve<PosService>());
        app.run(std::cin, std::cout);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Error: " << error.what() << '\n';
        return 1;
    }
}
