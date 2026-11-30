#include "debug_ui.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <esp_heap_caps.h>
#include <esp_log.h>

#include "debug_draw.h"
#include "display.h"

extern "C" {
#include "muse_audio.h"
#include "muse_board.h"
#include "muse_chat.h"
#include "muse_link.h"
#include "muse_settings.h"
#include "muse_wifi.h"
}

namespace {

constexpr char kTag[] = "debug_ui";
constexpr int kW = display::kWidth;
constexpr int kH = display::kHeight;
constexpr int kSafeX = 78;
constexpr int kSafeW = 310;
constexpr int kSwipeMin = 70;
constexpr int kTapSlop = 22;
constexpr uint32_t kIdleMs = 30 * 1000;
constexpr int kDotR = 8;
constexpr int kKnobR = 9;
constexpr int kTrackH = 10;

int clampf(int v, int lo, int hi)
{
    return std::max(lo, std::min(hi, v));
}

void setBrightnessHw(int pct)
{
    const muse_board_t* board = muse_board_get();
    if (board != nullptr && board->set_brightness != nullptr) {
        board->set_brightness(clampf(pct, 10, 100));
    }
}

bool wifiConnected()
{
    muse_wifi_status_t wifi{};
    muse_wifi_status(&wifi);
    return wifi.state == MUSE_WIFI_CONNECTED;
}

bool linkOnline()
{
    return muse_link_state() == MUSE_LINK_ONLINE;
}

bool inRect(int16_t x, int16_t y, int rx, int ry, int rw, int rh)
{
    return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

bool nearDot(int16_t x, int16_t y, int cx, int cy, int r)
{
    const int dx = x - cx;
    const int dy = y - cy;
    const int hit = r + 12;
    return dx * dx + dy * dy <= hit * hit;
}

void copyTrunc(char* dst, size_t cap, const char* src)
{
    if (dst == nullptr || cap == 0) {
        return;
    }
    if (src == nullptr || src[0] == '\0') {
        dst[0] = '\0';
        return;
    }
    std::snprintf(dst, cap, "%s", src);
}

void wrapTwoLines(const char* src, char* line1, size_t n1, char* line2, size_t n2, int maxChars)
{
    line1[0] = '\0';
    line2[0] = '\0';
    if (src == nullptr || src[0] == '\0' || maxChars <= 0) {
        return;
    }
    const int len = static_cast<int>(std::strlen(src));
    if (len <= maxChars) {
        copyTrunc(line1, n1, src);
        return;
    }
    int split = maxChars;
    for (int i = maxChars; i > maxChars / 2; --i) {
        if (src[i] == ' ' || src[i] == '-' || src[i] == '/') {
            split = i;
            break;
        }
    }
    std::snprintf(line1, n1, "%.*s", split, src);
    const char* rest = src + split;
    while (*rest == ' ') {
        ++rest;
    }
    copyTrunc(line2, n2, rest);
}

}  // namespace

bool DebugUi::begin()
{
    layout();
    const size_t bytes = static_cast<size_t>(kW) * static_cast<size_t>(kH) * sizeof(uint16_t);
    buffer_ = static_cast<uint16_t*>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM));
    if (buffer_ == nullptr) {
        ESP_LOGE(kTag, "no PSRAM for debug ui");
        return false;
    }
    return true;
}

void DebugUi::layout()
{
    auto make = [](int y, int minV, int maxV) {
        SliderGeom g;
        g.x = kSafeX;
        g.y = y;
        g.w = kSafeW;
        g.h = kTrackH;
        g.hitY = y - 18;
        g.hitH = 44;
        g.min = minV;
        g.max = maxV;
        return g;
    };

    sHappiness_ = make(168, 0, 10);
    sSleepiness_ = make(230, 0, 100);
    sBoredom_ = make(292, 0, 100);
    sBrightness_ = make(176, 10, 100);
    sVolume_ = make(248, 0, 100);

    chipW_ = 200;
    chipH_ = 40;
    chipX_ = (kW - chipW_) / 2;
    chipY_ = 348;
    dotY_ = 424;
    dot0X_ = kW / 2 - 16;
    dot1X_ = kW / 2 + 16;
}

