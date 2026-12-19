#include "sce_http_client.hpp"

#include <cstdio>
#include <vector>

#include <orbis/Http.h>
#include <orbis/Net.h>
#include <orbis/libkernel.h>
#include <orbis/Sysmodule.h>

#include "bscs/beatsaver.hpp"

namespace bscs {
void (*sceHttpTrace)(const char* step) = nullptr;

namespace {

constexpr size_t kNetPool = 64 * 1024;
constexpr size_t kSslPool = 512 * 1024;
constexpr size_t kHttpPool = 512 * 1024;
constexpr uint64_t kMaxBody = 512ull * 1024 * 1024;  // song zips are far smaller

std::string hex(const char* what, int code) {
    char b[96];
    std::snprintf(b, sizeof(b), "%s: 0x%08X", what, static_cast<unsigned>(code));
    return b;
}

// libSceSsl is resolved at run time: firmware 13.52 only offers it to a process as
// libSceSsl2.sprx (same function names), so a link-time import of libSceSsl can fail.
using SslInitFn = int (*)(size_t);
using SslTermFn = int (*)(int);
SslInitFn g_sslInit = nullptr;
SslTermFn g_sslTerm = nullptr;

void trace(const char* step) {
    if (sceHttpTrace) sceHttpTrace(step);
}

bool resolveSsl(std::string& error) {
    if (g_sslInit) return true;
    int handle = -1;
    for (const char* name : {"libSceSsl.sprx", "libSceSsl2.sprx"}) {
        handle = static_cast<int>(sceKernelLoadStartModule(name, 0, nullptr, 0, nullptr, nullptr));
        if (handle >= 0) break;
    }
    if (handle < 0) {
        error = hex("load libSceSsl", handle);
        return false;
    }
    void* init = nullptr;
    void* term = nullptr;
    sceKernelDlsym(handle, "sceSslInit", &init);
    sceKernelDlsym(handle, "sceSslTerm", &term);
    if (!init) {
        error = "sceSslInit not found";
        return false;
    }
    g_sslInit = reinterpret_cast<SslInitFn>(init);
    g_sslTerm = reinterpret_cast<SslTermFn>(term);
    return true;
}

struct Handles {
    int tpl = 0, conn = 0, req = 0;
    ~Handles() {
        if (req > 0) sceHttpDeleteRequest(req);
        if (conn > 0) sceHttpDeleteConnection(conn);
        if (tpl > 0) sceHttpDeleteTemplate(tpl);
    }
};

}  // namespace

SceHttpClient::SceHttpClient() {
    trace("load modules");
    sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NET);
    sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_SSL);
    sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_HTTP);
    trace("sceNetInit");
    sceNetInit();  // fails harmlessly when the process already initialised libSceNet
    int r = sceNetPoolCreate("bscs_http", kNetPool, 0);
    if (r < 0) {
        initError_ = hex("sceNetPoolCreate", r);
        return;
    }
    netPool_ = r;
    trace("resolve ssl");
    if (!resolveSsl(initError_)) return;
    trace("sceSslInit");
    r = g_sslInit(kSslPool);
    if (r < 0) {
        initError_ = hex("sceSslInit", r);
        return;
    }
    sslCtx_ = r;
    trace("sceHttpInit");
    r = sceHttpInit(netPool_, sslCtx_, kHttpPool);
    trace("done");
    if (r < 0) {
        initError_ = hex("sceHttpInit", r);
        return;
    }
    httpCtx_ = r;
}

SceHttpClient::~SceHttpClient() {
    if (httpCtx_ > 0) sceHttpTerm(httpCtx_);
    if (sslCtx_ > 0 && g_sslTerm) g_sslTerm(sslCtx_);
    if (netPool_ > 0) sceNetPoolDestroy(netPool_);
}

HttpResult SceHttpClient::get(const std::string& url, const ProgressFn& progress) {
    HttpResult out;
    if (!ok()) {
        out.error = initError_.empty() ? "http not initialised" : initError_;
        return out;
    }
    Handles h;
    // Redirects are followed by default (libSceHttp auto-redirect is on).
    h.tpl = sceHttpCreateTemplate(httpCtx_, kUserAgent, ORBIS_HTTP_VERSION_1_1, 1);
    if (h.tpl < 0) {
        out.error = hex("sceHttpCreateTemplate", h.tpl);
        return out;
    }
    sceHttpSetResolveTimeOut(h.tpl, 15 * 1000 * 1000);
    sceHttpSetConnectTimeOut(h.tpl, 20 * 1000 * 1000);
    h.conn = sceHttpCreateConnectionWithURL(h.tpl, url.c_str(), 1);
    if (h.conn < 0) {
        out.error = hex("sceHttpCreateConnectionWithURL", h.conn);
        return out;
    }
    h.req = sceHttpCreateRequestWithURL(h.conn, ORBIS_METHOD_GET, url.c_str(), 0);
    if (h.req < 0) {
        out.error = hex("sceHttpCreateRequestWithURL", h.req);
        return out;
    }
    int r = sceHttpSendRequest(h.req, nullptr, 0);
    if (r < 0) {
        out.error = hex("sceHttpSendRequest", r);
        return out;
    }
    int32_t status = 0;
    r = sceHttpGetStatusCode(h.req, &status);
    if (r < 0) {
        out.error = hex("sceHttpGetStatusCode", r);
        return out;
    }
    int lenType = 0;
    uint64_t total = 0;
    if (sceHttpGetResponseContentLength(h.req, &lenType, &total) < 0 || lenType != ORBIS_HTTP_CONTENTLEN_EXIST)
        total = 0;
    if (total > kMaxBody) {
        out.error = "response too large";
        return out;
    }
    if (total) out.body.reserve(static_cast<size_t>(total));

    std::vector<char> buf(64 * 1024);
    for (;;) {
        int n = sceHttpReadData(h.req, buf.data(), static_cast<uint32_t>(buf.size()));
        if (n < 0) {
            out.body.clear();
            out.error = hex("sceHttpReadData", n);
            return out;
        }
        if (n == 0) break;
        if (out.body.size() + static_cast<size_t>(n) > kMaxBody) {
            out.body.clear();
            out.error = "response too large";
            return out;
        }
        out.body.append(buf.data(), static_cast<size_t>(n));
        if (progress && !progress(out.body.size(), total)) {
            out.body.clear();
            out.error = "aborted";
            return out;
        }
    }
    out.status = status;
    return out;
}

}  // namespace bscs
