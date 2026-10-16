-- window-start: --new-game --quick-start -s ui.skin=modern
-- m7-polish-modern.lua - m7-polish.lua with the modern skin
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (see tests/window/README.org): the header
-- line starts the game with ui.skin = modern, then the same tour as
-- m7-polish.lua runs (loaded from beside this file), so every window
-- and the HUD are photographed in both skins.

local here = string.match(debug.getinfo(1, "S").source, "^@(.*)/[^/]*$") or "."
dofile(here .. "/m7-polish.lua")
