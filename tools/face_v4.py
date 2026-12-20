"""v4 静止画の上下輪郭を抽出し、プレビューと ESP32 で共有する。"""

from dataclasses import dataclass
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
PLATE = ROOT / "face/anim/plate.png"
SIZE = 466
SAMPLES = 65
PARTS = ((104, 186, 74, 82), (298, 186, 74, 82), (190, 262, 86, 52))
REFERENCES = (
    "01-normal", "02-happy", "03-grumpy", "04-drowsy", "05-sleeping", "06-listening",
    "07-thinking", "08-speaking", "09-network-error", "10-error", "11-boot", "12-off",
)
FIRMWARE = REFERENCES
BLINK_MS = (85, 45, 125)
DROWSY_BLINK_MS = (180, 220, 280)
PEEK_MS = (120, 80, 160)
TRANSITION_MS = 320
BLINK_RANGE = (2000, 5000)
SULK_BLINK_RANGE = (4000, 7000)
DROWSY_BLINK_RANGE = (3000, 6000)
LISTEN_BLINK_RANGE = (3000, 6000)
THINK_BLINK_RANGE = (4000, 8000)
NETWORK_BLINK_RANGE = (4000, 7000)
DROOP_MS = (250, 700, 250)
DROOP_RANGE = (6000, 10000)
NOD_MS = (400, 700, 500)
NOD_RANGE = (12000, 20000)
SLEEP_MOUTH_MS = (400, 350, 450)
SLEEP_MOUTH_RANGE = (8000, 15000)
DOWN_MS = (250, 500, 250)
DOWN_RANGE = (7000, 12000)
GLANCE_MS = (220, 700, 220)
GLANCE_RANGE = (4000, 8000)
PEEK_RANGE = (5000, 8000)
SPEAK_MOUTH_MS = 150
BOOT_HOLD_MS = 400
FRAME_MS = 20
ERROR_STROKES = (
    ((120.0, 222.0), (152.0, 236.0), (120.0, 250.0)),
    ((346.0, 222.0), (314.0, 236.0), (346.0, 250.0)),
)
ERROR_RADIUS = 3.6


@dataclass(frozen=True)
class Profile:
    left: float
    right: float
    edges: np.ndarray


def reference(name):
    with Image.open(ROOT / "design/muse-expressions-v4" / f"{name}.png") as image:
        return image.convert("RGB")


def profiles(name):
    image = reference(name)
    scale = image.width / SIZE
    green = np.asarray(image)[:, :, 1].astype(float)
    result = []
    for x, y, w, h in PARTS:
        x0, y0 = round(x * scale), round(y * scale)
        part = green[y0:round((y + h) * scale), x0:round((x + w) * scale)]
        # 上端・下端から探索するので、ハイライトや舌を輪郭と誤認しない。
        level = (np.median(part[:5], axis=0) + 25) / 2
        inside = part < level
        cols = np.flatnonzero(inside.any(axis=0))
        if not len(cols) or cols[0] == 0 or cols[-1] == part.shape[1] - 1:
            raise ValueError(f"{name}: 部品の範囲を確認してください ({x}, {y})")
        top = inside[:, cols].argmax(axis=0)
        bottom = len(part) - 1 - inside[::-1, cols].argmax(axis=0)
        if top.min() == 0 or bottom.max() == len(part) - 1:
            raise ValueError(f"{name}: 輪郭が上下にはみ出しています")

        def crossing(rows, direction):
            inner = part[rows, cols]
            outer = part[rows + direction, cols]
            offset = (level[cols] - inner) / (outer - inner)
            return (y0 + rows + 0.5 + direction * offset) / scale

        grid = np.linspace(cols[0], cols[-1], SAMPLES)
        edges = np.stack([np.interp(grid, cols, crossing(top, -1)),
                          np.interp(grid, cols, crossing(bottom, 1))])
        if name == "03-grumpy" and x == PARTS[1][0]:
            # 伏せ目では反射光が上まぶたに接する。
            edges[0, 38:51] = np.linspace(edges[0, 37], edges[0, 51], 15)[1:-1]
        result.append(Profile((x0 + cols[0]) / scale, (x0 + cols[-1] + 1) / scale, edges))
    return result


