-- endings.lua - the endings certification (cert-endings-*.lua)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Loaded with `local endings = require("lib.endings")` by the
-- cert-endings-*.lua scripts.  Not a certification itself.  Each script
-- certifies its ending (endings.run({ "blades" })), so `make
-- test-certify` plays the seven endings at once in separate processes
-- instead of one after the other in one process.
--
-- The final choice is S0000008's: the player carries the Mantella
-- (I.01) and gives it to one of seven recipients by speaking to them
-- (its tasks S.30 .. S.36 and S.48 set the recipient's global quest
-- variable); speaking to Nulfaga afterwards (S.40, S.42) starts
-- S0000016, which takes the player to the Mantellan Crux.  Finishing the
-- Crux (its last action sets global 36) brings the player back to
-- Shedungent, plays the Crux's cinematic (ANIM0003.VID) and the
-- ending's own, and sets the ending's global variable; the main quest
-- completes (game-completed, lf.mainquest.ending()/completed()).
--
-- 1. The story: cert-mainquest.lua's walk (lib/mainquest.lua) from a new
--    game up to Lysandus' revenge (S0000015), which starts S0000008.
-- 2. The final choice: S0000008 played until the player carries the
--    Mantella out of Castle Daggerfall (its task S.07), then saved in
--    the slot "cert-final-choice".
-- 3. For each of the script's recipients: the save is loaded, the Mantella given (the
--    recipient met where S0000008 put them, or visited at court),
--    Nulfaga visited, the Crux finished, and the script checks the
--    recipient's global variable, the cinematics played (video 3 and the
--    ending's), the ending's global variable, lf.mainquest.ending() and
--    completed(), and the recorder's "completed:" line.
--
-- Fights use debug.god-mode.  The Crux's lever search runs in
-- cert-mainquest.lua only (lib/crux.lua, crux.lever_search): here it
-- would replay the same orders to the same result
-- at the cost of minutes per crossing.

local cert = require("lib.cert")
local mq = require("lib.mainquest")
local crux = require("lib.crux")

local endings = {}

local SLOT = "cert-final-choice"

-- the recipients: how the Mantella is given (a person of S0000008 met
-- where the quest put them, or an individual visited at court), the
-- recipient global S0000008 sets, the ending (LfEnding nick), its global
-- variable and its video (S0000016)
endings.ENDINGS = {
	{ give = { "meet", "P.00" }, global = 8, ending = "blades", ending_global = 18, video = 10 },
	{ give = { "meet", "P.05" }, global = 6, ending = "underking", ending_global = 16, video = 15,
	  -- the Underking's agent comes to a temple some days after the choice
	  -- is offered (S.16 starts timer S.20, whose task places P.05)
	  wait = { "task", "S.20", 8 } },
	{ give = { "visit", 364 }, global = 1, ending = "daggerfall", ending_global = 11, video = 14 },
	{ give = { "visit", 380 }, global = 4, ending = "sentinel", ending_global = 14, video = 9 },
	{ give = { "visit", 390 }, global = 7, ending = "wayrest", ending_global = 17, video = 7 },
	{ give = { "visit", 357 }, global = 3, ending = "orsinium", ending_global = 13, video = 8 },
	{ give = { "visit", 305 }, global = 2, ending = "king-of-worms", ending_global = 12, video = 6 },
}

-- plays the walk, the final choice and its save, then from the save
-- each ending of @names in turn (LfEnding nicks of endings.ENDINGS)
function endings.run(names)
	local chosen = {}
	for _, name in ipairs(names) do
		local found = nil
		for _, e in ipairs(endings.ENDINGS) do
			if e.ending == name then
				found = e
			end
		end
		assert(found ~= nil, "endings.run: no ending " .. tostring(name))
		chosen[#chosen + 1] = found
	end

	lf.config_set("debug.god-mode", true)
	lf.test.quest_watch()
	crux.lever_search = false

	-- the walk's chapters up to S0000015 (which starts S0000008)
	local last = nil
	for i, chapter in ipairs(mq.WALK) do
		if chapter[1] == "S0000015" then
			last = i
		end
	end
	local steps = mq.steps({ ["until"] = last, ending = false })

	local function add(step)
		steps[#steps + 1] = step
	end

	-- 2. the final choice
	add({ "the-final-choice", mq.book("S0000008", {
		{ "started" }, { "task", "S.00", 15 }, { "meet", "P.00" }, { "task", "S.02" },
		{ "take", "I.01" }, { "leave" }, { "task", "S.07" },
	}), 20000 })
	add({ "save-the-choice", function()
		lf.test.assert(lf.quest.has_item(cert.uid("S0000008"), "I.01"), "the player carries the Mantella")
		cert.save(SLOT)
		-- from here on the player keeps the Mantella: S0000008's
		-- foes (F.00, placed at S.07) ask for it when injured (S.22,
		-- message 1040), and a yes hands it to them and sets global 1
		-- (S.28 -> S.31), Daggerfall's recipient, whatever the ending
		-- played; the choice belongs to the recipient met below
		cert.answers({ S0000008 = 1 })
		return true
	end })

	-- 3. the endings from the save
	for _, e in ipairs(chosen) do
		local cinematics_before = nil
		local name = e.ending
		local book = {}
		if e.wait ~= nil then
			book[#book + 1] = e.wait
		end
		book[#book + 1] = e.give
		book[#book + 1] = { "global", e.global }
		book[#book + 1] = { "task", "S.41" }
		book[#book + 1] = { "visit", 303 }
		book[#book + 1] = { "ended" }
		book[#book + 1] = { "next", "S0000016" }

		add({ name .. "-load", function()
			cert.load(SLOT)
			lf.test.assert_eq(lf.quest.status((cert.uid("S0000008"))), "active", "S0000008 waits for the choice")
			lf.test.assert_eq(lf.mainquest.ending(), "none", "no ending yet")
			cinematics_before = lf.test.cinematics()
			return true
		end })
		add({ name .. "-the-choice", mq.book("S0000008", book), 20000 })
		add({ name .. "-the-crux", mq.book("S0000016", {
			{ "started" }, { "cross-crux", 36 }, { "task", "S.17" },
		}), 60000 })
		add({ name .. "-the-ending", function()
			if not lf.mainquest.completed() then
				return false
			end
			local fresh = string.sub(lf.test.cinematics(), #cinematics_before + 1)
			lf.log(name, "cinematics:", fresh, "ending:", lf.mainquest.ending())
			lf.test.assert(string.find(fresh, string.format("ANIM%04d.VID", 3), 1, true) ~= nil,
			               name .. ": the Crux's cinematic played")
			lf.test.assert(string.find(fresh, string.format("ANIM0003.VID,ANIM%04d.VID", e.video), 1, true) ~= nil,
			               name .. ": the ending's cinematic played after the Crux's")
			lf.test.assert_eq(lf.mainquest.ending(), name, "the ending is " .. name)
			lf.test.assert(lf.quest.global(e.ending_global), "the ending's global variable is set")
			lf.test.assert_eq(lf.mainquest.global(name), e.ending_global, "the ending's global variable")
			lf.test.assert(string.find(lf.test.quest_log(), "completed:" .. name, 1, true) ~= nil,
			               "game-completed fired for " .. name)
			return true
		end, 3000 })
	end

	cert.run(steps)
end

return endings