void DebugUi::open(uint32_t nowMs)
{
    visible_ = true;
    closedSinceLastPoll_ = false;
    page_ = 0;
    press_ = Press::None;
    drag_ = SliderId::None;
    touchDown_ = false;
    brightness_ = clampf(muse_settings_brightness(), 10, 100);
    volume_ = clampf(muse_settings_volume(), 0, 100);
    lastMode_ = MUSE_MODE_COUNT;
    dirty_ = true;
    noteActivity(nowMs);
    ESP_LOGI(kTag, "open");
}

void DebugUi::close(MuseMoodMachine& mood, uint32_t nowMs)
{
    persistDrag(mood);
    if (mood.autoTickPaused()) {
        mood.setAutoTickPaused(false, nowMs);
    }
    mood.discardPendingEffects();
    visible_ = false;
    closedSinceLastPoll_ = true;
    press_ = Press::None;
    drag_ = SliderId::None;
    touchDown_ = false;
    ESP_LOGI(kTag, "close");
}

void DebugUi::noteActivity(uint32_t nowMs)
{
    lastActiveAt_ = nowMs;
}

bool DebugUi::idleTimedOut(uint32_t nowMs) const
{
    return visible_ && static_cast<int32_t>(nowMs - lastActiveAt_) >= static_cast<int32_t>(kIdleMs);
}

const DebugUi::SliderGeom* DebugUi::sliderGeom(SliderId id) const
{
    switch (id) {
        case SliderId::Happiness:
            return &sHappiness_;
        case SliderId::Sleepiness:
            return &sSleepiness_;
        case SliderId::Boredom:
            return &sBoredom_;
        case SliderId::Brightness:
            return &sBrightness_;
        case SliderId::Volume:
            return &sVolume_;
        default:
            return nullptr;
    }
}

DebugUi::SliderId DebugUi::hitSlider(int16_t x, int16_t y) const
{
    auto hit = [&](SliderId id, const SliderGeom& g) {
        return inRect(x, y, g.x - 8, g.hitY, g.w + 16, g.hitH) ? id : SliderId::None;
    };
    if (page_ == 0) {
        if (auto id = hit(SliderId::Happiness, sHappiness_); id != SliderId::None) {
            return id;
        }
        if (auto id = hit(SliderId::Sleepiness, sSleepiness_); id != SliderId::None) {
            return id;
        }
        return hit(SliderId::Boredom, sBoredom_);
    }
    if (auto id = hit(SliderId::Brightness, sBrightness_); id != SliderId::None) {
        return id;
    }
    return hit(SliderId::Volume, sVolume_);
}

bool DebugUi::hitChip(int16_t x, int16_t y) const
{
    return page_ == 0 && inRect(x, y, chipX_, chipY_, chipW_, chipH_);
}

int DebugUi::hitDot(int16_t x, int16_t y) const
{
    if (nearDot(x, y, dot0X_, dotY_, kDotR)) {
        return 0;
    }
    if (nearDot(x, y, dot1X_, dotY_, kDotR)) {
        return 1;
    }
    return -1;
}

void DebugUi::applySlider(SliderId id, int16_t x, uint32_t nowMs, MuseMoodMachine& mood, bool persist)
{
    const SliderGeom* g = sliderGeom(id);
    if (g == nullptr) {
        return;
    }
    const int span = std::max(1, g->w - 1);
    const int pos = clampf(x - g->x, 0, span);
    const int value = g->min + (pos * (g->max - g->min) + span / 2) / span;
    const MuseParams p = mood.params();

    switch (id) {
        case SliderId::Happiness:
            if (value != p.happiness) {
                mood.setParams(nowMs, value, p.sleepiness, p.boredom);
                dirty_ = true;
            }
            break;
        case SliderId::Sleepiness:
            if (value != p.sleepiness) {
                mood.setParams(nowMs, p.happiness, value, p.boredom);
                dirty_ = true;
            }
            break;
        case SliderId::Boredom:
            if (value != p.boredom) {
                mood.setParams(nowMs, p.happiness, p.sleepiness, value);
                dirty_ = true;
            }
            break;
        case SliderId::Brightness: {
            const int pct = clampf(value, 10, 100);
            if (pct != brightness_) {
                brightness_ = pct;
                setBrightnessHw(pct);
                dirty_ = true;
            }
            if (persist) {
                muse_settings_set_brightness(brightness_);
            }
            break;
        }
        case SliderId::Volume:
            if (value != volume_) {
                volume_ = clampf(value, 0, 100);
                muse_audio_set_volume(volume_);
                dirty_ = true;
            }
            if (persist) {
                muse_settings_set_volume(volume_);
            }
            break;
        default:
            break;
    }
}

