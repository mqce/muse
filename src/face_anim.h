#pragma once

#include <stdint.h>

#include "face_renderer.h"
#include "portrait_raster.h"

class FaceAnimator {
public:
    explicit FaceAnimator(FaceRenderer& renderer);

    void showPortrait(int face, uint32_t now, bool force);
    void update(uint32_t now);

private:
    void updatePortrait(uint32_t now);
    void armPortrait(uint32_t now);
    float pulse(uint32_t now, uint32_t start, uint32_t rise, uint32_t hold, uint32_t fall) const;
    bool samePose(const portrait::Pose& pose) const;
    void blinkWindow(uint32_t& minMs, uint32_t& maxMs) const;

    FaceRenderer& renderer_;
    bool frozen_ = false;
    bool started_ = false;
    int face_ = 0;
    int glanceDir_ = 1;
    portrait::Pose start_{};
    portrait::Pose pose_{};
    uint32_t transitionAt_ = 0;
    uint32_t paintedAt_ = 0;
    uint32_t blinkAt_ = 0;
    uint32_t droopAt_ = 0;
    uint32_t nodAt_ = 0;
    uint32_t mouthAt_ = 0;
    uint32_t downAt_ = 0;
    uint32_t glanceAt_ = 0;
    uint32_t peekAt_ = 0;
    uint32_t speakAt_ = 0;
    uint32_t seqAt_ = 0;
};
