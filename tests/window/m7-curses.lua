-- m7-curses.lua - the werewolf's form and the Daedra summoned window in
-- the game window (M7 acceptance)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (see tests/window/README.org).  Outside
-- Privateer's Hold the quick-start character becomes a werewolf and
-- changes into the beast: in first person the claws (WEAPON11.CIF) are
-- out at once, in third person the body is the werewolf's sprite (enemy
-- archive 264, LfPlayerBody's beast archive); changed back, the body is
-- the person again.  Then the Glenmoril Witches call Hircine: his FLC
-- and offer fill the screen, the character sheet's key (F7) does
-- nothing while the window waits for Y or N, and lf.ui.close() closes
-- the window itself (the offer is refused): the FLC is gone from the
-- next shot.  The windows hold the simulation, so the script advances
-- from draw-hud.
--
-- The refusal spawns Hircine's 3 .. 5 hostile foes 8 m and more away
-- (data/tables/daedra.yaml, refused-foes), and the window steps the
-- world by the wall clock (a frame's delta, up to a quarter second),
-- so a loaded machine simulates many seconds in the 30 frames before
-- the last shot: enough for the foes (or a wilderness encounter before)
-- to kill the level-1 quick-start character, whose death window then
-- stays open.  The run plays in god mode, so no amount of simulated
-- time decides the result, and step 06 checks the refusal's foes.  The
-- last check also closes any message box the wall clock let open before
-- it asks whether a window is left (G9: the flake's other cause).

local SHOT_LIMIT = 600

-- closes the quest message boxes the quick start's quests open
local function dismiss_messages()
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end

local steps = {
	{ name = "00-outside", wait = 120,
	  act = function()
		lf.config_set("debug.god-mode", true)
		dismiss_messages()
		lf.world.exit()
	  end },
	{ name = "01-werewolf-first-person", wait = 30,
	  act = function()
		dismiss_messages()
		lf.test.assert(lf.special.make_cursed("werewolf"), "the werewolf's curse")
		lf.test.assert(lf.special.shapechange(true), "into the beast")
		lf.set_camera_mode("first-person")
	  end,
	  check = function()
		lf.test.assert(lf.special.transformed(), "01: the beast")
		lf.test.assert(lf.player.weapon_ready(), "01: the claws are out")
	  end },
	{ name = "02-werewolf-third-person", wait = 60,
	  act = function()
		lf.set_camera_mode("third-person")
		lf.player.move(1, 0)
	  end,
	  check = function()
		lf.player.stop()
		lf.test.assert(lf.special.transformed(), "02: still the beast")
	  end },
	{ name = "03-person-third-person", wait = 30,
	  act = function()
		lf.test.assert(lf.special.shapechange(true), "back to the person")
	  end,
	  check = function()
		lf.test.assert(not lf.special.transformed(), "03: the person again")
		lf.set_camera_mode("first-person")
	  end },
	{ name = "04-hircine", wait = 30,
	  act = function()
		dismiss_messages()
		local result = "failed"
		local tries = 0
		while string.find(result, "^offered") == nil and tries < 20 do
			-- each try is paid (200000 gold at reputation 0)
			if lf.items.gold() < 200000 then
				lf.test.give_gold(200000)
			end
			result = lf.special.summon(419, 8, 22, 0)
			tries = tries + 1
		end
		lf.log("summon", result, "after", tries)
		lf.test.assert(string.find(result, "^offered") ~= nil, "Hircine offers his quest")
	  end,
	  check = function()
		lf.test.assert(lf.ui.is_open("daedra-summoned"), "04: the Daedra summoned window")
	  end },
	{ name = "05-hircine-after-f7", wait = 30,
	  act = function()
		lf.test.press_key("F7")
	  end,
	  check = function()
		lf.test.assert(lf.ui.is_open("daedra-summoned"), "05: F7 leaves the offer open")
		lf.test.assert(not lf.ui.is_open("character-sheet"), "05: no character sheet over it")
	  end },
	{ name = "06-hircine-closed", wait = 30,
	  act = function()
		before_refusal = lf.entity.count()
		lf.test.assert(lf.ui.close("daedra-summoned"), "the window closes")
	  end,
	  check = function()
		lf.test.assert(not lf.ui.is_open("daedra-summoned"), "06: closed")
		lf.test.assert(lf.entity.count() >= before_refusal + 3, "06: the refusal's foes came")
		lf.test.assert(not lf.player.dead(), "06: alive (god mode)")
		-- the quick start's quests, an encounter's notice or a level-up
		-- may have put a message box up between the shot and this check
		-- (the wall clock decides when): they are none of the Daedra
		-- window's business, so they are closed before the question
		-- "is any window left open" is asked
		dismiss_messages()
		-- name what is still open when something is (a diagnosis for a
		-- flaky run)
		if lf.ui.any_open() then
			for _, n in ipairs({ "inventory", "loot", "pause", "save", "load", "death", "character-sheet", "rest",
			                     "options", "spellbook", "spellmaker", "potion-maker",
			                     "item-maker", "use-magic-item", "effect-choice", "travel-map",
			                     "automap", "exterior-automap", "talk", "merchant-services",
			                     "trade", "guild-services", "bank", "tavern", "court",
			                     "quest-journal", "quest-offer", "message-box", "daedra-summoned",
			                     "credits", "book-reader", "transport", "player-history",
			                     "input-box", "teleport", "quest-log", "macros", "keybindings",
			                     "hud-layout", "skills", "reputation", "achievements",
			                     "mod-settings", "profiles", "mods", "tutorials", "gallery",
			                     "features", "tutorial" }) do
				if lf.ui.is_open(n) then
					lf.log("still open: " .. n)
				end
			end
		end
		lf.test.assert(not lf.ui.any_open(), "06: no window open")
	  end },
}

-- the entities of the active space before the refusal (step 06)
local before_refusal = 0

local index = 1
local phase = "act"
local frames = 0

function frame(event)
	local step = steps[index]
	if step == nil then
		return
	end
	frames = frames + 1
	if phase == "act" then
		lf.log("step", step.name)
		if step.act then
			step.act()
		end
		phase = "wait"
		frames = 0
	elseif phase == "wait" then
		-- the quick start's quests keep opening boxes: none may cover a
		-- shot (the Daedra window is no message box)
		if lf.ui.is_open("message-box") then
			dismiss_messages()
			frames = 0
		elseif frames >= step.wait then
			lf.test.screenshot(step.name .. ".png")
			phase = "shot"
			frames = 0
		end
	elseif phase == "shot" then
		if lf.test.screenshot_done() then
			if step.check then
				step.check()
			end
			index = index + 1
			phase = "act"
			if index > #steps then
				lf.test.quit(0)
			end
		else
			lf.test.assert(frames < SHOT_LIMIT, step.name .. ": the screenshot is written")
		end
	end
end

lf.on("draw-hud", "frame")
