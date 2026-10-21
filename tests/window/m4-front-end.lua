-- m4-front-end.lua - milestone 4 front end as the player sees it: the
-- intro, the title menu, the options window, every character creation
-- window, and the game the created character starts
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- window-start: -s ui.main-menu=classic
--
-- (The window-start line above makes `make test-window` launch this
-- script without --new-game, so the run opens on the intro; since M8 it
-- asks for the classic title, which the full main menu replaced as the
-- default: m8-front-end.lua photographs that one.)  Run
-- by `make test-window` (see tests/window/README.org) from inside the
-- screenshot directory as
--   librefall --no-sound --no-yaml-config --no-c-config --no-mods --seed 1 \
--             --saves-dir DIR --script tests/window/m4-front-end.lua
--
-- A windowed run that opens on the front end loads its --script with
-- the front end, before the window runs; draw-hud fires every drawn
-- frame (front-end true while the intro, title or creation is shown),
-- and lf.chargen.begin() at the creation takes the front end's own
-- creation, so its windows follow every step.  Each step acts, waits,
-- writes a PNG (lf.test.screenshot) and checks the stage.  What to look
-- for in the PNGs (docs/game/front-end.org, docs/ui/chargen.org): the
-- intro cinematic drawn full screen; the classic title (PICK03I0.IMG)
-- filling the 320x200 canvas with its buttons; the options window over
-- the title; the race map, then every creation window centred with its
-- art and text (the questionnaire's suggested class as a Yes / No box,
-- no message box left over a later window); the summary with the
-- character's statistics; Privateer's Hold with the created character's
-- HUD; the death screen, and the title menu a click on it returns to.

-- drawn frames a step may wait for its screenshot or condition
local SHOT_LIMIT = 600
local WAIT_LIMIT = 6000

-- the LfSkill nicks; the bonus skill pools accept only the class's own
local SKILLS = {
	"medical", "etiquette", "streetwise", "jumping", "orcish", "harpy",
	"giantish", "dragonish", "nymph", "daedric", "spriggan", "centaurian",
	"impish", "lockpicking", "mercantile", "pickpocket", "stealth",
	"swimming", "climbing", "backstabbing", "dodging", "running",
	"destruction", "restoration", "illusion", "alteration", "thaumaturgy",
	"mysticism", "short-blade", "long-blade", "hand-to-hand", "axe",
	"blunt-weapon", "archery", "critical-strike"
}

lf.test.watch("video-started")
lf.test.watch("character-created")
lf.test.watch("new-game")
lf.test.watch("world-ready")

-- the script loads with the front end, before any frame
lf.test.assert(lf.frontend.stage() == "intro" or lf.frontend.stage() == "title",
               "the run opens on the intro or the title (" .. lf.frontend.stage() .. ")")

-- the front-end flag of the draw-hud being handled
on_front_end = true

-- the character's name, set at the name step
character = nil