void DebugUi::persistDrag(MuseMoodMachine& mood)
{
    if (drag_ == SliderId::Brightness) {
        muse_settings_set_brightness(brightness_);
    } else if (drag_ == SliderId::Volume) {
        muse_settings_set_volume(volume_);
    }
    (void)mood;
}

void DebugUi::handleTouch(bool down, int16_t x, int16_t y, uint32_t nowMs, MuseMoodMachine& mood)
{
    if (!visible_) {
        return;
    }

    if (down && !touchDown_) {
        touchDown_ = true;
        startX_ = lastX_ = x;
        startY_ = lastY_ = y;
        noteActivity(nowMs);

        drag_ = hitSlider(x, y);
        if (drag_ != SliderId::None) {
            press_ = Press::Slider;
            applySlider(drag_, x, nowMs, mood, false);
            return;
        }
        if (hitChip(x, y)) {
            press_ = Press::Chip;
            return;
        }
        pressDot_ = hitDot(x, y);
        if (pressDot_ >= 0) {
            press_ = Press::Dot;
            return;
        }
        press_ = Press::Swipe;
        return;
    }

    if (down && touchDown_) {
        lastX_ = x;
        lastY_ = y;
        noteActivity(nowMs);
        if (press_ == Press::Slider && drag_ != SliderId::None) {
            applySlider(drag_, x, nowMs, mood, false);
        }
        return;
    }

    if (!down && touchDown_) {
        touchDown_ = false;
        noteActivity(nowMs);
        const int dx = lastX_ - startX_;
        const int dy = lastY_ - startY_;
        const bool small = std::abs(dx) < kTapSlop && std::abs(dy) < kTapSlop;

        if (press_ == Press::Slider) {
            persistDrag(mood);
            drag_ = SliderId::None;
            press_ = Press::None;
            return;
        }
        if (press_ == Press::Chip && small && hitChip(lastX_, lastY_)) {
            mood.setAutoTickPaused(!mood.autoTickPaused(), nowMs);
            dirty_ = true;
        } else if (press_ == Press::Dot && small) {
            const int dot = hitDot(lastX_, lastY_);
            if (dot >= 0 && dot != page_) {
                page_ = static_cast<uint8_t>(dot);
                dirty_ = true;
            }
        } else if (press_ == Press::Swipe) {
            if (dy <= -kSwipeMin && std::abs(dy) >= std::abs(dx)) {
                close(mood, nowMs);
            } else if (dx <= -kSwipeMin && std::abs(dx) >= std::abs(dy)) {
                if (page_ != 1) {
                    page_ = 1;
                    dirty_ = true;
                }
            } else if (dx >= kSwipeMin && std::abs(dx) >= std::abs(dy)) {
                if (page_ != 0) {
                    page_ = 0;
                    dirty_ = true;
                }
            }
        }
        press_ = Press::None;
        drag_ = SliderId::None;
        pressDot_ = -1;
    }
}

