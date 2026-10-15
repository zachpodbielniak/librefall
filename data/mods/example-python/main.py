# example-python/main.py - configuration access and per-frame hooks
#
# Copyright (C) 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Python handlers receive an event object: ev.get(field), ev.set(field, v).
# Options are read and written by their YAML key, values as YAML text.

camera_mode: str = lf.config_get("camera.mode")
time_scale: str = lf.config_get("world.time-scale")
lf.log("camera %s, time scale %sx" % (camera_mode, time_scale))

REPORT_EVERY: float = 60.0
elapsed: float = 0.0
total: float = 0.0


def on_pre_update(ev) -> None:
    """Accumulates the frame delta and logs once per real minute."""
    global elapsed, total
    delta: float = ev.get("delta") or 0.0
    elapsed += delta
    total += delta
    if elapsed >= REPORT_EVERY:
        elapsed -= REPORT_EVERY
        lf.log("played %.0f minutes" % (total / 60.0))


def on_time_of_day(ev) -> None:
    """Fires when the in-game hour changes (once the clock lands)."""
    lf.log("it is now %02d:00" % (ev.get("hour") or 0))


lf.on("pre-update", "on_pre_update")
lf.on("time-of-day", "on_time_of_day")
