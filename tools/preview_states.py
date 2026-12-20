"""python tools/preview_states.py — 1-9 0 で状態、q 起動、w 電源オフ、Space まばたき"""

import random
import time
import tkinter as tk

import numpy as np
from PIL import ImageTk

from face_v4 import (BLINK_MS, BLINK_RANGE, BOOT_HOLD_MS, DOWN_MS, DOWN_RANGE, DROOP_MS,
                     DROOP_RANGE, DROWSY_BLINK_MS, DROWSY_BLINK_RANGE, FRAME_MS,
                     GLANCE_MS, GLANCE_RANGE, LISTEN_BLINK_RANGE, NETWORK_BLINK_RANGE,
                     NOD_MS, NOD_RANGE, PARTS, PEEK_MS, PEEK_RANGE, REFERENCES, SIZE,
                     SLEEP_MOUTH_MS, SLEEP_MOUTH_RANGE, SPEAK_MOUTH_MS, SULK_BLINK_RANGE,
                     THINK_BLINK_RANGE, TRANSITION_MS, Portrait, blink_amount, ease, mix,
                     pulse)

LABELS = ("通常", "幸福", "すねてる", "眠い", "寝てる", "聞いている",
          "考え中", "話している", "接続エラー", "エラー", "起動中", "電源オフ")
TARGETS = np.eye(len(LABELS))
TARGETS[5] = TARGETS[0]   # 聞いている → 通常
for index in (6, 10, 11):  # 考え中・起動中・電源オフ → 寝てる
    TARGETS[index] = TARGETS[4]
TARGETS[8] = TARGETS[9]   # 接続エラー → エラー
KEYS = "1234567890qw"
GRUMPY, DROWSY, SLEEPING = 2, 3, 4
LISTENING, THINKING, SPEAKING = 5, 6, 7
NETWORK, ERROR, BOOT, OFF = 8, 9, 10, 11
SLEEP_FACES = (SLEEPING, THINKING, BOOT)
ERROR_FACES = (NETWORK, ERROR)


def now_ms():
    return time.monotonic_ns() // 1_000_000


