// PS4 home-screen app: search BeatSaver and download songs with the controller.
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <cstring>
#include <algorithm>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <orbis/ImeDialog.h>
#include <orbis/NetCtl.h>
#include <orbis/Pad.h>
#include <orbis/Sysmodule.h>
#include <orbis/SystemService.h>
#include <orbis/UserService.h>
#include <orbis/libkernel.h>

#include "bscs/assets.hpp"
#include "bscs/beatsaver.hpp"
#include "bscs/http_guard.hpp"
#include "bscs/i18n.hpp"
#include "bscs/import.hpp"
#include "bscs/fs.hpp"
#include "bscs/library.hpp"
#include "bscs/package.hpp"
#include "bscs/plugin_install.hpp"
#include "bscs/queue.hpp"
#include "audio.hpp"
#include "covers.hpp"
#include "gfx.hpp"
#include "sandbox.hpp"
#include "sce_http_client.hpp"
#include "thread.hpp"

int main();
namespace {
void logThread(const char* name);
}

namespace {

const char* const kRoot = "/data/BeatSaberCustomSongs";

// ---------------------------------------------------------------- log

std::mutex g_logMu;
void logf(const char* fmt, ...) {
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    std::lock_guard<std::mutex> lock(g_logMu);
    std::string path = bscs::fs::join(kRoot, "app.log");
    if (FILE* f = std::fopen(path.c_str(), "a")) {
        std::fprintf(f, "%s\n", line);
        std::fclose(f);
    }
}

// ---------------------------------------------------------------- texts

// Texts come from lang/<code>.json.
bscs::Translations& texts() {
    static bscs::Translations t(bscs::embeddedAssets());
    return t;
}
const char* tr(const char* key) { return texts().text(key).c_str(); }

constexpr const char* kTitle = "Custom4Saber";

// Language code for the system language number (ORBIS_SYSTEM_PARAM_LANG_*).
const char* systemLanguageCode(int lang) {
    static const char* const codes[] = {"ja", "en", "fr", "es", "de", "it", "nl", "pt", "ru", "ko",
                                        "zh-TW", "zh-CN", "fi", "sv", "da", "no", "pl", "pt-BR", "en-GB", "tr",
                                        "es-419", "ar", "fr-CA", "cs", "hu", "el", "ro", "th", "vi", "id"};
    return lang >= 0 && lang < static_cast<int>(sizeof(codes) / sizeof(codes[0])) ? codes[lang] : "en";
}

// ---------------------------------------------------------------- state shared with worker threads

// A song in an import folder and where that folder is.
struct ImportEntry {
    bscs::ImportItem item;
    std::string id;     // id of the installed song (bscs::importId)
    int usb = -1;       // number of the USB drive, or -1 for the console's own disk
};

struct Shared {
    std::mutex mu;
    std::vector<bscs::MapSummary> results;
    std::string query;
    bscs::SortOrder order = bscs::SortOrder::Latest;
    std::vector<std::string> tags;  // a map must have all of them
    int page = 0;
    bool searching = false, more = false;
    std::string searchError;
    uint64_t generation = 0;  // bumped by every new search; stale results are dropped
    std::vector<bscs::SongMeta> installed;
    std::set<std::string> installedIds;
    uint64_t installedBytes = 0;
    // Own songs found in the import folders, and what happened to the ones the user asked for.
    std::vector<ImportEntry> imports;
    std::vector<std::string> importWaiting;      // paths, in the order asked
    std::string importRunning;                   // path being installed now
    std::map<std::string, std::string> importErrors;  // path -> error code
};
Shared g;
std::atomic<bool> g_importsDirty{true};
std::atomic<bool> g_libraryDirty{true};
std::atomic<bool> g_quit{false};

void refreshLibrary(bscs::SongLibrary& library) {
    std::vector<bscs::SongMeta> list = library.list();
    std::set<std::string> ids;
    uint64_t bytes = 0;
    for (const auto& s : list) {
        ids.insert(s.id);
        bytes += s.sizeBytes;
    }
    std::lock_guard<std::mutex> lock(g.mu);
    g.installed = std::move(list);
    g.installedIds = std::move(ids);
    g.installedBytes = bytes;
}

// ---------------------------------------------------------------- import of own songs

// The user copies song folders or zip files into a folder with this name: on a USB drive, or on the
// console's disk next to the other data folders.
const char* const kImportFolder = "Custom4Saber";
const char* const kImportDisk = "/data/Custom4Saber";

void refreshImports() {
    std::vector<ImportEntry> found;
    auto scan = [&](const std::string& dir, int usb) {
        for (auto& item : bscs::listImports(dir)) {
            ImportEntry e;
            e.id = bscs::importId(item.name);
            e.item = std::move(item);
            e.usb = usb;
            found.push_back(std::move(e));
        }
    };
    int drives = 0;
    {
        // USB drives are outside the app sandbox.
        OutsideSandbox outside;
        for (int i = 0; outside.ok() && i < 8; ++i) {
            const std::string drive = "/mnt/usb" + std::to_string(i);
            if (!bscs::fs::isDir(drive)) continue;
            ++drives;
            scan(drive + "/" + kImportFolder, i);
        }
    }
    scan(kImportDisk, -1);
    static int logged = -1;
    if (static_cast<int>(found.size()) * 16 + drives != logged) {
        logged = static_cast<int>(found.size()) * 16 + drives;
        logf("import: %d songs found, %d USB drives", static_cast<int>(found.size()), drives);
    }
    std::lock_guard<std::mutex> lock(g.mu);
    g.imports = std::move(found);
}

// Installs the next song the user asked for. Returns false when nothing waits.
bool importOnce(bscs::DownloadQueue& queue) {
    ImportEntry e;
    {
        std::lock_guard<std::mutex> lock(g.mu);
        if (g.importWaiting.empty()) return false;
        const std::string path = g.importWaiting.front();
        g.importWaiting.erase(g.importWaiting.begin());
        auto it = std::find_if(g.imports.begin(), g.imports.end(), [&](const ImportEntry& x) { return x.item.path == path; });
        if (it == g.imports.end()) return true;  // the drive was taken out meanwhile
        e = *it;
        g.importRunning = path;
    }
    std::string error = "internal";
    queue.withInstallLock([&] {
        // A song on a USB drive is read from outside the app sandbox. The install runs inside it again,
        // so the new files belong to the app like every other song.
        bscs::Expected<std::string> zip;
        {
            std::unique_ptr<OutsideSandbox> outside;
            if (e.usb >= 0) outside = std::make_unique<OutsideSandbox>();
            zip = bscs::readImport(e.item);
        }
        if (!zip) {
            error = zip.error;
            return;
        }
        auto r = bscs::installImport(e.item.name, *zip.value, kRoot);
        error = r ? "" : r.error;
    });
    logf("import %s -> %s%s%s", e.item.path.c_str(), e.id.c_str(), error.empty() ? "" : ", error: ", error.c_str());
    {
        std::lock_guard<std::mutex> lock(g.mu);
        g.importRunning.clear();
        if (!error.empty()) g.importErrors[e.item.path] = error;
    }
    g_libraryDirty = true;
    return true;
}

void startSearch(bscs::BeatSaverClient& bs, const std::string& query, bscs::SortOrder order,
                 const std::vector<std::string>& tags, int page) {
    uint64_t gen;
    {
        std::lock_guard<std::mutex> lock(g.mu);
        if (page == 0) {
            g.results.clear();
            ++g.generation;
        } else if (g.searching) {
            return;
        }
        gen = g.generation;
        g.query = query;
        g.order = order;
        g.tags = tags;
        g.page = page;
        g.searching = true;
        g.more = false;
        g.searchError.clear();
    }
    bscs::Thread([&bs, query, order, tags, page, gen] {
        logThread("search");
        auto r = bs.search(query, order, page, tags);
        std::lock_guard<std::mutex> lock(g.mu);
        if (gen != g.generation) return;
        g.searching = false;
        if (!r) {
            g.searchError = r.error;
            logf("search '%s' page %d failed: %s", query.c_str(), page, r.error.c_str());
            return;
        }
        g.more = !r.value->empty();
        for (auto& m : *r.value) g.results.push_back(std::move(m));
    }).detach();
}

// ---------------------------------------------------------------- pad

struct Pad {
    int handle = -1;
    int32_t user = -1;
    uint32_t now = 0, pressed = 0;
    uint32_t injected = 0;  // buttons from the remote debugging file, pressed for one frame
    int repeatFrames = 0;

