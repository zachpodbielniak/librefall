-- patrol.lua - walk a round of points and fight what crosses the path
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- M22 (U22.1).  An autoplay behaviour on the scripting API: it notes
-- where the player stands, walks a square of 12 metres around it four
-- times, and fights any foe within 10 metres on the way.  Start it with
--   librefallctl autoplay start /usr/share/librefall/autoplay/patrol.lua
-- Change ROUNDS and SIDE to taste; a key in a window stops it.

local ROUNDS = 4
local SIDE = 12

lf.player.play_itself(function()
	local x, y, z = lf.player.x(), lf.player.y(), lf.player.z()
	local corners = {
		{ x + SIDE, z }, { x + SIDE, z + SIDE }, { x, z + SIDE }, { x, z }
	}
	for round = 1, ROUNDS do
		for _, corner in ipairs(corners) do
			lf.agent.fight(10)
			if not lf.agent.go_to(corner[1], y, corner[2], 1.5) then
				lf.log("patrol: " .. tostring(lf.agent.message()))
			end
		end
		lf.log("patrol: round " .. round .. " done")
	end
end, "patrol")