local steps = {
	{ name = "01-intro", wait = 120,
	  check = function()
		-- an install without the cinematics goes straight to the title
		if lf.frontend.stage() == "intro" then
			lf.test.assert(lf.test.count("video-started") > 0, "an intro video started")
		else
			lf.log("no intro cinematic found; the title shows at once")
		end
	  end },
	{ name = "02-title", wait = 30,
	  act = function()
		lf.frontend.skip_video()
	  end,
	  check = function()
		lf.test.assert_eq(lf.frontend.stage(), "title", "the title menu follows the intro")
		lf.test.assert(on_front_end, "draw-hud marks the front end")
	  end },
	{ name = "03-options", wait = 20,
	  act = function()
		lf.ui.open("options")
	  end,
	  check = function()
		lf.test.assert(lf.ui.is_open("options"), "the options window opens over the title")
		lf.ui.close("options")
	  end },
	{ name = "04-chargen-race", wait = 30,
	  act = function()
		lf.test.assert(lf.frontend.new_game(), "New Game")
	  end,
	  check = function()
		lf.test.assert_eq(lf.frontend.stage(), "chargen", "New Game opens character creation")
		lf.test.assert_eq(lf.chargen.begin(), "race", "the front end's creation at the race map")
	  end },
	{ name = "05-chargen-gender", wait = 20,
	  act = function()
		lf.test.assert_eq(lf.chargen.race("breton"), "gender", "race -> gender")
	  end },
	{ name = "06-chargen-class-method", wait = 20,
	  act = function()
		lf.test.assert_eq(lf.chargen.gender("male"), "class-method", "gender -> class method")
	  end },
	{ name = "07-chargen-class-question", wait = 20,
	  act = function()
		lf.test.assert_eq(lf.chargen.class_method(true), "class-questions", "the questionnaire")
	  end },
	{ name = "08-chargen-class-suggested", wait = 20,
	  act = function()
		local step, answers = "class-questions", 0
		while answers < 10 do
			step = lf.chargen.answer_class(answers % 3)
			answers = answers + 1
		end
		lf.test.assert_eq(step, "class-questions", "the suggestion waits for Yes / No")
		lf.test.assert(lf.chargen.suggested_class() ~= nil, "the questionnaire suggests a class")
	  end },
	{ name = "08b-chargen-biography-method", wait = 20,
	  act = function()
		-- the player's Yes on the suggestion box
		lf.test.assert(lf.ui.click("ChargenWindowConfirmYes"), "Yes takes the class")
		lf.test.assert_eq(lf.chargen.step(), "biography-method",
		                  "the class result leads to the biography")
	  end },
	{ name = "09-chargen-biography-question", wait = 20,
	  act = function()
		lf.test.assert_eq(lf.chargen.biography_method(true), "biography-questions",
		                  "the biography by hand")
	  end },
	{ name = "10-chargen-name", wait = 20,
	  act = function()
		local step, answers = "biography-questions", 0
		while step == "biography-questions" do
			step = lf.chargen.answer_biography(0)
			answers = answers + 1
			lf.test.assert(answers <= 20, "twenty biography questions at most")
		end
		lf.test.assert_eq(step, "name", "the biography leads to the name")
		-- the biography's reputation note shows over the name window
	  end },
	{ name = "10b-chargen-name-clear", wait = 20,
	  act = function()
		-- the player clicks the note away (a click anywhere closes it)
		if lf.ui.click("ChargenWindowMessage") then
			lf.log("the reputation note was dismissed")
		end
		lf.test.assert(not pcall(lf.ui.click, "ChargenWindowMessage"),
		               "no message box left over the name window")
	  end },
	{ name = "11-chargen-face", wait = 20,
	  act = function()
		character = lf.chargen.random_name()
		lf.test.assert(character ~= nil, "NAMEGEN gives a name")
		lf.test.assert_eq(lf.chargen.name(character), "face", "name -> face")
	  end },
	{ name = "12-chargen-bonus-stats", wait = 20,
	  act = function()
		lf.test.assert_eq(lf.chargen.face(2), "bonus-stats", "the face rolls the attributes")
	  end },
	{ name = "13-chargen-bonus-skills", wait = 20,
	  act = function()
		lf.chargen.add_attribute("strength", lf.chargen.bonus_points())
		lf.test.assert_eq(lf.chargen.next(), "bonus-skills", "attributes -> skills")
	  end },
	{ name = "14-chargen-reflexes", wait = 20,
	  act = function()
		for _, skill in ipairs(SKILLS) do
			while pcall(lf.chargen.add_skill, skill, 1) do
			end
		end
		lf.test.assert_eq(lf.chargen.next(), "reflexes", "skills -> reflexes")
	  end },
	{ name = "15-chargen-summary", wait = 20,
	  act = function()
		lf.test.assert_eq(lf.chargen.reflexes("average"), "summary", "reflexes -> summary")
	  end },
	{ name = "16-game-start", wait = 90,
	  act = function()
		-- the summary's button: the front end starts the game
		lf.test.assert_eq(lf.chargen.accept(), "done", "the summary accepts")
	  end,
	  after = function()
		-- the loading screen fires no draw-hud; the first world frame does
		return not on_front_end and lf.test.count("world-ready") > 0
	  end,
	  check = function()
		lf.test.assert(lf.chargen.start(), "the front end started the game")
		lf.test.assert_eq(lf.frontend.stage(), "game", "the game runs")
		lf.test.assert_eq(lf.test.count("character-created"), 1, "character-created fired")
		lf.test.assert_eq(lf.test.count("new-game"), 1, "one new game")
		lf.test.assert_eq(lf.player.name(), character, "the created character plays")
		lf.test.assert_eq(lf.world.location(), "Privateer's Hold", "the start location")
		lf.log("started as", character, "the", lf.player.class(), "in", lf.world.location())
	  end },
	{ name = "17-death-screen", wait = 240,
	  act = function()
		lf.entity.kill(lf.entity.player())
	  end,
	  after = function()
		return lf.ui.is_open("death")
	  end },
	{ name = "18-title-after-death", wait = 30,
	  act = function()
		lf.test.assert_eq(lf.frontend.stage(), "game", "the dead player is still in the game")
	  end,
	  after = function()
		-- the death screen takes a click once its art shows (three
		-- seconds); the click returns to the title menu
		if lf.frontend.stage() == "game" then
			pcall(lf.ui.click, "DeathScreen")
			return false
		end
		return on_front_end
	  end,
	  check = function()
		lf.test.assert_eq(lf.frontend.stage(), "title", "a death returns to the title")
		lf.test.assert(not lf.ui.any_open(), "the death screen closed")
	  end },
}

local index = 1
local phase = "act"
local frames = 0

function frame(event)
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
			frames = 0
			if index > #steps then
				lf.log("all", #steps, "screenshots taken")
				lf.test.quit(0)
			end
		else
			lf.test.assert(frames < SHOT_LIMIT, step.name .. ": the screenshot is written")
		end
	end
end

lf.on("draw-hud", "frame")
