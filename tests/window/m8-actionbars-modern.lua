-- window-start: --new-game --quick-start -s ui.skin=modern
-- m8-actionbars-modern.lua - m8-actionbars.lua with the modern skin
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (see tests/window/README.org): the header
-- line starts the game with ui.skin = modern, then the same steps as
-- m8-actionbars.lua run (loaded from beside this file), so the action
-- bars, the macro window and the key binding window are photographed in
-- both skins.

local here = string.match(debug.getinfo(1, "S").source, "^@(.*)/[^/]*$") or "."
dofile(here .. "/m8-actionbars.lua")
