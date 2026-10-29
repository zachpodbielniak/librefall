-- m24-dungeon-mechanisms.lua - the agent opens a dungeon's mechanisms to reach a quest marker (M24, v0.25.2)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org).
-- The brain's quest foes stand at a dungeon's quest markers; some of
-- them lie behind the dungeon's mechanisms (docs/mods/agent.org, "The
-- mechanism planner").  From the entrance, on the navigation mesh (the
-- brain's option), with god mode and every foe killed where it stands,
-- lf.agent.go_to() walks to the marker playing fair (walks, uses,
-- drops, climbs; no teleport but the dungeon's own), and where the walk
-- back is asserted lf.agent.exit() leaves the dungeon:
--
-- 1. The Azargoth Web, (30.4, 1.1, 47.5): a moving wall closes the way
--    behind a door; its button on the near side is pressed first
--    (wall_ahead()); then out.
-- 2. The Citadel of Wickhart, (15.6, 1.0, -27.6): the marker's part is
--    joined to the rest by a teleporter pair only (the planner's use);
--    then out, by the teleporter back.
-- 3. Dunore Laboratory, (39.0, 19.8, -35.2): a lift ridden down: the
--    button of the upper landing is pressed from the lift's platform.
-- Quits 0 when every walk arrived.

local CASES = {
	{ "The Azargoth Web", 30.4, 1.1, 47.5, true },
	{ "The Citadel of Wickhart", 15.6, 1.0, -27.6, true },
	{ "Dunore Laboratory", 39.0, 19.8, -35.2, false },
}

lf.config_set("debug.god-mode", true)
lf.config_set("ai.navigation", "navmesh")

local function enter(name)
	if lf.world.space() ~= "exterior" then
		lf.world.exit()
		lf.wait(0.5)
	end
	lf.test.assert(lf.world.enter_dungeon(name), "entered " .. name)
	lf.wait(2)
	lf.nav.rebake()
	lf.test.assert_eq(lf.nav.kind(), "navmesh", name .. ": the navigation mesh")
	for i = 0, lf.entity.count() - 1 do
		local id = lf.entity.id(i)
		if id ~= lf.entity.player() and not lf.entity.is_dead(id) then
			lf.entity.kill(id)
		end
	end
	lf.wait(0.5)
end

lf.spawn(function()
	lf.wait(1)
	lf.agent.set_timeout(400)
	for _, c in ipairs(CASES) do
		local name = c[1]
		enter(name)
		local ok = lf.agent.go_to(c[2], c[3], c[4], 1.5)
		lf.log(string.format("mech: %s (%.1f,%.1f,%.1f): %s %s at (%.1f,%.1f,%.1f)", name, c[2], c[3], c[4],
		                     ok and "reached" or "FAILED", tostring((lf.agent.message())),
		                     lf.player.x(), lf.player.y(), lf.player.z()))
		lf.test.assert(ok, name .. ": the marker reached (" .. tostring((lf.agent.message())) .. ")")
		if c[5] then
			lf.test.assert(lf.agent.exit(), name .. ": out (" .. tostring((lf.agent.message())) .. ")")
			lf.test.assert_eq(lf.world.space(), "exterior", name .. ": outside")
		end
	end
	lf.test.quit(0)
end)
