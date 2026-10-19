-- window-start: --new-game --quick-start --modern-ui -s video.width=1280 -s video.height=720
-- window-size: 1280x757
-- modern-ui-720p.lua - modern-ui.lua at 1280x720
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org): the header starts
-- the game with the modern UI at 1280x720, then modern-ui.lua's steps run.

local here = string.match(debug.getinfo(1, "S").source, "^@(.*)/[^/]*$") or "."
dofile(here .. "/modern-ui.lua")