    bool init() {
        OrbisUserServiceInitializeParams p;
        p.priority = 700;  // default thread priority
        sceUserServiceInitialize(&p);
        if (sceUserServiceGetInitialUser(&user) < 0) return false;
        if (scePadInit() < 0) return false;
        handle = scePadOpen(user, ORBIS_PAD_PORT_TYPE_STANDARD, 0, nullptr);
        return handle >= 0;
    }

    // `pressed` holds the buttons that went down this frame; the direction buttons repeat while held.
    void poll() {
        OrbisPadData d;
        std::memset(&d, 0, sizeof(d));
        uint32_t cur = (handle >= 0 && scePadReadState(handle, &d) == 0 && d.connected) ? d.buttons : 0;
        pressed = (cur & ~now) | injected;
        injected = 0;
        const uint32_t nav = ORBIS_PAD_BUTTON_UP | ORBIS_PAD_BUTTON_DOWN | ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT;
        if ((cur & nav) && (cur & nav) == (now & nav)) {
            if (++repeatFrames > 24 && repeatFrames % 4 == 0) pressed |= cur & nav;
        } else {
            repeatFrames = 0;
        }
        now = cur;
    }
    bool hit(uint32_t b) const { return (pressed & b) != 0; }
};

// ---------------------------------------------------------------- on-screen keyboard

std::string utf16ToUtf8(const uint16_t* s) {
    std::string out;
    for (; *s; ++s) {
        uint32_t c = *s;
        if (c >= 0xD800 && c <= 0xDBFF && s[1] >= 0xDC00 && s[1] <= 0xDFFF) {
            c = 0x10000 + ((c - 0xD800) << 10) + (s[1] - 0xDC00);
            ++s;
        }
        if (c < 0x80) {
            out += static_cast<char>(c);
        } else if (c < 0x800) {
            out += static_cast<char>(0xC0 | (c >> 6));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            out += static_cast<char>(0xE0 | (c >> 12));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (c >> 18));
            out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        }
    }
    return out;
}

void utf8ToUtf16(const std::string& in, uint16_t* out, size_t cap) {
    size_t n = 0;
    for (size_t i = 0; i < in.size() && n + 2 < cap;) {
        unsigned char c = static_cast<unsigned char>(in[i++]);
        uint32_t cp = c;
        int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        if (extra) cp = c & (0x3F >> extra);
        for (int k = 0; k < extra && i < in.size(); ++k) cp = (cp << 6) | (static_cast<unsigned char>(in[i++]) & 0x3F);
        if (cp >= 0x10000) {
            cp -= 0x10000;
            out[n++] = static_cast<uint16_t>(0xD800 + (cp >> 10));
            out[n++] = static_cast<uint16_t>(0xDC00 + (cp & 0x3FF));
        } else {
            out[n++] = static_cast<uint16_t>(cp);
        }
    }
    out[n] = 0;
}

// The system keyboard works with UTF-16 text; the SDK header spells that wchar_t.
constexpr uint32_t kMaxQuery = 64;
uint16_t g_imeText[kMaxQuery + 1];
uint16_t g_imeTitle[64];
bool g_imeOpen = false;

bool openKeyboard(int32_t user, const std::string& initial) {
    static bool loaded = false;
    if (!loaded) {
        if (sceSysmoduleLoadModule(ORBIS_SYSMODULE_IME_DIALOG) < 0) return false;
        loaded = true;
    }
    utf8ToUtf16(initial, g_imeText, kMaxQuery + 1);
    utf8ToUtf16(tr("app.keyboardTitle"), g_imeTitle, 64);
    OrbisImeDialogSetting p;
    std::memset(&p, 0, sizeof(p));
    p.userId = static_cast<uint32_t>(user);
    p.type = ORBIS_TYPE_DEFAULT;
    p.enterLabel = ORBIS_BUTTON_LABEL_SEARCH;
    p.maxTextLength = kMaxQuery;
    p.inputTextBuffer = reinterpret_cast<wchar_t*>(g_imeText);
    p.posx = gfx::kWidth / 2.0f;
    p.posy = gfx::kHeight / 2.0f;
    p.horizontalAlignment = ORBIS_H_CENTER;
    p.verticalAlignment = ORBIS_V_CENTER;
    p.title = reinterpret_cast<const wchar_t*>(g_imeTitle);
    int rc = sceImeDialogInit(&p, nullptr);
    if (rc < 0) {
        logf("sceImeDialogInit: 0x%08X", static_cast<unsigned>(rc));
        return false;
    }
    g_imeOpen = true;
    return true;
}

