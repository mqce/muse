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
#include "imu_tap.h"
#include "muse_mood.h"
#include "voice_clips.h"

namespace {

constexpr char kTag[] = "muse_face";
constexpr int kSwipeMin = 70;
constexpr int kTapSlop = 24;
constexpr uint32_t kPetOverlayMs = 1200;
constexpr uint32_t kShortTouchMs = 500;
constexpr uint32_t kPetHoldMs = 500;
constexpr uint32_t kScreenGuardMs = 250;
constexpr uint32_t kTalkPulseMs = 50;
constexpr uint32_t kTalkCooldownMs = 400;
constexpr uint32_t kPetGuardMs = 300;

FaceRenderer renderer;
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

bool screenDown = false;
uint32_t screenDownAt = 0;
uint32_t screenReleasedAt = 0;
int16_t screenStartX = 0;
int16_t screenStartY = 0;
int16_t screenLastX = 0;
int16_t screenLastY = 0;

bool headTouchReady = false;
bool headDown = false;
uint32_t headDownAt = 0;
bool headPetFired = false;
uint32_t petFiredAt = 0;

bool talkPulseDown = false;
uint32_t talkReleaseAt = 0;
uint32_t lastTalkAt = 0;

muse_mode_t prevMode = MUSE_MODE_BOOT;

uint32_t nowMs()
{
    return static_cast<uint32_t>(esp_timer_get_time() / 1000);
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

void clearPetOverlay()
{
    petOverlay = false;
}

void startPetOverlay(uint32_t now)
{
    petOverlay = true;
    petUntil = now + kPetOverlayMs;
    portrait::Pose eyes{};
    eyes.weight[portrait::kError] = 1.0f;
    portrait::Pose mouth{};
    mouth.weight[portrait::kNormal] = 1.0f;
    renderer.drawPortrait(eyes, true, true, &mouth);
}

void applyIdle(MuseIdleState state, uint32_t now, bool force)
{
    if (!force && state == applied && !inSdkFace && !petOverlay) {
        return;
    }
    applied = state;
    inSdkFace = false;
    appliedMode = MUSE_MODE_IDLE;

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

void fireHeadPet(uint32_t now)
{
    petFiredAt = now;
    imu_tap_cancel();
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
        imu_tap_cancel();
        return;
    }

    if (down && screenDown) {
        screenLastX = x;
        screenLastY = y;
        return;
    }

    if (!down && screenDown) {
        screenDown = false;
        screenReleasedAt = now;
        imu_tap_cancel();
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
        return;
    }

    if (down && headDown && !headPetFired &&
        static_cast<int32_t>(now - headDownAt) >= static_cast<int32_t>(kPetHoldMs)) {
        headPetFired = true;
        fireHeadPet(now);
    } else if (!down && headDown) {
        headDown = false;
    }
}

void pulseTalk(uint32_t now)
{
    talkPulseDown = true;
    talkReleaseAt = now + kTalkPulseMs;
    lastTalkAt = now;
    muse_input_touch_talk(true);
}

void finishTalkPulse(uint32_t now)
{
    if (!talkPulseDown || static_cast<int32_t>(now - talkReleaseAt) < 0) {
        return;
    }
    talkPulseDown = false;
    muse_input_touch_talk(false);
}

bool screenBlocksTalk(uint32_t now)
{
    if (screenDown) {
        return true;
    }
    return screenReleasedAt != 0 &&
           static_cast<int32_t>(now - screenReleasedAt) < static_cast<int32_t>(kScreenGuardMs);
}

bool headHoldBlocksTalk(uint32_t now)
{
    if (headDown && static_cast<int32_t>(now - headDownAt) >= static_cast<int32_t>(kPetHoldMs)) {
        return true;
    }
    return petFiredAt != 0 &&
           static_cast<int32_t>(now - petFiredAt) < static_cast<int32_t>(kPetGuardMs);
}

void handleImuTalk(uint32_t now)
{
    if (!imu_tap_take_double()) {
        return;
    }
    if (debugUi.visible()) {
        ESP_LOGI(kTag, "double tap ignored: debug ui");
        return;
    }
    if (screenBlocksTalk(now)) {
        ESP_LOGI(kTag, "double tap ignored: screen touch");
        return;
    }
    if (headHoldBlocksTalk(now)) {
        ESP_LOGI(kTag, "double tap ignored: head hold");
        return;
    }
    if (talkPulseDown ||
        (lastTalkAt != 0 && static_cast<int32_t>(now - lastTalkAt) < static_cast<int32_t>(kTalkCooldownMs))) {
        ESP_LOGI(kTag, "double tap ignored: cooldown");
        return;
    }

    const muse_mode_t mode = muse_state_mode(nullptr);
    if (mode == MUSE_MODE_OFF || mode == MUSE_MODE_BOOT || mode == MUSE_MODE_ERROR) {
        ESP_LOGI(kTag, "double tap ignored: mode");
        return;
    }
    if (!conversationMode(mode)) {
        stateMachine.onConversationStart(now);
        if (stateMachine.consumeWokeUp()) {
            muse_clip_play(MUSE_CLIP_WAKE_UP);
        }
    }
    ESP_LOGI(kTag, "double tap: talk toggle");
    pulseTalk(now);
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
    prevMode = muse_state_mode(nullptr);
    if (prevMode == MUSE_MODE_BOOT) {
        showBoot(now);
    } else if (prevMode == MUSE_MODE_OFF) {
        showOff(now);
    } else if (prevMode == MUSE_MODE_ERROR) {
        showError(now);
    } else if (prevMode == MUSE_MODE_LISTENING) {
        showListening(now, true);
    } else if (prevMode == MUSE_MODE_THINKING) {
        showThinking(now, true);
    } else if (prevMode == MUSE_MODE_SPEAKING) {
        showSpeaking(now, true);
    } else {
        applyIdle(stateMachine.state(), now, true);
    }
    headTouchReady = initActiveHighTouch(GPIO_NUM_16, "head touch");
    imu_tap_begin();

    for (;;) {
        now = nowMs();
        handleScreenTouch(now);
        if (!debugUi.visible() && debugUi.consumeClosed()) {
            applyIdle(stateMachine.state(), now, true);
        }
        handleHeadTouch(now);
        handleImuTalk(now);
        finishTalkPulse(now);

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
