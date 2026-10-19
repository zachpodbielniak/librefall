-- window-start: --new-game --quick-start --modern-ui -s video.width=2560 -s video.height=1440
-- window-size: 2560x1477
-- modern-ui-1440p.lua - modern-ui.lua at 2560x1440
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org): the header starts
-- the game with the modern UI at 2560x1440, then modern-ui.lua's steps run.

local here = string.match(debug.getinfo(1, "S").source, "^@(.*)/[^/]*$") or "."
dofile(here .. "/modern-ui.lua")
