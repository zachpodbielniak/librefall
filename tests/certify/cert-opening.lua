-- cert-opening.lua - certification: the opening of the game
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-certify` (docs/testing/certification.org):
--   librefall --no-window --no-yaml-config --no-c-config --no-mods \
--             --new-game --seed 1 --fixed-dt 0.0166 --frames N \
--             --saves-dir DIR --script tests/certify/cert-opening.lua
--
-- 1. The whole classic character creation, scripted (a Breton
--    questionnaire class), then the new game it starts: the character
--    stands in Privateer's Hold and the start quests _TUTOR__ and
--    _BRISIEN run.
-- 2. In the Hold, _BRISIEN sees the player at its fixed place (its
--    "pc at" task) and starts the main quest's watchers S0000977 and
--    S0000999.
-- 3. Out through the Hold's exit door (the real ray cast): the island's
--    exterior at map pixel 109,158.
-- 4. Fast travel to the city of Daggerfall (lf.travel.go_to, the travel
--    map's trip): the player arrives outside the city.
-- 5. Time passes (waiting) until the letter from Lady Brisienna arrives:
--    _BRISIEN's first timer fires, the letter is in the inventory, its
--    message showed, and Brisienna waits in the tavern the quest chose.
-- 6. The player reads the letter (the inventory's use mode): its "used"
--    message shows.
-- 7. The player goes to the tavern and talks to Brisienna
--    (lf.test.quest_goto / quest_meet): her "clicked" task runs, the
--    journal gets its step, the global variable of having met her is set.
-- Then quits 0.  Every check is an lf.test assertion.

local cert = require("lib.cert")

lf.test.quest_watch()

-- --- 1. character creation (top level, right after world-ready) ---

lf.test.watch("new-game")
local name = cert.chargen({ race = "breton", gender = "female", attribute = "endurance" })
lf.test.assert_eq(lf.test.count("new-game"), 1, "the created character's new game started")
lf.test.assert_eq(lf.world.space(), "dungeon", "the new game starts in a dungeon")
lf.test.assert_eq(lf.world.location(), "Privateer's Hold", "the start is Privateer's Hold")
lf.test.assert_eq(cert.status("_TUTOR__"), "active", "the tutorial quest runs")
lf.test.assert_eq(cert.status("_BRISIEN"), "active", "Brisienna's letter quest runs")
lf.log("created", name, "the", lf.player.class())

-- the ghosts that haunt Daggerfall by night (S0000977) and anything met
-- on the way may fight the player: certification allows debug.god-mode
-- for combat, so a fight never ends the run
lf.config_set("debug.god-mode", true)

local brisien = cert.uid("_BRISIEN")
local letter = nil
local before_letter = nil

cert.run({
	-- 2. _BRISIEN notices the Hold and starts the watchers
	{ "brisien-at-the-hold", function()
		if not lf.test.quest_task_seen("_BRISIEN", "S.05") then
			return false
		end
		lf.test.assert(cert.status("S0000977") ~= nil, "S0000977 started")
		lf.test.assert(cert.status("S0000999") ~= nil, "S0000999 started")
		return true
	end, 600 },

	-- 3. out of the Hold through its door
	{ "exit-the-hold", function()
		local door = lf.world.nearest("static-door")
		lf.test.assert(door ~= nil, "the Hold's exit door")
		lf.player.approach(door)
		lf.test.assert_eq(lf.player.activate(), "exited", "the exit door lets the player out")
		lf.test.assert_eq(lf.world.space(), "exterior", "outside")
		lf.test.assert_eq(lf.world.map_x(), 109, "the island, map pixel x")
		lf.test.assert_eq(lf.world.map_y(), 158, "the island, map pixel y")
		return true
	end },

	-- 4. fast travel to the city of Daggerfall
	{ "travel-to-daggerfall", function()
		lf.test.assert(lf.travel.can_travel(), "the travel map opens outside")
		local interrupted = lf.travel.go_to("Daggerfall", "Daggerfall")
		lf.test.assert(not interrupted, "the trip was not interrupted")
		lf.test.assert_eq(lf.world.space(), "exterior", "arrived outside")
		lf.test.assert_eq(lf.world.location(), "Daggerfall", "in the city of Daggerfall")
		lf.test.assert_eq(lf.world.region(), "Daggerfall", "in the region of Daggerfall")
		before_letter = cert.items()
		return true
	end },

	-- 5. waiting for the letter: _BRISIEN's timer (one to two weeks), then
	--    the courier, who finds the player in a town by day (7:00 to
	--    18:00) after a random while
	{ "wait-for-the-timer", (function()
		local skip = cert.skip_hours(24 * 15)
		return function()
			if lf.test.quest_task_seen("_BRISIEN", "S.00") then
				return true
			end
			lf.test.assert(not skip(), "the letter's timer fires within fifteen days")
			return false
		end
	end)(), 200 },
	{ "wait-for-the-courier", function()
		if lf.quest.has_item(brisien, "I.00") then
			return true
		end
		local hour = lf.world.hour()
		if hour < 8 or hour >= 17 then
			lf.world.advance_to_hour(9)
		end
		return false
	end, 6000 },

	{ "the-letter-arrived", function()
		lf.test.assert(lf.test.quest_message_seen("_BRISIEN", 1026), "the letter's message")
		for uid, item_name in pairs(cert.items()) do
			-- an archer's arrows that hit the player land in the inventory
			-- too (DFU's BowDamage port): only a non-arrow stack is the letter
			if before_letter[uid] == nil and string.find(item_name, "Arrow", 1, true) == nil then
				letter = uid
				lf.log("the letter:", item_name, uid)
			end
		end
		lf.test.assert(letter ~= nil, "a new item in the inventory")
		lf.test.assert(lf.quest.site(brisien, "dirtypit") ~= nil, "Brisienna's tavern is bound")
		cert.describe("_BRISIEN")
		return true
	end },

	-- 6. reading it
	{ "read-the-letter", function()
		lf.test.assert(lf.quest.use_item(letter), "the letter is a quest item and is read")
		return true
	end },
	{ "the-letter-read", function()
		return lf.test.quest_message_seen("_BRISIEN", 1020)
	end, 120 },

	-- 7. meeting Brisienna in her tavern
	{ "go-to-the-tavern", function()
		lf.world.advance_to_hour(18)
		lf.test.assert(lf.test.quest_goto(brisien, "dirtypit"), "to Brisienna's tavern")
		lf.test.assert_eq(lf.world.space(), "interior", "inside the tavern")
		return true
	end },
	{ "meet-brisienna", function()
		lf.test.assert(lf.test.quest_meet(brisien, "P.00"), "Brisienna is clicked")
		return true
	end },
	{ "brisienna-talked", function()
		if not lf.test.quest_task_seen("_BRISIEN", "S.03") then
			return false
		end
		lf.test.assert(lf.test.quest_message_seen("_BRISIEN", 1015), "she speaks")
		lf.test.assert(lf.quest.global(31), "the global variable of having met her")
		lf.test.assert(string.find(lf.quest.log(), brisien .. ":_BRISIEN:1", 1, true) ~= nil,
		               "the journal has her step")
		lf.test.assert(not lf.player.dead(), "the player is alive")
		lf.log("quests:", lf.quest.list())
		lf.log("journal:", lf.quest.log())
		lf.log("recorder:\n" .. lf.test.quest_log())
		return true
	end, 120 },
})
