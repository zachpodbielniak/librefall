-- hunt-and-loot.lua - an autoplay behaviour written on the scripting API
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- M22 (U22.1).  Start it with
--   librefall --headless --new-game --autoplay data/autoplay/hunt-and-loot.lua
--   librefallctl autoplay start ~/my/hunt-and-loot.lua
-- It fights what is around, loots the bodies, rests when hurt and stops
-- after ten kills or when nothing is left.  lf.player.play_itself()
-- hands the game to the function; autoplay ends with it (or on a key in
-- a window, a death, autoplay.max-minutes).  See docs/control/autoplay.org
-- and docs/mods/agent.org for every call.

local KILLS_WANTED = 10
local RADIUS = 20

lf.player.play_itself(function()
	local kills = 0
	local idle = 0
	while kills < KILLS_WANTED and idle < 3 do
		-- hurt: rest until healed (the rest is refused with foes near)
		if lf.player.health() < lf.player.max_health() * 0.4 then
			pcall(lf.player.rest, 0, "until-healed")
			lf.wait_frames(30)
		end
		local before = lf.agent.kills()
		lf.agent.fight(RADIUS)
		kills = kills + (lf.agent.kills() - before)
		lf.agent.loot(RADIUS)
		if lf.agent.kills() == before then
			idle = idle + 1
		else
			idle = 0
		end
		lf.wait_frames(60)
	end
	lf.log("hunt-and-loot: " .. kills .. " kills, done")
end, "hunt-and-loot")
