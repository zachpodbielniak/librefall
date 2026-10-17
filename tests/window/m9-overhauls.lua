-- m9-overhauls.lua - a UI pack on the HUD and the Overhauls picker (M9, U9.1)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- window-start: --new-game --quick-start -s replacements.dir=../../../../tests/fixtures/packs
--
-- Run by `make test-window` (tests/window/README.org).  The packs are
-- the committed tests/fixtures/packs (our own solid colours and test
-- tone): ui-demo replaces COMPBOX.IMG, the compass frame, with a
-- magenta one at twice the size; sound-demo replaces the ArrowShoot
-- clip.  The path is relative to the screenshot directory the run
-- starts in (build/<type>/screenshots/m9-overhauls).  One PNG per step:
--   01-hud-ui-pack   the HUD: the compass frame drawn from the pack, at
--                    the classic size
--   02-options       the options window with its Overhauls button
--   03-overhauls     the picker: both packs, on, in their order
--   04-toggled       ui-demo switched off and moved to the top (saved
--                    to the run's isolated configuration for the next
--                    start)
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)

local steps = {
	{ name = "01-hud-ui-pack", wait = 20 },

	{ name = "02-options", wait = 10, act = function()
		lf.test.assert(lf.ui.open("options"), "the options window")
	end },

	{ name = "03-overhauls", wait = 10, act = function()
		lf.test.assert(lf.ui.click("OptionsWindowOverhauls"), "the Overhauls button")
	end, check = function()
		lf.test.assert(lf.ui.is_open("overhauls"), "the picker is open")
	end },

	{ name = "04-toggled", wait = 10, act = function()
		-- packs sort by id: sound-demo, then ui-demo
		lf.test.assert(lf.ui.click("OverhaulsWindowRow1Toggle"), "ui-demo off")
		lf.test.assert(lf.ui.click("OverhaulsWindowRow1Up"), "ui-demo to the top")
	end },
}

local index = 1
local phase = "act"
local frames = 0

-- the quick start's message boxes: close them until none came for a second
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
