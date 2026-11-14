-- m24-reachable-quest-item.lua - a quest's item in a dungeon lies where the player can walk (M24, v0.25.3)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org).
-- The Underking's agent (S0000010) sends the player for an item in Castle
-- Llugwych; with seed 1 the marker Daggerfall picks lies behind a door
-- held by magic (lock 20: an Open spell of level 20), and brain runs
-- stopped there.  enhancements.reachable-quest-items (on by default)
-- puts the item at the first marker the player can walk to.
--
-- 1. A new game (seed 1); S0000010 started and its item placed (task S.02).
-- 2. Into Castle Llugwych: the item's container made at its marker.
-- 3. The agent walks to it from the entrance.
-- Quits 0 when the walk arrives.

lf.config_set("debug.god-mode", true)
lf.config_set("ai.navigation", "navmesh")
lf.config_set("quests.guidance", "exact")

lf.spawn(function()
	lf.wait(1)
	local uid = lf.quest.start("S0000010")
	lf.test.assert(uid ~= nil and uid > 0, "S0000010 started")
	lf.wait(0.5)
	lf.quest.set_task(uid, "S.02", true)
	lf.wait(1)
	if lf.world.space() ~= "exterior" then
		lf.world.exit()
		lf.wait(1)
	end
	lf.test.assert(lf.world.enter_dungeon("Castle Llugwych"), "into Castle Llugwych")
	lf.wait(2)
	-- the quest's item: the waypoint's target in the castle
	local wp = tostring((lf.guidance.waypoint(uid)))
	local step, x, y, z = string.match(wp, "^(%a+)|([%-%d%.]+),([%-%d%.]+),([%-%d%.]+)|")
	lf.test.assert(step == "target", "the waypoint points at the quest's item (" .. wp .. ")")
	x, y, z = tonumber(x), tonumber(y), tonumber(z)
	lf.log(string.format("reachable-item: at (%.1f, %.1f, %.1f)", x, y, z))
	lf.agent.set_timeout(400)
	lf.agent.goto_waypoint(uid)
	local t = 0
	while lf.agent.busy() and t < 450 do
		lf.wait(1)
		t = t + 1
	end
	lf.test.assert_eq(tostring((lf.agent.status())), "done",
	                  "a walk to the quest's item (" .. tostring((lf.agent.message())) .. ")")
	lf.test.quit(0)
end)
