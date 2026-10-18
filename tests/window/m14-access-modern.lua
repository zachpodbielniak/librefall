-- window-start: --new-game --quick-start -s ui.skin=modern
-- m14-access-modern.lua - m14-access.lua with the modern skin
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (see tests/window/README.org): the header
-- line starts the game with ui.skin = modern, then the same steps as
-- m14-access.lua run (loaded from beside this file), so the
-- high-contrast theme is photographed in both skins.

local here = string.match(debug.getinfo(1, "S").source, "^@(.*)/[^/]*$") or "."
dofile(here .. "/m14-access.lua")
