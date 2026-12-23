#pragma once

#include <stdint.h>

#include "portrait_raster.h"

class FaceRenderer {
public:
    bool begin();
    void drawPortrait(const portrait::Pose& pose, bool full, bool mouthChanged,
                      const portrait::Pose* mouthPose = nullptr);

private:
    uint16_t* buffer_ = nullptr;
};
