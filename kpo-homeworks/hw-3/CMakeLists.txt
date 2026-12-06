cmake_minimum_required(VERSION 3.24)
project(VyshMarket LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POLICY_VERSION_MINIMUM 3.10)

include(FetchContent)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(DISABLE_TESTS ON CACHE BOOL "" FORCE)
set(HTTPLIB_USE_OPENSSL_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
set(HTTPLIB_USE_ZLIB_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
set(HTTPLIB_USE_BROTLI_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
set(HTTPLIB_INSTALL OFF CACHE BOOL "" FORCE)

FetchContent_Declare(httplib URL https://codeload.github.com/yhirose/cpp-httplib/tar.gz/refs/tags/v0.18.1 DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_Declare(json URL https://codeload.github.com/nlohmann/json/tar.gz/refs/tags/v3.11.3 DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_Declare(hiredis URL https://codeload.github.com/redis/hiredis/tar.gz/refs/tags/v1.2.0 DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(httplib json hiredis)
set_property(TARGET hiredis PROPERTY INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "$<BUILD_INTERFACE:${hiredis_SOURCE_DIR}>")

find_package(SQLite3 REQUIRED)
find_package(Threads REQUIRED)

add_library(core
    src/storage/Database.cpp
    src/application/OrdersService.cpp
    src/application/PaymentsService.cpp
)
target_include_directories(core PUBLIC include ${SQLite3_INCLUDE_DIRS})
target_link_libraries(core PUBLIC ${SQLite3_LIBRARIES} nlohmann_json::nlohmann_json Threads::Threads)

add_library(transport
    src/messaging/RedisBroker.cpp
    src/messaging/MessageWorker.cpp
    src/http/HttpApi.cpp
)
target_link_libraries(transport PUBLIC core httplib::httplib hiredis::hiredis)

add_executable(orders src/orders_main.cpp)
target_link_libraries(orders PRIVATE transport)

add_executable(payments src/payments_main.cpp)
target_link_libraries(payments PRIVATE transport)

add_executable(tests tests/tests.cpp)
target_link_libraries(tests PRIVATE core)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    foreach(target core transport orders payments tests)
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endforeach()
endif()

enable_testing()
add_test(NAME unit_tests COMMAND tests)
