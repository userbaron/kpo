cmake_minimum_required(VERSION 3.16)
project(Pos LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(domain
    src/domain/Score.cpp
    src/domain/Rubric.cpp
    src/domain/Evaluation.cpp
    src/domain/Student.cpp
    src/domain/FinalScoreService.cpp
)
target_include_directories(domain PUBLIC include)

add_library(application src/application/PosService.cpp)
target_link_libraries(application PUBLIC domain)

add_library(infrastructure
    src/infrastructure/InMemoryRepositories.cpp
    src/infrastructure/CsvResultExporter.cpp
)
target_link_libraries(infrastructure PUBLIC application)

add_library(console
    src/app/ConsoleApp.cpp
    src/app/DemoScenario.cpp
)
target_link_libraries(console PUBLIC infrastructure)

add_executable(pos src/main.cpp)
target_link_libraries(pos PRIVATE console)

add_executable(tests tests/tests.cpp)
target_link_libraries(tests PRIVATE console)

add_executable(container_tests tests/container_tests.cpp)
target_link_libraries(container_tests PRIVATE infrastructure)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    foreach(target domain application infrastructure console pos tests container_tests)
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endforeach()
endif()

enable_testing()
add_test(NAME unit_tests COMMAND tests)
add_test(NAME container_tests COMMAND container_tests)
add_test(NAME demo COMMAND pos --demo "${CMAKE_CURRENT_BINARY_DIR}/demo-results.csv")
