-- m24-lysandus-tomb.lua - the agent walks Lysandus' Tomb from its entrance to the coffin (M24, v0.25.3)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org).
-- Lysandus' Tomb (Menevia) is the longest way of the main quest: a skull
-- teleporter, a pit jumped or flown across, a lift down from the far
-- side, a lift down to a lever that opens the burial chamber's secret
-- wall (LYS 55017, an open-door action on no door model: built as an
-- action door now), the lift back up, the lever behind that wall, which
-- lowers the chamber's floor, and the fall onto it beside the coffin.
-- Every brain run of S0000022 stopped at the entrance with "no path".
--
-- 1. A new game (seed 1), god mode as the brain's scenarios; Levitate
--    learned and flight on (the pit's jump links are flown).
-- 2. Into Lysandus' Tomb; the agent walks to the floor beside the coffin
--    (the mechanism planner: the teleporter, two rides, both levers).
-- 3. The coffin is clicked (set-global-var 43, LysandusSatisfied).
-- Quits 0 when the agent stood beside it and the click ran.

lf.config_set("debug.god-mode", true)
lf.config_set("ai.navigation", "navmesh")

-- the coffin of the tomb's layout
local COFFIN = "933058239687499934"

lf.spawn(function()
	lf.wait(1)
	if lf.world.space() ~= "exterior" then
		lf.world.exit()
		lf.wait(2)
	end
	lf.test.give_gold(50000)
	lf.travel.go_to("Lysandus' Tomb", "Menevia")
	lf.wait(2)
	lf.test.assert(lf.world.enter_dungeon("Lysandus' Tomb", "Menevia"), "into Lysandus' Tomb")
	lf.wait(3)
	lf.test.assert_eq(lf.world.space(), "dungeon", "in the tomb")
	lf.magic.learn(4)
	lf.agent.set_flight(true)
	lf.agent.set_timeout(3600)
	lf.agent.go_to(126.0, 0.2, -147.0, 3.0)
	local t = 0
	while lf.agent.busy() and t < 4000 do
		lf.wait(1)
		t = t + 1
	end
	lf.log(string.format("lysandus-tomb: %s %s after %d s at (%.1f,%.1f,%.1f)", tostring((lf.agent.status())),
	                     tostring((lf.agent.message())), t, lf.player.x(), lf.player.y(), lf.player.z()))
	lf.test.assert_eq(tostring((lf.agent.status())), "done", "the walk to the coffin (" .. tostring((lf.agent.message())) .. ")")
	lf.test.assert(lf.player.y() < 1.0, string.format("on the burial level (y %.2f)", lf.player.y()))
	local ok, outcome = pcall(lf.world.activate, COFFIN)
	lf.test.assert(ok and outcome == "action-triggered", "the coffin clicked (" .. tostring(outcome) .. ")")
	lf.test.quit(0)
end)
