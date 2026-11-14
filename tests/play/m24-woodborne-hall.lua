-- m24-woodborne-hall.lua - the agent walks Woodborne Hall from its entrance to the Parchment's pocket (M24, v0.25.3)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org).
-- Woodborne Hall (Wayrest) keeps S0000015's Woodborne diary (a
-- Parchment) in a pocket at (46, 25.6, -15) over the entrance hall.  The
-- pocket's own lift runs to a corridor at 38.4, and that corridor is
-- reached only from the long lift at (44.8, -41.6), which rests at the
-- entrance's level and at 44.8 and passes the corridor on its way: the
-- way is stepped off the moving lift (the mechanism planner's ride_exits()).
-- Every brain run of S0000015 stopped at the entrance with "no path".
--
-- 1. A new game (seed 1), god mode as the brain's scenarios.
-- 2. Into Woodborne Hall; the agent walks to the pocket's floor (the
--    long lift's lever, its ride left at 38.4, the corridor, the
--    pocket's lift down).
-- Quits 0 when the agent stood in the pocket.

lf.config_set("debug.god-mode", true)
lf.config_set("ai.navigation", "navmesh")

lf.spawn(function()
	lf.wait(1)
	if lf.world.space() ~= "exterior" then
		lf.world.exit()
		lf.wait(2)
	end
	lf.test.give_gold(50000)
	lf.travel.go_to("Woodborne Hall", "Wayrest")
	lf.wait(2)
	lf.test.assert(lf.world.enter_dungeon("Woodborne Hall", "Wayrest"), "into Woodborne Hall")
	lf.wait(3)
	lf.test.assert_eq(lf.world.space(), "dungeon", "in the hall")
	lf.agent.set_timeout(900)
	lf.agent.go_to(46.0, 25.6, -15.0, 2.0)
	lf.log(string.format("woodborne-hall: %s %s at (%.1f,%.1f,%.1f)", tostring((lf.agent.status())),
	                     tostring((lf.agent.message())), lf.player.x(), lf.player.y(), lf.player.z()))
	lf.test.assert_eq(tostring((lf.agent.status())), "done", "the walk to the pocket (" .. tostring((lf.agent.message())) .. ")")
	lf.test.assert(lf.player.y() > 24.5 and lf.player.y() < 27.0, string.format("in the pocket (y %.2f)", lf.player.y()))
	lf.test.quit(0)
end)
