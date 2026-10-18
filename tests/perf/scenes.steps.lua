-- scenes.steps.lua - the perf scenes: start dungeon, Daggerfall at noon
-- (street and gate) and midnight, wilderness at noon and midnight
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Each measured step holds the view still for PERF_HOLD frames (default
-- 600); its PERF scene line in the log marks where its averages begin.
lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
local HOLD = tonumber(os.getenv("PERF_HOLD") or "600")
-- the quick start's message boxes (the tutorial question, the opening
-- letter) hold the simulation, so the town's people stood still and the
-- clock did not move under them: closed every drawn frame (M14
-- integration; the foes scene does the same)
function perf_dismiss(event)
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end
lf.on("draw-hud", "perf_dismiss")
local function streamed() return lf.world.space() == "exterior" and lf.world.building_door(0) ~= nil end
local function outside() return lf.world.space() == "exterior" end
local function mark(n)
	return function()
		lf.log("PERF scene", n, "map", lf.world.map_x(), lf.world.map_y())
	end
end
local function street(door_index)
	return function()
		local id = lf.world.building_door(door_index)
		if id then
			lf.player.approach(id, 2.0)
			lf.player.look(lf.player.yaw() + 180, 2)
		end
	end
end
steps = {
	{ name = "s0-dungeon", wait = HOLD, act = function() lf.player.look(lf.player.yaw() + 180, 0); mark("dungeon")() end },
	{ name = "s1-setup", shot = false, wait = 5, act = function()
		lf.world.advance_to_hour(12)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
	  end, after = streamed },
	{ name = "s1-settle", shot = false, wait = 300, act = street(40) },
	{ name = "s1-city-noon", wait = HOLD, act = mark("city-noon") },
	{ name = "s2-city-gate", wait = HOLD, act = function() lf.player.look(0, 3); mark("city-gate")() end },
	{ name = "s3-settle", shot = false, wait = 60, act = function() lf.world.advance_to_hour(0); street(40)() end },
	{ name = "s3-city-night", wait = HOLD, act = mark("city-night") },
	{ name = "s4-setup", shot = false, wait = 5, act = function()
		lf.world.advance_to_hour(12)
		lf.world.teleport(200, 210)
	  end, after = outside },
	{ name = "s4-settle", shot = false, wait = 300, act = function() lf.player.look(45, 2) end },
	{ name = "s4-wild-noon", wait = HOLD, act = mark("wild-noon") },
	{ name = "s5-wild-night", wait = HOLD, act = function() lf.world.advance_to_hour(0); mark("wild-night")() end },
}
