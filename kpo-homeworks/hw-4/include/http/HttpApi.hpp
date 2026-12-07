#ifndef HTTPAPI_HPP
#define HTTPAPI_HPP

#include <httplib.h>

#include <string>

class OrdersService;
class PaymentsService;
class MessageWorker;

namespace HttpApi {

void configureOrders(httplib::Server& server, OrdersService& service);
void configurePayments(httplib::Server& server, PaymentsService& service);
std::string environment(const char* name, const std::string& fallback);
int environmentPort(const char* name, int fallback);
void runServer(httplib::Server& server, MessageWorker& worker, int port);

}

#endif
