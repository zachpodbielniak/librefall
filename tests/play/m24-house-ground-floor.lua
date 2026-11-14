-- m24-house-ground-floor.lua - a house with a door upstairs is entered below (M24, v0.25.3)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org).
-- Building 1,1,9 of Mesehret (a residence S0000010 binds for Soger) has
-- two doors out, one of them upstairs at the top of an outside stair,
-- and no stair inside between its floors.  The arrival is an enter flat
-- of the ground floor nearest a door out (the one by the upstairs door
-- put brain runs where no walk led down to Soger, and S0000010's clock
-- ran out); the walk to the ground floor's far side is made.
--
-- 1. A new game (seed 1); gold for the trip; to Mesehret.
-- 2. Into building 1,1,9; the arrival is on the ground floor.
-- 3. The agent's walk to the ground floor's far corner (Soger's place).

lf.config_set("ai.navigation", "navmesh")
lf.config_set("debug.god-mode", true)

lf.spawn(function()
	lf.wait(1)
	if lf.world.space() ~= "exterior" then
		lf.world.exit()
	end
	lf.test.give_gold(5000)
	lf.travel.go_to("Mesehret")
	lf.wait(3)
	lf.test.assert_eq(tostring((lf.world.location())), "Mesehret", "in Mesehret")
	lf.world.advance_to_hour(13)
	lf.test.assert(lf.world.enter_building(1, 1, 9), "into building 1,1,9")
	lf.wait(2)
	lf.test.assert_eq(lf.world.space(), "interior", "inside")
	lf.test.assert(lf.player.y() < 1.0, string.format("the arrival is on the ground floor (y %.2f)", lf.player.y()))
	lf.agent.set_timeout(60)
	lf.test.assert(lf.agent.go_to(8.0, 0.0, -3.2, 1.5), "the walk starts")
	local t = 0
	while lf.agent.busy() and t < 65 do
		lf.wait(1)
		t = t + 1
	end
	lf.test.assert_eq(tostring((lf.agent.status())), "done", "the walk to the far side (" .. tostring((lf.agent.message())) .. ")")
	lf.test.quit(0)
end)
