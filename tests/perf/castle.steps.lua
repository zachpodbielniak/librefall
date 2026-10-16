-- castle.steps.lua - the perf scene of a large dungeon: Castle Daggerfall
-- (several hundred instanced models, as many lights and enemies)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
local HOLD = tonumber(os.getenv("PERF_HOLD") or "600")
local function indungeon() return lf.world.space() == "dungeon" end
steps = {
	{ name = "c0-setup", shot = false, wait = 5, act = function() lf.world.enter_dungeon("Daggerfall", "Daggerfall") end,
	  after = indungeon },
	{ name = "c0-settle", shot = false, wait = 120 },
	{ name = "c1-castle", wait = HOLD, act = function() lf.log("PERF scene", "castle", "lights", lf.lighting.lights()) end },
	{ name = "c2-castle-back", wait = HOLD, act = function()
		lf.player.look(lf.player.yaw() + 180, 0)
		lf.log("PERF scene", "castle-back")
	  end },
}
