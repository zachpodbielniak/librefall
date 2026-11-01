-- m24-crux-fall-flight.lua - the agent falls off the Mantellan Crux's platforms and flies with Levitate (M24, v0.25.2)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org).
-- S0000016 is started on a new game and takes the player into the
-- Mantellan Crux (as tests/play/g7-crux-levers.lua does); god mode, as
-- the brain's scenarios and the certification play it.
--
-- 1. A long fall (docs/entity/navigation.org, "Long falls"): from the
--    start's platform (31.2 m) to the floor at -12.8 m.  The body drifts
--    and lands on a ledge the mesh lacks; the walker steps off it onto
--    the floor under it (docs/mods/agent.org, "Off the mesh") and
--    arrives.
-- 2. A flight (lf.agent.set_flight, Levitate learned by the test): toward
--    the Crux's last object, which nothing walks to, the agent casts
--    Levitate itself and flies a hop to the floor nearest it that a
--    flight reaches, and lands there on the mesh.
-- Quits 0 when both did.

lf.config_set("debug.god-mode", true)
lf.config_set("ai.navigation", "navmesh")

local phase, waited = "start", 0

function crux_fall_flight_tick()
	if phase == "start" then
		lf.quest.start("S0000016")
		phase = "enter"
		return
	end
	if phase == "enter" then
		waited = waited + 1
		lf.test.assert(waited < 3000, "S0000016 took the player into the Mantellan Crux")
		if lf.world.location() == "Mantellan Crux" and lf.world.space() == "dungeon" then
			phase = "settle"
			waited = 0
		end
		return
	end
	if phase == "settle" then
		waited = waited + 1
		if waited > 120 and lf.player.grounded() then
			phase = "walk"
			lf.spawn(function()
				lf.nav.rebake()
				for i = 0, lf.entity.count() - 1 do
					local id = lf.entity.id(i)
					if id ~= lf.entity.player() and not lf.entity.is_dead(id) then
						lf.entity.kill(id)
					end
				end
				lf.agent.set_timeout(300)

				-- 1. the long fall, and back onto the mesh
				local ok = lf.agent.go_to(16.4, -12.8, -41.0, 1.5)
				lf.log(string.format("crux-fall-flight: fall %s %s at (%.1f,%.1f,%.1f)", tostring(ok),
				                     tostring((lf.agent.message())), lf.player.x(), lf.player.y(), lf.player.z()))
				lf.test.assert(ok, "fell to the floor at -12.8 m (" .. tostring((lf.agent.message())) .. ")")

				-- 2. a flight's hop toward the last object
				lf.magic.learn(4)
				lf.agent.set_flight(true)
				local x, y, z = lf.player.x(), lf.player.y(), lf.player.z()
				ok = lf.agent.go_to(-237.2, 14.0, -76.8, 1.5)
				local moved = math.sqrt((lf.player.x() - x) ^ 2 + (lf.player.y() - y) ^ 2 + (lf.player.z() - z) ^ 2)
				lf.log(string.format("crux-fall-flight: flight %s %s at (%.1f,%.1f,%.1f), %.1f m from (%.1f,%.1f,%.1f)",
				                     tostring(ok), tostring((lf.agent.message())), lf.player.x(), lf.player.y(),
				                     lf.player.z(), moved, x, y, z))
				lf.test.assert(moved > 5.0, "a flight carried the player")
				lf.test.assert(lf.nav.project(lf.player.x(), lf.player.y(), lf.player.z()) ~= nil,
				               "the flight landed on the mesh")
				lf.test.quit(0)
			end)
		end
	end
end

lf.on("post-update", "crux_fall_flight_tick")
