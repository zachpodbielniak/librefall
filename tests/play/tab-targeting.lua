-- tab-targeting.lua - tab targeting on real data: Tab a foe of
-- Privateer's Hold, click one, auto-attack it until it dies
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` (see tests/play/README.org).  The quick-start
-- character starts in Privateer's Hold.  The script
--   1. turns on combat.tab-targeting (its keys move: Tab is target-next,
--      the mode wheel goes to keypad 0) and god mode;
--   2. stands at the nearest class enemy (a human opponent the iron
--      weapon can hurt), faces it and checks the Tab order is not empty
--      and Tab sets a hostile target;
--   3. clicks the enemy under the crosshair: it becomes the target;
--   4. starts auto-attack and only keeps the view on the target (no
--      lf.player.attack): Daggerfall's own swings go on by themselves
--      until the enemy dies, and auto-attack stops with "dead";
-- and quits 0.  A step that never finishes fails on its wait limit.

local WAIT_LIMIT = 3600
local REACH = 1.6

lf.test.watch("entity-died")
lf.test.watch("damage")

lf.test.assert_eq(lf.world.location(), "Privateer's Hold", "the start location")
lf.config_set("debug.god-mode", true)
lf.config_set("combat.tab-targeting", true)
lf.test.assert(lf.target.enabled(), "tab targeting is on")
lf.test.assert(string.find(lf.target.key_notes(), "interaction-wheel: Tab -> KP0", 1, true) ~= nil,
               "the mode wheel moved off Tab")

local state = "approach"
local since = lf.test.ticks()
local foe = nil

local function enter(next_state)
	lf.log("step", state, "->", next_state, "at tick", lf.test.ticks())
	state = next_state
	since = lf.test.ticks()
end

local function within_limit(what)
	lf.test.assert(lf.test.ticks() - since < WAIT_LIMIT, what)
end

local atan2 = math.atan2 or math.atan

local function distance_to(id)
	local dx = lf.entity.x(id) - lf.player.x()
	local dz = lf.entity.z(id) - lf.player.z()
	return math.sqrt(dx * dx + dz * dz), math.abs(lf.entity.y(id) - lf.player.y())
end

local function face_entity(id)
	local dx = lf.entity.x(id) - lf.player.x()
	local dz = lf.entity.z(id) - lf.player.z()
	local dy = (lf.entity.y(id) + 0.9) - (lf.player.y() + 1.6)
	lf.player.look(math.deg(atan2(dx, dz)), math.deg(atan2(dy, math.sqrt(dx * dx + dz * dz))))
end

local function nearest_class()
	local best, best_distance = nil, nil
	for i = 0, lf.entity.count() - 1 do
		local id = lf.entity.id(i)
		if lf.entity.kind(id) == "class" and not lf.entity.is_dead(id) then
			local flat, height = distance_to(id)
			if best == nil or flat + height < best_distance then
				best, best_distance = id, flat + height
			end
		end
	end
	return best
end

-- the target line's fields: kind, id, name, reaction, health, dead
local function target_fields()
	local line = lf.target.describe()
	local fields = {}
	for field in string.gmatch(line, "[^\t]+") do
		fields[#fields + 1] = field
	end
	return fields
end

function tick(event)
	if state == "approach" then
		foe = nearest_class()
		lf.test.assert(foe ~= nil, "a living class enemy")
		lf.player.stop()
		lf.player.teleport(lf.entity.x(foe), lf.entity.y(foe), lf.entity.z(foe))
		enter("tab")

	elseif state == "tab" then
		face_entity(foe)
		lf.test.assert(lf.target.order() ~= "", "the Tab order has the foes in sight")
		lf.test.assert(lf.target.next(), "Tab sets a target")
		local fields = target_fields()
		lf.test.assert_eq(fields[1], "entity", "the target is an entity")
		lf.test.assert_eq(fields[4], "hostile", "Tab targets a hostile foe")
		lf.test.assert(lf.target.clear(), "Escape clears it")
		enter("click")

	elseif state == "click" then
		face_entity(foe)
		if lf.target.click() then
			lf.test.assert_eq(lf.target.id(), foe, "the click targets the foe under the crosshair")
			lf.player.ready_weapon(true)
			lf.test.assert(lf.target.start_attack(), "auto-attack starts")
			enter("fight")
			return
		end
		within_limit("the foe can be clicked")

	elseif state == "fight" then
		if lf.entity.is_dead(foe) then
			lf.test.assert(lf.target.swings() >= 1, "auto-attack swung")
			lf.test.assert(lf.test.count("damage") >= 1, "a swing landed")
			-- the targeting stops on its next update
			if not lf.target.attacking() then
				lf.test.assert_eq(lf.target.stop_reason(), "dead", "auto-attack stopped: the foe died")
				lf.log("auto-attack swings", lf.target.swings(), "damage", lf.test.count("damage"))
				lf.test.quit(0)
			end
			return
		end
		within_limit("auto-attack kills the foe")
		lf.test.assert(lf.target.attacking(), "auto-attack stays on while the foe lives")
		local flat, height = distance_to(foe)
		if flat > REACH or height > 2.0 then
			lf.player.teleport(lf.entity.x(foe), lf.entity.y(foe), lf.entity.z(foe))
		end
		face_entity(foe)
	end
end

lf.on("post-update", "tick")
