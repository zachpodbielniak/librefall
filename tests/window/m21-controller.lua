-- m21-controller.lua - controllers: the offer, the one-click setup, the pad's
-- prompts and focus ring (M21, U21.1)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  No pad is needed:
-- lf.test.controller() stands a made-up pad of a family in, and the pad's
-- buttons are pressed with lf.test.press_key() ("PadUp", "PadB", ...).  One
-- PNG per step:
--   01-offer          a DualSense connects: the one-time question
--   02-set-up         Yes: the preset is applied and saved (profile dualsense)
--   03-inventory      the d-pad opens the inventory; the bottom line reads
--                     the DualSense's prompts (Cross Select, Circle Back, L1 / R1 Tabs)
--   04-focus-ring     the d-pad moves the gold focus ring onto a button
--   05-tab            the right bumper cycles the inventory's tabs
--   06-back           Circle closes the window
--   07-xbox-prompts   an Xbox Series pad: A Select, B Back, LB / RB Tabs
--   08-switch-prompts a Switch Pro pad over the options window: A Select, B Back
--   09-deck-controls  a Steam Deck over the options window's Controls page
--                     scrolled to the controller rows
-- Windows hold the simulation, so the script advances from draw-hud, once the
-- quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)

local function pad(key, frames)
	lf.test.assert(lf.test.press_key(key, frames or 2), "pad key " .. key)
end

local steps = {
	{ name = "01-offer", wait = 8, act = function()
		-- the runner starts with the offer off, so a host gamepad's
		-- question is not dismissed during settle() and spent
		lf.config_set("controller.offer", true)
		lf.config_set("controller.offered", false)
		lf.test.assert_eq(lf.test.controller("dualsense"), "dualsense", "a DualSense stood in")
	end, ready = function()
		return lf.ui.is_open("message-box")
	end },

	{ name = "02-set-up", wait = 8, act = function()
		lf.test.assert(lf.ui.click("MessageBoxWindowButton0"), "Yes to the offer")
	end, check = function()
		lf.test.assert(not lf.ui.is_open("message-box"), "the offer closed")
		-- lf.config_get() returns YAML scalar text: the string is quoted
		lf.test.assert(string.find(lf.config_get("controller.profile"), "dualsense", 1, true) ~= nil,
		               "the profile is recorded")
	end },

	{ name = "03-inventory", wait = 12, act = function()
		pad("PadUp", 2)
	end, ready = function()
		return lf.ui.is_open("inventory")
	end },

	{ name = "04-focus-ring", wait = 12, act = function()
		pad("PadRight", 2)
	end },

	{ name = "05-tab", wait = 12, act = function()
		pad("PadRB", 2)
	end },

	{ name = "06-back", wait = 8, act = function()
		pad("PadB", 2)
	end, ready = function()
		return not lf.ui.is_open("inventory")
	end },

	{ name = "07-xbox-prompts", wait = 12, act = function()
		lf.test.controller("xbox-series")
		pad("PadUp", 2)
	end, ready = function()
		return lf.ui.is_open("inventory")
	end },

	{ name = "08-switch-prompts", wait = 12, act = function()
		pad("PadB", 2)
		lf.test.controller("switch-pro")
	end, ready = function()
		if lf.ui.is_open("inventory") then
			return false
		end
		if not lf.ui.is_open("options") then
			lf.ui.open("options")
			return false
		end
		pad("PadDown", 2)
		return true
	end },

	{ name = "09-deck-controls", wait = 14, act = function()
		lf.test.controller("steam-deck")
		lf.test.assert(lf.ui.click("OptionsWindowTab2"), "the Controls page")
		lf.test.assert(lf.ui.click("OptionsWindowScrollDown"), "scrolled to the controller rows")
		pad("PadDown", 2)
	end, check = function()
		lf.ui.close("options")
	end }
}

local index = 1
local phase = "act"
local frames = 0

-- the quick start's message boxes (the tutorial question, the quests'
-- letters) hide the world: close them until none came for a second
local quiet = 0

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

local settled = false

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
		phase = "ready"
		frames = 0
	elseif phase == "ready" then
		if step.ready and not step.ready() then
			lf.test.assert(frames < LOAD_LIMIT, step.name .. ": ready in time")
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
			if index > #steps then
				lf.test.quit(0)
			end
		else
			lf.test.assert(frames < SHOT_LIMIT, step.name .. ": the screenshot is written")
		end
	end
end

-- a script error fails the run at once instead of timing out
function frame(event)
	local ok, err = pcall(advance)
	if not ok then
		lf.test.assert(false, tostring(err))
	end
end

lf.on("draw-hud", "frame")