// Returns true once the keyboard closed; `accepted` tells whether the text was confirmed.
bool pollKeyboard(bool& accepted, std::string& text) {
    if (!g_imeOpen) return false;
    if (sceImeDialogGetStatus() != ORBIS_DIALOG_STATUS_STOPPED) return false;
    OrbisDialogResult res;
    std::memset(&res, 0, sizeof(res));
    sceImeDialogGetResult(&res);
    sceImeDialogTerm();
    g_imeOpen = false;
    accepted = res.endstatus == ORBIS_DIALOG_OK;
    if (accepted) text = utf16ToUtf8(g_imeText);
    return true;
}

// ---------------------------------------------------------------- helpers

std::string consoleIp() {
    OrbisNetCtlInfo info;
    std::memset(&info, 0, sizeof(info));
    if (sceNetCtlGetInfo(ORBIS_NET_CTL_INFO_IP_ADDRESS, &info) < 0) return "";
    info.ip_address[sizeof(info.ip_address) - 1] = 0;
    return info.ip_address;
}

std::string duration(int sec) {
    char b[24];
    std::snprintf(b, sizeof(b), "%d:%02d", sec / 60, sec % 60);
    return b;
}

std::string megabytes(uint64_t bytes) {
    char b[32];
    std::snprintf(b, sizeof(b), "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    return b;
}

std::string joinDiffs(const std::vector<std::string>& d) {
    std::string out;
    for (const auto& s : d) {
        if (!out.empty()) out += " · ";
        out += s;
    }
    return out;
}

// "drum-and-bass" -> "Drum and bass". Tags are BeatSaver's own English slugs.
std::string tagLabel(const std::string& slug) {
    std::string s = slug;
    std::replace(s.begin(), s.end(), '-', ' ');
    if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = static_cast<char>(s[0] - 'a' + 'A');
    return s;
}

std::string joinTags(const std::vector<std::string>& tags) {
    std::string out;
    for (const auto& t : tags) {
        if (!out.empty()) out += "  ·  ";
        out += tagLabel(t);
    }
    return out;
}

// Tags offered in the filter; tags seen in search results are added to them.
const char* const kKnownTags[] = {
    "tech", "dance-style", "speed", "balanced", "challenge", "accuracy", "fitness",
    "pop", "rock", "electronic", "anime", "j-pop", "j-rock", "k-pop", "vocaloid", "metal", "punk", "indie",
    "alternative", "house", "techno", "trance", "dubstep", "drum-and-bass", "hardcore", "speedcore", "dance",
    "funk-disco", "soul", "jazz", "swing", "classical-orchestral", "instrumental", "video-game-soundtrack",
    "tv-movie-soundtrack", "kids-family",
};

// Text of an error code from the core ("error.<code>"), or the code itself when there is no text.
std::string errorText(const std::string& code) {
    const std::string key = "error." + code;
    const std::string& t = texts().text(key);
    return t == key ? code : t;
}

const char* phaseText(bscs::JobPhase p) {
    switch (p) {
        case bscs::JobPhase::Waiting: return tr("app.waiting");
        case bscs::JobPhase::Downloading: return tr("app.downloading");
        case bscs::JobPhase::Converting: return tr("app.installing");
        case bscs::JobPhase::Error: return tr("app.failed");
    }
    return "";
}

const char* sortText(bscs::SortOrder o) {
    switch (o) {
        case bscs::SortOrder::Relevance: return tr("app.sortRelevance");
        case bscs::SortOrder::Rating: return tr("app.sortRating");
        case bscs::SortOrder::Latest: return tr("app.sortLatest");
    }
    return "";
}

// ---------------------------------------------------------------- drawing

using gfx::rgb;
constexpr gfx::Color kBg = rgb(17, 21, 28), kPanel = rgb(27, 33, 44), kSelected = rgb(40, 52, 74),
                     kAccent = rgb(86, 156, 255), kText = rgb(236, 240, 247), kDim = rgb(150, 160, 178),
                     kGood = rgb(92, 204, 140), kBad = rgb(240, 110, 110), kWarn = rgb(240, 190, 90),
                     kChip = rgb(52, 62, 84);

constexpr int kMargin = 80, kRowH = 96, kListTop = 250, kRowsVisible = 7;

void drawCover(int x, int y, int size, const Picture* p) {
    if (p && p->w == size && p->h == size) gfx::image(x, y, p->px.data(), size, size);
    else gfx::rect(x, y, size, size, kChip);
}

struct Row {
    std::string title, sub, tags, state;
    gfx::Color stateColor = kDim;
    int progress = -1;  // 0..100 draws a bar
    std::shared_ptr<const Cover> cover;
};

void drawRow(int index, const Row& r, bool selected) {
    int y = kListTop + index * kRowH;
    int w = gfx::kWidth - 2 * kMargin;
    gfx::rect(kMargin, y, w, kRowH - 8, selected ? kSelected : kPanel);
    if (selected) gfx::rect(kMargin, y, 8, kRowH - 8, kAccent);
    drawCover(kMargin + 16, y + 4, CoverCache::kSmall, r.cover ? &r.cover->small : nullptr);
    const int stateW = 340, tx = kMargin + 16 + CoverCache::kSmall + 20;
    const int textW = w - stateW - (tx - kMargin) - 24;
    gfx::text(tx, y + 32, 30, kText, r.title, textW);
    gfx::text(tx, y + 58, 22, kDim, r.sub, textW);
    gfx::text(tx, y + 82, 20, kAccent, r.tags, textW);
    int sx = kMargin + w - stateW;
    gfx::text(sx, y + 40, 28, r.stateColor, r.state, stateW - 24);
    if (r.progress >= 0) {
        int barW = stateW - 48;
        gfx::rect(sx, y + 58, barW, 10, kBg);
        gfx::rect(sx, y + 58, barW * r.progress / 100, 10, kAccent);
    }
}

// Draws rounded-less "chips" left to right, wrapping at maxX; returns the y below the last line.
int drawChips(int x, int y, int maxX, const std::vector<std::string>& labels, gfx::Color bg, gfx::Color fg) {
    const int size = 26, padX = 16, h = 42, gap = 12;
    int cx = x;
    for (const auto& label : labels) {
        int w = gfx::textWidth(size, label) + 2 * padX;
        if (cx + w > maxX && cx > x) {
            cx = x;
            y += h + gap;
        }
        gfx::rect(cx, y, w, h, bg);
        gfx::text(cx + padX, y + 30, size, fg, label);
        cx += w + gap;
    }
    return y + h + gap;
}

// Keeps `selected` inside [0, count) and scrolls `top` so that it stays visible.
void clampList(int count, int& selected, int& top) {
    if (selected >= count) selected = count - 1;
    if (selected < 0) selected = 0;
    if (selected < top) top = selected;
    if (selected >= top + kRowsVisible) top = selected - kRowsVisible + 1;
    if (top < 0) top = 0;
}

// Crash report for remote debugging: the signal, the faulting address and the raw saved thread
// context go to app.log (the instruction pointer is in the context; `main` gives the load address).
extern "C" int sceKernelInstallExceptionHandler(int signal, void (*handler)(int, void*));
extern "C" int sceKernelRemoveExceptionHandler(int signal);

void crashHandler(int sig, void* context) {
    char buf[3000];
    int local = 0;
    int n = std::snprintf(buf, sizeof(buf), "CRASH signal %d main %p stack %p context:", sig,
                          reinterpret_cast<void*>(&main), static_cast<void*>(&local));
    const uint64_t* w = static_cast<const uint64_t*>(context);
    for (int i = 0; w && i < 80 && n < static_cast<int>(sizeof(buf)) - 20; ++i)
        n += std::snprintf(buf + n, sizeof(buf) - static_cast<size_t>(n), " %llx", static_cast<unsigned long long>(w[i]));
    buf[n++] = '\n';
    int fd = sceKernelOpen("/data/BeatSaberCustomSongs/app.log", 0x0001 | 0x0008 | 0x0200, 0666);
    if (fd >= 0) {
        sceKernelWrite(fd, buf, static_cast<size_t>(n));
        sceKernelClose(fd);
    }
    // Without the handler the faulting instruction runs again and the system closes the app.
    sceKernelRemoveExceptionHandler(sig);
}

void installCrashHandler() {
    for (int sig : {SIGSEGV, SIGBUS, SIGILL, SIGFPE}) {
        int rc = sceKernelInstallExceptionHandler(sig, crashHandler);
        if (rc != 0) logf("crash handler for signal %d: 0x%08X", sig, static_cast<unsigned>(rc));
    }
}

// Logs where the calling thread's stack is, to match a crash report to a thread.
void logThread(const char* name) {
    int local = 0;
    logf("thread %s: stack near %p", name, static_cast<void*>(&local));
}

// ---------------------------------------------------------------- game plugin

const char* const kPluginAsset = "/app0/assets/custom4saber.prx";
const char* const kPluginFile = "custom4saber.prx";
const char* const kGoldhenDir = "/data/GoldHEN";
// The title the plugin was made with. Other regions of the game have other identifiers; those are
// looked up among the installed titles.
const char* const kKnownGameId = "CUSA12878";

// Title identifiers of the installed copies of Beat Saber: every title whose param.sfo has the name
// "Beat Saber". The known identifier is always in the list (an entry for a title that is not
// installed does nothing).
std::vector<std::string> beatSaberTitles() {
    std::vector<std::string> ids{kKnownGameId};
    static const char kName[] = "\0Beat Saber";  // with the terminating zero: not "Beat Saber Demo"
    const std::string_view needle(kName, sizeof(kName));
    OutsideSandbox outside;  // the title folders are outside the app sandbox
    for (const std::string& id : bscs::fs::listDir("/user/app")) {
        if (id.size() != 9 || id == kKnownGameId) continue;
        auto sfo = bscs::fs::readFile("/system_data/priv/appmeta/" + id + "/param.sfo");
        if (sfo && sfo->find(needle) != std::string::npos) ids.push_back(id);
    }
    return ids;
}

// Puts the game plugin from the package where GoldHEN loads it from, lists it in GoldHEN's
// plugins.ini, and gives the plugin the fonts for song names in other scripts. Returns the text key
// of the message to show, or nullptr when nothing changed.
const char* installGamePlugin() {
    if (!bscs::fs::exists(kPluginAsset)) {
        logf("plugin: the package has no plugin, nothing installed");
        return nullptr;
    }
    // For development: with this file the plugin on the console is left alone.
    if (bscs::fs::exists(bscs::fs::join(kRoot, "keepplugin"))) {
        logf("plugin: 'keepplugin' is set, nothing installed");
        return nullptr;
    }
    const std::vector<std::string> ids = beatSaberTitles();
    std::string list;
    for (const std::string& id : ids) list += " " + id;
    const bscs::PluginInstall r = bscs::installPlugin(kPluginAsset, kGoldhenDir, kPluginFile, ids);
    logf("plugin: titles%s, ok %d, file written %d, plugins.ini written %d%s%s", list.c_str(), r.ok, r.pluginCopied,
         r.iniChanged, r.ok ? "" : ", error: ", r.error.c_str());

    const std::string fontDir = bscs::fs::join(kRoot, "fonts");
    for (const char* font : {"NotoSans-Regular.ttf", "NotoSansCJKjp-Regular.otf"}) {
        const std::string to = bscs::fs::join(fontDir, font);
        if (bscs::fs::exists(to)) continue;
        auto data = bscs::fs::readFile(std::string("/app0/assets/") + font);
        bool ok = data && bscs::fs::makeDirs(fontDir) && bscs::fs::writeFile(to, *data);
        logf("plugin: font %s %s", font, ok ? "copied" : "not copied");
    }

    if (!r.ok) return "app.pluginFailed";
    return r.pluginCopied || r.iniChanged ? "app.pluginInstalled" : nullptr;
}

}  // namespace

