-- cert.lua - shared helpers of the certification scripts (tests/certify)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Loaded with `local cert = require("lib.cert")` (the script's directory
-- is the Lua search path).  Not a certification itself: `make
-- test-certify` only runs tests/certify/*.lua.
--
-- What it gives the scripts:
--   cert.run(steps)        the state machine: a list of {name, fn [, limit]};
--                          fn() runs once per post-update tick and returns
--                          true when its step is done (anything else: wait);
--                          a step waiting past its limit (ticks, default
--                          WAIT) fails; after the last step the run quits 0
--   cert.uid(name)         the uid and status of a quest's newest run
--   cert.status(name)      the status of a quest's newest run, nil when none
--   cert.answers(map)      answers quest prompts: map[quest] is the button
--                          (0 yes, 1 no); unlisted quests get yes
--   cert.skip_hours(h)     a step function passing h game hours, 12 per tick
--   cert.chargen(opts)     the whole classic character creation, scripted
--   cert.find_item(name)   the uid of the first inventory stack named name
--   cert.items()           the set of inventory uids (for "what is new")
--   cert.save(slot), cert.load(slot)   a named save and its load, checked
--   cert.describe(name)    logs lf.test.quest_describe() of a quest
--
-- Every action of the harness (lf.test.quest_goto, quest_meet,
-- quest_defeat, quest_take) does what the player would do through the
-- game's own paths; a script that uses an explicit shortcut
-- (lf.quest.set_task, lf.quest.set_global) says why in a comment.

local cert = {}

-- ticks a step may wait by default (60 game seconds at 60 Hz)
cert.WAIT = 3600

-- the LfSkill nicks, for the bonus skill pools
cert.SKILLS = {
	"medical", "etiquette", "streetwise", "jumping", "orcish", "harpy",
	"giantish", "dragonish", "nymph", "daedric", "spriggan", "centaurian",
	"impish", "lockpicking", "mercantile", "pickpocket", "stealth",
	"swimming", "climbing", "backstabbing", "dodging", "running",
	"destruction", "restoration", "illusion", "alteration", "thaumaturgy",
	"mysticism", "short-blade", "long-blade", "hand-to-hand", "axe",
	"blunt-weapon", "archery", "critical-strike"
}

-- --- quests ---

-- the uid and status of the newest run of quest @name, nil when none
function cert.uid(name)
	local uid, status = nil, nil
	for entry in string.gmatch(lf.quest.list(), "[^,]+") do
		local u, q, s = string.match(entry, "^(%d+):([^:]*):(.*)$")
		if q == name and (uid == nil or tonumber(u) > uid) then
			uid, status = tonumber(u), s
		end
	end
	return uid, status
end

-- the status of the newest run of quest @name, nil when none
function cert.status(name)
	local _, status = cert.uid(name)
	return status
end

-- logs the description of the newest run of quest @name
function cert.describe(name)
	local uid = cert.uid(name)
	if uid ~= nil then
		lf.log("describe:\n" .. tostring(lf.test.quest_describe(uid)))
	else
		lf.log("describe: no run of " .. name)
	end
end

-- logs the description of every active run (a failing step's context)
function cert.describe_all()
	for entry in string.gmatch(lf.quest.list(), "[^,]+") do
		local u, q, s = string.match(entry, "^(%d+):([^:]*):(.*)$")
		if s == "active" then
			lf.log("describe:\n" .. tostring(lf.test.quest_describe(tonumber(u))))
		end
	end
end

-- the prompts' answers: quest name -> button
local prompt_answers = {}
local prompts_seen = {}

function cert_on_prompt(ev)
	local quest = ev:get("quest")
	local button = prompt_answers[quest]
	if button == nil then
		button = 0
	end
	prompts_seen[#prompts_seen + 1] = quest .. ":" .. tostring(ev:get("message"))
	lf.log("prompt", quest, ev:get("message"), "answered", button)
	lf.quest.answer(ev:get("prompt"), button)
	return true
end

-- answers quest prompts (0 yes, 1 no) per quest; unlisted quests say yes
function cert.answers(map)
	for quest, button in pairs(map) do
		prompt_answers[quest] = button
	end
end

-- the prompts answered so far, "QUEST:MESSAGE" each
function cert.prompts()
	return prompts_seen
end

lf.on("quest-prompt", "cert_on_prompt")

-- --- time ---

-- a step function that passes @hours game hours (at most 12 per tick,
-- through lf.world.advance_to_hour, as waiting or resting would)
function cert.skip_hours(hours)
	local left = hours
	return function()
		if left <= 0 then
			left = hours
			return true
		end
		local step = math.min(12, math.max(1, math.floor(left)))
		local target = (math.floor(lf.world.hour()) + step) % 24
		local passed = lf.world.advance_to_hour(target)
		if passed == nil or passed <= 0 then
			passed = 24
		end
		left = left - passed
		return false
	end
end

-- --- inventory ---

-- the set of inventory uids now
function cert.items()
	local set = {}
	for i = 0, lf.items.count() - 1 do
		set[lf.items.uid(i)] = lf.items.name(i)
	end
	return set
end

-- the uid of the first inventory stack whose name contains @name
function cert.find_item(name)
	for i = 0, lf.items.count() - 1 do
		if string.find(lf.items.name(i), name, 1, true) then
			return lf.items.uid(i)
		end
	end
	return nil
end

-- --- saves ---

-- saves into a named slot and checks it exists
function cert.save(slot)
	lf.test.assert(lf.save.save(slot), "saved " .. slot)
	lf.test.assert(lf.save.exists(slot), "the save " .. slot .. " exists")
end

-- loads a named slot
function cert.load(slot)
	lf.test.assert(lf.save.load(slot), "loaded " .. slot)
end

-- --- character creation ---

-- the whole classic character creation (race, gender, the class
-- questionnaire, the biography by hand, a NAMEGEN name, a face, every
-- bonus point, reflexes, the summary), then lf.chargen.start(): a new
-- game with the character at the configured start.  @opts: race,
-- gender, attribute (where the bonus points go), reflexes.  Returns the
-- name.
function cert.chargen(opts)
	opts = opts or {}
	local race = opts.race or "breton"
	local gender = opts.gender or "male"
	lf.test.assert_eq(lf.chargen.begin(), "race", "a creation starts at the race map")
	lf.test.assert_eq(lf.chargen.race(race), "gender", "race -> gender")
	lf.test.assert_eq(lf.chargen.gender(gender), "class-method", "gender -> class method")
	lf.test.assert_eq(lf.chargen.class_method(true), "class-questions", "the questionnaire")
	local step = "class-questions"
	local answers = 0
	while step == "class-questions" and lf.chargen.suggested_class() == nil do
		step = lf.chargen.answer_class(answers % 3)
		answers = answers + 1
		lf.test.assert(answers <= 10, "ten class questions at most")
	end
	lf.test.assert(lf.chargen.suggested_class() ~= nil, "the questionnaire suggests a class")
	lf.test.assert_eq(lf.chargen.confirm_class(true), "biography-method", "Yes to the class")
	lf.test.assert_eq(lf.chargen.biography_method(true), "biography-questions",
	                  "the biography by hand")
	step = "biography-questions"
	local bio = 0
	while step == "biography-questions" do
		step = lf.chargen.answer_biography(0)
		bio = bio + 1
		lf.test.assert(bio <= 20, "twenty biography questions at most")
	end
	lf.test.assert_eq(step, "name", "the biography leads to the name")
	local name = lf.chargen.random_name()
	lf.test.assert(name ~= nil and #name > 0, "NAMEGEN gives a name")
	lf.test.assert_eq(lf.chargen.name(name), "face", "name -> face")
	lf.test.assert_eq(lf.chargen.face(3), "bonus-stats", "the face rolls the attributes")
	lf.chargen.add_attribute(opts.attribute or "strength", lf.chargen.bonus_points())
	lf.test.assert_eq(lf.chargen.bonus_points(), 0, "every attribute point placed")
	lf.test.assert_eq(lf.chargen.next(), "bonus-skills", "attributes -> skills")
	for _, skill in ipairs(cert.SKILLS) do
		while pcall(lf.chargen.add_skill, skill, 1) do
		end
	end
	lf.test.assert_eq(lf.chargen.next(), "reflexes", "skills -> reflexes")
	lf.test.assert_eq(lf.chargen.reflexes(opts.reflexes or "average"), "summary",
	                  "reflexes -> summary")
	lf.test.assert_eq(lf.chargen.accept(), "done", "the summary accepts")
	lf.test.assert(lf.chargen.start(), "the new game starts with the created character")
	lf.test.assert_eq(lf.player.name(), name, "the player is the created character")
	return name
end

-- --- the state machine ---

-- runs @steps, one per post-update tick; see the header
function cert.run(steps)
	local index = 1
	local since = lf.test.ticks()
	lf.log("cert: step 1/" .. #steps .. " " .. steps[1][1])
	function cert_tick()
		local step = steps[index]
		if step == nil then
			return
		end
		local limit = step[3] or cert.WAIT
		lf.test.assert(lf.test.ticks() - since <= limit,
		               "step " .. step[1] .. " finished within " .. limit .. " ticks")
		-- a step that raises fails the run (a handler's error alone would
		-- only be logged and, after 16 in a row, disconnect the handler)
		local ok, done = pcall(step[2])
		if not ok then
			lf.log("cert: step " .. step[1] .. " raised: " .. tostring(done))
			cert.describe_all()
			lf.test.quit(1)
			steps = {}
			return
		end
		if done == true then
			index = index + 1
			since = lf.test.ticks()
			if steps[index] == nil then
				lf.log("cert: all " .. #steps .. " steps passed at tick " .. lf.test.ticks())
				lf.test.quit(0)
			else
				lf.log("cert: step " .. index .. "/" .. #steps .. " " .. steps[index][1] ..
				       " at tick " .. lf.test.ticks())
			end
		end
	end
	lf.on("post-update", "cert_tick")
end

return cert
