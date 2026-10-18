-- m14-access.lua - accessibility and the retro view (M14, U14.8)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start
-- in Privateer's Hold, god mode, the clock still; m14-access-modern.lua
-- runs the same steps in the modern skin.  One PNG per step:
--   01-dungeon-classic      the plain run: no pass, the classic UI
--   02-high-contrast-hud    a11y.high-contrast: outlined bright text, the
--                           larger crosshair, the large pointer
--   03-high-contrast-window the options window's Look page in high
--                           contrast: dark opaque backdrops
--   04-outside-classic      Daggerfall at noon, no filter (the reference)
--   05-protanopia           a11y.colour-blind protanopia, corrected
--   06-deuteranopia         deuteranopia, corrected
--   07-tritanopia           tritanopia, corrected
--   08-deuteranopia-sim     deuteranopia simulated (what such a player sees)
--   09-palettized           video.palettize: Daggerfall's 256 colours
--   10-palettized-dithered  video.dither as well: patterns, not bands
--   11-retro-dithered       the same at retro 320x200 (dithered retro pixels)
--   12-aspect-retro         video.aspect-correct with retro: 4:3, black bars,
--                           pixels 1.2 tall, nothing squashed
--   13-aspect-full          4:3 at full resolution, palette off
--   14-reduced-motion       a11y.reduced-motion: the flash and motion caps
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)

local function passes()
	return lf.a11y.passes()
end

local function has_pass(name)
	return string.find("," .. passes() .. ",", "," .. name .. ",", 1, true) ~= nil
end

local steps = {
	{ name = "01-dungeon-classic", wait = 60, act = function()
		lf.test.assert_eq(lf.world.space(), "dungeon", "the quick start is in the dungeon")
		lf.test.assert_eq(lf.a11y.flash(), 1, "the classic flash")
	end, check = function()
		lf.test.assert_eq(passes(), "", "a plain run draws no pass")
	end },

	{ name = "02-high-contrast-hud", wait = 20, act = function()
		lf.config_set("a11y.high-contrast", true)
	end },

	{ name = "03-high-contrast-window", wait = 20, act = function()
		lf.test.assert(lf.ui.open("options"), "the options window")
		lf.test.assert(lf.ui.click("OptionsWindowTab6"), "the Look page")
	end },

	{ name = "04-outside-classic", wait = 240, act = function()
		lf.ui.close("options")
		lf.config_set("a11y.high-contrast", false)
		lf.world.advance_to_hour(12)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
		lf.player.look(0, 5)
	end, ready = function()
		return lf.world.space() == "exterior"
	end },

	{ name = "05-protanopia", wait = 20, act = function()
		lf.config_set("a11y.colour-blind", "protanopia")
	end, check = function()
		lf.test.assert(has_pass("colour-blind"), "the filter pass")
	end },

	{ name = "06-deuteranopia", wait = 20, act = function()
		lf.config_set("a11y.colour-blind", "deuteranopia")
	end },

	{ name = "07-tritanopia", wait = 20, act = function()
		lf.config_set("a11y.colour-blind", "tritanopia")
	end },

	{ name = "08-deuteranopia-sim", wait = 20, act = function()
		lf.config_set("a11y.colour-blind", "deuteranopia")
		lf.config_set("a11y.colour-blind-mode", "simulate")
	end },

	{ name = "09-palettized", wait = 20, act = function()
		lf.config_set("a11y.colour-blind", "off")
		lf.config_set("a11y.colour-blind-mode", "correct")
		lf.config_set("video.palettize", true)
	end, check = function()
		lf.test.assert_eq(passes(), "palettize", "the palette alone")
	end },

	{ name = "10-palettized-dithered", wait = 20, act = function()
		lf.config_set("video.dither", true)
	end },

	{ name = "11-retro-dithered", wait = 20, act = function()
		lf.config_set("video.retro-mode", "320x200")
	end },

	{ name = "12-aspect-retro", wait = 20, act = function()
		lf.config_set("video.aspect-correct", true)
	end, check = function()
		local tw, th, x, y, w, h, aspect = string.match(lf.a11y.view_frame(1920, 1080),
			"^(%d+),(%d+),([%d.]+),([%d.]+),([%d.]+),([%d.]+),([%d.]+)$")
		lf.test.assert_eq(tonumber(tw), 320, "Daggerfall's columns")
		lf.test.assert_eq(tonumber(th), 200, "Daggerfall's rows")
		lf.test.assert_eq(tonumber(x), 240, "pillarboxed")
		lf.test.assert(math.abs(tonumber(aspect) - 4 / 3) < 0.001, "the camera at 4:3")
	end },

	{ name = "13-aspect-full", wait = 20, act = function()
		lf.config_set("video.retro-mode", "off")
		lf.config_set("video.palettize", false)
		lf.config_set("video.dither", false)
	end, check = function()
		lf.test.assert_eq(passes(), "", "the 4:3 view needs no colour pass")
	end },

	{ name = "14-reduced-motion", wait = 20, act = function()
		lf.config_set("video.aspect-correct", false)
		lf.config_set("a11y.reduced-motion", true)
	end, check = function()
		lf.test.assert_eq(lf.a11y.flash(), 0.25, "flashes at a quarter")
		lf.test.assert_eq(lf.a11y.motion("head-bob"), 0, "no head bob")
		lf.test.assert_eq(lf.a11y.motion("camera-shake"), 0.25, "the shake capped")
		lf.config_set("a11y.reduced-motion", false)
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
