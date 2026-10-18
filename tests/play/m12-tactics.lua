-- m12-tactics.lua - Privateer's Hold with the M12 tactics on (U12.2)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` (see tests/play/README.org) as
--   librefall --no-window --no-yaml-config --no-c-config --no-mods \
--             --new-game --seed 1 --fixed-dt 0.0166 --frames N \
--             --saves-dir DIR --script tests/play/m12-tactics.lua
--
-- The quick-start character starts inside Privateer's Hold.  The script
-- turns on everything U12.2 adds (ai.tactics, ai.prop-cover,
-- combat.telegraphs, combat.poise, combat.techniques) and god mode,
-- then fights its way through the Hold's foes: the nearest living
-- enemy is closed in on, faced and struck (lf.player.attack) until it
-- dies, the next one after it.  The foes fight back with tokens, the
-- ring, wind-ups and poise the whole time.  It quits 0 after KILLS kills
-- (or when no living foe is left; lf.test.quit), and fails when a foe cannot be
-- killed within its wait limit or the run ends first.

-- foes to kill
local KILLS = 4
-- ticks one foe may take (90 s at 60 Hz)
local WAIT_LIMIT = 5400
-- closer than this the player swings, farther it moves in
local REACH = 1.6

lf.test.watch("entity-died")
lf.test.watch("damage")

lf.test.assert_eq(lf.world.space(), "dungeon", "a new game starts inside the dungeon")
lf.test.assert_eq(lf.world.location(), "Privateer's Hold", "the start location")
lf.test.assert(lf.entity.count() > 0, "Privateer's Hold places enemies")

for _, key in ipairs({ "ai.tactics", "ai.prop-cover", "combat.telegraphs", "combat.poise",
                       "combat.techniques" }) do
	lf.test.assert_eq(tostring(lf.config_get(key)), "false", key .. " is off by default")
	lf.config_set(key, true)
	lf.test.assert_eq(tostring(lf.config_get(key)), "true", key .. " turns on")
end
lf.config_set("debug.god-mode", true)

local atan2 = math.atan2 or math.atan

local function distance_to(id)
	local dx = lf.entity.x(id) - lf.player.x()
	local dz = lf.entity.z(id) - lf.player.z()
	return math.sqrt(dx * dx + dz * dz), math.abs(lf.entity.y(id) - lf.player.y())
end

local function face_entity(id)
	local dx = lf.entity.x(id) - lf.player.x()
	local dz = lf.entity.z(id) - lf.player.z()
	local dy = (lf.entity.y(id) + 0.5) - (lf.player.y() + 1.6)
	lf.player.look(math.deg(atan2(dx, dz)), math.deg(atan2(dy, math.sqrt(dx * dx + dz * dz))))
end

-- the nearest living enemy the starting weapon can hurt (imps are
-- immune to iron), or nil
local function nearest_foe()
	local best = nil
	local best_distance = nil
	for i = 0, lf.entity.count() - 1 do
		local id = lf.entity.id(i)
		local kind = lf.entity.kind(id)
		if (kind == "class" or kind == "monster") and not lf.entity.is_dead(id) and
		   lf.entity.name(id) ~= "Imp" then
			local flat, height = distance_to(id)
			local d = flat + height
			if best == nil or d < best_distance then
				best = id
				best_distance = d
			end
		end
	end
	return best
end

local target = nil
local since = lf.test.ticks()
local kills = 0
local skipped = {}

function tick(event)
	if lf.test.ticks() % 600 == 0 then
		lf.log("m12-tactics: tick", lf.test.ticks(), "kills", kills, "health", lf.player.health())
	end
	if target == nil or lf.entity.is_dead(target) then
		if target ~= nil then
			kills = kills + 1
			lf.log("m12-tactics: killed", lf.entity.name(target), target, "after",
			       lf.test.ticks() - since, "ticks")
		end
		if kills >= KILLS then
			lf.test.assert(lf.test.count("entity-died") >= kills, "entity-died fired for every kill")
			lf.test.assert(not lf.player.dead(), "god mode kept the player alive")
			lf.log("m12-tactics: done,", kills, "kills,", lf.test.count("damage"), "damage events")
			lf.test.quit(0)
			return
		end
		target = nearest_foe()
		while target ~= nil and skipped[target] do
			target = nil
		end
		if target == nil then
			lf.test.assert(kills >= 1, "at least one foe killed before the Hold ran out")
			lf.log("m12-tactics: no living foe left after", kills, "kills")
			lf.test.quit(0)
			return
		end
		lf.log("m12-tactics: fighting", lf.entity.name(target), target)
		lf.player.ready_weapon(true)
		since = lf.test.ticks()
		return
	end
	lf.test.assert(lf.test.ticks() - since < WAIT_LIMIT,
	               "the foe " .. tostring(lf.entity.name(target)) .. " dies within the wait limit")
	local flat, height = distance_to(target)
	if flat > REACH or height > 2.0 then
		lf.player.stop()
		lf.player.teleport(lf.entity.x(target), lf.entity.y(target), lf.entity.z(target))
	end
	face_entity(target)
	lf.player.attack()
end
lf.on("post-update", "tick")
