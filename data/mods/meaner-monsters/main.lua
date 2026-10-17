-- meaner-monsters/main.lua - foes.meaner-monsters on, its sizes from the setting
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Meaner Monsters (Ralzar, MIT) rewrote Daggerfall Unity's enemy table at
-- start; librefall applies its rows to every monster spawned while the
-- option is on (docs/entity/foes.org).  Monsters already standing, and
-- saved ones, keep what they were.  Switching the mod off leaves the
-- option until the next start, which reads the player's config.

local function apply()
	lf.config_set("foes.meaner-monsters", true)
	lf.config_set("foes.meaner-sizes", lf.mod.setting("sizes"))
end

function on_setting(name)
	apply()
end

apply()
lf.mod.on_setting("on_setting")
