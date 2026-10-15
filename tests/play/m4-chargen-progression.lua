-- m4-chargen-progression.lua - milestone 4 end to end, headless
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` (see tests/play/README.org) as
--   librefall --no-window --no-yaml-config --no-c-config --no-mods \
--             --new-game --seed 1 --fixed-dt 0.0166 --frames N \
--             --saves-dir DIR --script tests/play/m4-chargen-progression.lua
--
-- Headless runs start with the quick-start character; the script then
-- plays milestone 4 on the real data:
--   1. character creation through lf.chargen with the rules of the
--      classic windows: race, gender, the class questionnaire from
--      CLASSES.DAT (ten answers), a random biography from BIOG*.TXT, a
--      NAMEGEN name, a face, every bonus attribute and skill point, the
--      reflexes, the summary; lf.chargen.start() begins a new game with
--      that character (character-created, new-game) at the configured
--      start (start.in-dungeon: Privateer's Hold);
--   2. lighting and music of the start: the torch burns, the dungeon is
--      dark apart from its point lights, the song manager picks a
--      dungeon playlist and a song from MIDI.BSA, the ambience is the
--      dungeon preset (all simulation state, no audio device needed);
--   3. progression: jumping tallies the jumping skill, running drains
--      fatigue, the starting gear does not encumber;
--   4. rest: either refused because enemies are near (the Privateer's
--      Hold start) or an hour passes and rest-end fires;
-- and quits 0.  A step that never finishes fails on its wait limit.

-- ticks a step may take (60 s at 60 Hz)
local WAIT_LIMIT = 3600
-- ticks the song manager and the lighting get before they are checked
local SETTLE_TICKS = 300
-- jumps the player makes for the jumping tally
local JUMPS = 6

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

lf.test.watch("character-created")
lf.test.watch("new-game")
lf.test.watch("rest-start")
lf.test.watch("rest-end")
lf.test.watch("music-changed")

-- --- 1. character creation (top level, right after world-ready) ---

lf.test.assert_eq(lf.chargen.begin(), "race", "a creation starts at the race map")
lf.test.assert_eq(lf.chargen.race("breton"), "gender", "race -> gender")
lf.test.assert_eq(lf.chargen.gender("female"), "class-method", "gender -> class method")
lf.test.assert_eq(lf.chargen.class_method(true), "class-questions", "the questionnaire")
local step = "class-questions"
local answers = 0
while step == "class-questions" do
	lf.test.assert_eq(lf.chargen.question(), answers, "the questions come in order")
	step = lf.chargen.answer_class(answers % 3)
	answers = answers + 1
	lf.test.assert(answers <= 10, "ten class questions at most")
end
lf.test.assert_eq(answers, 10, "ten class questions")
lf.test.assert_eq(step, "biography-method", "the class result leads to the biography")
lf.test.assert_eq(lf.chargen.biography_method(false), "name", "a random biography")

local name = lf.chargen.random_name()
lf.test.assert(name ~= nil and #name > 0, "NAMEGEN gives a name")
lf.test.assert_eq(lf.chargen.name(name), "face", "name -> face")
lf.test.assert_eq(lf.chargen.face(3), "bonus-stats", "the face rolls the attributes")

local points = lf.chargen.bonus_points()
lf.test.assert(points > 0, "bonus attribute points to place")
lf.chargen.add_attribute("willpower", points)
lf.test.assert_eq(lf.chargen.bonus_points(), 0, "every attribute point placed")
lf.test.assert_eq(lf.chargen.next(), "bonus-skills", "attributes -> skills")

local skill_points = 0
for _, skill in ipairs(SKILLS) do
	while pcall(lf.chargen.add_skill, skill, 1) do
		skill_points = skill_points + 1
	end
end
lf.test.assert(skill_points > 0, "bonus skill points placed in the class's pools")
lf.test.assert_eq(lf.chargen.next(), "reflexes", "skills -> reflexes")
lf.test.assert_eq(lf.chargen.reflexes("average"), "summary", "reflexes -> summary")
lf.test.assert_eq(lf.chargen.accept(), "done", "the summary accepts")
lf.test.assert(lf.chargen.start(), "the new game starts with the created character")

lf.test.assert_eq(lf.test.count("character-created"), 1, "character-created fired")
lf.test.assert_eq(lf.test.count("new-game"), 1, "new-game fired")
lf.test.assert_eq(lf.player.name(), name, "the player is the created character")
lf.test.assert_eq(lf.world.space(), "dungeon", "start.in-dungeon puts the character in Privateer's Hold")
lf.test.assert(lf.player.health() > 0, "the character is alive")
lf.config_set("debug.god-mode", true)
lf.log("created", name, "the", lf.player.class(), "with", skill_points, "bonus skill points")

-- --- helpers ---

local state = "settle"
local since = lf.test.ticks()
local jumps = 0
local jump_uses = 0
local fatigue_before = 0

local function enter(next_state)
	lf.log("step", state, "->", next_state, "at tick", lf.test.ticks())
	state = next_state
	since = lf.test.ticks()
end

local function waited()
	return lf.test.ticks() - since
end

local function within_limit(what)
	lf.test.assert(waited() < WAIT_LIMIT, what .. " within " .. WAIT_LIMIT .. " ticks")
end

-- --- the steps, one per tick ---

function tick()
	if state == "settle" then
		-- 2. lighting, music and ambience of the dungeon start
		if waited() < SETTLE_TICKS then
			return
		end
		lf.test.assert(lf.lighting.torch(), "the torch burns in the dungeon")
		lf.test.assert(lf.lighting.torch_radius() > 0, "the torch reaches")
		lf.test.assert(lf.lighting.ambient() < 0.5, "the dungeon ambient is dark")
		lf.test.assert(lf.lighting.lights() > 0, "LIGHT markers and light flats give point lights")
		lf.test.assert(not lf.lighting.sun(), "no sun in a dungeon")
		lf.log("lighting: ambient", lf.lighting.ambient(), "lights", lf.lighting.lights(),
		       "torch", lf.lighting.torch_radius())
		lf.test.assert(lf.music.environment() == "dungeon-interior" or
		               lf.music.environment() == "castle",
		               "the song manager knows the dungeon (" .. lf.music.environment() .. ")")
		lf.test.assert(lf.music.playlist() ~= "none", "a playlist for the dungeon")
		lf.test.assert(lf.music.song() ~= nil, "a song from MIDI.BSA")
		lf.test.assert(lf.test.count("music-changed") > 0, "music-changed fired")
		lf.test.assert_eq(lf.music.ambient_preset(), "dungeon", "the dungeon ambience")
		lf.log("music:", lf.music.environment(), lf.music.playlist(), lf.music.song())
		jump_uses = lf.progression.skill_uses("jumping")
		enter("jump")
	elseif state == "jump" then
		-- 3. a jump tallies the jumping skill
		within_limit("the jumps")
		if lf.player.grounded() then
			if jumps >= JUMPS then
				lf.test.assert(lf.progression.skill_uses("jumping") > jump_uses or
				               lf.progression.level() > 1,
				               "jumping tallied the jumping skill")
				lf.test.assert(lf.progression.encumbrance() < 1.0, "the starting gear does not encumber")
				lf.test.assert(lf.progression.speed_scale() > 0.0, "the player can move")
				fatigue_before = lf.progression.fatigue()
				lf.player.move(1, 0, true)
				enter("run")
			else
				lf.player.jump()
				jumps = jumps + 1
			end
		end
	elseif state == "run" then
		-- running for a while drains fatigue (or at least never adds)
		if waited() == 30 then
			lf.player.move(-1, 0, true)
		end
		if waited() < 60 then
			return
		end
		lf.player.stop()
		lf.test.assert(lf.progression.fatigue() <= fatigue_before, "running does not restore fatigue")
		enter("rest")
	elseif state == "rest" then
		-- 4. rest one hour, or a refusal with enemies near
		local ok, err = pcall(lf.progression.rest, "for-hours", 1)
		if ok then
			lf.test.assert(lf.progression.resting(), "the rest runs")
			enter("resting")
		else
			lf.log("rest refused:", err)
			lf.test.assert(tostring(err):find("enem") ~= nil, "a refused rest names the enemies")
			lf.test.assert(not lf.progression.resting(), "a refused rest does not run")
			enter("done")
		end
	elseif state == "resting" then
		within_limit("the rest")
		if not lf.progression.resting() then
			lf.test.assert_eq(lf.test.count("rest-end"), 1, "rest-end fired")
			lf.test.assert(lf.progression.hours_rested() >= 1, "an hour passed")
			enter("done")
		end
	elseif state == "done" then
		lf.log("hooks:", lf.test.log())
		lf.test.quit(0)
	end
end

lf.on("post-update", "tick")