void DebugUi::fillError(muse_mode_t mode, char* line1, size_t n1, char* line2, size_t n2)
{
    line1[0] = '\0';
    line2[0] = '\0';
    constexpr int kChars = 24;

    if (mode == MUSE_MODE_ERROR) {
        muse_state_caption(captionCache_, sizeof(captionCache_), &captionVersion_);
        if (captionCache_[0] != '\0') {
            wrapTwoLines(captionCache_, line1, n1, line2, n2, kChars);
        } else {
            copyTrunc(line1, n1, "SDK ERROR");
        }
        return;
    }

    muse_wifi_status_t wifi{};
    muse_wifi_status(&wifi);
    if (wifi.state == MUSE_WIFI_FAILED || wifi.state == MUSE_WIFI_NO_NETWORK ||
        wifi.state == MUSE_WIFI_NOT_NEARBY) {
        if (wifi.state == MUSE_WIFI_FAILED) {
            copyTrunc(line1, n1, "WIFI FAILED");
        } else if (wifi.state == MUSE_WIFI_NO_NETWORK) {
            copyTrunc(line1, n1, "NO WIFI SAVED");
        } else {
            copyTrunc(line1, n1, "WIFI NOT NEARBY");
        }
        copyTrunc(line2, n2, wifi.detail);
        return;
    }

    const muse_link_state_t link = muse_link_state();
    if (link == MUSE_LINK_OFFLINE || link == MUSE_LINK_ERROR) {
        std::snprintf(line1, n1, "LINK %s", link == MUSE_LINK_OFFLINE ? "OFFLINE" : "ERROR");
        return;
    }

    muse_hatch_status_t hatch{};
    muse_hatch_status(&hatch);
    if (hatch.state == MUSE_HATCH_UNREACHABLE) {
        copyTrunc(line1, n1, "MUSE UNREACHABLE");
        copyTrunc(line2, n2, hatch.detail);
    }
}

void DebugUi::drawError(const char* line1, const char* line2) const
{
    if (line1 == nullptr || line1[0] == '\0') {
        return;
    }
    debug_draw::Canvas c{buffer_, kW, kH};
    c.drawTextCenter(kW / 2, 110, line1, debug_draw::kWarn, 2);
    if (line2 != nullptr && line2[0] != '\0') {
        c.drawTextCenter(kW / 2, 128, line2, debug_draw::kWarn, 2);
    }
}

void DebugUi::poll(uint32_t nowMs, const MuseMoodMachine& mood, muse_mode_t mode)
{
    (void)nowMs;
    const bool wifi = wifiConnected();
    const bool link = linkOnline();
    const MuseParams p = mood.params();
    const bool autoOn = !mood.autoTickPaused();
    char err1[32] = {};
    char err2[40] = {};
    fillError(mode, err1, sizeof(err1), err2, sizeof(err2));
    if (mode != lastMode_ || mood.state() != lastState_ || wifi != lastWifi_ || link != lastLink_ ||
        autoOn != lastAuto_ || p.happiness != lastParams_.happiness || p.sleepiness != lastParams_.sleepiness ||
        p.boredom != lastParams_.boredom || std::strcmp(err1, lastError1_) != 0 ||
        std::strcmp(err2, lastError2_) != 0) {
        dirty_ = true;
    }
}

void DebugUi::drawSlider(const SliderGeom& g, const char* name, int value, const char* suffix) const
{
    debug_draw::Canvas c{buffer_, kW, kH};
    c.drawText(g.x, g.y - 22, name, debug_draw::kInk, 2);

    char val[24];
    std::snprintf(val, sizeof(val), "%d%s", value, suffix != nullptr ? suffix : "");
    const int vw = c.textWidth(val, 2);
    c.drawText(g.x + g.w - vw, g.y - 22, val, debug_draw::kAccent, 2);

    c.roundBar(g.x, g.y, g.w, g.h, debug_draw::kTrack);
    const int span = std::max(1, g.max - g.min);
    const int fill = ((value - g.min) * g.w) / span;
    if (fill > 0) {
        c.roundBar(g.x, g.y, std::max(g.h, fill), g.h, debug_draw::kAccentDeep);
    }
    const int knobX = g.x + clampf(fill, kKnobR, g.w - kKnobR);
    c.fillCircle(knobX, g.y + g.h / 2, kKnobR, debug_draw::kAccent);
}

void DebugUi::drawChip(bool autoOn) const
{
    debug_draw::Canvas c{buffer_, kW, kH};
    c.roundBar(chipX_, chipY_, chipW_, chipH_, debug_draw::kPanel);
    const int cy = chipY_ + chipH_ / 2;
    c.fillCircle(chipX_ + 22, cy, 6, autoOn ? debug_draw::kOk : debug_draw::kOff);
    char label[24];
    std::snprintf(label, sizeof(label), "AUTO %s", autoOn ? "ON" : "OFF");
    c.drawText(chipX_ + 38, cy - 7, label, autoOn ? debug_draw::kAccent : debug_draw::kInkFaint, 2);
}

