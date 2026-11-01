-- m24-exit-overhead.lua - the agent walks out of a building from a gallery right over its door (M24, v0.25.2)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org).
-- The brain stood wedged on the upper floor of Daggerfall's Fighters
-- Guild hall at (-4.29, 3.24, 2.33), right over the hall's door: the
-- exit walk measured the door's middle 2.1 m below, "arrived" within its
-- 2.5 m of height, used the door from up there (the use met nothing) and
-- stood until the goal timed out (docs/mods/agent.org, "The goals").
-- Now the door is walked to on its own floor and used from there.
--
-- 1. Daggerfall, then the Fighters Guild hall (block 3, 5, record 11).
-- 2. The player is put on the gallery spot (the test's setup, not the
--    walk) and lf.agent.exit() walks down and out.
-- 3. Back in, the player is put on the hall's stairs at (-2.76, 2.80,
--    -1.24), which the mesh lacks: the floor 2.8 m under the feet is not
--    walked toward (the brain pushed into the stairs until reloaded); the
--    route starts from the gallery at the feet's height (lifted_start()).
-- Quits 0 outside.

lf.config_set("debug.god-mode", true)
lf.config_set("ai.navigation", "navmesh")

lf.spawn(function()
	lf.wait(1)
	lf.test.assert(lf.world.teleport_to("Daggerfall"), "to Daggerfall")
	lf.wait(2)
	lf.test.assert(lf.world.enter_building(3, 5, 11), "into the Fighters Guild hall")
	lf.wait(2)
	lf.test.assert_eq(lf.world.space(), "interior", "inside")
	lf.player.teleport(-4.29, 3.30, 2.33)
	lf.wait(1)
	lf.log(string.format("exit-overhead: on the gallery at (%.2f,%.2f,%.2f)", lf.player.x(), lf.player.y(), lf.player.z()))
	lf.agent.set_timeout(120)
	local ok = lf.agent.exit()
	lf.log(string.format("exit-overhead: exit %s %s, %s", tostring(ok), tostring((lf.agent.message())), lf.world.space()))
	lf.test.assert(ok, "out of the hall (" .. tostring((lf.agent.message())) .. ")")
	lf.test.assert_eq(lf.world.space(), "exterior", "outside")
	-- the hall's stairs, which the mesh lacks: the floor 2.8 m under the
	-- feet cannot be walked to; the route starts from the gallery
	lf.test.assert(lf.world.enter_building(3, 5, 11), "into the hall again")
	lf.wait(2)
	lf.player.teleport(-2.76, 2.90, -1.24)
	lf.wait(1)
	lf.log(string.format("exit-overhead: on the stairs at (%.2f,%.2f,%.2f)", lf.player.x(), lf.player.y(), lf.player.z()))
	ok = lf.agent.exit()
	lf.log(string.format("exit-overhead: exit %s %s, %s", tostring(ok), tostring((lf.agent.message())), lf.world.space()))
	lf.test.assert(ok, "out of the hall from the stairs (" .. tostring((lf.agent.message())) .. ")")
	lf.test.assert_eq(lf.world.space(), "exterior", "outside again")
	lf.test.quit(0)
end)
