-- m24-tomb-gap.lua - the agent goes down through a tomb's gap to the King of Worms (M24, v0.25.3)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org).
-- Scourg Barrow's entrance hall has no way out on the mesh: the way down
-- is the second tomb on the left, whose lid swings aside over a shaft
-- narrower than the mesh's samples.  Brain runs of Princess Morgiah's
-- letter (S0000004) stopped there with "no path".  The agent now uses the
-- lid, finds the gap with rays and climbs into it.
--
-- 1. A new game (seed 1); S0000004 started and the Parchment given (S.05).
-- 2. Into Scourg Barrow; the agent walks to the King of Worms.
-- 3. He is clicked: the Parchment is delivered (task S.03).
-- 4. Out again: the shaft is one way on foot; with Levitate the agent
--    walks to its landing and flies back up it, then to the exit.
-- Quits 0 when the player stands outside.

lf.config_set("debug.god-mode", true)
lf.config_set("ai.navigation", "navmesh")

-- the King of Worms of Scourg Barrow's layout
local KING = "11378871423728628286"

lf.spawn(function()
	lf.wait(1)
	local uid = lf.quest.start("S0000004")
	lf.test.assert(uid ~= nil and uid > 0, "S0000004 started")
	lf.wait(0.5)
	lf.quest.set_task(uid, "S.05", true)
	lf.wait(1)
	if lf.world.space() ~= "exterior" then
		lf.world.exit()
		lf.wait(1)
	end
	lf.test.assert(lf.world.enter_dungeon("Scourg Barrow"), "into Scourg Barrow")
	lf.wait(2)
	lf.agent.set_timeout(400)
	lf.test.assert(lf.agent.go_to(29.6, 11.4, -31.0, 2.0), "a walk to the King of Worms (" ..
	               tostring((lf.agent.message())) .. ")")
	lf.log(string.format("tomb-gap: at (%.1f, %.1f, %.1f)", lf.player.x(), lf.player.y(), lf.player.z()))
	lf.test.assert(lf.npc.click(KING), "the King of Worms clicked")
	lf.wait(2)
	lf.test.assert(lf.quest.task(uid, "S.03"), "the Parchment delivered")
	lf.magic.learn(4)
	lf.agent.set_flight(true)
	lf.agent.set_timeout(600)
	lf.agent.exit()
	local t = 0
	while lf.agent.busy() and t < 650 do
		lf.wait(1)
		t = t + 1
	end
	lf.test.assert_eq(lf.world.space(), "exterior", "out of Scourg Barrow (" .. tostring((lf.agent.message())) .. ")")
	lf.test.quit(0)
end)
