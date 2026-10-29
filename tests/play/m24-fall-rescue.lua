-- m24-fall-rescue.lua - a body fallen through the world is put back where it last stood (M24, v0.25.2)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org).
-- Two brain runs (r71) fell through Daggerfall's street near
-- (700.44, 319.63, -317) and fell on until a save stored the body 533 m
-- down at 29571 m/s.  The session now puts a falling body that is 20 m
-- under the terrain back where it last stood (docs/physics/movement.org,
-- "Fallen through the world"), as Daggerfall Unity does.
--
-- 1. A dungeon's entrance, its foes killed; the player stands (its spot
--    noted).
-- 2. The player is put 25 m under The Haunt of Lithoghan's entrance,
--    where nothing lies under it (the test's setup), and falls.
-- 3. Within three seconds it stands on the spot it last stood on again,
--    alive and unhurt.  (Outside, the terrain's collision pushes a body
--    put under it back up; the street's fall happened where a tile's
--    collision was not there, which the same rule catches.)
-- Quits 0 when it did.

lf.config_set("debug.god-mode", false)

local DX = 0
local DY = -25

lf.spawn(function()
	lf.wait(1)
	lf.test.assert(lf.world.enter_dungeon("The Haunt of Lithoghan"), "into a dungeon")
	lf.wait(3)
	lf.test.assert(lf.player.grounded(), "standing at the entrance")
	-- the dungeon's foes would hurt the player; the test is about the fall
	for i = 0, lf.entity.count() - 1 do
		local id = lf.entity.id(i)
		if id ~= lf.entity.player() and not lf.entity.is_dead(id) then
			lf.entity.kill(id)
		end
	end
	lf.wait(0.5)
	local x, y, z = lf.player.x(), lf.player.y(), lf.player.z()
	local hp = lf.player.health()
	lf.player.teleport(x + DX, y + DY, z)
	lf.wait(0.2)
	lf.log(string.format("fall-rescue: put at (%.2f,%.2f), falling: %.2f", x + DX, y + DY, lf.player.y()))
	lf.wait(3.0)
	lf.log(string.format("fall-rescue: at (%.2f,%.2f,%.2f), stood at (%.2f,%.2f,%.2f), health %d of %d", lf.player.x(),
	                     lf.player.y(), lf.player.z(), x, y, z, lf.player.health(), hp))
	lf.test.assert(math.abs(lf.player.y() - y) < 1.0 and math.abs(lf.player.x() - x) < 1.0 and
	               math.abs(lf.player.z() - z) < 1.0, "back where it stood")
	lf.test.assert(not lf.player.dead() and lf.player.health() == hp, "alive and unhurt")
	lf.test.quit(0)
end)
