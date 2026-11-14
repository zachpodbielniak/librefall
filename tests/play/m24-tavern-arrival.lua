-- m24-tavern-arrival.lua - a building is entered beside its door (M24, v0.25.3)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org).
-- The Rat and Mug of Burgmarket Minster has several enter flats; the
-- central one put the player across the house from its only door, and
-- brain runs walking out of it ended stuck on its counter until they
-- failed.  The arrival is the enter flat nearest a door (DFU's
-- FindClosestEnterMarker), and the walk out reaches the street.
--
-- 1. A new game (seed 1); gold for the trip; to Burgmarket Minster.
-- 2. Into The Rat and Mug; the arrival is within 2 m of its door.
-- 3. The agent's walk out ends in the street.

lf.config_set("ai.navigation", "navmesh")
lf.config_set("debug.god-mode", true)

lf.spawn(function()
	lf.wait(1)
	if lf.world.space() ~= "exterior" then
		lf.world.exit()
	end
	lf.test.give_gold(5000)
	lf.travel.go_to("Burgmarket Minster")
	lf.wait(3)
	lf.test.assert_eq(tostring((lf.world.location())), "Burgmarket Minster", "in Burgmarket Minster")
	lf.world.advance_to_hour(13)
	local key = lf.society.building("The Rat and Mug")
	lf.test.assert(key ~= nil and key >= 0, "the directory knows The Rat and Mug")
	lf.test.assert(lf.world.enter_building(math.floor(key / 65536), math.floor(key / 256) % 256, key % 256),
	               "into The Rat and Mug")
	lf.wait(1)
	lf.test.assert_eq(lf.world.space(), "interior", "inside")
	local px, pz = lf.player.x(), lf.player.z()
	local nearest = nil
	for i = 0, lf.world.object_count() - 1 do
		local id = lf.world.object_id(i)
		if lf.world.object_kind(id) == "static-door" then
			local d = math.sqrt((lf.world.object_x(id) - px) ^ 2 + (lf.world.object_z(id) - pz) ^ 2)
			if nearest == nil or d < nearest then nearest = d end
		end
	end
	lf.test.assert(nearest ~= nil and nearest < 2.0,
	               string.format("the arrival is beside the door (%.1f m)", nearest or -1))
	lf.agent.set_timeout(60)
	lf.agent.exit()
	local t = 0
	while lf.agent.busy() and t < 65 do
		lf.wait(1)
		t = t + 1
	end
	lf.test.assert_eq(lf.world.space(), "exterior", "the walk out (" .. tostring((lf.agent.message())) .. ")")
	lf.test.quit(0)
end)
