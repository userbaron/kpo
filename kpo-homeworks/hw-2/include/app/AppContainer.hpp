#ifndef APPCONTAINER_HPP
#define APPCONTAINER_HPP

#include "app/ServiceContainer.hpp"
#include "application/PosService.hpp"
#include "infrastructure/CsvResultExporter.hpp"
#include "infrastructure/InMemoryRepositories.hpp"

class AppContainer {
public:
    AppContainer() {
        services_.registerFactory<IStudentRepository>([](ServiceContainer&) {
            return std::make_shared<InMemoryStudentRepository>();
        });
        services_.registerFactory<IRubricRepository>([](ServiceContainer&) {
            return std::make_shared<InMemoryRubricRepository>();
        });
        services_.registerFactory<IScoreStrategy>([](ServiceContainer&) {
            return std::make_shared<WeightedScoreStrategy>();
        });
        services_.registerFactory<FinalScoreService>([](ServiceContainer& services) {
            return std::make_shared<FinalScoreService>(services.resolve<IScoreStrategy>());
        });
        services_.registerFactory<IResultExporter>([](ServiceContainer&) {
            return std::make_shared<CsvResultExporter>();
        });
        services_.registerFactory<PosService>([](ServiceContainer& services) {
            return std::make_shared<PosService>(services.resolve<IStudentRepository>(),
                                                 services.resolve<IRubricRepository>(),
                                                 services.resolve<FinalScoreService>(),
                                                 services.resolve<IResultExporter>());
        });
    }

    AppContainer(const AppContainer&) = delete;
    AppContainer& operator=(const AppContainer&) = delete;

    template <typename T>
    [[nodiscard]] T& resolve() {
        return services_.resolve<T>();
    }

private:
    ServiceContainer services_;
};

#endif
