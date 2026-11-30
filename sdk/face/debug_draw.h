#pragma once

#include <stdint.h>

namespace debug_draw {

constexpr uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b)
{
    return static_cast<uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

constexpr uint16_t kBg = rgb565(0x10, 0x10, 0x12);
constexpr uint16_t kInk = rgb565(0xF5, 0xF1, 0xE6);
constexpr uint16_t kInkDim = rgb565(0xB9, 0xB4, 0xA6);
constexpr uint16_t kInkFaint = rgb565(0x7E, 0x7A, 0x6E);
constexpr uint16_t kAccent = rgb565(0xF2, 0xE2, 0xB8);
constexpr uint16_t kAccentDeep = rgb565(0xD9, 0xBC, 0x72);
constexpr uint16_t kTrack = rgb565(0x35, 0x32, 0x2B);
constexpr uint16_t kOk = rgb565(0x57, 0xD9, 0x77);
constexpr uint16_t kWarn = rgb565(0xE0, 0x70, 0x70);
constexpr uint16_t kOff = rgb565(0x55, 0x53, 0x4B);
constexpr uint16_t kPanel = rgb565(0x1C, 0x1C, 0x1F);
constexpr uint16_t kChipBorder = rgb565(0x3D, 0x3A, 0x30);

struct Canvas {
    uint16_t* pixels = nullptr;
    int16_t w = 0;
    int16_t h = 0;

    void clear(uint16_t color) const;
    void fillRect(int x, int y, int rw, int rh, uint16_t color) const;
    void fillCircle(int cx, int cy, int r, uint16_t color) const;
    void roundBar(int x, int y, int rw, int rh, uint16_t color) const;
    int textWidth(const char* s, int scale) const;
    int drawText(int x, int y, const char* s, uint16_t color, int scale) const;
    int drawTextCenter(int cx, int y, const char* s, uint16_t color, int scale) const;
};

}  // namespace debug_draw
