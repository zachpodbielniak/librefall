-- cert.lua - shared helpers of the certification scripts (tests/certify)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Loaded with `local cert = require("lib.cert")` (the script's directory
-- is the Lua search path).  Not a certification itself: `make
-- test-certify` only runs tests/certify/*.lua.
--
-- What it gives the scripts (docs/testing/certification.org, "The
-- script library"):
--   cert.run(steps)        the state machine: a list of {name, fn [, limit]};
--                          fn() runs once per post-update tick and returns
--                          true when its step is done (anything else: wait);
--                          a step waiting past its limit (ticks, default
--                          WAIT) or raising fails; after the last step the
--                          run quits 0, or 2 when there were blockers
--   cert.chargen(opts)     the whole classic character creation, scripted
--   cert.uid(name), cert.status(name)   a quest's newest run
--   cert.describe(name), cert.describe_all()   logs run descriptions
--   cert.answers(map)      answers quest prompts per quest (0 yes, 1 no)
--   cert.skip_hours(h)     a step function passing h game hours
--   cert.items(), cert.find_item(name)  the inventory
--   cert.save(slot), cert.load(slot)    a named save and its load
--   cert.find_building(p), cert.enter_building(p)   a building's door
--   cert.find_npc(accept)  a person of the active space
--   cert.act(a, uid, sym)  one harness action, people met by day
--   cert.resources(uid)    the run's resources from its description
--   cert.solve(uid)        plays a run to its end through the harness
--   cert.playbook(uid, b)  plays a run by a list written for it
--   cert.guild_steps(g), cert.initiation_steps(g)   a guild's first quest
--   cert.blocker(text)     records an engine gap (the run then quits 2)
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
-- gender, class (picked from the list instead of the questionnaire),
-- attribute (where the bonus points go), reflexes.  Returns the name.
function cert.chargen(opts)
	opts = opts or {}
	local race = opts.race or "breton"
	local gender = opts.gender or "male"
	lf.test.assert_eq(lf.chargen.begin(), "race", "a creation starts at the race map")
	lf.test.assert_eq(lf.chargen.race(race), "gender", "race -> gender")
	lf.test.assert_eq(lf.chargen.gender(gender), "class-method", "gender -> class method")
	local step
	if opts.class ~= nil then
		-- the class picked from the list
		lf.test.assert_eq(lf.chargen.class_method(false), "class-list", "the class list")
		lf.test.assert_eq(lf.chargen.class(opts.class), "biography-method",
		                  "the class " .. opts.class)
	else
		lf.test.assert_eq(lf.chargen.class_method(true), "class-questions", "the questionnaire")
		step = "class-questions"
		local answers = 0
		while step == "class-questions" and lf.chargen.suggested_class() == nil do
			step = lf.chargen.answer_class(answers % 3)
			answers = answers + 1
			lf.test.assert(answers <= 10, "ten class questions at most")
		end
		lf.test.assert(lf.chargen.suggested_class() ~= nil, "the questionnaire suggests a class")
		lf.test.assert_eq(lf.chargen.confirm_class(true), "biography-method", "Yes to the class")
	end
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

-- --- towns and halls ---

-- the key, block and record of the nearest building door whose building
-- name contains @pattern (plain text), nil when none has streamed in
function cert.find_building(pattern)
	local best, best_d = nil, nil
	local i = 0
	while true do
		local door = lf.world.building_door(i)
		if door == nil then
			break
		end
		local bx, by, record = string.match(lf.world.object_building(door), "^(%d+),(%d+),(%d+),")
		local key = tonumber(bx) * 65536 + tonumber(by) * 256 + tonumber(record)
		local name = lf.society.building_name(key)
		if name ~= nil and string.find(name, pattern, 1, true) then
			local dx = lf.world.object_x(door) - lf.player.x()
			local dz = lf.world.object_z(door) - lf.player.z()
			if best_d == nil or dx * dx + dz * dz < best_d then
				best = { door = door, key = key, name = name, bx = tonumber(bx), by = tonumber(by),
				         record = tonumber(record) }
				best_d = dx * dx + dz * dz
			end
		end
		i = i + 1
	end
	return best
end

-- a step function: walk up to the door of the nearest building named
-- like @pattern and open it (the real ray cast); waits for the town's
-- blocks to stream in.  Stores the building in cert.building.
function cert.enter_building(pattern)
	return function()
		if lf.world.space() == "interior" then
			lf.world.exit()
			return false
		end
		local b = cert.find_building(pattern)
		if b == nil then
			return false
		end
		lf.player.approach(b.door)
		local outcome = lf.player.activate()
		lf.test.assert_eq(outcome, "entered-building", "the door of " .. b.name .. " opens")
		cert.building = b
		lf.log("entered", b.name, "key", b.key)
		return true
	end
end

-- the load id of a person in the active space for whom @accept(id)
-- answers true, nil when none
function cert.find_npc(accept)
	for i = 0, lf.npc.count() - 1 do
		local id = lf.npc.id(i)
		if accept(id) then
			return id
		end
	end
	return nil
end

-- --- solving a quest through the harness ---

-- the resources of a run from lf.test.quest_describe(): a list of
-- { kind, symbol, state } (state: the text after the colon)
function cert.resources(uid)
	local text = lf.test.quest_describe(uid)
	local out = {}
	if text == nil then
		return out
	end
	for line in string.gmatch(text, "[^\n]+") do
		local kind, symbol, rest = string.match(line, "^  (%a+) ([^ ]+)(.*)$")
		if kind ~= nil then
			out[#out + 1] = { kind = kind, symbol = symbol, state = string.match(rest, ": (.*)$") or "",
			                  name = string.match(rest, '^ "([^"]*)"') }
		end
	end
	return out
end

-- one harness action (goto, meet, defeat, take): ok, error.  A person
-- who does not stand where they live while their hall or shop is closed
-- is met again at noon (the player waits for the opening hours).
function cert.act(action, uid, symbol)
	local ok, err = pcall(lf.test["quest_" .. action], uid, symbol)
	if not ok and action == "meet" and string.find(tostring(err), "does not stand", 1, true) then
		lf.log("waiting for the opening hours to meet", symbol)
		lf.world.advance_to_hour(12)
		ok, err = pcall(lf.test["quest_" .. action], uid, symbol)
	end
	return ok, err
end

-- one action of the player on a run, or nil: the foes placed somewhere,
-- the items lying somewhere, the persons placed somewhere, then the
-- questor, last the people at home; each tried a bounded number of
-- times while the run stays as it is (@tries: symbol -> count), people
-- at home once (@homes: symbol -> true)
local function next_action(uid, tries, homes)
	local res = cert.resources(uid)
	local function fresh(symbol, limit)
		return (tries[symbol] or 0) < limit
	end
	-- hidden (0x1) or destroyed (0x4) people are not there to meet
	local function present(r)
		local flags = tonumber(string.match(r.state, "%[flags 0x(%x+)%]") or "0", 16)
		return flags % 2 == 0 and math.floor(flags / 4) % 2 == 0
	end
	for _, r in ipairs(res) do
		if r.kind == "foe" and string.find(r.state, "placed at", 1, true) and
		   not string.find(r.state, "^[1-9]") and fresh(r.symbol, 1) then
			return "defeat", r.symbol
		end
	end
	for _, r in ipairs(res) do
		if r.kind == "item" and string.find(r.state, "^placed at") and fresh(r.symbol, 1) then
			return "take", r.symbol
		end
	end
	for _, r in ipairs(res) do
		if r.kind == "person" and string.find(r.state, "^placed at") and present(r) and
		   fresh(r.symbol, 2) then
			return "meet", r.symbol
		end
	end
	for _, r in ipairs(res) do
		if r.kind == "person" and string.find(r.state, "^questor at") and present(r) and
		   fresh(r.symbol, 2) then
			return "meet", r.symbol
		end
	end
	-- last: people the quest never placed, at their homes
	for _, r in ipairs(res) do
		if r.kind == "person" and string.find(r.state, "^home building") and present(r) and
		   homes[r.symbol] == nil then
			homes[r.symbol] = true
			return "meet", r.symbol
		end
	end
	return nil
end

-- a step function playing quest run @uid to its end through the
-- harness's actions (goto, meet, defeat, take), one action every
-- @gap ticks (default 30, the quest machine ticks at 10 Hz); done when
-- the run is no longer active.  People are met by cert.act().  Each
-- resource is tried a few times while the run stays as it is; whenever
-- the run changes (its description differs) every resource may be tried
-- again.  With nothing left to try the player waits six hours (quest
-- timers place people and items later) and tries again, at most @waits
-- times (default 40, ten days), then the run fails with the run's
-- description (with @soft the step returns the string "stalled"
-- instead, and the caller decides).  Each action and its outcome is
-- logged.
function cert.solve(uid, gap, waits, soft)
	gap = gap or 30
	waits = waits or 40
	local tries = {}
	local homes = {}
	local last = nil
	local seen = nil
	local waited = 0
	return function()
		local status = lf.quest.status(uid)
		if status ~= "active" then
			return true
		end
		if last ~= nil and lf.test.ticks() - last < gap then
			return false
		end
		last = lf.test.ticks()
		-- the run's state without its clocks' seconds
		local now = string.gsub(lf.test.quest_describe(uid) or "", "  clock [^\n]*\n", "")
		if now ~= seen then
			tries = {}
			seen = now
		end
		local action, symbol = next_action(uid, tries, homes)
		if action == nil then
			waited = waited + 1
			if waited > waits then
				for _, r in ipairs(cert.resources(uid)) do
					if r.kind == "person" and string.find(r.state, "^home building") then
						cert.blocker("quest run " .. uid .. ": person " .. r.symbol ..
						             " lives at home (" .. r.state .. ") but nobody stands " ..
						             "there: the quest world never places a person the " ..
						             "quest did not place (DFU Person.Tick / PlaceAtHome)")
					end
				end
				cert.describe_all()
				if soft then
					return "stalled"
				end
				lf.test.fail("quest run " .. uid .. " stalled: nothing left for the player to do")
			end
			lf.log("solve", uid, "waits six hours (" .. waited .. ")")
			lf.world.advance_to_hour((math.floor(lf.world.hour()) + 6) % 24)
			tries = {}
			return false
		end
		tries[symbol] = (tries[symbol] or 0) + 1
		local ok, err = cert.act(action, uid, symbol)
		lf.log("solve", uid, action, symbol, ok and "ok" or ("failed: " .. tostring(err)))
		return false
	end
end

-- a step function following @book, a playbook written for one quest
-- from its QBN logic: a list of
--   { "meet", symbol }  { "take", symbol }  { "defeat", symbol }
--   { "goto", symbol }  the harness's actions, which must succeed
--   { "task", name [, days] }  waits until the run's task is set, letting
--                       up to @days (default 21) pass six hours at a time
--   { "ended" }         waits until the run is no longer active
-- and the step is done when the book is finished and the run ended.
function cert.playbook(uid, book)
	local index = 1
	local waited = 0
	local pause = 0
	return function()
		if pause > 0 then
			pause = pause - 1
			return false
		end
		local entry = book[index]
		if entry == nil then
			return lf.quest.status(uid) ~= "active"
		end
		local what = entry[1]
		if what == "task" then
			if lf.quest.task(uid, entry[2]) or lf.test.quest_task_seen(nil, entry[2]) and
			   lf.quest.status(uid) ~= "active" then
				lf.log("playbook", uid, "task", entry[2], "set")
				index = index + 1
				waited = 0
				return false
			end
			waited = waited + 1
			lf.test.assert(waited <= (entry[3] or 21) * 4,
			               "task " .. entry[2] .. " set within " .. (entry[3] or 21) .. " days")
			lf.world.advance_to_hour((math.floor(lf.world.hour()) + 6) % 24)
			pause = 12
			return false
		elseif what == "ended" then
			return lf.quest.status(uid) ~= "active"
		elseif what == "drop" then
			-- the player drops the quest item where they stand (the real
			-- inventory path: inventory-changed, reason "drop", which a
			-- "dropped ... at" condition takes)
			local name = nil
			for _, r in ipairs(cert.resources(uid)) do
				if r.kind == "item" and r.symbol == entry[2] then
					name = r.name
				end
			end
			local item = name ~= nil and cert.find_item(name) or nil
			lf.test.assert(item ~= nil, "playbook: drop " .. entry[2] .. ": carried")
			lf.items.drop(item)
			lf.log("playbook", uid, "drop", entry[2], "ok")
			index = index + 1
			pause = 12
			return false
		end
		local ok, err = cert.act(what, uid, entry[2])
		lf.test.assert(ok, "playbook: " .. what .. " " .. entry[2] .. ": " .. tostring(err))
		lf.log("playbook", uid, what, entry[2], "ok", "at", lf.world.hour())
		index = index + 1
		pause = 12
		return false
	end
end

-- --- a guild's first quest ---

-- the steps that join a guild in a town's hall and play its first
-- quest: @g = {
--   town, region       where the hall is ("Daggerfall", "Daggerfall")
--   hall               a plain-text pattern of the hall's name
--   faction            the guild's faction name (lf.society.faction)
--   join               true: join through the guild's service (can_join,
--                      join); false: the guild is joined by its quest
--   giver(id)          optional: accepts the person who gives the quest
--                      (always one of the guild's own people)
--   playbooks          optional: quest name -> cert.playbook() list, for
--                      quests the generic solver cannot play
--   avoid              optional: quest name -> why another member's offer
--                      is taken instead (a known engine gap, logged)
-- }
-- The run's uid lands in g.uid, the quest's name in g.quest.
function cert.guild_steps(g)
	local faction = nil
	local gold = nil
	local reputation = nil
	local giver = nil
	return {
		{ "exit-the-hold", function()
			if lf.world.space() == "exterior" then
				return true
			end
			local door = lf.world.nearest("static-door")
			lf.player.approach(door)
			lf.test.assert_eq(lf.player.activate(), "exited", "out of Privateer's Hold")
			return true
		end },
		{ "travel-to-" .. g.town, function()
			local interrupted = lf.travel.go_to(g.town, g.region)
			lf.test.assert(not interrupted, "the trip to " .. g.town .. " went through")
			lf.test.assert_eq(lf.world.location(), g.town, "arrived at " .. g.town)
			-- by day: halls open at 11:00
			lf.world.advance_to_hour(12)
			return true
		end },
		{ "enter-the-hall", cert.enter_building(g.hall), 1800 },
		{ "join", function()
			faction = lf.society.faction(g.faction)
			lf.test.assert(faction ~= nil and faction > 0, g.faction .. " is a faction")
			lf.log("faction", g.faction, faction, "guild", lf.society.guild_kind(faction))
			if g.join then
				local can = lf.society.can_join(faction)
				lf.test.assert(can == true, "the player may join " .. g.faction .. ": " .. tostring(can))
				lf.test.assert(lf.society.join(faction), "joined " .. g.faction)
				lf.test.assert(lf.society.is_member(faction), "a member of " .. g.faction)
				lf.test.assert_eq(lf.society.rank(faction), 0, "at rank 0")
				lf.log("joined", g.faction, "as", tostring(lf.society.title(faction)))
			end
			return true
		end },
		{ "ask-for-work", function()
			if lf.npc.count() == 0 then
				return false
			end
			local kind = lf.society.guild_kind(faction)
			-- each question picks a quest (the guild's list, at random):
			-- the one asked is the one accepted
			local offers = {}
			giver = cert.find_npc(function(id)
				if g.giver ~= nil and not g.giver(id) then
					return false
				end
				-- a member of the guild (its own faction or one of its
				-- service factions), not a guest of another order
				local f = lf.npc.faction(id)
				if f == nil or f <= 0 or lf.society.guild_kind(f) ~= kind then
					return false
				end
				local ok, offer = pcall(lf.quest.offer, id)
				offers[id] = ok and offer or nil
				if ok and offer ~= nil and g.avoid ~= nil and g.avoid[offer] ~= nil then
					lf.log("passing over", offer, "offered by", lf.npc.name(id), ":", g.avoid[offer])
					return false
				end
				return ok and offer ~= nil
			end)
			lf.test.assert(giver ~= nil, "someone in " .. cert.building.name .. " offers work")
			g.quest = offers[giver]
			gold = lf.items.gold()
			reputation = lf.society.reputation(faction)
			lf.log("offer from", lf.npc.name(giver), "(", lf.npc.faction(giver), "):", g.quest)
			g.uid = lf.quest.accept(g.quest, giver)
			lf.test.assert(g.uid ~= nil and g.uid > 0, "the quest " .. g.quest .. " starts")
			return true
		end, 600 },
		{ "the-quest-runs", function()
			if lf.quest.status(g.uid) ~= "active" then
				return false
			end
			lf.log("journal:", lf.quest.log())
			cert.describe(g.quest)
			return true
		end, 120 },
		{ "play-the-quest", cert.solve_until_end(g), 60000 },
		{ "paid", function()
			cert.describe(g.quest)
			lf.test.assert(lf.quest.success(g.uid), g.quest .. " succeeded")
			lf.test.assert_eq(lf.test.quest_ended(g.quest), true, "quest-ended with success")
			lf.log("gold", gold, "->", lf.items.gold(), "reputation", reputation, "->",
			       lf.society.reputation(faction), "rank", lf.society.rank(faction))
			lf.test.assert(lf.items.gold() > gold or lf.society.reputation(faction) > reputation,
			               "the guild paid in gold or standing")
			lf.test.assert(lf.society.reputation(faction) > reputation,
			               "the guild's reputation rose")
			lf.test.assert(lf.society.is_member(faction), "still a member of " .. g.faction)
			return true
		end },
	}
end

-- the steps for a guild joined by its initiation quest (the Thieves
-- Guild, the Dark Brotherhood): @g = {
--   town, region       where the crimes are committed
--   faction            the guild's faction name
--   crime, count       the crime (LfCrime nick) and how many make the
--                      guild send its letter (classic: ten thefts,
--                      fifteen murders)
--   initiation         the initiation quest's name
-- }
-- The crimes, then up to four days outside for the guild's letter (the
-- quest starting by itself); when it never comes the gap is a blocker
-- and the initiation quest is started by name (an explicit shortcut, so
-- the rest is still certified).  The letter is read, the quest played
-- (cert.solve()), and the guild must have made the player a member.
function cert.initiation_steps(g)
	local before = nil
	local faction = nil
	return {
		{ "exit-the-hold", function()
			if lf.world.space() == "exterior" then
				return true
			end
			lf.player.approach(lf.world.nearest("static-door"))
			lf.test.assert_eq(lf.player.activate(), "exited", "out of Privateer's Hold")
			return true
		end },
		{ "travel-to-" .. g.town, function()
			lf.test.assert(not lf.travel.go_to(g.town, g.region), "the trip went through")
			faction = lf.society.faction(g.faction)
			lf.test.assert(faction > 0, g.faction .. " is a faction")
			lf.test.assert(not lf.society.is_member(faction), "not a member yet")
			before = cert.items()
			return true
		end },
		{ "commit-" .. g.crime, cert.crime_step(g), 20000 },
		{ "wait-for-the-letter", (function()
			local skip = cert.skip_hours(24 * 4)
			return function()
				if cert.status(g.initiation) ~= nil then
					lf.log(g.initiation, "started by the guild's letter")
					return true
				end
				if skip() then
					cert.blocker("no " .. g.faction .. " letter: the crimes and four days " ..
					             "outside never start " .. g.initiation)
					-- explicit shortcut: the invitation did not come
					lf.quest.start(g.initiation)
					return true
				end
				return false
			end
		end)(), 200 },
		{ "read-the-letter", function()
			g.uid = cert.uid(g.initiation)
			if g.uid == nil or lf.quest.status(g.uid) ~= "active" then
				return false
			end
			g.quest = g.initiation
			for uid, name in pairs(cert.items()) do
				if before[uid] == nil and lf.quest.use_item(uid) then
					lf.log("read", name)
				end
			end
			return true
		end, 600 },
		{ "play-the-initiation", cert.solve_until_end(g), 60000 },
		{ "joined", function()
			cert.describe(g.initiation)
			if lf.quest.status(g.uid) == "active" then
				return false
			end
			lf.test.assert(lf.quest.success(g.uid), g.initiation .. " succeeded")
			-- the guild manager joins on its next update
			return lf.society.is_member(faction)
		end, 600 },
	}
end

-- the guild's crime tally and the classic minute of its letter
function cert.crime_tally(thieving)
	local tally, letter = string.match(lf.society.crime_tally(thieving), "^(-?%d+),(%d+)$")
	return tonumber(tally), tonumber(letter)
end

-- a step function: commits g.crime the player's way until the guild
-- means to write (DFU PlayerEntity.TallyCrimeGuildRequirements):
-- "pickpocketing" picks the pocket of each passer-by once (a steal-mode
-- click next to them; a pinched coin counts 1 of the 10), "murder" kills
-- passers-by with a weapon swing (any hit kills a townsperson and counts
-- 5 of the 15).  The courts are kept out of it: every crime the town
-- notices is cleared before the next one.
function cert.crime_step(g)
	local thieving = g.crime ~= "murder"
	local tried = {}
	local wait = 0
	local idle = 0
	return function()
		local tally, letter = cert.crime_tally(thieving)
		if letter > 0 or tally >= 100 then
			lf.log("crime tally", tally, "the letter comes at minute", letter)
			lf.crime.clear()
			return true
		end
		if wait > 0 then
			-- a swing lands at its hit frame, a few ticks later
			wait = wait - 1
			if wait == 0 then
				lf.crime.clear()
			end
			return false
		end
		-- the nearest passer-by not tried yet
		local best, best_d = nil, 0
		for i = 0, lf.npc.count() - 1 do
			local id = lf.npc.id(i)
			if id ~= nil and lf.npc.kind(id) == "mobile" and not tried[id] then
				local d = lf.npc.distance(id)
				if best == nil or d < best_d then
					best, best_d = id, d
				end
			end
		end
		if best == nil then
			-- everyone around was tried: wait for new people to walk in
			-- (the population grows a person every few ticks), and let an
			-- hour pass now and then
			idle = idle + 1
			lf.test.assert(idle < 12000, "passers-by to " .. g.crime)
			if idle % 600 == 0 then
				lf.world.advance_to_hour((math.floor(lf.world.hour()) + 1) % 24)
			end
			return false
		end
		idle = 0
		tried[best] = true
		local x, y, z = string.match(lf.npc.position(best), "([^,]+),([^,]+),([^,]+)")
		lf.player.teleport(tonumber(x) + 0.8, tonumber(y), tonumber(z))
		lf.npc.face(best)
		if thieving then
			lf.npc.click(best, "steal")
			lf.crime.clear()
		else
			lf.player.attack("down")
			wait = 30
		end
		return false
	end
end

-- a step function: the playbook g.playbooks[g.quest] when the script
-- has one for the quest offered, else cert.solve(), of g.uid (both set
-- by an earlier step)
function cert.solve_until_end(g)
	local solver = nil
	return function()
		if solver == nil then
			if g.playbooks ~= nil and g.playbooks[g.quest] ~= nil then
				lf.log("playing", g.quest, "by its playbook")
				solver = cert.playbook(g.uid, g.playbooks[g.quest])
			else
				solver = cert.solve(g.uid)
			end
		end
		return solver()
	end
end

-- --- blockers ---

-- the blockers met so far (an engine gap a certification had to step
-- around with an explicit shortcut); cert.run fails at the end when
-- there is one
cert.blockers = {}

-- whether blockers fail the run (cert-save.lua certifies the saves of
-- the walk, not the walk, and turns this off)
cert.blockers_fatal = true

function cert.blocker(text)
	cert.blockers[#cert.blockers + 1] = text
	lf.log("BLOCKER: " .. text)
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
				if #cert.blockers > 0 and cert.blockers_fatal then
					lf.log("cert: all " .. #steps .. " steps ran, with " .. #cert.blockers ..
					       " blocker(s):")
					for _, b in ipairs(cert.blockers) do
						lf.log("  BLOCKER: " .. b)
					end
					lf.test.quit(2)
					return
				end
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
