-- m24-direnni-medora.lua - the agent walks Direnni Tower to Medora (M24, v0.25.3)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org).
-- The way to Medora drops a storey, climbs a wall in a corner, throws a
-- lever high in the tower and two of the four levers of a pillar (either
-- of the two alone opens nothing).  Brain runs failed "no path" there:
-- the mechanism planner dropped a use that opened nothing alone, the
-- climb went diagonally up the wrong wall onto a stair, and a waypoint's
-- walk took no drop.
--
-- 1. A new game (seed 1); Lady Brisienna's letter handed over (the courts
--    are the next objectives: S0000999's list).
-- 2. Into Direnni Tower; the walk to the waypoint of Medora.
-- Quits 0 when the walk arrives beside her.

lf.config_set("debug.god-mode", true)
lf.config_set("ai.navigation", "navmesh")
lf.config_set("quests.guidance", "exact")

lf.spawn(function()
	lf.wait(1)
	local bri = tonumber(string.match(tostring((lf.quest.list())), "(%d+):_BRISIEN"))
	lf.test.assert(bri ~= nil, "Lady Brisienna's letter running")
	lf.quest.set_task(bri, "S.03", true)
	lf.wait(1)
	if lf.world.space() ~= "exterior" then
		lf.world.exit()
		lf.wait(1)
	end
	lf.test.assert(lf.world.enter_dungeon("Direnni Tower"), "into Direnni Tower")
	lf.wait(2)
	local uid = tonumber(string.match(tostring((lf.quest.list())), "(%d+):S0000999"))
	lf.test.assert(uid ~= nil, "the list of the courts running")
	lf.guidance.focus(uid)
	lf.wait(1)
	local wp = tostring((lf.guidance.waypoint(uid)))
	lf.test.assert(string.find(wp, "Medora", 1, true) ~= nil, "the waypoint is Medora (" .. wp .. ")")
	lf.agent.set_timeout(1500)
	lf.agent.goto_waypoint(uid)
	local t = 0
	while lf.agent.busy() and t < 1550 do
		lf.wait(1)
		t = t + 1
	end
	lf.log(string.format("direnni-medora: at (%.1f, %.1f, %.1f)", lf.player.x(), lf.player.y(), lf.player.z()))
	lf.test.assert_eq(tostring((lf.agent.status())), "done", "the walk to Medora (" .. tostring((lf.agent.message())) .. ")")
	lf.test.quit(0)
end)
