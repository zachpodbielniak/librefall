-- window-start: --new-game --quick-start -s ui.skin=plus
-- m14-plus.lua - every major window in the Plus skin, then the live
-- skin switch (M14, U14.5)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The header line
-- starts the quick start in Privateer's Hold with ui.skin = plus.  One
-- PNG per step:
--   01-hud               the HUD in the Plus skin
--   02-inventory         the inventory: its art inside the gilt frame
--   03-character-sheet   F7's window
--   04-spellbook         the spellbook
--   05-rest              the rest window
--   06-pause             the pause menu
--   07-options           the options window
--   08-save              the save window
--   09-load              the load window
--   10-quest-journal     the journal
--   11-automap           the automap
--   12-skills            librefall's own skills window: plates
--   13-switch-modern     the inventory open, ui.skin = modern at run time
--   14-switch-classic    ui.skin = classic: the same window, classic art
--   15-switch-plus       ui.skin = plus again: framed at once
-- Windows hold the simulation, so the script advances from draw-hud.

local SHOT_LIMIT = 600

lf.config_set("world.time-scale", 0)
lf.config_set("debug.god-mode", true)

-- opens one window alone (the earlier one closed)
local open_now = nil
local function show(window)
	if open_now ~= nil then
		lf.ui.close(open_now)
	end
	lf.test.assert(lf.ui.open(window), window .. " opens")
	open_now = window
end

local function skin_is(kind)
	lf.test.assert_eq(tostring(lf.config_get("ui.skin")), kind, "ui.skin is " .. kind)
end

local steps = {
	{ name = "01-hud", wait = 20, act = function()
		skin_is("plus")
	end },
	{ name = "02-inventory", wait = 10, act = function() show("inventory") end },
	{ name = "03-character-sheet", wait = 10, act = function() show("character-sheet") end },
	{ name = "04-spellbook", wait = 10, act = function() show("spellbook") end },
	{ name = "05-rest", wait = 10, act = function() show("rest") end },
	{ name = "06-pause", wait = 10, act = function() show("pause") end },
	{ name = "07-options", wait = 10, act = function() show("options") end },
	{ name = "08-save", wait = 10, act = function() show("save") end },
	{ name = "09-load", wait = 10, act = function() show("load") end },
	{ name = "10-quest-journal", wait = 10, act = function() show("quest-journal") end },
	{ name = "11-automap", wait = 15, act = function() show("automap") end },
	{ name = "12-skills", wait = 10, act = function() show("skills") end },
	{ name = "13-switch-modern", wait = 10, act = function()
		show("inventory")
		lf.config_set("ui.skin", "modern")
	end, check = function()
		skin_is("modern")
		lf.test.assert(lf.ui.is_open("inventory"), "the inventory stays open")
	end },
	{ name = "14-switch-classic", wait = 10, act = function()
		lf.config_set("ui.skin", "classic")
	end, check = function()
		skin_is("classic")
		lf.test.assert(lf.ui.is_open("inventory"), "the inventory stays open")
	end },
	{ name = "15-switch-plus", wait = 10, act = function()
		lf.config_set("ui.skin", "plus")
	end, check = function()
		skin_is("plus")
		lf.test.assert(lf.ui.is_open("inventory"), "the inventory stays open")
		lf.ui.close("inventory")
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
