"""Single-owner VR confirmation mapping; independent of OS/device APIs."""
import math

class ConfirmButton:
    PRESS = 0.55
    RELEASE = 0.25
    HOLD_SECONDS = 0.10

    def __init__(self):
        self.reset()

    def reset(self):
        self.until = 0.0
        self.was_down = False
        self.trigger = False

    def update(self, buttons, lt, rt, now):
        value = max(v if math.isfinite(v) else 0.0 for v in (lt, rt))
        self.trigger = value >= (self.RELEASE if self.trigger else self.PRESS)
        down = bool(buttons & 1) or self.trigger
        if down and not self.was_down:
            self.until = now + self.HOLD_SECONDS
        self.was_down = down
        buttons &= ~((1 << 0) | (1 << 4) | (1 << 5))
        if down or now < self.until:
            buttons |= 1
        return buttons
