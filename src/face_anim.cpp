#include "face_anim.h"

#include <algorithm>

#include "esp_random.h"
#include "generated/face_assets.h"
#include "portrait_raster.h"

static long randomRange(long min, long max)
{
    if (max <= min) {
        return min;
    }
    return min + static_cast<long>(esp_random() % static_cast<uint32_t>(max - min));
}

FaceAnimator::FaceAnimator(FaceRenderer& renderer) : renderer_(renderer)
{
}

void FaceAnimator::begin(uint32_t now)
{
    setBlinkEnabled(true, now);
}

void FaceAnimator::blinkWindow(uint32_t& minMs, uint32_t& maxMs) const
{
    using namespace portrait;
    minMs = kMinDelayMs;
    maxMs = kMaxDelayMs;
    if (face_ == kGrumpy) {
        minMs = kSulkMinDelayMs;
        maxMs = kSulkMaxDelayMs;
    } else if (face_ == kDrowsy) {
        minMs = kDrowsyMinDelayMs;
        maxMs = kDrowsyMaxDelayMs;
    } else if (face_ == kSpeaking) {
        minMs = kListenMinDelayMs;
        maxMs = kListenMaxDelayMs;
    }
}

void FaceAnimator::armPortrait(uint32_t now)
{
    using namespace portrait;
    uint32_t minMs = 0;
    uint32_t maxMs = 0;
    blinkWindow(minMs, maxMs);
    const bool sleeping = face_ == kSleeping || face_ == kThinking || face_ == kBoot;
    const bool error = face_ == kError || face_ == kNetwork;
    const bool quiet = sleeping || error || face_ == kOff;
    blinkAt_ = quiet ? 0 : now + static_cast<uint32_t>(randomRange(minMs, maxMs + 1));
    if (face_ == kBoot) {
        blinkAt_ = now + kBootHoldMs;
    }
    droopAt_ = face_ == kDrowsy ? now + static_cast<uint32_t>(randomRange(kDroopMinMs, kDroopMaxMs + 1)) : 0;
    nodAt_ = face_ == kDrowsy ? now + static_cast<uint32_t>(randomRange(kNodMinMs, kNodMaxMs + 1)) : 0;
    mouthAt_ = sleeping ? now + static_cast<uint32_t>(randomRange(kMouthMinMs, kMouthMaxMs + 1)) : 0;
    downAt_ = face_ == kGrumpy ? now + static_cast<uint32_t>(randomRange(kDownMinMs, kDownMaxMs + 1)) : 0;
    glanceAt_ = 0;
    peekAt_ = error ? now + static_cast<uint32_t>(randomRange(kPeekMinMs, kPeekMaxMs + 1)) : 0;
    speakAt_ = face_ == kSpeaking ? now : 0;
    seqAt_ = (face_ == kBoot || face_ == kOff) ? now : 0;
    frozen_ = false;
}

static int adoptedFace(int face)
{
    using namespace portrait;
    if (face == kListening) {
        return kNormal;
    }
    if (face == kThinking || face == kBoot || face == kOff) {
        return kSleeping;
    }
    if (face == kNetwork) {
        return kError;
    }
    return face;
}

void FaceAnimator::showPortrait(int face, uint32_t now, bool force)
{
    face_ = face;
    transitionAt_ = now;
    if (!portrait_ || force) {
        portrait_ = true;
        enabled_ = false;
        stepIndex_ = -1;
        pose_ = {};
        pose_.weight[adoptedFace(face)] = 1;
        pose_.mouth = face == portrait::kSpeaking ? 1 : 0;
        paintedAt_ = now;
        renderer_.drawPortrait(pose_, true, true);
        armPortrait(now);
    } else {
        armPortrait(now + portrait::kTransitionMs);
    }
    start_ = pose_;
}

float FaceAnimator::pulse(uint32_t now, uint32_t start, uint32_t rise, uint32_t hold, uint32_t fall) const
{
    if (start == 0 || static_cast<int32_t>(now - start) < 0) {
        return 0;
    }
    const uint32_t elapsed = now - start;
    if (elapsed < rise) {
        return portrait::ease(static_cast<float>(elapsed) / rise);
    }
    if (elapsed < rise + hold) {
        return 1;
    }
    if (elapsed < rise + hold + fall) {
        return 1 - portrait::ease(static_cast<float>(elapsed - rise - hold) / fall);
    }
    return 0;
}

