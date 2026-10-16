-- cert-endings.lua - certification: the seven endings
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-certify` (docs/testing/certification.org).
--
-- The final choice is S0000008's: the player carries the Mantella
-- (I.01) and gives it to one of seven recipients by speaking to them
-- (its tasks S.30 .. S.36 and S.48 set the recipient's global quest
-- variable); S0000008 then starts S0000016, which takes the player to
-- the Mantellan Crux, plays the cinematic of the ending (video 3, then
-- the ending's own) and sets the ending's global variable; the main
-- quest completes (game-completed, lf.mainquest.ending()/completed()).
--
-- 1. The final choice: S0000008 played until the player carries the
--    Mantella and has left the Crux (its task S.07), then saved in the
--    slot "cert-final-choice".  The walk of the main quest to S0000008
--    is cert-mainquest.lua's; here S0000008 is started by name.
-- 2. For each recipient: the save is loaded, the Mantella given (the
--    recipient met through the harness, or visited at court), and the
--    script checks the recipient's global variable, S0000016 starting,
--    the cinematics played (video 3 and the ending's video), the
--    ending's global variable, lf.mainquest.ending() and completed(),
--    and the recorder's "completed:" line.
--
-- Whatever the engine cannot do yet is a blocker (logged, then stepped
-- around with an explicit shortcut so the rest is still checked: a task
-- or global set by hand, a quest started by name); the run then fails
-- with status 2.  Fights use debug.god-mode.

local cert = require("lib.cert")
local mq = require("lib.mainquest")

lf.config_set("debug.god-mode", true)
lf.test.quest_watch()

local SLOT = "cert-final-choice"

-- the recipients: their person in S0000008, their faction (individuals
-- are visited at court), the recipient global S0000008 sets, the ending
-- (LfEnding nick), its global variable and its video (S0000016)
local ENDINGS = {
	{ person = "P.00", global = 8, ending = "blades",        ending_global = 18, video = 10 },
	{ person = "P.05", global = 6, ending = "underking",     ending_global = 16, video = 15,
	  -- the Underking's agent comes to a temple some days after the choice
	  -- is offered (S.16 starts timer S.20, whose task places P.05)
	  wait = "S.20" },
	{ person = "P.01", faction = 364, global = 1, ending = "daggerfall", ending_global = 11, video = 14 },
	{ person = "P.03", faction = 380, global = 4, ending = "sentinel",   ending_global = 14, video = 9 },
	{ person = "P.02", faction = 390, global = 7, ending = "wayrest",    ending_global = 17, video = 7 },
	{ person = "P.04", faction = 357, global = 3, ending = "orsinium",   ending_global = 13, video = 8 },
	{ person = "P.06", faction = 305, global = 2, ending = "king-of-worms", ending_global = 12, video = 6 },
}

local s8 = nil

-- waits (six hours at a time) for a task of S0000008, up to @days
local function wait_task(task, days)
	local waited = 0
	return function()
		if lf.quest.task(s8, task) then
			return true
		end
		waited = waited + 1
		if waited > days * 4 then
			cert.blocker("S0000008's task " .. task .. " was not set within " .. days .. " days")
			cert.describe("S0000008")
			-- explicit shortcut: the task the play could not reach
			lf.quest.set_task(s8, task, true)
			return true
		end
		lf.world.advance_to_hour((math.floor(lf.world.hour()) + 6) % 24)
		return false
	end
end

-- a harness action that must work, else a blocker and @shortcut()
local function act_or(action, symbol, shortcut)
	local ok, err = cert.act(action, s8, symbol)
	if not ok then
		cert.blocker("S0000008: " .. action .. " " .. symbol .. ": " .. tostring(err))
		shortcut()
	end
end

local steps = {
	-- 1. the final choice
	{ "reach-s0000008", function()
		cert.blocker("the walk of the main quest does not reach S0000008 " ..
		             "(cert-mainquest.lua's blockers); it is started by name")
		-- explicit shortcut: S0000015 starts S0000008 in the story
		lf.quest.start("S0000008")
		return true
	end },
	{ "s0000008-runs", function()
		s8 = cert.uid("S0000008")
		return s8 ~= nil and lf.quest.status(s8) == "active"
	end, 300 },
	{ "brisienna-waits", wait_task("S.00", 15), 2000 },
	{ "brisienna-asks", function()
		-- in town by day for her letter's courier, then to her tavern
		act_or("meet", "P.00", function() lf.quest.set_task(s8, "S.01", true) end)
		return true
	end },
	{ "the-mantella-placed", wait_task("S.02", 1), 300 },
	{ "take-the-mantella", function()
		act_or("take", "I.01", function() lf.quest.set_task(s8, "S.04", true) end)
		return true
	end },
	{ "the-mantella-taken", (function()
		local waited = 0
		return function()
			if lf.quest.task(s8, "S.04") then
				return true
			end
			waited = waited + 1
			if waited > 60 then
				cert.blocker("S0000008's S.04 (clicked item I.01) was not set by taking the " ..
				             "Mantella from its container: taking a quest item does not count as " ..
				             "clicking it")
				-- explicit shortcut: the click on the Mantella
				lf.quest.set_task(s8, "S.04", true)
				return true
			end
			return false
		end
	end)(), 300 },
	{ "leave-the-crux", function()
		mq.travel_to("Daggerfall", "Daggerfall")
		return true
	end },
	{ "the-choice-ready", wait_task("S.07", 2), 600 },
	{ "save-the-choice", function()
		lf.test.assert(lf.quest.has_item(s8, "I.01") or #cert.blockers > 0,
		               "the player carries the Mantella")
		cert.save(SLOT)
		return true
	end },
}

-- 2. each ending from the save
for _, e in ipairs(ENDINGS) do
	local s16 = nil
	local cinematics_before = nil
	local name = e.ending
	steps[#steps + 1] = { name .. "-load", function()
		cert.load(SLOT)
		s8 = cert.uid("S0000008")
		lf.test.assert(s8 ~= nil and lf.quest.status(s8) == "active", "S0000008 waits for the choice")
		lf.test.assert_eq(lf.mainquest.ending(), "none", "no ending yet")
		cinematics_before = lf.test.cinematics()
		return true
	end }
	if e.wait ~= nil then
		steps[#steps + 1] = { name .. "-wait-for-" .. e.wait, (function()
			local waiter = nil
			return function()
				waiter = waiter or wait_task(e.wait, 8)
				return waiter()
			end
		end)(), 2000 }
	end
	steps[#steps + 1] = { name .. "-give-the-mantella", function()
		local ok, err
		if e.faction ~= nil then
			ok, err = pcall(mq.visit, e.faction)
			if ok and err ~= true then
				ok, err = false, "the visit at court found nobody to speak to"
			end
		else
			ok, err = cert.act("meet", s8, e.person)
		end
		if not ok then
			cert.blocker(name .. ": giving the Mantella to " .. e.person .. ": " .. tostring(err))
		end
		return true
	end }
	steps[#steps + 1] = { name .. "-recipient-chosen", (function()
		local waited = 0
		return function()
			if lf.quest.global(e.global) then
				return true
			end
			waited = waited + 1
			if waited < 60 then
				return false
			end
			cert.blocker(name .. ": the recipient's global variable " .. e.global ..
			             " was not set by giving " .. e.person .. " the Mantella")
			-- explicit shortcut: the recipient's choice
			lf.quest.set_global(e.global, true)
			return true
		end
	end)(), 300 }
	steps[#steps + 1] = { name .. "-s0000016-starts", (function()
		local waited = 0
		return function()
			local u, status = cert.uid("S0000016")
			if u ~= nil and status == "active" then
				s16 = u
				return true
			end
			waited = waited + 1
			if waited == 60 then
				cert.blocker(name .. ": S0000016 did not start after the choice (S0000008's " ..
				             "S.42 waits for S.40, speaking to Nulfaga, faction 303, whose " ..
				             "home the harness cannot find)")
				-- explicit shortcut: what S.42 does (setting S.40 by hand is
				-- undone by S.41's "clear task" on the next tick)
				lf.quest.start("S0000016")
				lf.quest.stop(s8)
			end
			return false
		end
	end)(), 600 }
	steps[#steps + 1] = { name .. "-the-ending-plays", (function()
		local waited = 0
		return function()
			if lf.quest.global(e.ending_global) and lf.mainquest.completed() then
				return true
			end
			waited = waited + 1
			if waited == 120 and not lf.quest.global(36) then
				cert.blocker(name .. ": S0000016 waits for global 36 (set by S0000009 " ..
				             "in the story)")
				-- explicit shortcut: the story's earlier global
				lf.quest.set_global(36, true)
			end
			if waited % 30 == 0 then
				-- the Crux's minute (S.17) passes
				lf.world.advance_to_hour((math.floor(lf.world.hour()) + 1) % 24)
			end
			if waited > 900 then
				if not lf.quest.global(e.ending_global) then
					cert.blocker(name .. ": S0000016 did not set the ending's global " ..
					             e.ending_global)
				end
				if not lf.mainquest.completed() then
					cert.blocker(name .. ": the main quest did not complete " ..
					             "(game-completed never fired; ending: " ..
					             lf.mainquest.ending() .. ")")
				end
				cert.describe("S0000016")
				return true
			end
			return false
		end
	end)(), 2000 }
	steps[#steps + 1] = { name .. "-checked", function()
		local played = lf.test.cinematics()
		local fresh = string.sub(played, #cinematics_before + 1)
		lf.log(name, "cinematics:", fresh, "ending:", lf.mainquest.ending())
		local want3 = string.format("ANIM%04d.VID", 3)
		local want = string.format("ANIM%04d.VID", e.video)
		if not string.find(fresh, want3, 1, true) then
			cert.blocker(name .. ": the Crux's cinematic " .. want3 .. " did not play")
		end
		if not string.find(fresh, want, 1, true) then
			cert.blocker(name .. ": the ending's cinematic " .. want .. " did not play")
		end
		if lf.mainquest.completed() then
			lf.test.assert_eq(lf.mainquest.ending(), name, "the ending is " .. name)
			lf.test.assert_eq(lf.mainquest.global(name), e.ending_global,
			                  "the ending's global variable")
			lf.test.assert(string.find(lf.test.quest_log(), "completed:" .. name, 1, true) ~= nil,
			               "game-completed fired for " .. name)
		end
		return true
	end }
end

cert.run(steps)
