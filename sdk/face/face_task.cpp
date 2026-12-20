extern "C" {
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "muse_board.h"
#include "muse_chat.h"
#include "muse_input.h"
#include "muse_link.h"
#include "muse_settings.h"
#include "muse_state.h"
#include "muse_wifi.h"
}

#include "debug_ui.h"
#include "display.h"
#include "face_anim.h"
#include "face_renderer.h"
#include "generated/face_assets.h"
#include "muse_mood.h"
#include "voice_clips.h"

namespace {

constexpr char kTag[] = "muse_face";
constexpr int kSwipeMin = 70;
constexpr int kTapSlop = 24;
constexpr uint32_t kPetOverlayMs = 1200;
constexpr uint32_t kShortTouchMs = 500;
constexpr uint32_t kPetHoldMs = 500;
constexpr uint32_t kTapWindowMs = 1500;
constexpr int kTapPetCount = 3;
constexpr uint32_t kLookMinMs = 2500;
constexpr uint32_t kLookMaxMs = 5000;
constexpr uint32_t kLookHoldMs = 450;

FaceRenderer renderer(face_assets::bg);
FaceAnimator animator(renderer);
MuseMoodMachine stateMachine;
DebugUi debugUi;

MuseIdleState applied = MuseIdleState::Normal;
muse_mode_t appliedMode = MUSE_MODE_IDLE;
bool inSdkFace = false;
muse_clip_id_t touchClip = MUSE_CLIP_NONE;
bool touchClipSet = false;

bool petOverlay = false;
uint32_t petUntil = 0;

bool looking = false;
int lookIndex = 0;
uint32_t lookAt = 0;

bool screenDown = false;
uint32_t screenDownAt = 0;
int16_t screenStartX = 0;
int16_t screenStartY = 0;
int16_t screenLastX = 0;
int16_t screenLastY = 0;

bool headTouchReady = false;
bool headDown = false;
uint32_t headDownAt = 0;
bool headPetFired = false;
uint32_t headTapTimes[3] = {};
int headTapCount = 0;

bool talkTouchReady = false;
bool talkDown = false;

muse_mode_t prevMode = MUSE_MODE_BOOT;

uint32_t nowMs()
{
    return static_cast<uint32_t>(esp_timer_get_time() / 1000);
}

uint32_t randRange(uint32_t lo, uint32_t hiInclusive)
{
    if (hiInclusive <= lo) {
        return lo;
    }
    return lo + (esp_random() % (hiInclusive - lo + 1));
}

const char* idleName(MuseIdleState state)
{
    switch (state) {
        case MuseIdleState::Normal:
            return "normal";
        case MuseIdleState::Happy:
            return "happy";
        case MuseIdleState::Grumpy:
            return "grumpy";
        case MuseIdleState::Drowsy:
            return "drowsy";
        case MuseIdleState::Sleeping:
            return "sleeping";
        case MuseIdleState::NetworkError:
            return "network_error";
    }
    return "?";
}

bool conversationMode(muse_mode_t mode)
{
    return mode == MUSE_MODE_LISTENING || mode == MUSE_MODE_THINKING || mode == MUSE_MODE_SPEAKING;
}

void queueTouchClip(muse_clip_id_t id)
{
    touchClip = id;
    touchClipSet = true;
}

void queuePetVoice()
{
    // なでられ抽選は100%発声: ふんふん50% / 笑い30% / えへへ20%
    const uint32_t roll = esp_random() % 100;
    if (roll < 50) {
        queueTouchClip(MUSE_CLIP_HAPPY);
    } else if (roll < 80) {
        queueTouchClip(MUSE_CLIP_LAUGH_SHORT);
    } else {
        queueTouchClip(MUSE_CLIP_EHEHE);
    }
}

bool linkFatalNow()
{
    const muse_link_state_t link = muse_link_state();
    if (link == MUSE_LINK_OFFLINE || link == MUSE_LINK_ERROR) {
        return true;
    }

    muse_wifi_status_t wifi{};
    muse_wifi_status(&wifi);
    if (wifi.state == MUSE_WIFI_FAILED || wifi.state == MUSE_WIFI_NO_NETWORK) {
        return true;
    }

    muse_hatch_status_t hatch{};
    muse_hatch_status(&hatch);
    if (hatch.state == MUSE_HATCH_UNREACHABLE) {
        return true;
    }
    return false;
}

int portraitFace(MuseIdleState state)
{
    switch (state) {
        case MuseIdleState::Happy:
            return portrait::kHappy;
        case MuseIdleState::Grumpy:
            return portrait::kGrumpy;
        case MuseIdleState::Drowsy:
            return portrait::kDrowsy;
        case MuseIdleState::Sleeping:
            return portrait::kSleeping;
        case MuseIdleState::NetworkError:
            return portrait::kNetwork;
        default:
            return portrait::kNormal;
    }
}

const FaceLayer* lookEyes(int index)
{
    static const FaceLayer* kLooks[] = {
        &face_assets::eyes_look_up,
        &face_assets::eyes_look_up_l,
        &face_assets::eyes_look_up_r,
    };
    return kLooks[index % 3];
}

void clearPetOverlay()
{
    petOverlay = false;
}

void startPetOverlay(uint32_t now)
{
    petOverlay = true;
    petUntil = now + kPetOverlayMs;
    renderer.setExpression({&face_assets::eyes_squeeze, &face_assets::mouth_m1_closed});
    animator.setBlinkEnabled(false, now);
}

void applyIdle(MuseIdleState state, uint32_t now, bool force)
{
    if (!force && state == applied && !inSdkFace && !petOverlay) {
        return;
    }
    applied = state;
    inSdkFace = false;
    appliedMode = MUSE_MODE_IDLE;
    looking = false;

    if (petOverlay) {
        return;
    }

    const MuseParams p = stateMachine.params();
    animator.showPortrait(portraitFace(state), now, force);
    ESP_LOGI(kTag, "idle: %s (h=%d s=%d b=%d)", idleName(state), p.happiness, p.sleepiness, p.boredom);
}

void showPortraitMode(muse_mode_t mode, int face, uint32_t now, bool force)
{
    inSdkFace = true;
    appliedMode = mode;
    animator.showPortrait(face, now, force);
}

void showBoot(uint32_t now)
{
    showPortraitMode(MUSE_MODE_BOOT, portrait::kBoot, now, true);
}

void showOff(uint32_t now)
{
    showPortraitMode(MUSE_MODE_OFF, portrait::kOff, now, false);
}

void showError(uint32_t now)
{
    showPortraitMode(MUSE_MODE_ERROR, portrait::kError, now, false);
}

void showListening(uint32_t now, bool)
{
    showPortraitMode(MUSE_MODE_LISTENING, portrait::kListening, now, false);
}

void showThinking(uint32_t now, bool)
{
    showPortraitMode(MUSE_MODE_THINKING, portrait::kThinking, now, false);
}

void showSpeaking(uint32_t now, bool entering)
{
    if (entering) {
        muse_clip_cancel();
    }
    showPortraitMode(MUSE_MODE_SPEAKING, portrait::kSpeaking, now, false);
}

void updateSelfPlay(uint32_t now)
{
    if (animator.portraitActive() || petOverlay || inSdkFace || !stateMachine.selfPlayActive()) {
        if (looking) {
            looking = false;
            if (!animator.inBlink()) {
                renderer.overrideEyes(nullptr);
            }
        }
        return;
    }
    if (animator.inBlink()) {
        return;
    }
    if (!looking) {
        if (lookAt == 0) {
            lookAt = now + randRange(kLookMinMs, kLookMaxMs);
        }
        if (static_cast<int32_t>(now - lookAt) < 0) {
            return;
        }
        looking = true;
        lookIndex = static_cast<int>(esp_random() % 3);
        lookAt = now + kLookHoldMs;
        renderer.overrideEyes(lookEyes(lookIndex));
        ESP_LOGI(kTag, "self-play look / hand flap (servo stub)");
        return;
    }
    if (static_cast<int32_t>(now - lookAt) >= 0) {
        looking = false;
        lookAt = now + randRange(kLookMinMs, kLookMaxMs);
        renderer.overrideEyes(nullptr);
    }
}

void fireHeadPet(uint32_t now)
{
    stateMachine.onHeadPet(now);
    queuePetVoice();
    if (!debugUi.visible() && !conversationMode(muse_state_mode(nullptr))) {
        startPetOverlay(now);
    }
    if (stateMachine.state() == MuseIdleState::Happy) {
        ESP_LOGI(kTag, "happy pet hand flap (servo stub)");
    }
}

bool initActiveHighTouch(gpio_num_t gpio, const char* name)
{
    gpio_config_t cfg = {};
    cfg.pin_bit_mask = 1ULL << gpio;
    cfg.mode = GPIO_MODE_INPUT;
    cfg.pull_up_en = GPIO_PULLUP_DISABLE;
    cfg.pull_down_en = GPIO_PULLDOWN_ENABLE;
    cfg.intr_type = GPIO_INTR_DISABLE;
    if (gpio_config(&cfg) != ESP_OK) {
        ESP_LOGE(kTag, "%s GPIO%d init failed", name, static_cast<int>(gpio));
        return false;
    }
    ESP_LOGI(kTag, "%s GPIO%d active-high", name, static_cast<int>(gpio));
    return true;
}

void handleScreenTouch(uint32_t now)
{
    const muse_board_t* board = muse_board_get();
    int16_t x = 0;
    int16_t y = 0;
    const bool down = board != nullptr && board->touch_read != nullptr && board->touch_read(&x, &y);

    if (debugUi.visible()) {
        debugUi.handleTouch(down, x, y, now, stateMachine);
        return;
    }

    if (down && !screenDown) {
        screenDown = true;
        screenDownAt = now;
        screenStartX = screenLastX = x;
        screenStartY = screenLastY = y;
        return;
    }

    if (down && screenDown) {
        screenLastX = x;
        screenLastY = y;
        return;
    }

    if (!down && screenDown) {
        screenDown = false;
        const int dx = screenLastX - screenStartX;
        const int dy = screenLastY - screenStartY;
        if (dy >= kSwipeMin && dy >= (dx < 0 ? -dx : dx) + 16) {
            if (petOverlay) {
                clearPetOverlay();
            }
            debugUi.open(now);
            return;
        }
        const uint32_t held = now - screenDownAt;
        const int adx = dx < 0 ? -dx : dx;
        const int ady = dy < 0 ? -dy : dy;
        if (held < kShortTouchMs && adx < kTapSlop && ady < kTapSlop) {
            stateMachine.onFaceTouch(now);
            queueTouchClip(MUSE_CLIP_TOUCH);
            if (!conversationMode(muse_state_mode(nullptr))) {
                startPetOverlay(now);
            }
        }
    }
}

void handleHeadTouch(uint32_t now)
{
    if (!headTouchReady) {
        return;
    }
    const bool down = gpio_get_level(GPIO_NUM_16) == 1;

    if (down && !headDown) {
        headDown = true;
        headDownAt = now;
        headPetFired = false;
        if (headTapCount > 0 &&
            static_cast<int32_t>(now - headTapTimes[headTapCount - 1]) > static_cast<int32_t>(kTapWindowMs)) {
            headTapCount = 0;
        }
        if (headTapCount < kTapPetCount) {
            headTapTimes[headTapCount++] = now;
        }
        if (headTapCount >= kTapPetCount) {
            headTapCount = 0;
            headPetFired = true;
            fireHeadPet(now);
        }
        return;
    }

    if (down && headDown && !headPetFired &&
        static_cast<int32_t>(now - headDownAt) >= static_cast<int32_t>(kPetHoldMs)) {
        headPetFired = true;
        headTapCount = 0;
        fireHeadPet(now);
    } else if (!down && headDown) {
        headDown = false;
    }
}

void handleTalkTouch()
{
    if (!talkTouchReady) {
        return;
    }
    const bool down = gpio_get_level(GPIO_NUM_17) == 1;
    if (down == talkDown) {
        return;
    }
    talkDown = down;
    muse_input_touch_talk(down);
}

void playSideEffects(uint32_t now)
{
    if (stateMachine.consumeWokeUp()) {
        muse_clip_play(MUSE_CLIP_WAKE_UP);
    }
    if (stateMachine.consumeEnteredHappy()) {
        muse_clip_play(MUSE_CLIP_HAPPY);
    }
    if (stateMachine.consumeEnteredDrowsy()) {
        // ねむい突入時に「眠いよぅ」「ねむくなってきた…」のどちらかを1回
        muse_clip_play(esp_random() % 2 == 0 ? MUSE_CLIP_SLEEPY_1 : MUSE_CLIP_SLEEPY_2);
    }
    if (stateMachine.takeCallCue(now)) {
        muse_clip_play(MUSE_CLIP_NEE_NEE);
    }
}

void faceTask(void*)
{
    muse_settings_set_sleep_s(0);

    if (!display::begin() || !renderer.begin() || !debugUi.begin()) {
        ESP_LOGE(kTag, "face: init failed");
        vTaskDelete(nullptr);
        return;
    }

    uint32_t now = nowMs();
    stateMachine.begin(now);
    applyIdle(stateMachine.state(), now, true);
    prevMode = muse_state_mode(nullptr);
    headTouchReady = initActiveHighTouch(GPIO_NUM_16, "head touch");
    talkTouchReady = initActiveHighTouch(GPIO_NUM_17, "talk touch");

    for (;;) {
        now = nowMs();
        handleScreenTouch(now);
        if (!debugUi.visible() && debugUi.consumeClosed()) {
            applyIdle(stateMachine.state(), now, true);
        }
        handleHeadTouch(now);
        handleTalkTouch();

        if (petOverlay && static_cast<int32_t>(now - petUntil) >= 0) {
            clearPetOverlay();
            if (!debugUi.visible()) {
                applyIdle(stateMachine.state(), now, true);
            }
        }

        const muse_mode_t mode = muse_state_mode(nullptr);
        const bool wasConversation = conversationMode(prevMode);
        const bool isConversation = conversationMode(mode);

        if (debugUi.visible() &&
            (isConversation || mode == MUSE_MODE_OFF || mode == MUSE_MODE_BOOT || debugUi.idleTimedOut(now))) {
            debugUi.close(stateMachine, now);
            applyIdle(stateMachine.state(), now, true);
        }

        if (debugUi.visible()) {
            stateMachine.update(now, false, linkFatalNow());
            if (touchClipSet) {
                if (touchClip == MUSE_CLIP_NONE) {
                    muse_clip_cancel();
                } else {
                    muse_clip_play(touchClip);
                }
                touchClipSet = false;
            }
            debugUi.poll(now, stateMachine, mode);
            debugUi.render(stateMachine, mode);
            prevMode = mode;
            vTaskDelay(pdMS_TO_TICKS(5));
            continue;
        }

        if (prevMode == MUSE_MODE_SPEAKING && mode == MUSE_MODE_IDLE) {
            stateMachine.onConversationEnd(now);
        }

        if (mode == MUSE_MODE_OFF || mode == MUSE_MODE_BOOT) {
            if (!inSdkFace || appliedMode != mode) {
                if (mode == MUSE_MODE_BOOT) {
                    showBoot(now);
                } else {
                    showOff(now);
                }
            }
            animator.update(now);
        } else if (mode == MUSE_MODE_ERROR) {
            if (!inSdkFace || appliedMode != MUSE_MODE_ERROR) {
                showError(now);
            }
            animator.update(now);
        } else if (isConversation) {
            if (petOverlay) {
                clearPetOverlay();
            }
            if (mode == MUSE_MODE_LISTENING && (!inSdkFace || appliedMode != MUSE_MODE_LISTENING)) {
                showListening(now, true);
            } else if (mode == MUSE_MODE_THINKING && (!inSdkFace || appliedMode != MUSE_MODE_THINKING)) {
                showThinking(now, true);
            } else if (mode == MUSE_MODE_SPEAKING && (!inSdkFace || appliedMode != MUSE_MODE_SPEAKING)) {
                showSpeaking(now, true);
            }
            animator.update(now);
        } else {
            stateMachine.update(now, false, linkFatalNow());
            playSideEffects(now);
            if (touchClipSet) {
                if (touchClip == MUSE_CLIP_NONE) {
                    muse_clip_cancel();
                } else {
                    muse_clip_play(touchClip);
                }
                touchClipSet = false;
            }
            if (inSdkFace || wasConversation) {
                applyIdle(stateMachine.state(), now, true);
            } else if (!petOverlay) {
                const MuseIdleState st = stateMachine.state();
                if (st != applied) {
                    applyIdle(st, now, false);
                }
                animator.update(now);
                updateSelfPlay(now);
            }
        }

        prevMode = mode;
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

}  // namespace

extern "C" void muse_face_start(void)
{
    if (xTaskCreate(faceTask, "muse_face", 12288, nullptr, 4, nullptr) != pdPASS) {
        ESP_LOGE(kTag, "face task failed");
    }
}
