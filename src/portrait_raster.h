#pragma once

#include <algorithm>
#include <cmath>

#include "generated/normal_face_assets.h"

namespace portrait {

inline float mix(float a, float b, float t) {
    return a + (b - a) * t;
}

inline float ease(float t) {
    if (t <= 0) return 0;
    if (t >= 1) return 1;
    return t * t * (3.0f - 2.0f * t);
}

struct Color {
    float r, g, b;

    Color towards(Color other, float t) const {
        return {mix(r, other.r, t), mix(g, other.g, t), mix(b, other.b, t)};
    }

    uint16_t rgb565() const {
        return ((static_cast<int>(r + 0.5f) >> 3) << 11)
             | ((static_cast<int>(g + 0.5f) >> 2) << 5)
             | (static_cast<int>(b + 0.5f) >> 3);
    }
};

struct Column {
    float top, bottom, side, arc;

    float depth(float y) const {
        return std::min(y - top, bottom - y);
    }
};

struct Pose {
    float weight[kFaces];
    float blink;
    float droop;
    float down;
    float mouth;
    float gaze;
    float peek;
};

inline float segmentDistance(float x, float y, Point a, Point b) {
    const float vx = b.x - a.x;
    const float vy = b.y - a.y;
    const float span = vx * vx + vy * vy;
    float t = ((x - a.x) * vx + (y - a.y) * vy) / span;
    t = std::clamp(t, 0.0f, 1.0f);
    return std::hypot(x - (a.x + t * vx), y - (a.y + t * vy));
}

class Raster {
public:
    Raster(int index, const Pose& pose)
        : part_(parts[index]), index_(index), pose_(pose),
          smile_(pose.weight[kHappy]), drowsy_(pose.weight[kDrowsy]),
          sleeping_(pose.weight[kSleeping]), speaking_(pose.weight[kSpeaking]),
          error_(pose.weight[kError]), off_(pose.weight[kOff]),
          stroke_(index < 2 ? error_ * (1.0f - pose.peek) : 0.0f),
          opened_(std::min(1.0f, smile_ + speaking_ * pose.mouth + pose.mouth * sleeping_)),
          left_(0), right_(1), invWidth_(1), softness_(1.0f / mix(4.0f, 3.1f, smile_)) {
        float shaped[kFaces];
        float total = 0;
        for (int face = 0; face < kFaces; ++face) {
            shaped[face] = index == 2 ? pose.weight[face] : pose.weight[face];
        }
        if (index < 2) {
            shaped[kError] = 0;
            shaped[kNormal] += error_ * pose.peek;
            for (int face = 0; face < kFaces; ++face) total += shaped[face];
            if (total > 0) {
                for (int face = 0; face < kFaces; ++face) shaped[face] /= total;
            }
        }
        if (index == 2) {
            shaped[kOff] += shaped[kDrowsy];
            shaped[kDrowsy] = 0;
        }
        for (int face = 0; face < kFaces; ++face) shaped_[face] = shaped[face];
        left_ = bound(true);
        right_ = bound(false);
        if (index == 2 && speaking_ > 0 && pose.mouth < 1) {
            const float t = speaking_ * (1.0f - pose.mouth);
            left_ = mix(left_, listeningMouth.left, t);
            right_ = mix(right_, listeningMouth.right, t);
        }
        invWidth_ = 1.0f / std::max(right_ - left_, 1.0f);
        if (index == 2) {
            ink_ = Color{49, 38, 24}.towards({41, 28, 19}, smile_);
        } else {
            Color eye = index == 0 ? Color{26, 24, 20} : Color{11, 10, 9};
            ink_ = eye.towards({35, 26, 19}, smile_ + pose.blink * (1 - smile_));
        }
        float top = 0;
        float bottom = 0;
        for (int sample = 0; sample < kSamples; ++sample) {
            float t = 0;
            float b = 0;
            for (int face = 0; face < kFaces; ++face) {
                t += part_.face[face].top[sample] * shaped_[face];
                b += part_.face[face].bottom[sample] * shaped_[face];
            }
            top += t;
            bottom += b;
        }
        centerY_ = (top + bottom) / (2 * kSamples) + 3 * pose_.down + 4.5f * pose_.droop;
    }

    float stroke() const { return stroke_; }

    float strokeCoverage(float x, float y) const {
        const Point* s = errorStroke[index_];
        const float dist = std::min(segmentDistance(x, y, s[0], s[1]), segmentDistance(x, y, s[2], s[1]));
        return ease(0.5f + (kErrorRadius - dist) / 1.6f);
    }

