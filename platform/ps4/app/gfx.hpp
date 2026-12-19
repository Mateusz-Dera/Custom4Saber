#pragma once
#include <cstdint>
#include <string>

namespace gfx {

constexpr int kWidth = 1920;
constexpr int kHeight = 1080;

using Color = uint32_t;  // 0x00RRGGBB
constexpr Color rgb(int r, int g, int b) {
    return (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
}

// Opens the video output, two frame buffers and the system fonts. Call once.
bool init(std::string* error);
// Which font files were opened or failed, for the log.
const std::string& fontReport();

void clear(Color c);
void rect(int x, int y, int w, int h, Color c);
// Outline of the given thickness.
void frame(int x, int y, int w, int h, int t, Color c);

// Copies w*h pixels (0xFFRRGGBB, row by row) to the screen, clipped at the edges.
void image(int x, int y, const uint32_t* pixels, int w, int h);

// Draws UTF-8 text with its baseline at y; returns the x after the last glyph.
// With maxWidth > 0 the text is cut and ends with an ellipsis when it does not fit.
int text(int x, int y, int size, Color c, const std::string& utf8, int maxWidth = 0);
int textWidth(int size, const std::string& utf8);

// Writes the frame being drawn (before present) as a half-size BMP. For remote debugging.
bool saveFrame(const char* path);
// Shows the frame that was drawn and waits for the flip.
void present();

}  // namespace gfx
