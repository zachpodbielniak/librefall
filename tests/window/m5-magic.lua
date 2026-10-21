-- m5-magic.lua - milestone 5 magic as the player sees it: the cast
-- animation, a missile with its trail, the HUD's active effect icons, the
-- spellbook, the effect choice window and the crafting stations
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (see tests/window/README.org) from inside the
-- screenshot directory as
--   librefall --no-sound --no-yaml-config --no-c-config --no-mods --seed 1 \
--             --new-game --quick-start \
--             --saves-dir DIR --script tests/window/m5-magic.lua
--
-- Each step acts, waits, writes a PNG (lf.test.screenshot) and checks
-- the state.  What to look for in the PNGs (docs/combat/spells.org,
-- docs/ui/magic-windows.org): the fire hands (FIRE CIF) mid-cast; the
-- fireball billboard in flight with its particle trail and its light on
-- the walls; Light's icon in the HUD's top row; the spellbook listing the
-- spells with their costs; the Recall choice ("Anchor" / "Teleport"); the
-- spellmaker, the potion maker and the item maker over the world.
--
-- The quick start's message boxes (the tutorial's question) are closed
-- as they open: they cover the view and hold the game.
--
-- Advances from draw-hud (once per drawn frame), as m3-windows.lua.

-- drawn frames a step may wait for its screenshot or condition
local SHOT_LIMIT = 600
local WAIT_LIMIT = 6000

-- the user's SPELLS.STD ids
local SPELL_LIGHT = 5
local SPELL_FIREBALL = 14
local SPELL_RECALL = 94

lf.test.assert_eq(lf.world.space(), "dungeon", "a new game starts inside the dungeon")
lf.config_set("debug.god-mode", true)
lf.config_set("debug.unlimited-magicka", true)
lf.config_set("debug.spellmaker-anywhere", true)
for _, id in ipairs({ SPELL_LIGHT, SPELL_FIREBALL, SPELL_RECALL }) do
	lf.test.assert(lf.magic.learn(id) >= 0, "spell " .. id .. " is learnt")
end
-- nothing interferes with the shots
for i = 0, lf.entity.count() - 1 do
	local id = lf.entity.id(i)
	if id ~= lf.entity.player() and not lf.entity.is_dead(id) then
		lf.entity.kill(id)
	end
end

local steps = {
	{ name = "01-light-icon", wait = 30,
	  act = function()
		lf.test.assert(lf.magic.cast("Light"), "Light is cast")
	  end,
	  check = function()
		lf.test.assert(lf.magic.has_effect("Light"), "Light runs")
	  end },
	{ name = "02-fireball-hands", wait = 3,
	  act = function()
		lf.player.look(lf.player.yaw(), 0)
		lf.test.assert(lf.magic.cast("Fireball", true), "Fireball is cast with the animation")
	  end,
	  check = function()
		lf.test.assert(lf.magic.casting() or lf.magic.missiles() > 0, "the cast is under way")
	  end },
	{ name = "03-fireball-flight", wait = 1,
	  after = function()
		return lf.magic.missiles() > 0 and not lf.magic.missile_impacted(0)
	  end,
	  check = function()
		lf.test.assert(lf.magic.missiles() > 0, "the missile flies")
	  end },
	{ name = "04-spellbook", wait = 10,
	  act = function()
		lf.test.assert_eq(lf.ui.open("spellbook"), true, "the spellbook opens")
	  end,
	  check = function()
		lf.test.assert(lf.ui.is_open("spellbook"), "the spellbook is shown")
		lf.ui.close("spellbook")
	  end },
	{ name = "05-recall-choice", wait = 10,
	  act = function()
		lf.test.assert(lf.magic.cast("Recall"), "Recall is cast")
	  end,
	  after = function()
		return lf.ui.is_open("effect-choice")
	  end,
	  check = function()
		lf.test.assert_eq(lf.magic.choice_key(), "Teleport-Effect", "Recall asks")
		lf.test.assert(lf.ui.click("EffectChoiceWindowPickerRow0"), "the anchor is chosen")
		lf.test.assert(not lf.ui.is_open("effect-choice"), "the answer closes the window")
		lf.test.assert_eq(lf.magic.choice_key(), nil, "the choice is answered")
	  end },
	{ name = "06-spellmaker", wait = 10,
	  act = function()
		lf.test.assert_eq(lf.ui.open("spellmaker"), true, "the spellmaker opens")
	  end,
	  check = function()
		lf.ui.close("spellmaker")
	  end },
	{ name = "07-potion-maker", wait = 10,
	  act = function()
		lf.test.assert_eq(lf.ui.open("potion-maker"), true, "the potion maker opens")
	  end,
	  check = function()
		lf.ui.close("potion-maker")
	  end },
	{ name = "08-item-maker", wait = 10,
	  act = function()
		lf.test.assert_eq(lf.ui.open("item-maker"), true, "the item maker opens")
	  end,
	  check = function()
		lf.ui.close("item-maker")
		lf.test.assert(not lf.ui.any_open(), "no window left open")
	  end },
}

-- closes the quest message boxes the quick start's quests open (the
-- tutorial's question, letters): none may cover a shot, and while one is
-- open the game (its clock, its lighting) holds
local function dismiss_messages()
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end

local index = 1
local phase = "act"
local frames = 0

function frame(event)
	local step = steps[index]
	if step == nil then
		return
	end
	frames = frames + 1
	if lf.ui.is_open("message-box") then
		dismiss_messages()
		if phase == "wait" then
			frames = 0
		end
	end
	if phase == "act" then
		lf.log("step", step.name)
		if step.act then
			step.act()
		end
		phase = "after"
		frames = 0
	elseif phase == "after" then
		if step.after and not step.after() then
			lf.test.assert(frames < WAIT_LIMIT, step.name .. ": its condition is met")
			return
		end
		phase = "wait"
		frames = 0
	elseif phase == "wait" then
		if frames >= step.wait then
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
			frames = 0
			if index > #steps then
				lf.log("all", #steps, "screenshots taken")
				lf.test.quit(0)
			end
		else
			lf.test.assert(frames < SHOT_LIMIT, step.name .. ": the screenshot is written")
		end
	end
end

lf.on("draw-hud", "frame")