def ease(t):
    t = np.clip(t, 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def pulse(ms, timing):
    close, hold, release = timing
    if ms < 0 or ms >= close + hold + release:
        return 0.0
    if ms < close:
        return float(ease(ms / close))
    if ms < close + hold:
        return 1.0
    return float(1.0 - ease((ms - close - hold) / release))


def blink_amount(ms, timing=BLINK_MS):
    close, hold, release = timing
    if ms < close:
        return float(ease(ms / close))
    return float(1.0 - ease((ms - close - hold) / release))


def mix(a, b, t):
    return a + (b - a) * t


def segment_distance(px, py, a, b):
    vx, vy = b[0] - a[0], b[1] - a[1]
    span = vx * vx + vy * vy
    t = np.clip(((px - a[0]) * vx + (py - a[1]) * vy) / span, 0.0, 1.0)
    return np.hypot(px - (a[0] + t * vx), py - (a[1] + t * vy))


class Portrait:
    def __init__(self, names=REFERENCES[:2]):
        self.skin = Image.open(PLATE).convert("RGB")
        if self.skin.size != (SIZE, SIZE):
            raise ValueError("plate.png は 466×466 が必要です")
        self.names = tuple(names)
        self.parts = list(zip(*(profiles(name) for name in self.names)))
        self.listening = profiles("01-normal")[2] if "08-speaking" in self.names else None

    def weight(self, weights, name):
        return float(weights[self.names.index(name)]) if name in self.names else 0.0

    def contour_weights(self, weights, peek):
        mixed = np.array(weights, dtype=float)
        error = self.weight(weights, "10-error")
        if error and "10-error" in self.names:
            mixed[self.names.index("10-error")] = 0.0
            if "01-normal" in self.names:
                mixed[self.names.index("01-normal")] += error * peek
            elif peek:
                mixed[self.names.index("10-error")] = error * peek
        total = mixed.sum()
        return mixed / total if total else mixed

    def draw_part(self, index, weights, blink, downward=0.0, droop=0.0, mouth=0.0, gaze=0.0, peek=0.0):
        x, y, w, h = PARTS[index]
        px = np.arange(w) + x + 0.5
        py = np.arange(h)[:, None] + y + 0.5
        error = self.weight(weights, "10-error")
        stroke = error * (1.0 - peek) if index < 2 else 0.0
        source = self.parts[index]
        shaped = self.contour_weights(weights, peek) if index < 2 else np.array(weights, dtype=float)
        if index == 2 and "04-drowsy" in self.names and "12-off" in self.names:
            drowsy_index = self.names.index("04-drowsy")
            shaped[self.names.index("12-off")] += shaped[drowsy_index]
            shaped[drowsy_index] = 0.0
        left = sum(p.left * t for p, t in zip(source, shaped))
        right = sum(p.right * t for p, t in zip(source, shaped))
        edges = sum(p.edges * t for p, t in zip(source, shaped))
        speak = self.weight(weights, "08-speaking")
        if index == 2 and speak and self.listening is not None and mouth < 1:
            closed = self.listening
            left = mix(left, closed.left, speak * (1.0 - mouth))
            right = mix(right, closed.right, speak * (1.0 - mouth))
            edges = mix(edges, closed.edges, speak * (1.0 - mouth))
        u = (px - left) / max(right - left, 1.0)
        grid = np.linspace(0, 1, SAMPLES)
        top, bottom = (np.interp(u, grid, edge) for edge in edges)
        arc = 4 * u * (1 - u)
        smile = self.weight(weights, "02-happy")
        drowsy = self.weight(weights, "04-drowsy")
        sleeping = self.weight(weights, "05-sleeping")
        off = self.weight(weights, "12-off")
        if index < 2:
            top += 10 * downward + 7 * droop
            bottom += 4 * downward + 2 * droop
            local = min(1.0, self.weight(weights, "06-listening") + self.weight(weights, "07-thinking")
                        + speak + self.weight(weights, "09-network-error") + self.weight(weights, "11-boot")
                        + error * peek)
            line = mix(237 + 5 * arc, 242 - 8 * arc, smile) + 4 * downward
            radius = (1.6 + 1.2 * smile) * (0.65 + 0.35 * arc)
            shut = (top + bottom) / 2 + 1.5 * arc
            shut_radius = 2.0 * (0.65 + 0.35 * arc)
            line = mix(line, shut, max(drowsy, local))
            radius = mix(radius, shut_radius, max(drowsy, local))
            top = mix(top, line - radius, blink)
            bottom = mix(bottom, line + radius, blink * (1 - 0.7 * (1 - blink) * (1 - smile)))
            ink = mix(np.array((26, 24, 20) if index == 0 else (11, 10, 9)),
                      np.array((35, 26, 19)), smile + blink * (1 - smile))
            cy = float(np.mean((top + bottom) / 2))
            dx = px - (146.2 if index == 0 else 338.8) - 8 * gaze
            dy = py - (227.0 if index == 0 else 225.9) - 4 * downward - (cy - 236.0)
            d = ((dx - 0.56 * dy) / (4.3 + index)) ** 2 + (dy / (5.6 + index)) ** 2
            opening = float(np.mean(bottom - top))
            glint = (ease((2.0 - d) / 1.9) * (1 - smile) * (1 - blink) * (1 - drowsy)
                     * (1 - sleeping) * (1 - off) * (1 - stroke) * ease((opening - 12) / 10))
            color = mix(ink, np.array((177, 179, 185) if index == 0 else (194, 196, 202)),
                        glint[..., None])
        else:
            gap = 3.2 * mouth * sleeping * arc
            top -= 0.6 * gap
            bottom += gap
            opened = min(1.0, smile + speak * mouth + mouth * sleeping)
            depth = np.minimum(py - top, bottom - py)
            rim = mix(np.array((49, 38, 24)), np.array((41, 28, 19)), smile)
            tongue_y = mix(bottom + 1, mix(bottom - mix(0.38, 0.22, speak) * np.maximum(bottom - top, 1), 294 + 3 * arc, smile), opened)
            tongue = ease((py - tongue_y + 1.4) / 2.8)
            interior = mix(np.array((77, 39, 26)), np.array((218, 138, 103)), tongue[..., None])
            inset = ease((depth - 1.4) / 2.6) * ease(opened * 3)
            color = mix(rim, interior, inset[..., None])
        distance = np.minimum(np.minimum(px - left, right - px), np.minimum(py - top, bottom - py))
        alpha = ease(0.5 + distance / mix(4.0, 3.1, smile))
        alpha[:, 1:-1] = (alpha[:, :-2] + 2 * alpha[:, 1:-1] + alpha[:, 2:]) / 4
        skin = np.asarray(self.skin.crop((x, y, x + w, y + h)), dtype=float)
        pixels = mix(skin, color, alpha[..., None])
        if stroke > 0:
            a, b, c = ERROR_STROKES[index]
            dist = np.minimum(segment_distance(px, py, a, b), segment_distance(px, py, c, b))
            stroke_alpha = ease(0.5 + (ERROR_RADIUS - dist) / 1.6)
            drawn = mix(skin, np.array((28, 24, 20)), stroke_alpha[..., None])
            pixels = mix(pixels, drawn, stroke)
        return Image.fromarray(np.rint(pixels).astype(np.uint8))

    def render(self, weights, blink=0.0, downward=0.0, droop=0.0, mouth=0.0, gaze=0.0, peek=0.0):
        frame = self.skin.copy()
        for i, (x, y, _, _) in enumerate(PARTS):
            frame.paste(self.draw_part(i, weights, blink, downward, droop, mouth, gaze, peek), (x, y))
        return frame
