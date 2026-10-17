-- window-start: -s video.intro=false -s debug.console=true -s start.quick-character=true -s ui.skin=modern
-- m8-front-end-modern.lua - m8-front-end.lua with the modern skin
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (see tests/window/README.org): the header
-- line starts on the front end with ui.skin = modern, then the same steps
-- as m8-front-end.lua run (loaded from beside this file), so the main
-- menu, its pages, the popup, the console and the load window's
-- thumbnail are photographed in both skins.

local here = string.match(debug.getinfo(1, "S").source, "^@(.*)/[^/]*$") or "."
dofile(here .. "/m8-front-end.lua")
