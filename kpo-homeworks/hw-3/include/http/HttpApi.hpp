#ifndef HTTPAPI_HPP
#define HTTPAPI_HPP

#include <httplib.h>

#include <string>

class ArtifactStore;
class BuildService;

namespace HttpApi {

void configureStore(httplib::Server& server, ArtifactStore& store);
void configureAnalysis(httplib::Server& server, BuildService& service, const std::string& storeUrl);
void configureGateway(httplib::Server& server, const std::string& storeUrl,
                      const std::string& analysisUrl);
std::string environment(const char* name, const std::string& fallback);
int environmentPort(const char* name, int fallback);
void run(httplib::Server& server, int port);

}

#endif
