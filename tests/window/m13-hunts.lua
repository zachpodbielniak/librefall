-- m13-hunts.lua - hunts on screen: the hunt board at hard difficulty,
-- the hunt vendor's page, the hunt tracker on the HUD, the board while
-- hunting (M13, U13.3)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start
-- in Privateer's Hold, god mode, the clock still, hunts on with the
-- board anywhere (the Hold has no tavern).  One PNG per step:
--   01-hunt-board     the board at hard: four prey of the day ("Name the
--                     Epithet, Champion <kind>, level N"), the difficulty
--                     buttons with [Hard] chosen, the Hunt buttons
--   02-hunt-vendor    the vendor's page: the wares and their marks
--   03-hunt-tracker   the first prey taken at hard, a rumour heard and a
--                     torment run: the tracker on the right of the HUD
--                     (the prey in red, the signs and the area, the curse
--                     or the stolen gold)
--   04-board-hunting  the board again: the hunt's status lines, Rumours
--                     and Abandon, no Hunt buttons
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("hunts.enabled", true)
lf.config_set("hunts.board-anywhere", true)

local prey = nil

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

local steps = {
	{ name = "01-hunt-board", wait = 10, act = function()
		lf.test.assert(lf.hunts.enabled(), "hunts are on")
		lf.test.assert_eq(lf.hunts.board(), 4, "four prey on the board")
		lf.test.assert(lf.hunts.open_board(false, "hard"), "the board opens")
	end, check = function()
		local line = lf.hunts.board_line(0)
		lf.log("board", line)
		lf.test.assert(line ~= nil and string.find(line, "Champion", 1, true), "a champion at hard")
		lf.test.assert(lf.ui.is_open("hunt-board"), "the board is open")
	end },

	{ name = "02-hunt-vendor", wait = 10, act = function()
		lf.hunts.currency(120)
		lf.test.assert(lf.hunts.open_board(true, "hard", true), "the vendor's page")
	end, check = function()
		local line = lf.hunts.board_line(0)
		lf.log("vendor", line)
		lf.test.assert(line ~= nil and string.find(line, "marks", 1, true), "a ware and its marks")
	end },

	{ name = "03-hunt-tracker", wait = 20, act = function()
		lf.ui.close("hunt-board")
		prey = lf.hunts.accept(0, "hard")
		lf.test.assert(prey ~= nil, "the prey is taken")
		lf.test.assert(lf.hunts.rumour(), "a rumour heard")
		lf.hunts.torment()
	end, ready = function()
		return lf.hunts.tracker_line(0) ~= nil
	end, check = function()
		local line = lf.hunts.tracker_line(0)
		lf.log("tracker", line, lf.hunts.tracker_line(1), lf.hunts.tracker_line(2))
		lf.test.assert(string.find(line, prey, 1, true), "the tracker names the prey")
		lf.test.assert(string.find(lf.hunts.tracker_line(1), "Signs 1 of 4", 1, true), "one sign of four")
	end },

	{ name = "04-board-hunting", wait = 10, act = function()
		lf.test.assert(lf.hunts.open_board(false, "hard", false), "the board opens again")
	end, check = function()
		lf.test.assert(lf.ui.is_open("hunt-board"), "the board is open")
		lf.test.assert_eq(lf.hunts.get("signs"), 1, "the hunt goes on")
		lf.ui.close("hunt-board")
	end }
}

local index = 1
local phase = "act"
local frames = 0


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
