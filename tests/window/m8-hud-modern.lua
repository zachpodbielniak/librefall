-- window-start: --new-game --quick-start -s ui.skin=modern
-- m8-hud-modern.lua - m8-hud.lua with the modern skin
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (see tests/window/README.org): the header
-- line starts the game with ui.skin = modern, then the same steps as
-- m8-hud.lua run (loaded from beside this file), so the camera zoom,
-- every HUD piece of U8.4 and the HUD layout editor are photographed in
-- both skins.

local here = string.match(debug.getinfo(1, "S").source, "^@(.*)/[^/]*$") or "."
dofile(here .. "/m8-hud.lua")