bool FaceAnimator::samePose(const portrait::Pose& pose) const
{
    if (pose.blink != pose_.blink || pose.droop != pose_.droop || pose.down != pose_.down
        || pose.mouth != pose_.mouth || pose.gaze != pose_.gaze || pose.peek != pose_.peek) {
        return false;
    }
    for (int i = 0; i < portrait::kFaces; ++i) {
        if (pose.weight[i] != pose_.weight[i]) {
            return false;
        }
    }
    return true;
}

void FaceAnimator::updatePortrait(uint32_t now)
{
    using namespace portrait;
    if (frozen_ || now - paintedAt_ < kFrameMs) {
        return;
    }

    const bool drowsy = face_ == kDrowsy;
    const uint32_t closeMs = drowsy ? kDrowsyCloseMs : kCloseMs;
    const uint32_t holdMs = drowsy ? kDrowsyHoldMs : kHoldMs;
    const uint32_t openMs = drowsy ? kDrowsyOpenMs : kOpenMs;
    uint32_t minMs = 0;
    uint32_t maxMs = 0;
    blinkWindow(minMs, maxMs);
    if (blinkAt_ != 0 && static_cast<int32_t>(now - blinkAt_) >= 0
        && now - blinkAt_ >= closeMs + holdMs + openMs && face_ != kBoot && face_ != kOff) {
        blinkAt_ = now + static_cast<uint32_t>(randomRange(minMs, maxMs + 1));
    }
    auto renew = [&](uint32_t& stamp, uint32_t span, uint32_t minGap, uint32_t maxGap) {
        if (stamp != 0 && static_cast<int32_t>(now - stamp) >= 0 && now - stamp >= span) {
            stamp = now + static_cast<uint32_t>(randomRange(minGap, maxGap + 1));
        }
    };
    renew(droopAt_, kDroopInMs + kDroopHoldMs + kDroopOutMs, kDroopMinMs, kDroopMaxMs);
    renew(nodAt_, kNodCloseMs + kNodHoldMs + kNodOpenMs, kNodMinMs, kNodMaxMs);
    renew(mouthAt_, kMouthOpenMs + kMouthHoldMs + kMouthCloseMs, kMouthMinMs, kMouthMaxMs);
    renew(downAt_, kDownInMs + kDownHoldMs + kDownOutMs, kDownMinMs, kDownMaxMs);
    if (glanceAt_ != 0 && static_cast<int32_t>(now - glanceAt_) >= 0
        && now - glanceAt_ >= kGlanceInMs + kGlanceHoldMs + kGlanceOutMs) {
        glanceAt_ = now + static_cast<uint32_t>(randomRange(kGlanceMinMs, kGlanceMaxMs + 1));
        glanceDir_ = -glanceDir_;
    }
    renew(peekAt_, kPeekInMs + kPeekHoldMs + kPeekOutMs, kPeekMinMs, kPeekMaxMs);

    Pose pose{};
    const uint32_t elapsed = now - transitionAt_;
    const float t = elapsed >= kTransitionMs ? 1.0f : ease(static_cast<float>(elapsed) / kTransitionMs);
    const int target = adoptedFace(face_);
    for (int i = 0; i < kFaces; ++i) {
        pose.weight[i] = mix(start_.weight[i], i == target ? 1.0f : 0.0f, t);
    }
    const bool sleeping = face_ == kSleeping || face_ == kThinking || face_ == kBoot;
    const bool error = face_ == kError || face_ == kNetwork;
    pose.blink = (sleeping || error || face_ == kOff) ? 0.0f
        : std::max(pulse(now, blinkAt_, closeMs, holdMs, openMs),
                   pulse(now, nodAt_, kNodCloseMs, kNodHoldMs, kNodOpenMs));
    pose.droop = pulse(now, droopAt_, kDroopInMs, kDroopHoldMs, kDroopOutMs);
    pose.down = pulse(now, downAt_, kDownInMs, kDownHoldMs, kDownOutMs);
    pose.mouth = face_ == kSpeaking ? 1.0f : pulse(now, mouthAt_, kMouthOpenMs, kMouthHoldMs, kMouthCloseMs);
    if (face_ == kSpeaking && speakAt_ != 0) {
        const uint32_t cycle = kSpeakMouthMs * 2;
        const uint32_t phase = (now - speakAt_) % cycle;
        pose.mouth = phase < kSpeakMouthMs
            ? 1.0f - 0.6f * ease(static_cast<float>(phase) / kSpeakMouthMs)
            : 0.4f + 0.6f * ease(static_cast<float>(phase - kSpeakMouthMs) / kSpeakMouthMs);
    }
    pose.gaze = glanceAt_ == 0 ? 0.0f : glanceDir_ * pulse(now, glanceAt_, kGlanceInMs, kGlanceHoldMs, kGlanceOutMs);
    pose.peek = pulse(now, peekAt_, kPeekInMs, kPeekHoldMs, kPeekOutMs);

    if (seqAt_ != 0) {
        const uint32_t age = now - seqAt_;
        const uint32_t blinkSpan = kCloseMs + kHoldMs + kOpenMs;
        if (face_ == kBoot) {
            pose = {};
            if (age < kBootHoldMs) {
                pose.weight[kSleeping] = 1;
            } else if (age < kBootHoldMs + blinkSpan) {
                pose.weight[kSleeping] = 1;
                pose.blink = pulse(now, seqAt_ + kBootHoldMs, kCloseMs, kHoldMs, kOpenMs);
            } else {
                const float u = ease(static_cast<float>(age - kBootHoldMs - blinkSpan) / kTransitionMs);
                pose.weight[kSleeping] = 1.0f - u;
                pose.weight[kNormal] = u;
                if (u >= 1) {
                    face_ = kNormal;
                    seqAt_ = 0;
                    armPortrait(now);
                    pose = {};
                    pose.weight[kNormal] = 1;
                }
            }
        } else if (face_ == kOff) {
            if (age < blinkSpan) {
                pose = start_;
                pose.blink = pulse(now, seqAt_, kCloseMs, kHoldMs, kOpenMs);
            } else {
                const float u = ease(static_cast<float>(age - blinkSpan) / kTransitionMs);
                pose = {};
                for (int i = 0; i < kFaces; ++i) {
                    pose.weight[i] = mix(start_.weight[i], i == kSleeping ? 1.0f : 0.0f, u);
                }
                if (u >= 1) {
                    frozen_ = true;
                }
            }
        }
    }

    if (samePose(pose)) {
        return;
    }
    bool mouthChanged = pose.mouth != pose_.mouth;
    for (int i = 0; i < kFaces; ++i) {
        mouthChanged = mouthChanged || pose.weight[i] != pose_.weight[i];
    }
    renderer_.drawPortrait(pose, false, mouthChanged);
    pose_ = pose;
    paintedAt_ = now;
}

