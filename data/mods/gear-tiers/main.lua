-- gear-tiers/main.lua - loot.tiers and its group from the mod's settings
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Turns gear tiers on when the mod loads and keeps the loot options in
-- step with its settings (lf.mod.on_setting).  Switching the mod off
-- leaves the options until the next start, which reads the player's
-- config; saved tiers stay on their items either way.

local function apply()
	lf.config_set("loot.tiers", true)
	lf.config_set("loot.drought-protection", lf.mod.setting("drought"))
	lf.config_set("loot.curses", lf.mod.setting("curses"))
	lf.config_set("loot.unidentified", lf.mod.setting("unidentified"))
	lf.config_set("loot.beams", lf.mod.setting("beams"))
end

function on_setting(name)
	apply()
end

apply()
lf.mod.on_setting("on_setting")
