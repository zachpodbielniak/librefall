-- m4-chargen.lua - milestone 4 character creation and the start it leads to, headless
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` (see tests/play/README.org) as
--   librefall --no-window --no-yaml-config --no-c-config --no-mods \
--             --new-game --seed 1 --fixed-dt 0.0166 --frames N \
--             --saves-dir DIR --script tests/play/m4-chargen.lua
--
-- Headless runs start with the quick-start character; the script then
-- creates a character on the real data through lf.chargen with the rules
-- of the classic windows: race and gender (a male Breton), the class questionnaire from
-- CLASSES.DAT (ten answers), the biography questionnaire from BIOG*.TXT
-- answered by hand (its effects applied), a NAMEGEN name, a face, every
-- bonus attribute and skill point, the reflexes, the summary.
-- lf.chargen.start() begins a new game with that character
-- (character-created, new-game) at the configured start
-- (start.in-dungeon: Privateer's Hold).  The script checks every
-- character-created field against the player, the player's attributes
-- and skills against the creation document (skills plus the biography's
-- skill effects, applied as the game starts), the start location by
-- name, then the lighting and music of the start: the torch burns, the
-- dungeon is dark apart from its point lights, the song manager picks a
-- dungeon playlist and a song from MIDI.BSA, the ambience is the dungeon
-- preset (all simulation state, no audio device needed); and quits 0.
-- Progression and resting are tests/play/m4-progression.lua.

-- ticks the song manager and the lighting get before they are checked
local SETTLE_TICKS = 300

-- the LfAttribute nicks
local ATTRIBUTES = {
	"strength", "intelligence", "willpower", "agility", "endurance",
	"personality", "speed", "luck"
}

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
lf.test.watch("music-changed")

-- --- 1. character creation (top level, right after world-ready) ---

lf.test.assert_eq(lf.chargen.begin(), "race", "a creation starts at the race map")
lf.test.assert_eq(lf.chargen.race("breton"), "gender", "race -> gender")
lf.test.assert_eq(lf.chargen.gender("male"), "class-method", "gender -> class method")
lf.test.assert_eq(lf.chargen.class_method(true), "class-questions", "the questionnaire")
local step = "class-questions"
local answers = 0
while step == "class-questions" and lf.chargen.suggested_class() == nil do
	lf.test.assert_eq(lf.chargen.question(), answers, "the questions come in order")
	step = lf.chargen.answer_class(answers % 3)
	answers = answers + 1
	lf.test.assert(answers <= 10, "ten class questions at most")
end
lf.test.assert_eq(answers, 10, "ten class questions")
-- the suggested class waits for Yes / No (DFU EndQuestions)
lf.test.assert_eq(step, "class-questions", "the suggestion waits for an answer")
local suggested = lf.chargen.suggested_class()
lf.test.assert(suggested ~= nil, "the questionnaire suggests a class")
lf.test.assert(not pcall(lf.chargen.answer_class, 0), "no eleventh question")
step = lf.chargen.confirm_class(true)
lf.test.assert_eq(step, "biography-method", "Yes to the class leads to the biography")
lf.log("the questionnaire suggested", suggested)
lf.test.assert_eq(lf.chargen.biography_method(true), "biography-questions",
                 "the biography questionnaire by hand")
local bio_answers = 0
step = "biography-questions"
while step == "biography-questions" do
	lf.test.assert_eq(lf.chargen.question(), bio_answers, "the biography questions come in order")
	step = lf.chargen.answer_biography(0)
	bio_answers = bio_answers + 1
	lf.test.assert(bio_answers <= 20, "twenty biography questions at most")
end
lf.test.assert(bio_answers >= 10, "the biography asks at least ten questions")
lf.test.assert_eq(step, "name", "the biography leads to the name")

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
lf.test.assert_eq(lf.chargen.reflexes("high"), "summary", "reflexes -> summary")

-- the finished document: attributes, skills and the biography's skill
-- effects, which the new game adds to the player's skills (DFU applies
-- BiogFile.ApplyEffects in StartGameBehaviour, after the bonus skills)
local doc_attributes, doc_skills, bio_skills = {}, {}, {}
local bio_skill_effects = 0
for _, attribute in ipairs(ATTRIBUTES) do
	doc_attributes[attribute] = lf.chargen.attribute(attribute)
	lf.test.assert(doc_attributes[attribute] > 0, "document attribute " .. attribute)
end
for _, skill in ipairs(SKILLS) do
	doc_skills[skill] = lf.chargen.skill(skill)
	bio_skills[skill] = lf.chargen.biography_skill(skill)
	if bio_skills[skill] ~= 0 then
		bio_skill_effects = bio_skill_effects + 1
	end
end
lf.test.assert_eq(lf.chargen.accept(), "done", "the summary accepts")
-- character-created carries the document the new game was built from
created = nil
function on_created(ev)
	created = {
		name = lf.event_get("name"),
		race = lf.event_get("race"),
		gender = lf.event_get("gender"),
		class = lf.event_get("class"),
		reflexes = lf.event_get("reflexes"),
		class_index = lf.event_get("class-index"),
		custom = lf.event_get("custom-class"),
		has_player = lf.event_has("player"),
	}
end
lf.on("character-created", "on_created")

lf.test.assert(lf.chargen.start(), "the new game starts with the created character")

lf.test.assert_eq(lf.test.count("character-created"), 1, "character-created fired")
lf.test.assert_eq(lf.test.count("new-game"), 1, "new-game fired")
lf.test.assert(created ~= nil, "the character-created handler ran")
lf.test.assert_eq(created.name, name, "character-created: the name")
lf.test.assert_eq(created.race, "breton", "character-created: the race")
lf.test.assert_eq(created.gender, "male", "character-created: the gender")
lf.test.assert_eq(created.reflexes, "high", "character-created: the reflexes")
lf.test.assert_eq(created.class, lf.player.class(), "character-created: the class is the player's")
lf.test.assert(created.class_index >= 0 and created.class_index <= 17,
               "character-created: a classic class from the questionnaire (" ..
               tostring(created.class_index) .. ")")
lf.test.assert_eq(created.custom, false, "character-created: not a custom class")
lf.test.assert(created.has_player, "character-created: carries the player")
lf.test.assert_eq(lf.player.name(), name, "the player is the created character")

-- the player is the document: every attribute as rolled and placed,
-- every skill as rolled and placed plus its biography effect (0 .. 100)
for _, attribute in ipairs(ATTRIBUTES) do
	lf.test.assert_eq(lf.entity.attribute(attribute), doc_attributes[attribute],
	                  "the player's " .. attribute .. " is the document's")
end
for _, skill in ipairs(SKILLS) do
	local want = math.max(0, math.min(100, doc_skills[skill] + bio_skills[skill]))
	lf.test.assert_eq(lf.entity.skill(skill), want,
	                  "the player's " .. skill .. " is the document's " .. doc_skills[skill] ..
	                  " with the biography's " .. bio_skills[skill])
end
lf.log("the player matches the document: 8 attributes,", #SKILLS, "skills,",
       bio_skill_effects, "with biography effects")
lf.test.assert_eq(lf.world.space(), "dungeon", "start.in-dungeon puts the character in a dungeon")
lf.test.assert_eq(lf.world.location(), "Privateer's Hold", "the start location")
lf.test.assert(lf.player.health() > 0, "the character is alive")
lf.test.assert_eq(lf.player.health(), lf.player.max_health(), "the character starts unhurt")
lf.test.assert(lf.items.gold() > 0, "the character carries gold")
lf.config_set("debug.god-mode", true)
lf.log("created", name, "the", created.class, "(class", created.class_index .. ")",
       "with", skill_points, "bonus skill points,", bio_answers, "biography answers,",
       lf.items.gold(), "gold, in", lf.world.location())

-- --- helpers ---

local state = "settle"
local since = lf.test.ticks()

local function enter(next_state)
	lf.log("step", state, "->", next_state, "at tick", lf.test.ticks())
	state = next_state
	since = lf.test.ticks()
end

local function waited()
	return lf.test.ticks() - since
end

-- --- the steps, one per tick ---

function tick()
	if state == "settle" then
		-- lighting, music and ambience of the dungeon start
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
		enter("done")
	elseif state == "done" then
		lf.log("hooks:", lf.test.log())
		lf.test.quit(0)
	end
end

lf.on("post-update", "tick")
