-- window-start: --new-game --quick-start -s ui.skin=modern
-- m8-guidance-modern.lua - m8-guidance.lua with the modern skin
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (see tests/window/README.org): the header
-- line starts the game with ui.skin = modern, then the same steps as
-- m8-guidance.lua run (loaded from beside this file), so the quest log,
-- the tracker, the herald, the beacon's label and the maps' quest marks
-- are photographed in both skins.

local here = string.match(debug.getinfo(1, "S").source, "^@(.*)/[^/]*$") or "."
dofile(here .. "/m8-guidance.lua")