int main() {
    bscs::fs::makeDirs(bscs::fs::join(kRoot, "CustomLevels"));
    bscs::fs::makeDirs(bscs::fs::join(kRoot, "tmp"));
    bscs::fs::makeDirs(kImportDisk);
    logf("---- app start ----");
    installCrashHandler();
    logThread("main");
    const char* pluginNotice = installGamePlugin();
    audioTrace = [](const char* line) { logf("preview: %s", line); };
    coverTrace = [](const char* step, const std::string& what) { logf("covers: %s %s", step, what.c_str()); };

    std::string err;
    if (!gfx::init(&err)) {
        logf("gfx init failed: %s", err.c_str());
        for (;;) sceKernelUsleep(1000000);
    }
    logf("fonts: %s", gfx::fontReport().c_str());
    sceSystemServiceHideSplashScreen();

    int32_t lang = 1;
    sceSystemServiceParamGetInt(ORBIS_SYSTEM_SERVICE_PARAM_ID_LANG, &lang);
    logf("system language %d -> texts '%s'", lang, texts().select(systemLanguageCode(lang)).c_str());

    Pad pad;
    if (!pad.init()) logf("pad init failed");
    sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NETCTL);
    sceNetCtlInit();

    bscs::SceHttpClient rawHttp;
    if (!rawHttp.ok()) logf("http init failed: %s", rawHttp.initError().c_str());
    // Everything goes through the guard: API requests are spaced, cached and stop after a 429.
    bscs::GuardedHttpClient http(rawHttp, bscs::kBeatSaverApi);
    bscs::BeatSaverClient bs(http);
    bscs::SongLibrary library(kRoot);
    bscs::DownloadQueue queue(
        http,
        [](std::string_view zip, const bscs::MapSummary& m) {
            // Game 2.00 and later read BeatSaver formats themselves: install the files unchanged.
            return bscs::installPackage(zip, bscs::toSourceMeta(m), kRoot, bscs::InstallMode::Raw);
        },
        bscs::fs::join(kRoot, "queue.json"));
    queue.onInstalled = [](const bscs::SongMeta& m) {
        logf("installed %s (%s)", m.id.c_str(), m.songName.c_str());
        g_libraryDirty = true;
    };
    queue.load();
    queue.setGameState(bscs::GameState::Off);
    logf("start: covers");
    CoverCache covers(http, bscs::fs::join(bscs::fs::join(kRoot, "cache"), "covers"));
    PreviewPlayer preview(http);
    logf("start: preview player made");

    bscs::Thread worker([&] {
        logThread("worker");
        while (!g_quit) {
            if (g_libraryDirty.exchange(false)) refreshLibrary(library);
            if (g_importsDirty.exchange(false)) refreshImports();
            if (importOnce(queue)) continue;
            if (!queue.runOnce()) sceKernelUsleep(300000);
        }
    });
    worker.detach();
    logf("start: worker started");

    startSearch(bs, "", bscs::SortOrder::Latest, {}, 0);

    enum class Screen { List, Detail, Tags };
    Screen screen = Screen::List;
    int tab = 0;
    int selSearch = 0, topSearch = 0, selSongs = 0, topSongs = 0, selImport = 0, topImport = 0, selTag = 0;
    bscs::MapSummary detail;
    std::vector<std::string> allTags(std::begin(kKnownTags), std::end(kKnownTags));
    std::set<std::string> pickedTags;
    std::string notice, confirmId;
    int noticeFrames = 0, confirmFrames = 0;
    auto say = [&](const std::string& s) {
        notice = s;
        noticeFrames = 180;
    };
    constexpr int kTagCols = 4;
    if (pluginNotice) {
        say(tr(pluginNotice));
        noticeFrames = 600;
    }

    logf("start: main loop");
    for (uint64_t frameNo = 0;; ++frameNo) {
        if (frameNo == 1) logf("start: first frame drawn");
        pad.poll();
        if (frameNo % 120 == 0) g_libraryDirty = true;
        if (tab == 2 && frameNo % 120 == 0) g_importsDirty = true;  // a drive may come and go

        // Snapshot of everything drawn this frame.
        std::vector<bscs::MapSummary> results;
        std::vector<bscs::SongMeta> installed;
        std::set<std::string> installedIds;
        std::vector<std::string> tags;
        std::string query, searchError;
        bscs::SortOrder order;
        bool searching, more;
        int page;
        uint64_t installedBytes;
        std::vector<ImportEntry> imports;
        std::vector<std::string> importWaiting;
        std::string importRunning;
        std::map<std::string, std::string> importErrors;
        {
            std::lock_guard<std::mutex> lock(g.mu);
            imports = g.imports;
            importWaiting = g.importWaiting;
            importRunning = g.importRunning;
            importErrors = g.importErrors;
            results = g.results;
            installed = g.installed;
            installedIds = g.installedIds;
            tags = g.tags;
            query = g.query;
            searchError = g.searchError;
            order = g.order;
            searching = g.searching;
            more = g.more;
            page = g.page;
            installedBytes = g.installedBytes;
        }
        std::vector<bscs::Job> jobs = queue.jobs();
        auto jobFor = [&](const std::string& id) -> const bscs::Job* {
            for (const auto& j : jobs)
                if (j.map.id == id) return &j;
            return nullptr;
        };
        static bool sawResults = false;
        if (!sawResults && !results.empty()) {
            sawResults = true;
            logf("start: first results (%d)", static_cast<int>(results.size()));
        }
        // Tags that the results carry but the filter list does not know yet.
        for (const auto& m : results)
            for (const auto& t : m.tags)
                if (std::find(allTags.begin(), allTags.end(), t) == allTags.end()) allTags.push_back(t);

        // ---- input ----
        bool accepted = false;
        std::string typed;
        if (pollKeyboard(accepted, typed)) {
            if (accepted) {
                selSearch = topSearch = 0;
                startSearch(bs, typed, typed.empty() ? bscs::SortOrder::Latest : bscs::SortOrder::Relevance, tags, 0);
            }
        } else if (g_imeOpen) {
            // The system keyboard has the controller.
        } else if (screen == Screen::Detail) {
            if (pad.hit(ORBIS_PAD_BUTTON_CIRCLE)) {
                preview.stop();
                screen = Screen::List;
            }
            if (pad.hit(ORBIS_PAD_BUTTON_CROSS)) {
                if (!detail.requiresMods && !installedIds.count(detail.id) && queue.enqueue(detail)) say(tr("app.queued"));
            }
            if (pad.hit(ORBIS_PAD_BUTTON_SQUARE) && !detail.previewUrl.empty()) {
                bool active = preview.url() == detail.previewUrl && preview.state() != PreviewPlayer::State::Idle &&
                              preview.state() != PreviewPlayer::State::Failed;
                if (active) preview.stop();
                else preview.play(detail.previewUrl);
            }
        } else if (screen == Screen::Tags) {
            const int count = static_cast<int>(allTags.size());
            if (pad.hit(ORBIS_PAD_BUTTON_RIGHT)) ++selTag;
            if (pad.hit(ORBIS_PAD_BUTTON_LEFT)) --selTag;
            if (pad.hit(ORBIS_PAD_BUTTON_DOWN) && selTag + kTagCols < count) selTag += kTagCols;
            if (pad.hit(ORBIS_PAD_BUTTON_UP) && selTag - kTagCols >= 0) selTag -= kTagCols;
            selTag = std::max(0, std::min(selTag, count - 1));
            if (pad.hit(ORBIS_PAD_BUTTON_CROSS) && count > 0) {
                const std::string& t = allTags[static_cast<size_t>(selTag)];
                if (!pickedTags.erase(t)) pickedTags.insert(t);
            }
            if (pad.hit(ORBIS_PAD_BUTTON_SQUARE)) pickedTags.clear();
            if (pad.hit(ORBIS_PAD_BUTTON_CIRCLE) || pad.hit(ORBIS_PAD_BUTTON_TRIANGLE)) {
                screen = Screen::List;
                std::vector<std::string> chosen;
                for (const auto& t : allTags)
                    if (pickedTags.count(t)) chosen.push_back(t);
                if (chosen != tags) {
                    selSearch = topSearch = 0;
                    startSearch(bs, query, order, chosen, 0);
                }
            }
        } else {
            if (pad.hit(ORBIS_PAD_BUTTON_R1)) tab = (tab + 1) % 3;
            if (pad.hit(ORBIS_PAD_BUTTON_L1)) tab = (tab + 2) % 3;
            if (tab == 2 && pad.hit(ORBIS_PAD_BUTTON_L1 | ORBIS_PAD_BUTTON_R1)) g_importsDirty = true;
            int songRows = static_cast<int>(jobs.size() + installed.size());
            int& sel = tab == 0 ? selSearch : tab == 1 ? selSongs : selImport;
            if (pad.hit(ORBIS_PAD_BUTTON_DOWN)) ++sel;
            if (pad.hit(ORBIS_PAD_BUTTON_UP)) --sel;
            if (pad.hit(ORBIS_PAD_BUTTON_UP | ORBIS_PAD_BUTTON_DOWN)) confirmId.clear();

            if (tab == 0) {
                if (pad.hit(ORBIS_PAD_BUTTON_SQUARE)) {
                    if (!openKeyboard(pad.user, query)) say("keyboard unavailable");
                }
                if (pad.hit(ORBIS_PAD_BUTTON_TRIANGLE)) {
                    pickedTags = std::set<std::string>(tags.begin(), tags.end());
                    selTag = 0;
                    screen = Screen::Tags;
                }
                if (pad.hit(ORBIS_PAD_BUTTON_L2) || pad.hit(ORBIS_PAD_BUTTON_R2)) {
                    int o = static_cast<int>(order) + (pad.hit(ORBIS_PAD_BUTTON_R2) ? 1 : 2);
                    selSearch = topSearch = 0;
                    startSearch(bs, query, static_cast<bscs::SortOrder>(o % 3), tags, 0);
                }
                if (pad.hit(ORBIS_PAD_BUTTON_CROSS) && selSearch >= 0 && selSearch < static_cast<int>(results.size())) {
                    detail = results[static_cast<size_t>(selSearch)];
                    screen = Screen::Detail;
                }
                if (more && !searching && !results.empty() && selSearch >= static_cast<int>(results.size()) - 1)
                    startSearch(bs, query, order, tags, page + 1);
            } else if (tab == 2) {
                if (pad.hit(ORBIS_PAD_BUTTON_CROSS) && selImport >= 0 && selImport < static_cast<int>(imports.size())) {
                    const std::string& path = imports[static_cast<size_t>(selImport)].item.path;
                    std::lock_guard<std::mutex> lock(g.mu);
                    g.importErrors.erase(path);
                    if (g.importRunning != path &&
                        std::find(g.importWaiting.begin(), g.importWaiting.end(), path) == g.importWaiting.end())
                        g.importWaiting.push_back(path);
                }
            } else if (selSongs >= 0 && selSongs < songRows) {
                bool isJob = selSongs < static_cast<int>(jobs.size());
                std::string id = isJob ? jobs[static_cast<size_t>(selSongs)].map.id
                                       : installed[static_cast<size_t>(selSongs) - jobs.size()].id;
                if (pad.hit(ORBIS_PAD_BUTTON_CROSS) && isJob) queue.retry(id);
                if (pad.hit(ORBIS_PAD_BUTTON_TRIANGLE)) {
                    if (isJob) {
                        queue.cancel(id);
                    } else if (confirmId == id && confirmFrames > 0) {
                        queue.withInstallLock([&] { library.remove(id); });
                        logf("deleted %s", id.c_str());
                        confirmId.clear();
                        refreshLibrary(library);
                        say(tr("app.deleted"));
                    } else {
                        confirmId = id;
                        confirmFrames = 240;
                    }
                }
            }
        }
        if (confirmFrames > 0 && --confirmFrames == 0) confirmId.clear();

        // State of a map from the search: queued job, installed, needs mods or free to download.
        auto mapState = [&](const bscs::MapSummary& m, Row& r) {
            if (const bscs::Job* j = jobFor(m.id)) {
                r.state = phaseText(j->phase);
                r.stateColor = j->phase == bscs::JobPhase::Error ? kBad : kWarn;
                if (j->phase == bscs::JobPhase::Downloading) r.progress = j->progress;
                if (j->phase == bscs::JobPhase::Error && !j->error.empty()) r.sub = errorText(j->error);
            } else if (installedIds.count(m.id)) {
                r.state = tr("app.installed");
                r.stateColor = kGood;
            } else if (m.requiresMods) {
                r.state = tr("app.needsMods");
            } else if (m.experimental) {
                r.state = tr("app.experimental");
                r.stateColor = kWarn;
            }
        };

        // ---- draw ----
        gfx::clear(kBg);
        gfx::text(kMargin, 96, 52, kText, kTitle);
        static bool offline = false;
        if (frameNo % 120 == 0) offline = consoleIp().empty();
        if (offline) {
            const char* off = tr("app.noNetwork");
            gfx::text(gfx::kWidth - kMargin - gfx::textWidth(30, off), 70, 30, kBad, off);
        }
        const char* hint = "";
        if (screen == Screen::Detail) {
            const bscs::MapSummary& m = detail;
            auto cover = covers.remote(m.hash, m.coverUrl);
            drawCover(kMargin, 200, CoverCache::kLarge, cover ? &cover->large : nullptr);
            const int x = kMargin + CoverCache::kLarge + 60, maxX = gfx::kWidth - kMargin;
            int y = 250;
            gfx::text(x, y, 48, kText, m.songName, maxX - x);
            if (!m.songSubName.empty()) gfx::text(x, y += 44, 30, kDim, m.songSubName, maxX - x);
            gfx::text(x, y += 52, 36, kText, m.songAuthor, maxX - x);
            gfx::text(x, y += 48, 28, kDim, texts().format("app.mappedBy", {{"name", m.mapper}}), maxX - x);
            std::string stats = std::to_string(static_cast<int>(m.bpm + 0.5)) + " BPM   ·   " + duration(m.durationSec) +
                                "   ·   " + texts().format("app.rating", {{"n", std::to_string(m.ratingPercent)}});
            gfx::text(x, y += 48, 28, kDim, stats, maxX - x);
            y = drawChips(x, y + 28, maxX, m.difficulties, kSelected, kText);
            std::vector<std::string> labels;
            for (const auto& t : m.tags) labels.push_back(tagLabel(t));
            y = drawChips(x, y + 6, maxX, labels, kChip, kAccent);

            Row r;
            mapState(m, r);
            if (r.state.empty()) {
                r.state = tr("app.download");
                r.stateColor = kAccent;
            }
            y += 30;
            gfx::text(x, y, 36, r.stateColor, r.state, maxX - x);
            if (r.progress >= 0) {
                gfx::rect(x, y + 20, 600, 12, kPanel);
                gfx::rect(x, y + 20, 600 * r.progress / 100, 12, kAccent);
            }
            if (!r.sub.empty()) gfx::text(x, y + 70, 26, kBad, r.sub, maxX - x);

            if (preview.url() == m.previewUrl && !m.previewUrl.empty()) {
                const char* p = nullptr;
                switch (preview.state()) {
                    case PreviewPlayer::State::Loading: p = tr("app.previewLoading"); break;
                    case PreviewPlayer::State::Playing: p = tr("app.previewPlaying"); break;
                    case PreviewPlayer::State::Failed: p = tr("app.previewFailed"); break;
                    case PreviewPlayer::State::Idle: break;
                }
                const int py = 200 + CoverCache::kLarge + 50;
                if (p) gfx::text(kMargin, py, 28, kWarn, p, CoverCache::kLarge);
                const uint32_t total = preview.durationMs(), at = std::min(preview.positionMs(), total);
                if (preview.state() == PreviewPlayer::State::Playing && total > 0) {
                    char clock[32];
                    std::snprintf(clock, sizeof(clock), "%u:%02u / %u:%02u", at / 60000, at / 1000 % 60, total / 60000,
                                  total / 1000 % 60);
                    int cw = gfx::textWidth(28, clock);
                    gfx::text(kMargin + CoverCache::kLarge - cw, py, 28, kDim, clock);
                    gfx::rect(kMargin, py + 18, CoverCache::kLarge, 10, kPanel);
                    gfx::rect(kMargin, py + 18, static_cast<int>(uint64_t{CoverCache::kLarge} * at / total), 10, kAccent);
                }
            }
            hint = tr("app.hintDetail");
        } else if (screen == Screen::Tags) {
            gfx::text(kMargin, 180, 36, kText, tr("app.tagsTitle"));
            const int colW = (gfx::kWidth - 2 * kMargin) / kTagCols, rowH = 62;
            for (size_t i = 0; i < allTags.size(); ++i) {
                int cx = kMargin + static_cast<int>(i % kTagCols) * colW;
                int cy = 230 + static_cast<int>(i / kTagCols) * rowH;
                bool on = pickedTags.count(allTags[i]) != 0, cur = static_cast<int>(i) == selTag;
                gfx::rect(cx, cy, colW - 16, rowH - 10, cur ? kSelected : kPanel);
                if (cur) gfx::rect(cx, cy, 6, rowH - 10, kAccent);
                gfx::frame(cx + 20, cy + 14, 26, 26, 3, on ? kGood : kDim);
                if (on) gfx::rect(cx + 26, cy + 20, 14, 14, kGood);
                gfx::text(cx + 62, cy + 37, 26, on ? kText : kDim, tagLabel(allTags[i]), colW - 90);
            }
            hint = tr("app.hintTags");
        } else {
            // Tabs.
            {
                int x = kMargin;
                const char* names[3] = {tr("app.tabSearch"), tr("app.tabSongs"), tr("app.tabImport")};
                for (int i = 0; i < 3; ++i) {
                    std::string label = names[i];
                    if (i == 1) label += " (" + std::to_string(installed.size() + jobs.size()) + ")";
                    int w = gfx::textWidth(36, label);
                    gfx::text(x, 180, 36, i == tab ? kText : kDim, label);
                    if (i == tab) gfx::rect(x, 194, w, 5, kAccent);
                    x += w + 64;
                }
            }
            int listCount = 0;
            if (tab == 0) {
                std::string line = std::string(tr("app.queryLabel")) + ": " +
                                   (query.empty() ? tr("app.queryLatest") : "\"" + query + "\"") + "     " +
                                   tr("app.sortLabel") + ": " + sortText(order) + "     " + tr("app.tagsLabel") + ": " +
                                   (tags.empty() ? tr("app.tagsAny") : joinTags(tags));
                gfx::text(kMargin + 700, 180, 26, kDim, line, gfx::kWidth - 2 * kMargin - 700);
                listCount = static_cast<int>(results.size());
                clampList(listCount, selSearch, topSearch);
                for (int i = 0; i < kRowsVisible && topSearch + i < listCount; ++i) {
                    const bscs::MapSummary& m = results[static_cast<size_t>(topSearch + i)];
                    Row r;
                    r.title = m.songName + (m.songAuthor.empty() ? "" : "  –  " + m.songAuthor);
                    r.sub = m.mapper + "   ·   " + std::to_string(static_cast<int>(m.bpm + 0.5)) + " BPM   ·   " +
                            duration(m.durationSec) + "   ·   " + std::to_string(m.ratingPercent) + "%   ·   " +
                            joinDiffs(m.difficulties);
                    r.tags = joinTags(m.tags);
                    r.cover = covers.remote(m.hash, m.coverUrl);
                    mapState(m, r);
                    drawRow(i, r, topSearch + i == selSearch);
                }
                const char* status = nullptr;
                if (searching) status = results.empty() ? tr("app.searching") : tr("app.more");
                else if (!searchError.empty()) status = tr("app.searchFailed");
                else if (results.empty()) status = tr("app.noResults");
                if (status) {
                    std::string s = status;
                    if (!searching && !searchError.empty()) s += ": " + errorText(searchError);
                    gfx::text(kMargin + 32, results.empty() ? kListTop + 60 : kListTop + kRowsVisible * kRowH + 30, 30,
                              searchError.empty() ? kDim : kBad, s);
                }
            } else if (tab == 1) {
                std::string line = texts().format("app.songsCount", {{"n", std::to_string(installed.size())}}) +
                                   "   ·   " + megabytes(installedBytes);
                gfx::text(kMargin + 700, 180, 26, kDim, line);
                listCount = static_cast<int>(jobs.size() + installed.size());
                clampList(listCount, selSongs, topSongs);
                for (int i = 0; i < kRowsVisible && topSongs + i < listCount; ++i) {
                    size_t idx = static_cast<size_t>(topSongs + i);
                    Row r;
                    if (idx < jobs.size()) {
                        const bscs::Job& j = jobs[idx];
                        r.title = j.map.songName + (j.map.songAuthor.empty() ? "" : "  –  " + j.map.songAuthor);
                        r.sub = j.map.mapper + (j.error.empty() ? "" : "   ·   " + errorText(j.error));
                        r.tags = joinTags(j.map.tags);
                        r.cover = covers.remote(j.map.hash, j.map.coverUrl);
                        r.state = phaseText(j.phase);
                        r.stateColor = j.phase == bscs::JobPhase::Error ? kBad : kWarn;
                        if (j.phase == bscs::JobPhase::Downloading) r.progress = j.progress;
                    } else {
                        const bscs::SongMeta& s = installed[idx - jobs.size()];
                        r.title = s.songName + (s.songAuthor.empty() ? "" : "  –  " + s.songAuthor);
                        // An own song has no length from BeatSaver.
                        r.sub = s.mapper + "   ·   " + std::to_string(static_cast<int>(s.bpm + 0.5)) + " BPM   ·   " +
                                (s.own ? "" : duration(s.durationSec) + "   ·   ") + megabytes(s.sizeBytes) + "   ·   " +
                                joinDiffs(s.difficulties);
                        if (s.own) r.tags = tr("app.own");
                        if (!s.coverFile.empty())
                            r.cover = covers.local(s.id, bscs::fs::join(bscs::fs::join(bscs::fs::join(kRoot, "CustomLevels"), s.id), s.coverFile));
                        bool confirming = confirmId == s.id;
                        r.state = confirming ? tr("app.confirmDelete") : tr("app.installed");
                        r.stateColor = confirming ? kBad : kGood;
                    }
                    drawRow(i, r, topSongs + i == selSongs);
                }
                if (listCount == 0) gfx::text(kMargin + 32, kListTop + 60, 30, kDim, tr("app.nothingHere"));
            } else {
                listCount = static_cast<int>(imports.size());
                clampList(listCount, selImport, topImport);
                for (int i = 0; i < kRowsVisible && topImport + i < listCount; ++i) {
                    const ImportEntry& e = imports[static_cast<size_t>(topImport + i)];
                    Row r;
                    r.title = e.item.name;
                    r.sub = e.usb < 0 ? std::string(tr("app.importDisk"))
                                      : texts().format("app.importUsb", {{"n", std::to_string(e.usb)}});
                    if (e.item.zip) r.sub += "   ·   zip";
                    const auto err = importErrors.find(e.item.path);
                    if (e.item.path == importRunning) {
                        r.state = tr("app.installing");
                        r.stateColor = kWarn;
                    } else if (std::find(importWaiting.begin(), importWaiting.end(), e.item.path) != importWaiting.end()) {
                        r.state = tr("app.waiting");
                        r.stateColor = kWarn;
                    } else if (err != importErrors.end()) {
                        r.state = tr("app.failed");
                        r.stateColor = kBad;
                        r.sub = errorText(err->second);
                    } else if (installedIds.count(e.id)) {
                        r.state = tr("app.imported");
                        r.stateColor = kGood;
                    }
                    drawRow(i, r, topImport + i == selImport);
                }
                if (listCount == 0) {
                    gfx::text(kMargin + 32, kListTop + 60, 30, kDim, tr("app.importEmpty1"));
                    gfx::text(kMargin + 32, kListTop + 110, 30, kDim, tr("app.importEmpty2"));
                }
            }
            // Scroll position.
            if (listCount > kRowsVisible) {
                int trackH = kRowsVisible * kRowH - 8;
                int barH = trackH * kRowsVisible / listCount;
                int top = tab == 0 ? topSearch : tab == 1 ? topSongs : topImport;
                gfx::rect(gfx::kWidth - kMargin + 16, kListTop + (trackH - barH) * top / (listCount - kRowsVisible), 6,
                          barH, kDim);
            }
            hint = tab == 0 ? tr("app.hintSearch") : tab == 1 ? tr("app.hintSongs") : tr("app.hintImport");
        }
        // Footer.
        gfx::text(kMargin, gfx::kHeight - 100, 28, kDim, hint);
        if (screen == Screen::List) gfx::text(kMargin, gfx::kHeight - 56, 28, kDim, tr("app.hintCommon"));
        if (int wait = http.backoffSecondsLeft()) {
            std::string s = errorText(bscs::err::kRateLimited) + " (" + std::to_string(wait) + " s)";
            gfx::text(kMargin, 140, 24, kBad, s);
        }
        if (noticeFrames > 0) {
            --noticeFrames;
            int w = gfx::textWidth(30, notice);
            gfx::text(gfx::kWidth - kMargin - w, gfx::kHeight - 56, 30, kGood, notice);
        }
        if (!rawHttp.ok()) gfx::text(kMargin, 140, 24, kBad, "HTTP: " + rawHttp.initError());

        // Remote debugging: a file "pad" in the data folder holds button names (L1 R1 L2 R2 UP DOWN LEFT
        // RIGHT CROSS CIRCLE SQUARE TRIANGLE); one is pressed every half second.
        if (frameNo % 30 == 0) {
            const std::string flag = bscs::fs::join(kRoot, "pad");
            if (auto keys = bscs::fs::readFile(flag)) {
                static const std::pair<const char*, uint32_t> kNames[] = {
                    {"L1", ORBIS_PAD_BUTTON_L1}, {"R1", ORBIS_PAD_BUTTON_R1}, {"L2", ORBIS_PAD_BUTTON_L2},
                    {"R2", ORBIS_PAD_BUTTON_R2}, {"UP", ORBIS_PAD_BUTTON_UP}, {"DOWN", ORBIS_PAD_BUTTON_DOWN},
                    {"LEFT", ORBIS_PAD_BUTTON_LEFT}, {"RIGHT", ORBIS_PAD_BUTTON_RIGHT}, {"CROSS", ORBIS_PAD_BUTTON_CROSS},
                    {"CIRCLE", ORBIS_PAD_BUTTON_CIRCLE}, {"SQUARE", ORBIS_PAD_BUTTON_SQUARE},
                    {"TRIANGLE", ORBIS_PAD_BUTTON_TRIANGLE}};
                const size_t from = keys->find_first_not_of(" \r\n\t");
                const size_t to = from == std::string::npos ? from : keys->find_first_of(" \r\n\t", from);
                const std::string key = from == std::string::npos ? "" : keys->substr(from, to == std::string::npos ? to : to - from);
                for (const auto& n : kNames)
                    if (key == n.first) pad.injected = n.second;
                const std::string rest = to == std::string::npos ? "" : keys->substr(to);
                if (rest.find_first_not_of(" \r\n\t") == std::string::npos) ::unlink(flag.c_str());
                else bscs::fs::writeFile(flag, rest);
            }
        }
        // Remote debugging: an empty file "shot" in the data folder asks for a picture of this frame.
        if (frameNo % 15 == 0) {
            const std::string flag = bscs::fs::join(kRoot, "shot");
            if (bscs::fs::exists(flag)) {
                ::unlink(flag.c_str());
                const bool ok = gfx::saveFrame(bscs::fs::join(kRoot, "shot.bmp").c_str());
                logf("frame picture %s", ok ? "saved" : "failed");
            }
        }
        gfx::present();
        static bool drewResults = false;
        if (!drewResults && sawResults) {
            drewResults = true;
            logf("start: first results drawn");
        }
    }
}
