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
--    button of the upper landing is pressed from the lift's platform;
--    out by calling it back from below and riding it up (v0.25.2).
-- 4. Dunore Laboratory, (42.8, 39.2, -23.2): another lift called down by
--    the button of its lower landing, then ridden up; out by riding it
--    down (v0.25.2).
-- 5. The Citadel of Wickhart, (94.0, 39.2, -23.2): the same lift in
--    Wickhart's copy of the block (v0.25.2).
-- 6. The Haunt of Lithoghan, (40.4, 7.2, -128.4): the way runs under
--    water through a passage below a wall: the swimmer dives to the
--    floor ahead and climbs out beyond (v0.25.2).
-- 7. The Haunt of Lithoghan, (-38.2, 32.6, -145.6): a teleporter, then a
--    room whose prop's foot holds the walker short of a corner (the
--    corner is passed) (v0.25.2).
-- Quits 0 when every walk arrived.

local CASES = {
	{ "The Azargoth Web", 30.4, 1.1, 47.5, true },
	{ "The Citadel of Wickhart", 15.6, 1.0, -27.6, true },
	{ "Dunore Laboratory", 39.0, 19.8, -35.2, true },
	{ "Dunore Laboratory", 42.8, 39.2, -23.2, true },
	{ "The Citadel of Wickhart", 94.0, 39.2, -23.2, true },
	{ "The Haunt of Lithoghan", 40.4, 7.2, -128.4, true },
	{ "The Haunt of Lithoghan", -38.2, 32.6, -145.6, true },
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
