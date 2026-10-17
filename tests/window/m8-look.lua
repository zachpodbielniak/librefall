-- m8-look.lua - the colour presets, the map pins, the way-out compass,
-- the dungeon sense and the Look page (M8, U8.8)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start
-- in Privateer's Hold, god mode, the clock still.  One PNG per step:
--   01-dungeon-classic   the classic look: the dungeon dark between its
--                        torches (the identity grade, the direct path)
--   02-dungeon-bright    the bright preset: lifted midtones, the floor of
--                        light: walls visible away from the torches
--   03-dungeon-soft      soft: calmer and warmer
--   04-dungeon-vivid     vivid: stronger colours
--   05-pin-way-out       a pin placed and chosen behind the player, walked
--                        away from: its cyan beacon and label, the cyan
--                        compass mark, and the green way-out mark
--   06-sense             the dungeon sense: diamonds over the doors and
--                        mechanisms nearby, through the walls
--   07-look-page         the options window's Look page
--   08-outside-classic   Daggerfall at midnight, classic: near black
--   09-outside-bright    the same, bright: the night floor
--   10-outside-vivid     the same at noon, vivid
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)

local function preset(name)
	lf.test.assert(lf.look.set_preset(name), "the " .. name .. " preset")
	lf.test.assert_eq(lf.look.preset(), name, "colour.preset")
end

local function ambient()
	local r = string.match(lf.look.ambient(), "^([^,]+)")
	return tonumber(r)
end

local pin = nil

local steps = {
	{ name = "01-dungeon-classic", wait = 60, act = function()
		lf.test.assert_eq(lf.world.space(), "dungeon", "the quick start is in the dungeon")
		preset("classic")
		lf.test.assert(lf.look.identity(), "classic is the identity")
	end, check = function()
		lf.test.assert(ambient() < 0.2, "the classic dungeon is dark")
	end },

	{ name = "02-dungeon-bright", wait = 240, act = function()
		preset("bright")
		lf.test.assert(not lf.look.identity(), "bright grades the view")
	end, check = function()
		-- the dungeon's ambient fades to the new floor (PlayerAmbientLight's fade)
		lf.test.assert(ambient() >= 0.37, "the bright floor lights the dungeon")
	end },

	{ name = "03-dungeon-soft", wait = 30, act = function()
		preset("soft")
	end },

	{ name = "04-dungeon-vivid", wait = 30, act = function()
		preset("vivid")
	end },

	{ name = "05-pin-way-out", wait = 40, act = function()
		preset("classic")
		lf.config_set("explore.way-out-compass", true)
		pin = lf.explore.pin_here("Entrance")
		lf.test.assert(lf.explore.pin_choose(pin), "the pin chosen")
		-- step away and turn round so the beacon stands ahead
		lf.player.teleport(lf.player.x() + 6, lf.player.y(), lf.player.z())
		lf.player.look(-90, 0)
	end, check = function()
		lf.test.assert(lf.explore.pin_mark() >= 0, "the pin's compass mark")
		lf.test.assert(lf.explore.pin_label() ~= nil, "the pin's label")
		lf.test.assert(lf.explore.way_out() ~= "", "a way out")
		lf.log("way out:", lf.explore.way_out(), "mark", lf.explore.way_out_mark())
	end },

	{ name = "06-sense", wait = 10, act = function()
		lf.config_set("explore.sense-pulse", true)
		lf.test.assert_eq(lf.explore.pulse(), "ok", "the sense pulse")
	end, check = function()
		lf.test.assert(lf.explore.sense_marks() ~= "", "something sensed")
		lf.test.assert(lf.explore.pulse() ~= "ok", "then it cools down")
	end },

	{ name = "07-look-page", wait = 10, act = function()
		lf.test.assert(lf.ui.open("options"), "the options window")
		lf.test.assert(lf.ui.click("OptionsWindowTab6"), "the Look page")
	end },

	{ name = "08-outside-classic", wait = 240, act = function()
		lf.ui.close("options")
		preset("classic")
		lf.world.advance_to_hour(0)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
		lf.player.look(0, 5)
	end, ready = function()
		return lf.world.space() == "exterior"
	end },

	{ name = "09-outside-bright", wait = 30, act = function()
		preset("bright")
	end, check = function()
		lf.test.assert(ambient() >= 0.29, "the night floor")
	end },

	{ name = "10-outside-vivid", wait = 60, act = function()
		preset("vivid")
		lf.world.advance_to_hour(12)
	end }
}

local index = 1
local phase = "act"
local frames = 0

-- the quick start's message boxes (the tutorial question, the quests'
-- letters) hide the view: close them until none came for a second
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
