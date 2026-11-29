#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>

namespace er_tft050_9 {
struct DamageRect { int x1, y1, x2, y2; };
inline bool clip_damage(DamageRect &r, int width, int height) {
    r.x1 = std::max(r.x1, 0); r.y1 = std::max(r.y1, 0);
    r.x2 = std::min(r.x2, width - 1); r.y2 = std::min(r.y2, height - 1);
    return r.x1 <= r.x2 && r.y1 <= r.y2;
}

// Same exact pixel permutation as LVGL's RGB565 ROTATION_90; no filtering.
// Strides are in pixels. A small internal-stack tile avoids reading PSRAM by
// columns, which cost ~400 ms/full frame on the ER bench prototype.
inline void rotate_damage90(const uint16_t *src, uint16_t *dst,
                            int width, int height, int src_stride, int dst_stride,
                            DamageRect r) {
    if (!clip_damage(r, width, height)) return;
    constexpr int side = 32;
    alignas(64) uint16_t tile[side * side];
    for (int by = r.y1; by <= r.y2; by += side) {
        const int rows = std::min(side, r.y2 - by + 1);
        for (int bx = r.x1; bx <= r.x2; bx += side) {
            const int cols = std::min(side, r.x2 - bx + 1);
            for (int y = 0; y < rows; ++y)
                std::memcpy(tile + y * side, src + (by + y) * src_stride + bx, cols * sizeof(uint16_t));
            for (int x = 0; x < cols; ++x) {
                uint16_t *out = dst + (width - 1 - bx - x) * dst_stride + by;
                for (int y = 0; y < rows; ++y) out[y] = tile[y * side + x];
            }
        }
    }
}

// After a confirmed scanout switch, synchronize only changed pixels into the
// now-free old scanout buffer. Both buffers then represent the same full frame.
inline void mirror_damage90(const uint16_t *src, uint16_t *dst,
                            int width, int height, int stride, DamageRect r) {
    if (!clip_damage(r, width, height)) return;
    for (int x = r.x1; x <= r.x2; ++x) {
        const int offset = (width - 1 - x) * stride + r.y1;
        std::memcpy(dst + offset, src + offset, (r.y2 - r.y1 + 1) * sizeof(uint16_t));
    }
}
} // namespace er_tft050_9
