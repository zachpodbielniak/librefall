-- m24-wedged.lua - a body wedged between a roof and a wall stands, walks, and gets down to the street (M24, v0.25.2)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org).
-- A brain run (r75, mages, seed 3) hung 7 m over Daggerfall's street at
-- (700.44, 326.65, -316.80): its capsule sat in a gutter between a
-- 45-degree roof slope and a wall, no walkable floor under it, so the
-- motor never grounded it and its fall speed grew without end
-- (docs/physics/movement.org, "Wedged").
--
-- 1. Daggerfall; the player is put in that gutter and lets go.
-- 2. Within a second it stands (wedged), its fall cleared, not falling;
--    standing still five seconds more it stays there (the session's
--    wedged clock runs only while it is asked to walk).
-- 3. It walks north: within eight seconds it is on the street, standing
--    on a floor and alive, either walked out of the gutter's end and
--    dropped the 7 m (hurt as any such fall) or, where the gutter is
--    closed (the r75 save's spot), put back by the session after 4 s
--    walking ("the player was wedged").
-- Quits 0 when it did.

lf.config_set("debug.god-mode", false)

local GX, GY, GZ = 700.44, 326.70, -316.80

lf.spawn(function()
	lf.wait(1)
	lf.test.assert(lf.world.teleport_to("Daggerfall"), "to Daggerfall")
	lf.wait(3)
	local hp = lf.player.health()
	lf.player.teleport(GX, GY, GZ)
	lf.wait(1.0)
	lf.log(string.format("wedged: at (%.2f,%.2f,%.2f) state %s grounded %s", lf.player.x(), lf.player.y(),
	                     lf.player.z(), lf.player.state(), tostring(lf.player.grounded())))
	lf.test.assert(lf.player.grounded() and lf.player.state() ~= "fall", "wedged, standing")
	lf.test.assert(math.abs(lf.player.y() - GY) < 0.5, "held in the gutter")
	lf.wait(5.0)
	lf.test.assert(math.abs(lf.player.y() - GY) < 0.5 and lf.player.grounded(), "still there, standing still")
	lf.player.look(0, 0)
	lf.player.move(1, 0)
	local back = false
	for i = 1, 80 do
		lf.wait(0.1)
		if lf.player.y() < GY - 3.0 and lf.player.grounded() then
			back = true
			break
		end
	end
	lf.player.stop()
	lf.wait(1.0)
	lf.log(string.format("wedged: on the street at (%.2f,%.2f,%.2f) state %s grounded %s health %d of %d",
	                     lf.player.x(), lf.player.y(), lf.player.z(), lf.player.state(),
	                     tostring(lf.player.grounded()), lf.player.health(), hp))
	lf.test.assert(back and lf.player.grounded(), "on the street")
	lf.test.assert(not lf.player.dead(), "alive")
	lf.test.quit(0)
end)
