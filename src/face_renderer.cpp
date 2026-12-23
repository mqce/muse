#include "face_renderer.h"

#include <esp_heap_caps.h>
#include <string.h>

#include "display.h"
#include "portrait_raster.h"

namespace {

uint16_t blend565(uint16_t dst, uint16_t src, uint8_t alpha) {
    uint32_t inv = 255 - alpha;
    uint32_t r = (((src >> 11) & 0x1F) * alpha + ((dst >> 11) & 0x1F) * inv) / 255;
    uint32_t g = (((src >> 5) & 0x3F) * alpha + ((dst >> 5) & 0x3F) * inv) / 255;
    uint32_t b = ((src & 0x1F) * alpha + (dst & 0x1F) * inv) / 255;
    return static_cast<uint16_t>((r << 11) | (g << 5) | b);
}

}  // namespace

bool FaceRenderer::begin() {
    const FaceLayer& skin = portrait::skin;
    size_t bytes = static_cast<size_t>(skin.w) * skin.h * sizeof(uint16_t);
    buffer_ = static_cast<uint16_t*>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM));
    return buffer_ != nullptr;
}

void FaceRenderer::drawPortrait(const portrait::Pose& pose, bool full, bool mouthChanged,
                                const portrait::Pose* mouthPose) {
    const FaceLayer& skin = portrait::skin;
    if (buffer_ == nullptr) {
        return;
    }
    if (full) {
        memcpy(buffer_, skin.pixels, skin.w * skin.h * sizeof(uint16_t));
    }
    const int count = (full || mouthChanged) ? 3 : 2;
    for (int i = 0; i < count; ++i) {
        const portrait::Part& p = portrait::parts[i];
        const portrait::Raster raster(i, i == 2 && mouthPose != nullptr ? *mouthPose : pose);
        const int stride = full ? skin.w : p.w;
        uint16_t* dst = full ? buffer_ + p.y * stride + p.x : buffer_;
        portrait::Column columns[portrait::kMaxWidth + 2];
        for (int col = 0; col < p.w + 2; ++col) {
            columns[col] = raster.column(p.x + col - 0.5f);
        }
        for (int row = 0; row < p.h; ++row) {
            const float y = p.y + row + 0.5f;
            const uint16_t* src = skin.pixels + (p.y + row) * skin.w + p.x;
            float prev = raster.coverage(columns[0], y);
            float cur = raster.coverage(columns[1], y);
            for (int col = 0; col < p.w; ++col) {
                const float next = raster.coverage(columns[col + 2], y);
                const float a = prev + 2 * cur + next;
                prev = cur;
                cur = next;
                const float x = p.x + col + 0.5f;
                uint16_t pixel = src[col];
                if (a > 0) {
                    const uint16_t color = raster.color(columns[col + 1], x, y);
                    pixel = a >= 4 ? color : blend565(src[col], color, static_cast<uint8_t>(a * 63.75f + 0.5f));
                }
                if (raster.stroke() > 0) {
                    const float stroke = raster.strokeCoverage(x, y);
                    uint16_t ink = src[col];
                    if (stroke > 0) {
                        ink = stroke >= 1 ? raster.strokeColor()
                            : blend565(src[col], raster.strokeColor(), static_cast<uint8_t>(stroke * 255 + 0.5f));
                    }
                    pixel = raster.stroke() >= 1 ? ink : blend565(pixel, ink, static_cast<uint8_t>(raster.stroke() * 255 + 0.5f));
                }
                dst[col] = pixel;
            }
            dst += stride;
        }
        if (!full) display::push(p.x, p.y, buffer_, p.w, p.h);
    }
    if (full) display::push(0, 0, buffer_, skin.w, skin.h);
}
