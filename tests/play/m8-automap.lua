-- m8-automap.lua - the M8 automap lane in the game, headless
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Added by the M6 contract once the session owns the automap.  The
-- quick start in Privateer's Hold: the automap has the Hold's space and
-- reveals what the player sees within a few ticks (it scans at 5 Hz);
-- a note is added at the player and edited; a quicksave and a
-- quickload keep the revealed count and the note; reveal_all() reveals
-- every segment; the script quits 0.

local WAIT_LIMIT = 600

local state = "start"
local since = lf.test.ticks()
local revealed = 0
local note = 0

local function enter(next_state)
	state = next_state
	since = lf.test.ticks()
end

function tick(ev)
	lf.test.assert(lf.test.ticks() - since < WAIT_LIMIT, "step " .. state .. " in time")
	if state == "start" then
		lf.test.assert(lf.automap.space() ~= nil, "a space inside the Hold")
		lf.test.assert(lf.automap.segments() > 0, "the Hold has segments")
		if lf.automap.revealed() == 0 then
			return
		end
		revealed = lf.automap.revealed()
		note = lf.automap.add_note("start")
		lf.test.assert(note > 0, "a note")
		lf.test.assert(lf.automap.edit_note(note, "the start"), "the note edits")
		lf.save.quicksave()
		enter("saved")
	elseif state == "saved" then
		lf.save.quickload()
		enter("loaded")
	elseif state == "loaded" then
		lf.test.assert(lf.automap.revealed() >= revealed, "the save kept the reveal")
		lf.test.assert(string.find(lf.automap.notes(), "the start", 1, true) ~= nil,
		               "the save kept the note")
		lf.automap.reveal_all()
		lf.test.assert_eq(lf.automap.revealed(), lf.automap.segments(), "everything revealed")
		lf.test.quit(0)
	end
end

lf.on("post-update", "tick")