    Column column(float x) const {
        const float u = (x - left_) * invWidth_;
        const float pos = std::clamp(u, 0.0f, 1.0f) * (kSamples - 1);
        const int i = std::min(static_cast<int>(pos), kSamples - 2);
        const auto sample = [i, pos](const float* edge) {
            return mix(edge[i], edge[i + 1], pos - i);
        };
        float top = 0;
        float bottom = 0;
        for (int face = 0; face < kFaces; ++face) {
            top += sample(part_.face[face].top) * shaped_[face];
            bottom += sample(part_.face[face].bottom) * shaped_[face];
        }
        if (index_ == 2 && speaking_ > 0 && pose_.mouth < 1) {
            const float t = speaking_ * (1.0f - pose_.mouth);
            top = mix(top, sample(listeningMouth.top), t);
            bottom = mix(bottom, sample(listeningMouth.bottom), t);
        }
        const float arc = 4 * u * (1 - u);
        if (index_ != 2) {
            top += 10 * pose_.down + 7 * pose_.droop;
            bottom += 4 * pose_.down + 2 * pose_.droop;
            if (pose_.blink > 0) {
                const float local = std::min(1.0f, pose_.weight[kListening] + pose_.weight[kThinking]
                    + speaking_ + pose_.weight[kNetwork] + pose_.weight[kBoot] + error_ * pose_.peek);
                const float line = mix(mix(237 + 5 * arc, 242 - 8 * arc, smile_) + 4 * pose_.down,
                                       (top + bottom) / 2 + 1.5f * arc, std::max(drowsy_, local));
                const float radius = mix((1.6f + 1.2f * smile_) * (0.65f + 0.35f * arc),
                                         2.0f * (0.65f + 0.35f * arc), std::max(drowsy_, local));
                top = mix(top, line - radius, pose_.blink);
                bottom = mix(bottom, line + radius,
                             pose_.blink * (1 - 0.7f * (1 - pose_.blink) * (1 - smile_)));
            }
        } else {
            const float gap = 3.2f * pose_.mouth * sleeping_ * arc;
            top -= 0.6f * gap;
            bottom += gap;
        }
        return {top, bottom, std::min(x - left_, right_ - x), arc};
    }

    float coverage(const Column& c, float y) const {
        return ease(0.5f + std::min(c.side, c.depth(y)) * softness_);
    }

    uint16_t color(const Column& c, float x, float y) const {
        if (index_ == 2) {
            const float inset = ease((c.depth(y) - 1.4f) / 2.6f) * ease(opened_ * 3);
            if (inset <= 0) return ink_.rgb565();
            const float tongueY = mix(c.bottom + 1,
                                      mix(c.bottom - mix(0.38f, 0.22f, speaking_) * std::max(c.bottom - c.top, 1.0f),
                                          294 + 3 * c.arc, smile_),
                                      opened_);
            const float tongue = ease((y - tongueY + 1.4f) / 2.8f);
            const Color inside = Color{77, 39, 26}.towards({218, 138, 103}, tongue);
            return ink_.towards(inside, inset).rgb565();
        }
        const float opening = c.bottom - c.top;
        if (opening < 12 || smile_ >= 1 || pose_.blink >= 1 || drowsy_ >= 1 || sleeping_ >= 1
            || off_ >= 1 || stroke_ >= 1) {
            return ink_.rgb565();
        }
        const float dx = x - (index_ == 0 ? 146.2f : 338.8f) - 8 * pose_.gaze;
        const float dy = y - (index_ == 0 ? 227.0f : 225.9f) - 4 * pose_.down - (centerY_ - 236.0f);
        const float u = (dx - 0.56f * dy) * (index_ == 0 ? 1 / 4.3f : 1 / 5.3f);
        const float v = dy * (index_ == 0 ? 1 / 5.6f : 1 / 6.6f);
        const float glint = ease((2 - u * u - v * v) / 1.9f) * (1 - smile_) * (1 - pose_.blink)
            * (1 - drowsy_) * (1 - sleeping_) * (1 - off_) * (1 - stroke_) * ease((opening - 12) / 10);
        const Color light = index_ == 0 ? Color{177, 179, 185} : Color{194, 196, 202};
        return ink_.towards(light, glint).rgb565();
    }

    uint16_t strokeColor() const {
        return Color{28, 24, 20}.rgb565();
    }

private:
    float bound(bool left) const {
        float value = 0;
        for (int face = 0; face < kFaces; ++face) {
            value += (left ? part_.face[face].left : part_.face[face].right) * shaped_[face];
        }
        return value;
    }

    const Part& part_;
    int index_;
    Pose pose_;
    float shaped_[kFaces]{};
    float smile_, drowsy_, sleeping_, speaking_, error_, off_, stroke_, opened_;
    float left_, right_, invWidth_, softness_, centerY_ = 236;
    Color ink_;
};

}  // namespace portrait
