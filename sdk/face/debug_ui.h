#pragma once

#include <stddef.h>
#include <stdint.h>

#include "muse_mood.h"

extern "C" {
#include "muse_state.h"
}

class DebugUi {
public:
    bool begin();
    bool visible() const { return visible_; }
    bool consumeClosed()
    {
        const bool was = closedSinceLastPoll_;
        closedSinceLastPoll_ = false;
        return was;
    }

    void open(uint32_t nowMs);
    void close(MuseMoodMachine& mood, uint32_t nowMs);

    void handleTouch(bool down, int16_t x, int16_t y, uint32_t nowMs, MuseMoodMachine& mood);
    bool idleTimedOut(uint32_t nowMs) const;
    void poll(uint32_t nowMs, const MuseMoodMachine& mood, muse_mode_t mode);
    void render(const MuseMoodMachine& mood, muse_mode_t mode);

private:
    enum class Press : uint8_t { None, Slider, Chip, Dot, Swipe };
    enum class SliderId : uint8_t {
        None,
        Happiness,
        Sleepiness,
        Boredom,
        Brightness,
        Volume,
    };

    struct SliderGeom {
        int x = 0;
        int y = 0;
        int w = 0;
        int h = 0;
        int hitY = 0;
        int hitH = 0;
        int min = 0;
        int max = 0;
    };

    void noteActivity(uint32_t nowMs);
    void layout();
    const SliderGeom* sliderGeom(SliderId id) const;
    SliderId hitSlider(int16_t x, int16_t y) const;
    bool hitChip(int16_t x, int16_t y) const;
    int hitDot(int16_t x, int16_t y) const;
    void applySlider(SliderId id, int16_t x, uint32_t nowMs, MuseMoodMachine& mood, bool persist);
    void persistDrag(MuseMoodMachine& mood);
    void drawSlider(const SliderGeom& g, const char* name, int value, const char* suffix) const;
    void drawChip(bool autoOn) const;
    void drawDots() const;
    void drawConn(bool wifiOn, bool linkOn) const;
    void fillError(muse_mode_t mode, char* line1, size_t n1, char* line2, size_t n2);
    void drawError(const char* line1, const char* line2) const;

    static const char* modeName(muse_mode_t mode);
    static const char* stateName(MuseIdleState state);

    uint16_t* buffer_ = nullptr;
    bool visible_ = false;
    bool dirty_ = false;
    bool closedSinceLastPoll_ = false;
    uint8_t page_ = 0;
    uint32_t lastActiveAt_ = 0;

    bool touchDown_ = false;
    int16_t startX_ = 0;
    int16_t startY_ = 0;
    int16_t lastX_ = 0;
    int16_t lastY_ = 0;
    Press press_ = Press::None;
    SliderId drag_ = SliderId::None;
    int pressDot_ = -1;

    int brightness_ = 70;
    int volume_ = 60;

    muse_mode_t lastMode_ = MUSE_MODE_COUNT;
    MuseIdleState lastState_ = MuseIdleState::Normal;
    MuseParams lastParams_{};
    bool lastWifi_ = false;
    bool lastLink_ = false;
    bool lastAuto_ = true;
    char lastError1_[32] = {};
    char lastError2_[40] = {};
    char captionCache_[64] = {};
    uint32_t captionVersion_ = 0;

    SliderGeom sHappiness_{};
    SliderGeom sSleepiness_{};
    SliderGeom sBoredom_{};
    SliderGeom sBrightness_{};
    SliderGeom sVolume_{};
    int chipX_ = 0;
    int chipY_ = 0;
    int chipW_ = 0;
    int chipH_ = 0;
    int dotY_ = 0;
    int dot0X_ = 0;
    int dot1X_ = 0;
};