void FaceAnimator::setBlinkEnabled(bool enabled, uint32_t now)
{
    portrait_ = false;
    frozen_ = false;
    if (enabled_ == enabled && stepIndex_ == -1) {
        return;
    }
    if (stepIndex_ >= 0) {
        renderer_.overrideEyes(nullptr);
    }
    enabled_ = enabled;
    stepIndex_ = -1;
    if (enabled_) {
        scheduleNext(now);
    } else {
        nextChangeAt_ = now;
    }
}

void FaceAnimator::update(uint32_t now)
{
    if (portrait_) {
        updatePortrait(now);
        return;
    }
    if (!enabled_) {
        return;
    }
    if (static_cast<int32_t>(now - nextChangeAt_) < 0) {
        return;
    }
    ++stepIndex_;
    applyStep(now);
}

void FaceAnimator::scheduleNext(uint32_t now)
{
    nextChangeAt_ = now + static_cast<uint32_t>(randomRange(portrait::kMinDelayMs, portrait::kMaxDelayMs + 1));
}

void FaceAnimator::applyStep(uint32_t now)
{
    const Step kBlinkSteps[] = {
        {&face_assets::eyes_e2_half, 50},
        {&face_assets::eyes_e3_closed, 80},
        {&face_assets::eyes_e2_half, 50},
        {nullptr, 0},
    };
    constexpr int kCount = static_cast<int>(sizeof(kBlinkSteps) / sizeof(kBlinkSteps[0]));

    if (stepIndex_ < 0 || stepIndex_ >= kCount) {
        stepIndex_ = -1;
        scheduleNext(now);
        return;
    }

    const Step& step = kBlinkSteps[stepIndex_];
    renderer_.overrideEyes(step.eyes);

    if (stepIndex_ == kCount - 1) {
        stepIndex_ = -1;
        scheduleNext(now);
    } else {
        nextChangeAt_ = now + step.durationMs;
    }
}
