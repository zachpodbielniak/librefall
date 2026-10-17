-- bright-dungeons/main.lua - the light options from the mod's settings
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Sets the two light options when the mod loads and again whenever one
-- of its settings changes (lf.mod.on_setting).  Switching the mod off
-- leaves them until the next start, which reads the player's config.

local function apply()
	lf.config_set("enhancements.dungeon-ambient-light-scale", lf.mod.setting("ambient"))
	lf.config_set("enhancements.player-torch-light-scale", lf.mod.setting("torch"))
end

function on_setting(name)
	apply()
end

apply()
lf.mod.on_setting("on_setting")
