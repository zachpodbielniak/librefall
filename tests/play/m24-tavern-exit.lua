-- m24-tavern-exit.lua - out of a building where the player went in, never into its walls (M24, v0.25.2)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org).
-- The Bat and Wolf in Daggerfall (block 6, 3, record 16) has its door
-- record inside the building, behind the face the player uses: going in
-- from its east or west side, the return point outside "the door" fell in
-- a closed pen of the building's walls (x 694.76 .. 700.44, z -326.04 ..
-- -320.36), and brain runs stood there for days (docs/world/scene.org).
-- Now a return point a wall hides from where the player stood is that
-- spot itself.
--
-- 1. Daggerfall by day; the player is put beside the tavern, east and
--    west of its door record (the test's setup, not a walk).
-- 2. In through lf.world.enter_building() and out through lf.world.exit().
-- 3. Outside, never in the pen, and a walk away from the tavern works.
-- 4. The Feather and Goat (6, 6, 16), the same tavern elsewhere in town:
--    entered from 16 .. 20 m off, out never in its closed yard.
-- Quits 0 when every exit is free.

lf.config_set("debug.god-mode", true)
lf.config_set("ai.navigation", "navmesh")

-- inside the pen of the tavern's walls
local function in_pen(x, z)
	return x > 694.5 and x < 700.6 and z > -326.2 and z < -320.2
end

lf.spawn(function()
	lf.wait(1)
	if lf.world.space() ~= "exterior" then
		lf.world.exit()
	end
	lf.test.assert(lf.world.teleport_to("Daggerfall"), "to Daggerfall")
	lf.world.advance_to_hour(13)
	lf.wait(3)
	for _, side in ipairs({ { 703.6, -323.2 }, { 691.6, -323.2 }, { 704.5, -326.1 }, { 690.7, -320.3 } }) do
		lf.player.teleport(side[1], 320.5, side[2])
		lf.wait(0.5)
		lf.test.assert(lf.world.enter_building(6, 3, 16), "into The Bat and Wolf")
		lf.wait(0.5)
		lf.world.exit()
		lf.wait(0.5)
		lf.log(string.format("tavern-exit: in from (%.1f,%.1f), out at (%.2f,%.2f,%.2f)", side[1], side[2],
		                     lf.player.x(), lf.player.y(), lf.player.z()))
		lf.test.assert_eq(lf.world.space(), "exterior", "outside")
		lf.test.assert(not in_pen(lf.player.x(), lf.player.z()), "not in the pen of the tavern's walls")
	end
	-- The Feather and Goat (block 6, 6, record 16), the same tavern: its
	-- door faces a closed yard (x 685 .. 699, z -640 .. -626); going in from
	-- farther off (8 .. 32 m), the way out fell in the yard
	for _, side in ipairs({ { 697.6 + 20.0, -630.4 }, { 697.6 - 16.0, -630.4 + 9.0 } }) do
		lf.player.teleport(side[1], 321.0, side[2])
		lf.wait(0.5)
		lf.test.assert(lf.world.enter_building(6, 6, 16), "into The Feather and Goat")
		lf.wait(0.5)
		lf.world.exit()
		lf.wait(0.5)
		lf.log(string.format("tavern-exit: Feather and Goat from (%.1f,%.1f), out at (%.2f,%.2f)", side[1], side[2],
		                     lf.player.x(), lf.player.z()))
		lf.test.assert(not (lf.player.x() > 685 and lf.player.x() < 699 and lf.player.z() > -640 and
		                    lf.player.z() < -626), "not in The Feather and Goat's yard")
	end
	lf.player.teleport(697.47, 320.5, -313.24)
	lf.wait(0.5)
	lf.agent.set_timeout(90)
	local ok = lf.agent.go_to(697.47, 319.63, -313.24, 2.0)
	lf.test.assert(ok, "a walk away from the tavern (" .. tostring((lf.agent.message())) .. ")")
	lf.test.quit(0)
end)
