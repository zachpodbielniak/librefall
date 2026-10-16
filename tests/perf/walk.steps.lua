-- walk.steps.lua - the perf scene of streaming: the eye moves east 3 units
-- a frame through the wilderness, crossing a map pixel every ~270 frames
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Read the "perf: spike" lines: each crossing loads a row of map pixels
-- (one a frame) and uploads them.
lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
local function outside() return lf.world.space() == "exterior" end
walking = false
function perf_walk()
	if walking then
		lf.player.teleport(lf.player.x() + 3.0, lf.player.y() + 0.5, lf.player.z())
	end
end
lf.on("draw-hud", "perf_walk")
steps = {
	{ name = "w0-setup", shot = false, wait = 5, act = function()
		lf.world.advance_to_hour(12)
		lf.world.teleport(198, 210)
	  end, after = outside },
	{ name = "w1-settle", shot = false, wait = 300, act = function() lf.player.look(90, 2) end },
	{ name = "w2-walk", wait = 1800, act = function() lf.log("PERF scene", "walk"); walking = true end },
	{ name = "w9-end", shot = false, wait = 5, act = function() walking = false end },
}
