"""python tools/test_face_v4.py"""

import unittest

import numpy as np
from PIL import Image

from face_v4 import (BLINK_MS, DROWSY_BLINK_MS, PARTS, REFERENCES, SLEEP_MOUTH_MS,
                     Portrait, blink_amount, pulse, reference)


class FaceTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.face = Portrait()
        cls.states = Portrait(REFERENCES)

    def parts_changed(self, before, after):
        changed = np.any(before != after, axis=2)
        hits = []
        for x, y, w, h in PARTS:
            hits.append(changed[y:y+h, x:x+w].any())
            changed[y:y+h, x:x+w] = False
        self.assertFalse(changed.any())
        return hits

    def weights(self, name):
        values = [0] * len(REFERENCES)
        values[REFERENCES.index(name)] = 1
        return values

    def test_rest_matches_each_reference_part(self):
        for name in REFERENCES:
            expected = np.asarray(reference(name).resize(self.states.skin.size, Image.Resampling.LANCZOS), dtype=int)
            if name == "04-drowsy":
                off = np.asarray(reference("12-off").resize(self.states.skin.size, Image.Resampling.LANCZOS), dtype=int)
                x, y, w, h = PARTS[2]
                expected[y:y+h, x:x+w] = off[y:y+h, x:x+w]
            mouth = 1 if name == "08-speaking" else 0
            actual = self.states.render(self.weights(name), mouth=mouth)
            diff = np.abs(expected - np.asarray(actual, dtype=int))
            for x, y, w, h in PARTS:
                with self.subTest(name=name, x=x):
                    self.assertLess(diff[y:y+h, x:x+w].mean(), 9)

    def test_blink_only_changes_eyes_and_returns_to_rest(self):
        for smile in (0, 0.5, 1):
            weights = (1 - smile, smile)
            rest = np.asarray(self.face.render(weights))
            for ms in (0, 25, 60, 110, 169, 229, sum(BLINK_MS)):
                frame = np.asarray(self.face.render(weights, blink_amount(ms)))
                changed = np.any(frame != rest, axis=2)
                for x, y, w, h in PARTS[:2]:
                    eye = changed[y:y+h, x:x+w]
                    self.assertEqual(eye.any(), 0 < ms < sum(BLINK_MS))
                    eye[:] = False
                self.assertFalse(changed.any())

    def test_morph_has_no_shape_switch(self):
        previous = None
        for i in range(101):
            smile = i / 100
            frame = np.asarray(self.face.render((1 - smile, smile)), dtype=int)
            if previous is not None:
                self.assertLess(np.abs(frame - previous).max(), 100)
            previous = frame

    def test_drowsy_blink_and_droop_stay_on_eyes(self):
        weights = self.weights("04-drowsy")
        rest = np.asarray(self.states.render(weights))
        for ms in (40, 180, 320, 500, sum(DROWSY_BLINK_MS)):
            frame = np.asarray(self.states.render(weights, blink_amount(ms, DROWSY_BLINK_MS)))
            eyes = self.parts_changed(rest, frame)
            self.assertEqual(eyes, [0 < ms < sum(DROWSY_BLINK_MS)] * 2 + [False])
        droop = np.asarray(self.states.render(weights, droop=1))
        self.assertEqual(self.parts_changed(rest, droop), [True, True, False])

    def test_sleeping_mouth_opens_and_returns(self):
        weights = self.weights("05-sleeping")
        rest = np.asarray(self.states.render(weights))
        opened = np.asarray(self.states.render(weights, mouth=1))
        closed = np.asarray(self.states.render(weights, mouth=pulse(sum(SLEEP_MOUTH_MS), SLEEP_MOUTH_MS)))
        self.assertEqual(self.parts_changed(rest, opened), [False, False, True])
        np.testing.assert_array_equal(rest, closed)

    def test_state_morphs_have_no_shape_switch(self):
        pairs = (("01-normal", "04-drowsy"), ("04-drowsy", "05-sleeping"),
                 ("06-listening", "08-speaking"), ("10-error", "09-network-error"))
        for start, end in pairs:
            previous = None
            for i in range(101):
                t = i / 100
                weights = [0] * len(REFERENCES)
                weights[REFERENCES.index(start)] = 1 - t
                weights[REFERENCES.index(end)] = t
                mouth = t if end == "08-speaking" else 0
                frame = np.asarray(self.states.render(weights, mouth=mouth, peek=t if start == "10-error" else 0), dtype=int)
                if previous is not None:
                    self.assertLess(np.abs(frame - previous).max(), 120)
                previous = frame


if __name__ == "__main__":
    unittest.main()
