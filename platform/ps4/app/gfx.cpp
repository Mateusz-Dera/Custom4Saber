// 2D drawing straight into the video-out frame buffers; text through the system FreeType
// module with the Noto fonts from the package.
#include "gfx.hpp"

#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <vector>

#include <orbis/Sysmodule.h>
#include <orbis/VideoOut.h>
#include <orbis/libkernel.h>
#include <proto-include.h>

namespace gfx {
namespace {

constexpr int kBuffers = 2;
constexpr size_t kFrameBytes = static_cast<size_t>(kWidth) * kHeight * 4;
constexpr size_t kAlign = 0x200000;
constexpr uint32_t kPixelFormatA8R8G8B8Srgb = 0x80000000;

int g_video = -1;
OrbisKernelEqueue g_flipQueue;
uint32_t* g_frames[kBuffers];
int g_active = 0;
int64_t g_frameId = 0;

FT_Library g_ft;
constexpr int kMaxFaces = 8;
FT_Face g_faces[kMaxFaces];  // in fallback order: the first face that has a character draws it
int g_faceCount = 0;

struct Glyph {
    int w = 0, h = 0, left = 0, top = 0, advance = 0;
    std::vector<uint8_t> alpha;
};
std::unordered_map<uint64_t, Glyph> g_cache;

const Glyph& glyph(uint32_t cp, int size) {
    uint64_t key = (static_cast<uint64_t>(size) << 32) | cp;
    auto it = g_cache.find(key);
    if (it != g_cache.end()) return it->second;
    if (g_cache.size() > 6000) g_cache.clear();
    Glyph g;
    // Variation selectors and the zero-width joiner only modify the character before them.
    if ((cp >= 0xFE00 && cp <= 0xFE0F) || cp == 0x200D) return g_cache.emplace(key, std::move(g)).first->second;
    g.advance = size / 3;
    for (int f = 0; f < g_faceCount; ++f) {
        FT_UInt index = FT_Get_Char_Index(g_faces[f], cp);
        if (index == 0 && f + 1 < g_faceCount) continue;
        if (FT_Set_Pixel_Sizes(g_faces[f], 0, static_cast<FT_UInt>(size)) != 0) break;
        // No hinting: the system FreeType crashes in its TrueType hinter (null execution context)
        // with the Noto fonts. At the sizes used on a TV the difference is not visible.
        if (FT_Load_Glyph(g_faces[f], index, FT_LOAD_NO_HINTING) != 0) break;
        FT_GlyphSlot slot = g_faces[f]->glyph;
        if (FT_Render_Glyph(slot, FT_RENDER_MODE_NORMAL) != 0) break;
        g.w = static_cast<int>(slot->bitmap.width);
        g.h = static_cast<int>(slot->bitmap.rows);
        g.left = slot->bitmap_left;
        g.top = slot->bitmap_top;
        g.advance = static_cast<int>(slot->advance.x >> 6);
        g.alpha.resize(static_cast<size_t>(g.w) * g.h);
        for (int y = 0; y < g.h; ++y)
            std::memcpy(g.alpha.data() + static_cast<size_t>(y) * g.w,
                        slot->bitmap.buffer + static_cast<ptrdiff_t>(y) * slot->bitmap.pitch, static_cast<size_t>(g.w));
        break;
    }
    return g_cache.emplace(key, std::move(g)).first->second;
}

// Decodes one UTF-8 code point; invalid bytes become U+FFFD.
uint32_t nextCodePoint(const std::string& s, size_t& i) {
    unsigned char c = static_cast<unsigned char>(s[i++]);
    if (c < 0x80) return c;
    int extra = (c >= 0xF0) ? 3 : (c >= 0xE0) ? 2 : (c >= 0xC0) ? 1 : -1;
    if (extra < 0) return 0xFFFD;
    uint32_t cp = c & (0x3F >> extra);
    for (int k = 0; k < extra; ++k) {
        if (i >= s.size() || (static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) return 0xFFFD;
        cp = (cp << 6) | (static_cast<unsigned char>(s[i++]) & 0x3F);
    }
    return cp;
}

void blit(const Glyph& g, int x0, int y0, Color c) {
    uint32_t* fb = g_frames[g_active];
    const uint32_t cr = (c >> 16) & 0xFF, cg = (c >> 8) & 0xFF, cb = c & 0xFF;
    for (int y = 0; y < g.h; ++y) {
        int py = y0 + y;
        if (py < 0 || py >= kHeight) continue;
        for (int x = 0; x < g.w; ++x) {
            int px = x0 + x;
            if (px < 0 || px >= kWidth) continue;
            uint32_t a = g.alpha[static_cast<size_t>(y) * g.w + x];
            if (!a) continue;
            uint32_t& dst = fb[static_cast<size_t>(py) * kWidth + px];
            uint32_t dr = (dst >> 16) & 0xFF, dg = (dst >> 8) & 0xFF, db = dst & 0xFF;
            dr = (cr * a + dr * (255 - a)) / 255;
            dg = (cg * a + dg * (255 - a)) / 255;
            db = (cb * a + db * (255 - a)) / 255;
            dst = 0xFF000000u | (dr << 16) | (dg << 8) | db;
        }
    }
}

std::string g_fontReport;

bool openFace(const char* path) {
    if (g_faceCount >= kMaxFaces) return false;
    int err = FT_New_Face(g_ft, path, 0, &g_faces[g_faceCount]);
    char line[200];
    if (err != 0) {
        FILE* f = std::fopen(path, "rb");
        std::snprintf(line, sizeof(line), "%s: FreeType error %d, file %s; ", path, err, f ? "readable" : "not readable");
        if (f) std::fclose(f);
        g_fontReport += line;
        return false;
    }
    std::snprintf(line, sizeof(line), "%s: ok; ", path);
    g_fontReport += line;
    ++g_faceCount;
    return true;
}

std::string code(const char* what, int rc) {
    char b[96];
    std::snprintf(b, sizeof(b), "%s: 0x%08X", what, static_cast<unsigned>(rc));
    return b;
}

}  // namespace

const std::string& fontReport() { return g_fontReport; }

bool init(std::string* error) {
    auto fail = [&](const std::string& e) {
        if (error) *error = e;
        return false;
    };
    g_video = sceVideoOutOpen(ORBIS_VIDEO_USER_MAIN, ORBIS_VIDEO_OUT_BUS_MAIN, 0, nullptr);
    if (g_video < 0) return fail(code("sceVideoOutOpen", g_video));
    int rc = sceKernelCreateEqueue(&g_flipQueue, "bscs flip");
    if (rc < 0) return fail(code("sceKernelCreateEqueue", rc));
    sceVideoOutAddFlipEvent(g_flipQueue, g_video, nullptr);

    size_t bytes = (kFrameBytes * kBuffers + kAlign - 1) / kAlign * kAlign;
    off_t offset = 0;
    rc = sceKernelAllocateDirectMemory(0, static_cast<off_t>(sceKernelGetDirectMemorySize()), bytes, kAlign,
                                       3 /* write-combining */, &offset);
    if (rc < 0) return fail(code("sceKernelAllocateDirectMemory", rc));
    void* mem = nullptr;
    rc = sceKernelMapDirectMemory(&mem, bytes, 0x33 /* CPU + GPU read/write */, 0, offset, kAlign);
    if (rc < 0) return fail(code("sceKernelMapDirectMemory", rc));
    void* list[kBuffers];
    for (int i = 0; i < kBuffers; ++i) {
        g_frames[i] = reinterpret_cast<uint32_t*>(static_cast<char*>(mem) + kFrameBytes * i);
        list[i] = g_frames[i];
    }
    OrbisVideoOutBufferAttribute attr;
    sceVideoOutSetBufferAttribute(&attr, kPixelFormatA8R8G8B8Srgb, 1 /* linear */, 0, kWidth, kHeight, kWidth);
    rc = sceVideoOutRegisterBuffers(g_video, 0, list, kBuffers, &attr);
    if (rc < 0) return fail(code("sceVideoOutRegisterBuffers", rc));
    sceVideoOutSetFlipRate(g_video, 0);

    rc = sceSysmoduleLoadModule(ORBIS_SYSMODULE_FREETYPE_OL);
    if (rc < 0) return fail(code("load FreeType", rc));
    if (FT_Init_FreeType(&g_ft) != 0) return fail("FT_Init_FreeType");
    // The fonts come from the package: an application cannot read the system fonts.
    // Order matters: Latin, Greek and Cyrillic; Japanese, Chinese and Korean; symbols; emoji.
    for (const char* font : {"NotoSans-Regular.ttf", "NotoSansCJKjp-Regular.otf", "NotoSansSymbols-Regular.ttf",
                             "NotoSansSymbols2-Regular.ttf", "NotoSansMath-Regular.ttf", "NotoEmoji-Variable.ttf"})
        openFace((std::string("/app0/assets/") + font).c_str());
    if (g_faceCount == 0) return fail("no font: " + g_fontReport);
    return true;
}

void clear(Color c) { rect(0, 0, kWidth, kHeight, c); }

void rect(int x, int y, int w, int h, Color c) {
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > kWidth ? kWidth : x + w, y1 = y + h > kHeight ? kHeight : y + h;
    uint32_t v = 0xFF000000u | c;
    uint32_t* fb = g_frames[g_active];
    for (int py = y0; py < y1; ++py) {
        uint32_t* row = fb + static_cast<size_t>(py) * kWidth;
        for (int px = x0; px < x1; ++px) row[px] = v;
    }
}

void frame(int x, int y, int w, int h, int t, Color c) {
    rect(x, y, w, t, c);
    rect(x, y + h - t, w, t, c);
    rect(x, y, t, h, c);
    rect(x + w - t, y, t, h, c);
}

int textWidth(int size, const std::string& utf8) {
    int w = 0;
    for (size_t i = 0; i < utf8.size();) w += glyph(nextCodePoint(utf8, i), size).advance;
    return w;
}

int text(int x, int y, int size, Color c, const std::string& utf8, int maxWidth) {
    bool cut = maxWidth > 0 && textWidth(size, utf8) > maxWidth;
    int limit = cut ? maxWidth - glyph(0x2026, size).advance : 0;
    int pen = x;
    for (size_t i = 0; i < utf8.size();) {
        const Glyph& g = glyph(nextCodePoint(utf8, i), size);
        if (cut && pen - x + g.advance > limit) {
            const Glyph& dots = glyph(0x2026, size);
            blit(dots, pen + dots.left, y - dots.top, c);
            return pen + dots.advance;
        }
        blit(g, pen + g.left, y - g.top, c);
        pen += g.advance;
    }
    return pen;
}

void image(int x, int y, const uint32_t* pixels, int w, int h) {
    uint32_t* fb = g_frames[g_active];
    for (int row = 0; row < h; ++row) {
        int dy = y + row;
        if (dy < 0 || dy >= kHeight) continue;
        int x0 = x < 0 ? -x : 0;
        int x1 = x + w > kWidth ? kWidth - x : w;
        if (x1 > x0)
            std::memcpy(fb + static_cast<size_t>(dy) * kWidth + (x + x0), pixels + static_cast<size_t>(row) * w + x0,
                        static_cast<size_t>(x1 - x0) * 4);
    }
}

bool saveFrame(const char* path) {
    // Half-size 24-bit BMP of the frame being drawn (bottom-up rows, BGR), about 1.5 MiB.
    const int w = kWidth / 2, h = kHeight / 2;
    const uint32_t bytes = static_cast<uint32_t>(w) * h * 3;
    std::vector<uint8_t> out(54 + bytes, 0);
    auto put32 = [&](size_t at, uint32_t v) { std::memcpy(&out[at], &v, 4); };
    out[0] = 'B';
    out[1] = 'M';
    put32(2, 54 + bytes);
    put32(10, 54);
    put32(14, 40);
    put32(18, static_cast<uint32_t>(w));
    put32(22, static_cast<uint32_t>(h));
    out[26] = 1;
    out[28] = 24;
    put32(34, bytes);
    const uint32_t* fb = g_frames[g_active];
    uint8_t* p = &out[54];
    for (int y = h - 1; y >= 0; --y) {
        for (int x = 0; x < w; ++x) {
            uint32_t c = fb[static_cast<size_t>(y) * 2 * kWidth + static_cast<size_t>(x) * 2];
            *p++ = static_cast<uint8_t>(c);
            *p++ = static_cast<uint8_t>(c >> 8);
            *p++ = static_cast<uint8_t>(c >> 16);
        }
    }
    FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    bool ok = std::fwrite(out.data(), 1, out.size(), f) == out.size();
    return std::fclose(f) == 0 && ok;
}

void present() {
    sceVideoOutSubmitFlip(g_video, g_active, ORBIS_VIDEO_OUT_FLIP_VSYNC, g_frameId);
    for (;;) {
        OrbisVideoOutFlipStatus st;
        std::memset(&st, 0, sizeof(st));
        sceVideoOutGetFlipStatus(g_video, &st);
        if (st.flipArg == g_frameId) break;
        OrbisKernelEvent ev;
        int count = 0;
        if (sceKernelWaitEqueue(g_flipQueue, &ev, 1, &count, nullptr) != 0) break;
    }
    ++g_frameId;
    g_active = (g_active + 1) % kBuffers;
}

}  // namespace gfx
