-- window-start: --new-game --quick-start -s ui.modern-hud=true -s video.width=1280 -s video.height=800
-- window-size: 1280x837
-- modern-ui-classic.lua - modern-ui.lua in the classic skin with the modern HUD
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org): the classic skin
-- (Daggerfall's arrangement: compass bottom right, vitals bottom left)
-- with every modern HUD piece on at 1280x800, then modern-ui.lua's steps.

local here = string.match(debug.getinfo(1, "S").source, "^@(.*)/[^/]*$") or "."
dofile(here .. "/modern-ui.lua")