class Preview:
    def __init__(self, root):
        self.root = root
        self.face = Portrait(REFERENCES)
        root.resizable(False, False)
        canvas = tk.Canvas(root, width=SIZE, height=SIZE, bg="black", highlightthickness=0)
        canvas.pack()
        self.background = ImageTk.PhotoImage(self.face.skin)
        canvas.create_image(0, 0, anchor="nw", image=self.background)
        self.images = []
        for x, y, w, h in PARTS:
            photo = ImageTk.PhotoImage(self.face.skin.crop((x, y, x+w, y+h)))
            canvas.create_image(x, y, anchor="nw", image=photo)
            self.images.append(photo)

        self.state = 0
        self.start = TARGETS[0]
        self.changed_at = now_ms() - TRANSITION_MS
        self.blink_at = now_ms() + self.delay()
        self.look_at = None
        self.droop_at = None
        self.nod_at = None
        self.mouth_at = None
        self.glance_at = None
        self.glance_dir = 1
        self.peek_at = None
        self.speak_at = None
        self.seq_at = None
        self.frozen = False
        self.last = [None] * len(PARTS)
        self.timer = None
        root.bind("<Escape>", lambda _: root.destroy())
        root.bind("<space>", lambda _: self.blink())
        for key, index in zip(KEYS, range(len(LABELS))):
            root.bind(key, lambda _, index=index: self.select(index))
        self.title()
        self.tick()

    def title(self):
        self.root.title(
            f"muse v4 · {LABELS[self.state]}    1-9 0 状態   q 起動   w 電源オフ   Space まばたき")

    def delay(self):
        ranges = {
            GRUMPY: SULK_BLINK_RANGE,
            DROWSY: DROWSY_BLINK_RANGE,
            SPEAKING: LISTEN_BLINK_RANGE,
        }
        return random.randint(*ranges.get(self.state, BLINK_RANGE))

    def blink_timing(self):
        return DROWSY_BLINK_MS if self.state == DROWSY else BLINK_MS

    def weights(self, now):
        t = ease((now - self.changed_at) / TRANSITION_MS)
        return mix(self.start, TARGETS[self.state], t)

    def arm(self, now):
        self.look_at = now + random.randint(*DOWN_RANGE) if self.state == GRUMPY else None
        self.droop_at = now + random.randint(*DROOP_RANGE) if self.state == DROWSY else None
        self.nod_at = now + random.randint(*NOD_RANGE) if self.state == DROWSY else None
        self.mouth_at = now + random.randint(*SLEEP_MOUTH_RANGE) if self.state in SLEEP_FACES else None
        self.glance_at = None
        self.peek_at = now + random.randint(*PEEK_RANGE) if self.state in ERROR_FACES else None
        self.speak_at = now if self.state == SPEAKING else None
        self.seq_at = now if self.state in (BOOT, OFF) else None
        self.frozen = False
        if self.state in SLEEP_FACES or self.state in ERROR_FACES or self.state == OFF:
            self.blink_at = now + 10**9
        elif self.state == BOOT:
            self.blink_at = now + BOOT_HOLD_MS
        elif now < self.blink_at:
            self.blink_at = now + TRANSITION_MS + self.delay()

    def select(self, state):
        if state == self.state and state not in (BOOT, OFF):
            return
        now = now_ms()
        self.start = self.weights(now)
        self.changed_at = now
        self.state = state
        self.arm(now)
        self.title()
        self.tick()

    def blink(self):
        now = now_ms()
        if self.state not in SLEEP_FACES and self.state not in ERROR_FACES and self.state != OFF and now < self.blink_at:
            self.blink_at = now
            self.tick()

    def advance(self, stamp, span, gap, now):
        if stamp is None or now < stamp + span:
            return stamp
        return now + random.randint(*gap)

    def sequence(self, now):
        if self.seq_at is None:
            return None
        age = now - self.seq_at
        blink_span = sum(BLINK_MS)
        if self.state == BOOT:
            if age < BOOT_HOLD_MS:
                return TARGETS[BOOT], 0.0, False
            if age < BOOT_HOLD_MS + blink_span:
                return TARGETS[BOOT], blink_amount(age - BOOT_HOLD_MS), False
            t = ease((age - BOOT_HOLD_MS - blink_span) / TRANSITION_MS)
            if t >= 1:
                self.state = 0
                self.start = TARGETS[0]
                self.changed_at = now - TRANSITION_MS
                self.seq_at = None
                self.arm(now)
                self.title()
                return TARGETS[0], 0.0, False
            return mix(TARGETS[BOOT], TARGETS[0], t), 0.0, False
        if age < blink_span:
            return self.weights(now), blink_amount(age), False
        t = ease((age - blink_span) / TRANSITION_MS)
        weights = mix(self.start, TARGETS[OFF], t)
        if t >= 1:
            self.frozen = True
        return weights, 0.0, self.frozen

    def tick(self):
        if self.timer is not None:
            self.root.after_cancel(self.timer)
        now = now_ms()
        timing = self.blink_timing()
        if self.state not in SLEEP_FACES and self.state not in ERROR_FACES and self.state != OFF and now >= self.blink_at + sum(timing):
            self.blink_at = now + self.delay()
        blink = 0.0 if self.state in SLEEP_FACES or self.state in ERROR_FACES or self.state == OFF or now < self.blink_at else blink_amount(now - self.blink_at, timing)
        weights = self.weights(now)
        if self.state in (BOOT, OFF) or self.seq_at is not None:
            sequenced = self.sequence(now)
            if sequenced is not None:
                weights, blink, _ = sequenced
        down = pulse(now - self.look_at, DOWN_MS) if self.look_at is not None else 0.0
        droop = pulse(now - self.droop_at, DROOP_MS) if self.droop_at is not None else 0.0
        nod = pulse(now - self.nod_at, NOD_MS) if self.nod_at is not None else 0.0
        mouth = 1.0 if self.state == SPEAKING else 0.0
        if self.mouth_at is not None:
            mouth = pulse(now - self.mouth_at, SLEEP_MOUTH_MS)
        if self.speak_at is not None:
            cycle = SPEAK_MOUTH_MS * 2
            phase = (now - self.speak_at) % cycle
            mouth = 1.0 - 0.6 * ease(phase / SPEAK_MOUTH_MS) if phase < SPEAK_MOUTH_MS else 0.4 + 0.6 * ease((phase - SPEAK_MOUTH_MS) / SPEAK_MOUTH_MS)
        gaze = 0.0
        if self.glance_at is not None:
            gaze = self.glance_dir * pulse(now - self.glance_at, GLANCE_MS)
        peek = pulse(now - self.peek_at, PEEK_MS) if self.peek_at is not None else 0.0
        blink = max(blink, nod)
        self.look_at = self.advance(self.look_at, sum(DOWN_MS), DOWN_RANGE, now)
        self.droop_at = self.advance(self.droop_at, sum(DROOP_MS), DROOP_RANGE, now)
        self.nod_at = self.advance(self.nod_at, sum(NOD_MS), NOD_RANGE, now)
        self.mouth_at = self.advance(self.mouth_at, sum(SLEEP_MOUTH_MS), SLEEP_MOUTH_RANGE, now)
        before = self.glance_at
        self.glance_at = self.advance(self.glance_at, sum(GLANCE_MS), GLANCE_RANGE, now)
        if before is not None and self.glance_at != before:
            self.glance_dir *= -1
        self.peek_at = self.advance(self.peek_at, sum(PEEK_MS), PEEK_RANGE, now)

        if not self.frozen:
            for i, image in enumerate(self.images):
                key = (*weights, blink, down, droop, gaze, peek) if i < 2 else (*weights, mouth)
                if key != self.last[i]:
                    image.paste(self.face.draw_part(i, weights, blink, down, droop, mouth, gaze, peek))
                    self.last[i] = key

        wake = self.blink_at
        for stamp in (self.look_at, self.droop_at, self.nod_at, self.mouth_at,
                      self.glance_at, self.peek_at, self.speak_at, self.seq_at):
            if stamp is not None:
                wake = min(wake, stamp if stamp > now else now)
        if (now < self.changed_at + TRANSITION_MS or wake <= now or self.speak_at is not None
                or self.seq_at is not None):
            wake = now + FRAME_MS
        if self.frozen:
            wake = now + 1000
        self.timer = self.root.after(max(1, wake - now_ms()), self.tick)


def main():
    root = tk.Tk()
    Preview(root)
    root.mainloop()


if __name__ == "__main__":
    main()
