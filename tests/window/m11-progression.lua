-- m11-progression.lua - the path page of character creation and the
-- skills tracker past 100 (M11, U11.4)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- window-start: -s ui.main-menu=classic
--
-- (The window-start line makes `make test-window` launch this script on
-- the front end, as m4-front-end.lua: the creation's windows are drawn.)
-- The progression options are set before New Game.  One PNG per step:
--   01-path-page       the reflexes' OK opened the path page over the
--                      summary: Leveling Classic, Specialisation none
--   02-path-chosen     after a click on each: Remastered, Destruction,
--                      with their lines
--   03-summary         the page closed (OK): the summary with its Path
--                      button
--   04-skills-tracker  in the game, skills set past 100: the tracker's
--                      rows show 151, 176, 200 with "^" and "+" marks,
--                      Long Blade selected with its title, effective
--                      value, ladder and master perk
--   05-skills-banked   a career skill at 163 with a banked part of its
--                      next point
-- What to look for (docs/entity/mastery.org, docs/ui/chargen.org): the
-- path box readable inside the 320x200 canvas over the summary art, its
-- buttons' labels centred; the tracker's values past 100 not clipped.

local SHOT_LIMIT = 600
local WAIT_LIMIT = 6000

local SKILLS = {
	"medical", "etiquette", "streetwise", "jumping", "orcish", "harpy",
	"giantish", "dragonish", "nymph", "daedric", "spriggan", "centaurian",
	"impish", "lockpicking", "mercantile", "pickpocket", "stealth",
	"swimming", "climbing", "backstabbing", "dodging", "running",
	"destruction", "restoration", "illusion", "alteration", "thaumaturgy",
	"mysticism", "short-blade", "long-blade", "hand-to-hand", "axe",
	"blunt-weapon", "archery", "critical-strike"
}

lf.config_set("progression.leveling-choice", true)
lf.config_set("progression.specialisations", true)
lf.config_set("progression.softcap", true)
lf.config_set("progression.master-perks", true)
lf.test.watch("world-ready")

on_front_end = true
quiet = 0
begun = false

-- the creation from the race map to the reflexes, without screenshots
local function to_reflexes()
	lf.test.assert_eq(lf.chargen.begin(), "race", "the front end's creation")
	lf.test.assert_eq(lf.chargen.race("breton"), "gender", "race")
	lf.test.assert_eq(lf.chargen.gender("female"), "class-method", "gender")
	lf.chargen.class_method(false)
	lf.chargen.class("Spellsword")
	lf.test.assert_eq(lf.chargen.biography_method(false), "name", "a random biography")
	lf.test.assert_eq(lf.chargen.name("Sage"), "face", "the name")
	lf.test.assert_eq(lf.chargen.face(1), "bonus-stats", "the face")
	lf.chargen.add_attribute("intelligence", lf.chargen.bonus_points())
	lf.test.assert_eq(lf.chargen.next(), "bonus-skills", "attributes")
	for _, skill in ipairs(SKILLS) do
		while pcall(lf.chargen.add_skill, skill, 1) do
		end
	end
	lf.test.assert_eq(lf.chargen.next(), "reflexes", "skills")
end

local steps = {
	{ name = "00-title", wait = 60, shot = false,
	  act = function()
		if lf.frontend.stage() == "intro" then
			lf.frontend.skip_video()
		end
	  end,
	  after = function()
		return lf.frontend.stage() == "title"
	  end },
	{ name = "01-path-page", wait = 30,
	  act = function()
		lf.test.assert(lf.frontend.new_game(), "New Game")
	  end,
	  after = function()
		if lf.frontend.stage() ~= "chargen" then
			return false
		end
		if not begun then
			begun = true
			to_reflexes()
			-- the window's OK: the reflexes, then the path page
			lf.ui.click("ChargenWindowReflexesOk")
		end
		return lf.chargen.step() == "summary"
	  end },
	{ name = "02-path-chosen", wait = 20,
	  act = function()
		lf.ui.click("ChargenWindowPathLeveling")
		lf.ui.click("ChargenWindowPathSchool")
	  end },
	{ name = "03-summary", wait = 20,
	  act = function()
		lf.ui.click("ChargenWindowPathOk")
	  end },
	{ name = "04-skills-tracker", wait = 20,
	  act = function()
		lf.test.assert_eq(lf.chargen.accept(), "done", "the summary accepts")
		quiet = 0
	  end,
	  after = function()
		if on_front_end or lf.test.count("world-ready") == 0 then
			return false
		end
		-- the new game's message boxes (the tutorial question, the
		-- letters): closed until none came for a second
		if lf.ui.is_open("message-box") then
			while lf.ui.is_open("message-box") do
				lf.ui.close("message-box")
			end
			quiet = 0
			return false
		end
		quiet = quiet + 1
		if quiet < 60 then
			return false
		end
		if not lf.ui.is_open("skills") then
			lf.test.assert_eq(lf.progression.leveling(), "remastered", "the page's leveling")
			lf.test.assert_eq(lf.progression.specialisation(), "destruction", "the page's school")
			lf.config_set("world.time-scale", 0)
			lf.progression.set_base_skill("long-blade", 151)
			lf.progression.set_base_skill("destruction", 176)
			lf.progression.set_base_skill("lockpicking", 100)
			lf.progression.set_base_skill("medical", 163)
			lf.progression.set_base_skill("short-blade", 200)
			lf.test.assert(lf.character.window("skills"), "the skills tracker")
			lf.test.assert(lf.character.select("skills", "long-blade"), "Long Blade selected")
		end
		return true
	  end,
	  check = function()
		local details = lf.character.details("skills")
		lf.test.assert(string.find(details, "Mastery: 151, Master", 1, true) ~= nil,
		               "the milestone and the permanent value: " .. details)
		lf.test.assert(string.find(details, "Blade Dancer", 1, true) ~= nil, "the master perk")
	  end },
	{ name = "05-skills-banked", wait = 20,
	  act = function()
		-- every career skill at 163 banks part of its next point
		for _, skill in ipairs({ "medical", "etiquette", "streetwise", "jumping", "mercantile",
		                         "stealth", "destruction", "restoration", "illusion",
		                         "alteration", "thaumaturgy", "mysticism", "axe", "archery",
		                         "blunt-weapon", "critical-strike", "dodging" }) do
			lf.progression.set_base_skill(skill, 163)
			lf.progression.tally(skill, 20000)
		end
		lf.progression.check_skills()
		banked = nil
		for _, skill in ipairs(SKILLS) do
			if banked == nil and lf.progression.skill_progress(skill) > 0 then
				banked = skill
			end
		end
		lf.test.assert(banked ~= nil, "a career skill banked part of its next point")
		lf.test.assert(lf.character.select("skills", banked), banked .. " selected")
	  end,
	  check = function()
		lf.test.assert(string.find(lf.character.details("skills"), "softcap", 1, true) ~= nil,
		               "the ladder's line")
	  end },
}

local index = 1
local phase = "act"
local frames = 0

local function advance()
	local step = steps[index]
	on_front_end = lf.event_get("front-end") == true
	if step == nil then
		return
	end
	frames = frames + 1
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
			if step.shot == false then
				phase = "shot"
			else
				lf.test.screenshot(step.name .. ".png")
				phase = "shot"
			end
			frames = 0
		end
	elseif phase == "shot" then
		if step.shot == false or lf.test.screenshot_done() then
			if step.check then
				step.check()
			end
			index = index + 1
			phase = "act"
			frames = 0
			if index > #steps then
				lf.log("all", #steps, "steps done")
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
