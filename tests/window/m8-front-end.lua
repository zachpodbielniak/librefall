-- window-start: -s video.intro=false -s debug.console=true -s start.quick-character=true
-- m8-front-end.lua - the full main menu, its pages, the tutorial popup,
-- the console, the gallery and the load window's thumbnails (M8, U8.6)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The header line
-- starts on the front end (no --new-game) without the intro, with the
-- developer console on and New Game making the quick-start character.
-- The script loads with the front end and advances from draw-hud.  One
-- PNG per step:
--   01-main-menu       the full main menu: two columns, the profile, no save
--   02-profiles        the profiles page: default in use and "alt"
--   03-mods            the mods page (this run loads none)
--   04-tutorials       the tutorials page, Your belongings selected
--   05-tutorial-popup  its popup over the page, page 1 / 2
--   06-gallery         the gallery with the screenshot of step 01
--   07-features        the features pane: the modern HUD group
--   08-console         the console dropped down over the menu, 1 + 2 = 3
--   09-credits         the credits from the menu
--   10-classic-title   the Classic button: Daggerfall's title instead
--   11-game            New Game: the quick start in Privateer's Hold
--   12-load-thumbnail  saved, then the load window with the thumbnail
--   13-console-game    the console over the game
--   14-render-scale    video.render-scale 0.5: the world drawn at half size

local SHOT_LIMIT = 600
local LOAD_LIMIT = 1800

local saved_slot = "front-end-shot"

local function close_pages()
	for _, w in ipairs({ "profiles", "mods", "tutorials", "tutorial", "gallery", "features", "credits", "load",
	                     "options", "message-box" }) do
		if lf.ui.is_open(w) then
			lf.ui.close(w)
		end
	end
end

local function contains(text, part)
	return text ~= nil and string.find(text, part, 1, true) ~= nil
end

local steps = {
	{ name = "01-main-menu", wait = 20, act = function()
		if lf.frontend.stage() == "intro" then
			lf.frontend.skip_video()
		end
		lf.test.assert_eq(lf.frontend.stage(), "title", "the title stage")
		lf.test.assert_eq(lf.frontend.menu_style(), "full", "the full menu is the default")
		-- runs share the save directory: Continue is there with a save only
		lf.test.assert_eq(lf.frontend.available("continue"), lf.frontend.continue_slot() ~= nil,
		                  "Continue follows the saves")
	end, check = function()
		-- a screenshot of the player's own for the gallery
		lf.frontend.screenshot()
	end },

	{ name = "02-profiles", wait = 10, act = function()
		-- the runs of one make test-window share the profiles
		if not contains(lf.frontend.profiles(), "alt") then
			lf.test.assert(lf.frontend.profile_create("alt"), "a second profile")
		end
		lf.test.assert(lf.frontend.activate("profiles"), "the profiles page")
		lf.test.assert_eq(lf.frontend.page_rows("profiles"), 2, "default and alt")
		lf.test.assert(lf.frontend.page_select("profiles", "alt"), "alt selected")
	end },

	{ name = "03-mods", wait = 10, act = function()
		close_pages()
		lf.test.assert(lf.frontend.activate("mods"), "the mods page")
	end },

	{ name = "04-tutorials", wait = 10, act = function()
		close_pages()
		lf.test.assert(lf.frontend.activate("tutorials"), "the tutorials page")
		lf.test.assert(lf.frontend.page_select("tutorials", "inventory"), "Your belongings")
	end },

	{ name = "05-tutorial-popup", wait = 10, act = function()
		lf.test.assert(lf.frontend.page_press("tutorials", 0), "Show")
		lf.test.assert(lf.ui.is_open("tutorial"), "the popup")
		lf.test.assert_eq(lf.frontend.tutorial_pending(), "inventory", "the inventory's tutorial")
	end },

	{ name = "06-gallery", wait = 10, act = function()
		close_pages()
		lf.test.assert(lf.frontend.screenshots() ~= "", "the menu's screenshot was written")
		lf.test.assert(lf.frontend.activate("gallery"), "the gallery")
		lf.test.assert(lf.frontend.page_rows("gallery") >= 1, "the screenshot listed")
	end },

	{ name = "07-features", wait = 10, act = function()
		close_pages()
		lf.test.assert(lf.frontend.activate("features"), "the features pane")
		lf.test.assert(lf.frontend.page_select("features", "ui-quick-loot"), "quick loot selected")
	end },

	{ name = "08-console", wait = 10, act = function()
		close_pages()
		lf.test.assert(lf.console.open(true), "the console drops down")
		lf.console.run("1 + 2")
		for _, key in ipairs({ "l", "f", ".", "c", "o", "n" }) do
			lf.console.key(key)
		end
	end, check = function()
		lf.test.assert(contains(lf.console.lines(4), "\n3"), "1 + 2 printed 3")
		lf.console.open(false)
	end },

	{ name = "09-credits", wait = 10, act = function()
		lf.test.assert(lf.frontend.activate("credits"), "the credits")
	end },

	{ name = "10-classic-title", wait = 10, act = function()
		close_pages()
		lf.test.assert(lf.frontend.set_menu_style("classic"), "the classic title")
	end, check = function()
		lf.frontend.set_menu_style("full")
	end },

	{ name = "11-game", wait = 30, act = function()
		lf.test.assert(lf.frontend.new_game(), "New Game")
	end, ready = function()
		return lf.frontend.stage() == "game" and lf.player.x ~= nil and pcall(lf.player.x)
	end },

	{ name = "12-load-thumbnail", wait = 15, act = function()
		close_pages()
		lf.test.assert(lf.save.save(saved_slot, "Front end"), "saved")
	end, ready = function()
		-- the thumbnail is written on the frame after the save
		if lf.frontend.thumbnail(saved_slot) == nil then
			return false
		end
		lf.test.assert(lf.ui.open("load"), "the load window")
		lf.ui.click("SaveLoadWindowSlot0")
		return true
	end },

	{ name = "13-console-game", wait = 10, act = function()
		close_pages()
		lf.test.assert(lf.console.open(true), "the console over the game")
		lf.console.run("lf.frontend.profile()")
	end, check = function()
		lf.test.assert(contains(lf.console.lines(3), "default"), "the profile printed")
		lf.console.open(false)
	end },

	{ name = "14-render-scale", wait = 15, act = function()
		lf.config_set("video.render-scale", 0.5)
	end }
}

local index = 1
local phase = "act"
local frames = 0

local function advance()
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
		-- the quick start's message boxes close while a step waits
		if lf.ui.is_open("message-box") then
			lf.ui.close("message-box")
		end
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
