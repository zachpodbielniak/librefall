-- m14-effects.lua - weapon glow, blood decals, the shield, the handheld
-- torch and the condition bars in first person (M14, U14.5)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start
-- in Privateer's Hold, god mode, the clock still, the five effect
-- options on and the weapon readied.  One PNG per step:
--   01-weapon-bars       the plain weapon (no glow) and the condition bars
--   02-glow-destruction  potent versus: an ember red glow
--   03-glow-mysticism    vampiric: a cyan glow
--   04-glow-restoration  regenerates health: a green glow
--   05-blood             blood sprayed ahead, looking down at the floor
--   06-shield-round      a steel round shield in the off hand
--   07-shield-kite       an ebony kite shield
--   08-torch             the shield off, a torch carried: held, flickering
--   09-lantern           the torch dropped, a lantern
--   10-options-off       every effect option off again: the classic view
-- Windows hold the simulation, so the script advances from draw-hud.

local SHOT_LIMIT = 600

lf.config_set("world.time-scale", 0)
lf.config_set("debug.god-mode", true)
lf.config_set("video.weapon-glow", true)
lf.config_set("video.blood-decals", true)
lf.config_set("video.handheld-torch", true)
lf.config_set("ui.shield-widget", true)
lf.config_set("ui.weapon-widget", true)

-- LfEnchantmentType numbers
local POTENT_VS = 4
local REGENS_HEALTH = 5
local VAMPIRIC = 6

local shield = nil
local torch = nil

local steps = {
	{ name = "01-weapon-bars", wait = 30, act = function()
		lf.test.assert_eq(lf.world.space(), "dungeon", "the quick start is in the dungeon")
		lf.player.ready_weapon(true)
	end, check = function()
		lf.log("school", lf.fx.school(), "condition", lf.fx.condition())
	end },
	{ name = "02-glow-destruction", wait = 20, act = function()
		lf.test.assert(lf.fx.enchant_weapon(POTENT_VS, 0), "a readied weapon to enchant")
		lf.test.assert_eq(lf.fx.school(), "destruction", "potent versus is destruction")
	end },
	{ name = "03-glow-mysticism", wait = 20, act = function()
		lf.fx.enchant_weapon(VAMPIRIC, 0)
		lf.test.assert_eq(lf.fx.school(), "mysticism", "vampiric is mysticism")
	end },
	{ name = "04-glow-restoration", wait = 20, act = function()
		lf.fx.enchant_weapon(REGENS_HEALTH, 0)
		lf.test.assert_eq(lf.fx.school(), "restoration", "regenerates health is restoration")
	end },
	{ name = "05-blood", wait = 20, act = function()
		lf.player.look(lf.player.yaw(), -40)
		local added = 0
		for i = 1, 4 do
			added = added + lf.fx.spray()
		end
		lf.test.assert(added >= 4, "the sprays reached the floor")
		lf.test.assert(lf.fx.decals() >= 4, "the decals lie in the space")
	end },
	{ name = "06-shield-round", wait = 20, act = function()
		lf.player.look(lf.player.yaw(), 0)
		shield = lf.fx.give_shield("round")
		lf.test.assert(lf.items.equip(shield), "the shield is worn")
	end, check = function()
		lf.test.assert_eq(lf.fx.hands(), "shield:round", "the round shield in the off hand")
	end },
	{ name = "07-shield-kite", wait = 20, act = function()
		lf.items.unequip(shield)
		shield = lf.fx.give_shield("kite", 0x207)
		lf.test.assert(lf.items.equip(shield), "the kite shield is worn")
	end, check = function()
		lf.test.assert_eq(lf.fx.hands(), "shield:kite", "the kite shield in the off hand")
	end },
	{ name = "08-torch", wait = 20, act = function()
		lf.items.unequip(shield)
		torch = lf.fx.give_light("torch")
	end, check = function()
		lf.test.assert(string.find(lf.fx.hands(), "^light:") ~= nil, "a light in the free hand")
	end },
	{ name = "09-lantern", wait = 20, act = function()
		lf.items.drop(torch)
		lf.fx.give_light("lantern")
	end, check = function()
		lf.log("hands", lf.fx.hands())
	end },
	{ name = "10-options-off", wait = 20, act = function()
		lf.config_set("video.weapon-glow", false)
		lf.config_set("video.blood-decals", false)
		lf.config_set("video.handheld-torch", false)
		lf.config_set("ui.shield-widget", false)
		lf.config_set("ui.weapon-widget", false)
		lf.fx.clear_decals()
	end, check = function()
		lf.test.assert_eq(lf.fx.hands(), "none", "nothing in the off hand")
		lf.test.assert_eq(lf.fx.decals(), 0, "the decals are gone")
	end }
}

local index = 1
local phase = "act"
local frames = 0
local quiet = 0
local settled = false

-- the quick start's message boxes: closed until none came for a second
local function settle()
	if lf.ui.is_open("message-box") then
		local guard = 0
		while lf.ui.is_open("message-box") and guard < 16 do
			lf.ui.close("message-box")
			guard = guard + 1
		end
		quiet = 0
		return false
	end
	quiet = quiet + 1
	return quiet > 60
end

local function advance()
	if not settled then
		settled = settle()
		return
	end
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
			if index > #steps then
				lf.test.quit(0)
			end
		else
			lf.test.assert(frames < SHOT_LIMIT, step.name .. ": the screenshot is written")
		end
	end
end

function frame(event)
	local ok, err = pcall(advance)
	if not ok then
		lf.test.assert(false, tostring(err))
	end
end

lf.on("draw-hud", "frame")
