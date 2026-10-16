-- m7-quests.lua - the M7 quest lane in the game: the new game's quests
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Added by the M6 contract once the session owns the quest machine.
-- The quick start queues _TUTOR__ and _BRISIEN (start.tutorial); the
-- session's new-game handler starts both from the user's QBN/QRC files
-- before the script loads.  The script finds both running, reads the
-- journal, starts a third quest by name through lf.quest.start
-- (quest-started fires), checks its tasks and globals answer, quick
-- saves, stops the third quest, quick loads and finds it running again
-- with the first two, then quits 0.

local WAIT_LIMIT = 600

lf.test.watch("quest-started")

local state = "start"
local since = lf.test.ticks()
local extra = nil

local function enter(next_state)
	state = next_state
	since = lf.test.ticks()
end

-- the status of the run of quest @name in lf.quest.list(), nil when absent
local function status_of(name)
	for entry in string.gmatch(lf.quest.list(), "[^,]+") do
		local uid, quest, status = string.match(entry, "^(%d+):([^:]*):(.*)$")
		if quest == name then
			return status, tonumber(uid)
		end
	end
	return nil
end

function tick(ev)
	lf.test.assert(lf.test.ticks() - since < WAIT_LIMIT, "step " .. state .. " in time")
	if state == "start" then
		lf.test.assert_eq(status_of("_TUTOR__"), "active", "_TUTOR__ runs")
		lf.test.assert_eq(status_of("_BRISIEN"), "active", "_BRISIEN runs")
		lf.test.assert(lf.quest.log() ~= nil, "a journal")
		extra = lf.quest.start("S0000999")
		lf.test.assert(extra > 0, "a third quest starts by name")
		enter("started")
	elseif state == "started" then
		if status_of("S0000999") ~= "active" then
			return
		end
		lf.test.assert(lf.test.count("quest-started") >= 1, "quest-started fired")
		lf.test.assert(lf.quest.global(0) ~= nil, "globals answer")
		lf.save.quicksave()
		lf.quest.stop(extra)
		enter("stopped")
	elseif state == "stopped" then
		if status_of("S0000999") == "active" then
			return
		end
		lf.save.quickload()
		enter("loaded")
	elseif state == "loaded" then
		lf.test.assert_eq(status_of("S0000999"), "active", "the save kept the third quest")
		lf.test.assert_eq(status_of("_TUTOR__"), "active", "and _TUTOR__")
		lf.test.assert_eq(status_of("_BRISIEN"), "active", "and _BRISIEN")
		lf.test.quit(0)
	end
end

lf.on("post-update", "tick")