void DebugUi::drawDots() const
{
    debug_draw::Canvas c{buffer_, kW, kH};
    c.fillCircle(dot0X_, dotY_, kDotR, page_ == 0 ? debug_draw::kAccent : debug_draw::kOff);
    c.fillCircle(dot1X_, dotY_, kDotR, page_ == 1 ? debug_draw::kAccent : debug_draw::kOff);
}

void DebugUi::drawConn(bool wifiOn, bool linkOn) const
{
    debug_draw::Canvas c{buffer_, kW, kH};
    const int y = 328;
    c.fillCircle(kSafeX + 10, y, 6, wifiOn ? debug_draw::kOk : debug_draw::kOff);
    c.drawText(kSafeX + 24, y - 7, "WI-FI", debug_draw::kInkDim, 2);
    c.fillCircle(kSafeX + kSafeW / 2 + 4, y, 6, linkOn ? debug_draw::kOk : debug_draw::kOff);
    c.drawText(kSafeX + kSafeW / 2 + 18, y - 7, "MUSE LINK", debug_draw::kInkDim, 2);
}

const char* DebugUi::modeName(muse_mode_t mode)
{
    switch (mode) {
        case MUSE_MODE_BOOT:
            return "BOOT";
        case MUSE_MODE_IDLE:
            return "IDLE";
        case MUSE_MODE_LISTENING:
            return "LISTENING";
        case MUSE_MODE_THINKING:
            return "THINKING";
        case MUSE_MODE_SPEAKING:
            return "SPEAKING";
        case MUSE_MODE_ERROR:
            return "ERROR";
        case MUSE_MODE_OFF:
            return "OFF";
        default:
            return "?";
    }
}

const char* DebugUi::stateName(MuseIdleState state)
{
    switch (state) {
        case MuseIdleState::Normal:
            return "NORMAL";
        case MuseIdleState::Happy:
            return "HAPPY";
        case MuseIdleState::Grumpy:
            return "GRUMPY";
        case MuseIdleState::Drowsy:
            return "DROWSY";
        case MuseIdleState::Sleeping:
            return "SLEEPING";
        case MuseIdleState::NetworkError:
            return "NET ERR";
    }
    return "?";
}

void DebugUi::render(const MuseMoodMachine& mood, muse_mode_t mode)
{
    if (!visible_ || buffer_ == nullptr || !dirty_) {
        return;
    }

    const MuseParams p = mood.params();
    const bool autoOn = !mood.autoTickPaused();
    const bool wifi = wifiConnected();
    const bool link = linkOnline();

    debug_draw::Canvas c{buffer_, kW, kH};
    c.clear(debug_draw::kBg);

    char err1[32] = {};
    char err2[40] = {};
    fillError(mode, err1, sizeof(err1), err2, sizeof(err2));

    if (page_ == 0) {
        char modeLine[32];
        std::snprintf(modeLine, sizeof(modeLine), "MODE %s", modeName(mode));
        c.drawTextCenter(kW / 2, 52, modeLine, debug_draw::kInkFaint, 2);
        const bool hasError = err1[0] != '\0';
        c.drawTextCenter(kW / 2, hasError ? 74 : 88, stateName(mood.state()), debug_draw::kAccent,
                         hasError ? 3 : 4);
        drawError(err1, err2);

        drawSlider(sHappiness_, "HAPPINESS", p.happiness, " / 10");
        drawSlider(sSleepiness_, "SLEEPINESS", p.sleepiness, " / 100");
        drawSlider(sBoredom_, "BOREDOM", p.boredom, " / 100");
        drawChip(autoOn);
    } else {
        drawSlider(sBrightness_, "BRIGHTNESS", brightness_, " %");
        drawSlider(sVolume_, "VOLUME", volume_, " %");
        drawConn(wifi, link);
    }
    drawDots();

    display::push(0, 0, buffer_, kW, kH);

    lastMode_ = mode;
    lastState_ = mood.state();
    lastParams_ = p;
    lastWifi_ = wifi;
    lastLink_ = link;
    lastAuto_ = autoOn;
    std::snprintf(lastError1_, sizeof(lastError1_), "%s", err1);
    std::snprintf(lastError2_, sizeof(lastError2_), "%s", err2);
    dirty_ = false;
}
