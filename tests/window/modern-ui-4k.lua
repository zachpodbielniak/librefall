-- window-start: --new-game --quick-start --modern-ui -s video.width=3840 -s video.height=2160
-- window-size: 3840x2197
-- modern-ui-4k.lua - modern-ui.lua at 3840x2160
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org): the header starts
-- the game with the modern UI at 3840x2160, then modern-ui.lua's steps run.

local here = string.match(debug.getinfo(1, "S").source, "^@(.*)/[^/]*$") or "."
dofile(here .. "/modern-ui.lua")
