#pragma once
#include <cstdint>
#include <functional>
#include <string>

namespace bscs {

struct HttpResult {
    int status = 0;  // 0 = network error (see `error`)
    std::string body;
    std::string error;
};

// Called with bytes received so far and the total (0 if unknown). Return false to abort.
using ProgressFn = std::function<bool(uint64_t received, uint64_t total)>;

// Outgoing HTTP GET. There is no headers parameter: implementations MUST send the
// header `User-Agent: <kUserAgent>` (see beatsaver.hpp) and follow redirects.
class HttpClient {
public:
    virtual ~HttpClient() = default;
    virtual HttpResult get(const std::string& url, const ProgressFn& progress = {}) = 0;
};

}  // namespace bscs
