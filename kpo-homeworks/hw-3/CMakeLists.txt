cmake_minimum_required(VERSION 3.24)
project(VyshBuild LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POLICY_VERSION_MINIMUM 3.10)

include(FetchContent)
set(HTTPLIB_USE_OPENSSL_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
set(HTTPLIB_USE_ZLIB_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
set(HTTPLIB_USE_BROTLI_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
set(HTTPLIB_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(httplib URL https://codeload.github.com/yhirose/cpp-httplib/tar.gz/refs/tags/v0.18.1 DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_Declare(json URL https://codeload.github.com/nlohmann/json/tar.gz/refs/tags/v3.11.3 DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(httplib json)

find_package(SQLite3 REQUIRED)
find_package(Threads REQUIRED)

add_library(core
    src/storage/Database.cpp
    src/domain/BuildChecker.cpp
    src/application/ArtifactStore.cpp
    src/application/BuildService.cpp
)
target_include_directories(core PUBLIC include ${SQLite3_INCLUDE_DIRS})
target_link_libraries(core PUBLIC ${SQLite3_LIBRARIES} nlohmann_json::nlohmann_json Threads::Threads)

add_library(http src/http/HttpApi.cpp)
target_link_libraries(http PUBLIC core httplib::httplib)

add_executable(store src/store_main.cpp)
target_link_libraries(store PRIVATE http)
add_executable(analysis src/analysis_main.cpp)
target_link_libraries(analysis PRIVATE http)
add_executable(gateway src/gateway_main.cpp)
target_link_libraries(gateway PRIVATE http)

add_executable(tests tests/tests.cpp)
target_link_libraries(tests PRIVATE core)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    foreach(target core http store analysis gateway tests)
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endforeach()
endif()

enable_testing()
add_test(NAME unit_tests COMMAND tests)
