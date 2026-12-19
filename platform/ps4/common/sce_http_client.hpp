#pragma once
#include <string>

#include "bscs/http_client.hpp"

namespace bscs {

// HttpClient on the console's own libSceHttp / libSceSsl (HTTPS with the system CA store).
// One instance per process. get() may be called from several threads.
// Optional start-up trace: called with the name of each initialisation step before it runs.
extern void (*sceHttpTrace)(const char* step);

class SceHttpClient : public HttpClient {
public:
    SceHttpClient();
    ~SceHttpClient() override;
    SceHttpClient(const SceHttpClient&) = delete;
    SceHttpClient& operator=(const SceHttpClient&) = delete;

    // False when a system module or pool could not be set up; get() then fails at once.
    bool ok() const { return httpCtx_ > 0; }
    const std::string& initError() const { return initError_; }

    HttpResult get(const std::string& url, const ProgressFn& progress = {}) override;

private:
    int netPool_ = 0, sslCtx_ = 0, httpCtx_ = 0;
    std::string initError_;
};

}  // namespace bscs
