-- m13-hunts.lua - a prey hunted from the board to its death (M13, U13.3)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org),
-- headless with --fixed-dt 0.0166.  With hunts on (the board readable
-- anywhere):
--
-- 1. out of the starting dungeon the board offers prey at the player's
--    location; one is accepted at normal difficulty (hunt-started, the
--    tracker);
-- 2. the signs: each next sign's position is read from the mark and found
--    there (the rumour once a day), until the lair is revealed;
-- 3. the prey stands (the stand), is killed, and the hunt ends slain:
--    hunt-ended, the marks paid, the record and the board's vendor.
--    Then a second prey is accepted at nightmare difficulty and
--    abandoned.  Quits 0.

local here = string.match(debug.getinfo(1, "S").source, "^@(.*)/[^/]*$") or "tests/play"
package.path = here .. "/../certify/?.lua;" .. package.path
local cert = require("lib.cert")

lf.config_set("hunts.enabled", true)
lf.config_set("hunts.board-anywhere", true)
lf.config_set("hunts.ambush", false)
lf.config_set("hunts.torment", false)
lf.config_set("debug.god-mode", true)

started, ended = 0, 0
local outcome = nil
function on_started(event) started = started + 1 end
function on_ended(event)
	ended = ended + 1
	outcome = event:get("outcome")
end
lf.on("hunt-started", "on_started")
lf.on("hunt-ended", "on_ended")

local prey, marks = nil, nil

cert.run({
	{ "outside", function()
		if lf.world.space() ~= "exterior" then
			lf.world.exit()
			return false
		end
		return true
	end, 600 },

	{ "board", function()
		lf.test.assert(lf.hunts.available(), "the board is readable (board-anywhere)")
		local board = lf.hunts.board()
		lf.test.assert(board ~= nil and board ~= "", "the board offers prey")
		lf.log("board: " .. board)
		lf.test.assert(not lf.hunts.active(), "no hunt yet")
		marks = lf.hunts.currency()
		return true
	end, 10 },

	{ "accept", function()
		prey = lf.hunts.accept(0, "normal")
		lf.test.assert(prey ~= nil and prey ~= "", "a prey is named")
		lf.test.assert(lf.hunts.active(), "the hunt is under way")
		lf.test.assert_eq(started, 1, "hunt-started was emitted")
		lf.test.assert(lf.hunts.get("needed") >= 1, "signs to find")
		lf.test.assert(lf.hunts.tracker() ~= "", "the tracker has lines")
		lf.log("hunting " .. prey .. ": " .. lf.hunts.get("needed") .. " signs")
		return true
	end, 10 },

	{ "signs", function()
		-- each sign's world position is read from the mark and found there
		local n = 0
		while lf.hunts.get("revealed") ~= true and lf.hunts.get("revealed") ~= 1 and n < 20 do
			local wx, wz = lf.hunts.mark("x"), lf.hunts.mark("z")
			lf.test.assert(wx ~= nil and wz ~= nil, "the mark names a place")
			lf.test.assert(lf.hunts.find(wx, wz), "a sign lay there")
			n = n + 1
		end
		lf.test.assert(n >= 1, "at least one sign was found")
		lf.test.assert(lf.hunts.sign(0) ~= nil, "the first sign has a kind")
		lf.log("signs found: " .. n .. ", first: " .. tostring(lf.hunts.sign(0)))
		return true
	end, 10 },

	{ "stand", function()
		local id = lf.hunts.stand(6)
		lf.test.assert(id ~= nil, "the prey stands")
		lf.test.assert(not lf.entity.is_dead(id), "alive")
		lf.test.assert_eq(lf.entity.name(id), prey, "named as offered")
		lf.entity.kill(id)
		return true
	end, 10 },

	{ "slain", function()
		if ended < 1 then
			return false
		end
		lf.test.assert_eq(outcome, "slain", "the hunt ended slain")
		lf.test.assert(not lf.hunts.active(), "no hunt now")
		lf.test.assert_eq(lf.hunts.completed("normal"), 1, "the record counts it")
		lf.test.assert(lf.hunts.currency() > marks, "marks were paid")
		return true
	end, 600 },

	{ "nightmare", function()
		local second = lf.hunts.accept(1, "nightmare")
		lf.test.assert(second ~= nil, "a prey at nightmare")
		lf.test.assert(lf.hunts.abandon(), "abandoned")
		lf.test.assert(not lf.hunts.active(), "no hunt")
		return true
	end, 10 },

	{ "abandoned", function()
		if ended < 2 then
			return false
		end
		lf.test.assert_eq(outcome, "abandoned", "the second hunt was abandoned")
		return true
	end, 600 },
})
