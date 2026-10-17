-- m8-character.lua - the skills tracker, the reputation window, the
-- achievements window and the achievement toast (M8, U8.5)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start,
-- god mode, the clock still.  One PNG per step:
--   01-character-sheet   the character sheet with its three links under
--                        the portrait
--   02-skills            Comma: the skills tracker, a primary skill
--                        selected, the bars of the uses to the next point
--   03-skills-misc       scrolled to the miscellaneous skills, Medical
--                        selected
--   04-reputation        Period: the reputation window, the guilds
--   05-reputation-all    every faction, the first guild's next rank
--   06-achievements      Semicolon: the achievements window, an earned
--                        achievement selected (gold, its date)
--   07-achievements-endings  the endings' category: hidden achievements
--   08-toast             the windows closed: the toast of the first
--                        achievement earned (windows hold the game, so
--                        it waited), the second queued behind it
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)

local function close_all()
	for _, w in ipairs({ "skills", "reputation", "achievements", "character-sheet" }) do
		if lf.ui.is_open(w) then
			lf.ui.close(w)
		end
	end
end

local function first(list)
	return string.match(list or "", "^([^,]+)")
end

local steps = {
	{ name = "01-character-sheet", wait = 20, act = function()
		lf.test.assert(lf.ui.open("character-sheet"), "the character sheet")
	end },

	{ name = "02-skills", wait = 10, act = function()
		close_all()
		lf.test.assert(lf.character.window("skills"), "the skills tracker")
		lf.test.assert(lf.character.rows("skills") > 35, "every skill with the group headers")
		lf.test.assert(string.find(lf.character.title("skills"), "level", 1, true) ~= nil, "the level in the title")
	end },

	{ name = "03-skills-misc", wait = 10, act = function()
		lf.test.assert(lf.character.select("skills", "medical"), "Medical selected")
	end, check = function()
		lf.test.assert(string.find(lf.character.details("skills"), "Medical", 1, true) ~= nil, "its details")
	end },

	{ name = "04-reputation", wait = 10, act = function()
		lf.test.assert(lf.character.window("reputation"), "the reputation window")
		lf.test.assert(not lf.ui.is_open("skills"), "one character window at a time")
		lf.test.assert(lf.character.filter("reputation", 1), "the guilds")
		lf.test.assert(lf.character.rows("reputation") > 1, "guild rows")
	end },

	{ name = "05-reputation-all", wait = 10, act = function()
		local guild = first(lf.character.factions("guilds"))
		lf.test.assert(guild ~= nil, "a guild")
		lf.test.assert(lf.character.filter("reputation", 2), "every faction")
		lf.test.assert(lf.character.select("reputation", guild), "the guild selected")
	end, check = function()
		lf.test.assert(string.find(lf.character.details("reputation"), "Needs reputation", 1, true) ~= nil,
		               "what joining needs")
	end },

	{ name = "06-achievements", wait = 10, act = function()
		lf.test.assert(lf.achievements.unlock("first-errand"), "an achievement earned")
		lf.test.assert(lf.character.window("achievements"), "the achievements window")
		lf.test.assert(lf.character.select("achievements", "first-errand"), "it is selected")
	end, check = function()
		lf.test.assert(string.find(lf.character.details("achievements"), "Earned", 1, true) ~= nil, "its date")
	end },

	{ name = "07-achievements-endings", wait = 10, act = function()
		lf.test.assert(lf.character.filter("achievements", 3), "the endings")
	end, check = function()
		lf.test.assert(string.find(lf.character.row("achievements", 1) or "", "Hidden", 1, true) ~= nil,
		               "the endings are hidden")
	end },

	{ name = "08-toast", wait = 25, act = function()
		close_all()
		lf.config_set("ui.achievement-toasts", true)
		lf.test.assert(lf.achievements.unlock("wanderer"), "another achievement earned")
	end, check = function()
		-- the windows held the game: the first earned one's toast shows first
		lf.test.assert_eq(lf.achievements.toast(), "First Errand", "the toast")
	end }
}

local index = 1
local phase = "act"
local frames = 0

-- the quick start's message boxes (the tutorial question, the quests'
-- letters) hide the bars: close them until none came for a second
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
