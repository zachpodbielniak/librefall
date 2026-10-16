-- m4-progression.lua - milestone 4 progression and resting, headless
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` (see tests/play/README.org) as
--   librefall --no-window --no-yaml-config --no-c-config --no-mods \
--             --new-game --seed 1 --fixed-dt 0.0166 --frames N \
--             --saves-dir DIR --script tests/play/m4-progression.lua
--
-- The quick-start character in Privateer's Hold plays milestone 4's
-- progression on the real data:
--   1. skill advance: the player jumps (real jumps through the motor);
--      the jumping skill does not rise at the jumps but at the skill
--      check (DFU RaiseSkills: every six game hours, the clock raised
--      past them every few jumps), which raises it once enough jumps
--      were tallied;
--   2. fatigue and encumbrance: running drains fatigue, the starting
--      gear does not encumber;
--   3. level up: lf.progression.tally() counts skill uses as play does
--      and lf.progression.check_skills() raises them until the level-up
--      skill sum gives level 2 (level-up hook with its fields, the bonus
--      points), and the points are spent;
--   4. rest refused: resting next to the Hold's enemies is refused;
--   5. rest until healed: with the enemies dead and the player hurt, the
--      rest runs, the clock passes hours (time-of-day), rest-end fires
--      with "until-healed" / "healed" and the health is full again;
--   6. loiter: a 24 hour loiter stops at enhancements.loiter-limit-hours;
-- and quits 0.  A step that never finishes fails on its wait limit.

-- ticks a step may take (60 s at 60 Hz)
local WAIT_LIMIT = 3600
-- ticks a rest may take (hours pass while the session ticks)
local REST_LIMIT = 36000
-- jumps before the jumping skill must have gained a point
local MAX_JUMPS = 400
-- jumps between two skill checks (the clock then passes six hours)
local JUMPS_PER_CHECK = 10
-- ticks the player runs before fatigue is compared
local RUN_TICKS = 1200

-- the LfSkill nicks
local SKILLS = {
	"medical", "etiquette", "streetwise", "jumping", "orcish", "harpy",
	"giantish", "dragonish", "nymph", "daedric", "spriggan", "centaurian",
	"impish", "lockpicking", "mercantile", "pickpocket", "stealth",
	"swimming", "climbing", "backstabbing", "dodging", "running",
	"destruction", "restoration", "illusion", "alteration", "thaumaturgy",
	"mysticism", "short-blade", "long-blade", "hand-to-hand", "axe",
	"blunt-weapon", "archery", "critical-strike"
}

-- the LfAttribute nicks
local ATTRIBUTES = {
	"strength", "intelligence", "willpower", "agility",
	"endurance", "personality", "speed", "luck"
}

lf.test.watch("level-up")
lf.test.watch("rest-start")
lf.test.watch("rest-end")
lf.test.watch("time-of-day")

lf.test.assert_eq(lf.world.location(), "Privateer's Hold", "the quick start is in Privateer's Hold")
lf.test.assert_eq(lf.progression.level(), 1, "the character starts at level 1")
lf.test.assert_eq(lf.progression.bonus_points(), 0, "no bonus points at the start")

-- level-up and rest-end fields, kept by their handlers
level_up = nil
function on_level_up(ev)
	level_up = {
		level = lf.event_get("level"),
		previous = lf.event_get("previous-level"),
		health = lf.event_get("health-gained"),
	}
end
lf.on("level-up", "on_level_up")

rest_end = nil
function on_rest_end(ev)
	rest_end = {
		mode = lf.event_get("mode"),
		reason = lf.event_get("reason"),
		hours = lf.event_get("hours"),
	}
end
lf.on("rest-end", "on_rest_end")

-- --- helpers ---

local state = "jump"
local since = lf.test.ticks()
local jumps = 0
local jumping_before = lf.entity.skill("jumping")
local checked_at = -1
local fatigue_before = 0
local tod_before = 0

local function enter(next_state)
	lf.log("step", state, "->", next_state, "at tick", lf.test.ticks())
	state = next_state
	since = lf.test.ticks()
end

local function waited()
	return lf.test.ticks() - since
end

local function within_limit(what, limit)
	limit = limit or WAIT_LIMIT
	lf.test.assert(waited() < limit, what .. " within " .. limit .. " ticks")
end

-- kills every living enemy of the space; returns how many
local function clear_enemies()
	local killed = 0
	local player = lf.entity.player()
	for i = 0, lf.entity.count() - 1 do
		local id = lf.entity.id(i)
		if id ~= player and not lf.entity.is_dead(id) then
			lf.entity.kill(id)
			killed = killed + 1
		end
	end
	return killed
end

-- tallies every skill in turn (as many uses as one point needs at most),
-- each followed by the skill check that raises it, until the player
-- gains a level; returns the tallies made
local function tally_to_level_up()
	local tallies = 0
	while tallies < 2000 do
		for _, skill in ipairs(SKILLS) do
			tallies = tallies + 1
			local before = lf.entity.skill(skill)
			lf.test.assert(lf.progression.tally(skill, 20000) > 0, "the uses are counted")
			lf.test.assert_eq(lf.entity.skill(skill), before, "a tally alone raises nothing")
			if lf.progression.check_skills() then
				return tallies
			end
		end
	end
	lf.test.fail("no level up after " .. tallies .. " tallies")
end

-- --- the steps, one per tick ---

function tick()
	if state == "jump" then
		-- 1. real jumps tally the jumping skill; it rises only at a check
		within_limit("the jumping advance", MAX_JUMPS * 60)
		lf.test.assert_eq(lf.entity.skill("jumping"), jumping_before,
		                  "jumping does not rise between skill checks")
		if lf.player.grounded() then
			if jumps > 0 and jumps % JUMPS_PER_CHECK == 0 and jumps ~= checked_at then
				-- the six-hour skill check: the clock passes more than six hours
				checked_at = jumps
				local hours = lf.world.advance_to_hour((math.floor(lf.world.hour()) + 7) % 24)
				lf.test.assert(hours > 6, "the clock passes the skill check interval")
				enter("jump-check")
			else
				lf.test.assert(jumps < MAX_JUMPS, "jumping advances within " .. MAX_JUMPS ..
				               " jumps")
				lf.player.jump()
				jumps = jumps + 1
			end
		end
	elseif state == "jump-check" then
		-- the session's next tick ran the skill check
		if waited() < 2 then
			return
		end
		if lf.entity.skill("jumping") > jumping_before then
			lf.test.assert_eq(lf.progression.skill_uses("jumping"), 0,
			                  "the risen skill's tally restarts")
			lf.log("jumping advanced", jumping_before, "->", lf.entity.skill("jumping"),
			       "after", jumps, "jumps, at the skill check")
			fatigue_before = lf.progression.fatigue()
			lf.player.move(1, 0, true)
			enter("run")
		else
			lf.test.assert(lf.progression.skill_uses("jumping") > 0, "the jumps are tallied")
			enter("jump")
		end
	elseif state == "run" then
		-- 2. running back and forth drains fatigue
		if waited() % 120 == 60 then
			lf.player.move(-1, 0, true)
		elseif waited() % 120 == 0 then
			lf.player.move(1, 0, true)
		end
		if waited() < RUN_TICKS then
			return
		end
		lf.player.stop()
		lf.log("fatigue", fatigue_before, "->", lf.progression.fatigue(), "after running")
		lf.test.assert(lf.progression.fatigue() < fatigue_before, "running drains fatigue")
		lf.test.assert(lf.progression.encumbrance() < 1.0, "the starting gear does not encumber")
		lf.test.assert(lf.progression.speed_scale() > 0.0, "the player can move")
		enter("level")
	elseif state == "level" then
		-- 3. a level up from tallied skill uses, then its bonus points
		local health_before = lf.player.max_health()
		local tallies = tally_to_level_up()
		lf.test.assert_eq(lf.progression.level(), 2, "the tallies give level 2")
		lf.test.assert_eq(lf.test.count("level-up"), 1, "level-up fired once")
		lf.test.assert(level_up ~= nil, "the level-up handler ran")
		lf.test.assert_eq(level_up.level, 2, "level-up: the new level")
		lf.test.assert_eq(level_up.previous, 1, "level-up: the previous level")
		lf.test.assert(level_up.health >= 0, "level-up: health gained")
		lf.test.assert_eq(lf.player.max_health(), health_before + level_up.health,
		                  "the maximum health grew by the health gained")
		local points = lf.progression.bonus_points()
		lf.test.assert(points > 0, "the level up gives bonus points")
		for _, attribute in ipairs(ATTRIBUTES) do
			local room = 100 - lf.entity.attribute(attribute)
			local give = math.min(room, lf.progression.bonus_points())
			if give > 0 then
				lf.progression.spend(attribute, give)
			end
		end
		lf.test.assert_eq(lf.progression.bonus_points(), 0, "every bonus point spent")
		lf.log("level", level_up.previous, "->", level_up.level, "after", tallies,
		       "tallies: health +" .. level_up.health, points, "bonus points")
		enter("rest-refused")
	elseif state == "rest-refused" then
		-- 4. the Hold's enemies refuse the rest
		local ok, err = pcall(lf.progression.rest, "until-healed")
		lf.test.assert(not ok, "resting next to enemies is refused")
		lf.test.assert(tostring(err):find("enem") ~= nil, "a refused rest names the enemies")
		lf.test.assert(not lf.progression.resting(), "a refused rest does not run")
		lf.log("rest refused:", err)
		lf.log("killed", clear_enemies(), "enemies")
		lf.entity.damage(lf.entity.player(), math.floor(lf.player.max_health() / 2))
		lf.test.assert(lf.player.health() < lf.player.max_health(), "the player is hurt")
		enter("rest")
	elseif state == "rest" then
		-- 5. rest until healed, the enemies dead
		tod_before = lf.test.count("time-of-day")
		lf.log("resting at", lf.player.health(), "/", lf.player.max_health())
		lf.test.assert(lf.progression.rest("until-healed"), "the rest starts")
		lf.test.assert(lf.progression.resting(), "the rest runs")
		enter("resting")
	elseif state == "resting" then
		within_limit("the rest until healed", REST_LIMIT)
		if lf.progression.resting() then
			return
		end
		lf.test.assert(rest_end ~= nil, "rest-end fired")
		lf.test.assert_eq(rest_end.mode, "until-healed", "rest-end: the mode")
		lf.test.assert_eq(rest_end.reason, "healed", "rest-end: healed")
		lf.test.assert(rest_end.hours >= 1, "rest-end: hours passed")
		lf.test.assert_eq(lf.progression.hours_rested(), rest_end.hours, "the hours rested")
		lf.test.assert(lf.test.count("time-of-day") > tod_before, "the clock passed hours")
		lf.test.assert_eq(lf.player.health(), lf.player.max_health(), "the rest healed the player")
		lf.log("healed in", rest_end.hours, "hours")
		rest_end = nil
		lf.test.assert(lf.progression.rest("loiter", 24), "the loiter starts")
		enter("loitering")
	elseif state == "loitering" then
		-- 6. the loiter stops at its limit
		within_limit("the loiter", REST_LIMIT)
		if lf.progression.resting() then
			return
		end
		local limit = tonumber(lf.config_get("enhancements.loiter-limit-hours"))
		lf.test.assert(rest_end ~= nil, "rest-end fired for the loiter")
		lf.test.assert_eq(rest_end.mode, "loiter", "rest-end: the loiter")
		lf.test.assert(limit > 0 and limit < 24, "a loiter limit below 24 hours")
		lf.test.assert_eq(rest_end.hours, limit, "the loiter stops at its limit")
		lf.log("loitered", rest_end.hours, "hours (limit", limit .. ")")
		enter("done")
	elseif state == "done" then
		lf.test.assert_eq(lf.test.count("rest-start"), 2, "rest-start for the rest and the loiter")
		lf.test.assert_eq(lf.test.count("rest-end"), 2, "rest-end for the rest and the loiter")
		lf.test.quit(0)
	end
end

lf.on("post-update", "tick")
