-- m3-fight-loot-save.lua - milestone 3 end to end: kill, loot, save, reload
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` (see tests/play/README.org) as
--   librefall --no-window --no-yaml-config --no-c-config --no-mods \
--             --new-game --seed 1 --fixed-dt 0.0166 --frames N \
--             --saves-dir DIR --script tests/play/m3-fight-loot-save.lua
--
-- The default new game puts the quick-start character inside
-- Privateer's Hold, whose RDB markers place enemies and treasure.  The
-- script
--   1. checks the start: dungeon, enemies placed, treasure piles placed,
--      the quick start's weapon in the right hand; turns on god mode
--      (debug.god-mode, applied to the player at once) so the enemies
--      that notice the player cannot end the run;
--   2. picks the nearest living class enemy (a human opponent: archer,
--      thief, warrior...; class enemies carry their equipment and a loot
--      table, while rats and bats carry nothing and imps cannot be hurt
--      by the starting iron weapon), stands at it, faces it and swings
--      the weapon (lf.player.attack) until it dies: entity-died fires
--      and its corpse becomes a container;
--   3. loots the corpse: takes everything from it; item-picked-up and
--      inventory-changed fire and the inventory (or gold) grows.  Loot
--      is random, so an empty corpse sends the player on to the next
--      class enemy, up to MAX_KILLS kills; the run fails unless a
--      corpse gave something;
--   4. saves to slot "m3test" (save, save-slot-written);
--   5. changes the world: kills a second enemy, drops an item, walks
--      away;
--   6. loads "m3test" (load fires) and checks the first enemy is still
--      dead, the second alive again, the inventory and gold are the
--      saved ones and the player stands where the save was made;
-- and quits 0.  A step that never finishes fails on its wait limit.

-- ticks a step may take (60 s at 60 Hz)
local WAIT_LIMIT = 3600
-- engine units: closer than this the player swings, farther it moves in
local REACH = 1.6
-- engine units the player may be away from the saved feet after a load
local POSITION_TOLERANCE = 0.25
-- enemies the player may kill looking for a corpse that carries loot
local MAX_KILLS = 12

lf.test.watch("entity-died")
lf.test.watch("item-picked-up")
lf.test.watch("inventory-changed")
lf.test.watch("save")
lf.test.watch("save-slot-written")
lf.test.watch("load")
lf.test.watch("damage")

-- --- the start, checked at the top level (right after world-ready) ---

lf.test.assert_eq(lf.world.space(), "dungeon", "a new game starts inside the dungeon")
lf.test.assert_eq(lf.world.location(), "Privateer's Hold", "the start location")
lf.test.assert(lf.entity.count() > 0, "Privateer's Hold places enemies")
lf.test.assert(lf.items.containers() > 0, "Privateer's Hold places treasure")
lf.test.assert(lf.items.count() > 0, "the quick start carries its starting gear")
lf.test.assert(lf.items.equipped("right-hand") ~= nil, "the starting weapon is in the right hand")
lf.test.assert(lf.player.health() > 0, "the player is alive")
lf.config_set("debug.god-mode", true)

-- --- helpers ---

local state = "hunt"
local since = lf.test.ticks()

local function enter(next_state)
	lf.log("step", state, "->", next_state, "at tick", lf.test.ticks())
	state = next_state
	since = lf.test.ticks()
end

local function waited()
	return lf.test.ticks() - since
end

local function within_limit(what)
	lf.test.assert(waited() < WAIT_LIMIT, what)
end

-- horizontal and vertical distance from the player's feet to an entity
local function distance_to(id)
	local dx = lf.entity.x(id) - lf.player.x()
	local dz = lf.entity.z(id) - lf.player.z()
	return math.sqrt(dx * dx + dz * dz), math.abs(lf.entity.y(id) - lf.player.y())
end

-- two-argument arctangent: the Lua backend is LuaJIT (Lua 5.1), whose
-- math.atan takes one argument and silently ignores a second; Lua 5.3+
-- dropped math.atan2 in favour of math.atan(y, x)
local atan2 = math.atan2 or math.atan

-- turns the view to an entity's middle (yaw 0 looks along +Z)
local function face_entity(id)
	local dx = lf.entity.x(id) - lf.player.x()
	local dz = lf.entity.z(id) - lf.player.z()
	local dy = (lf.entity.y(id) + 0.5) - (lf.player.y() + 1.6)
	local yaw = math.deg(atan2(dx, dz))
	local pitch = math.deg(atan2(dy, math.sqrt(dx * dx + dz * dz)))
	lf.player.look(yaw, pitch)
end

-- one tick of fighting @id: close in, face it, swing
local function fight(id)
	local flat, height = distance_to(id)
	if flat > REACH or height > 2.0 then
		-- the enemy's own feet are a spot the player can stand on
		lf.player.stop()
		lf.player.teleport(lf.entity.x(id), lf.entity.y(id), lf.entity.z(id))
	end
	face_entity(id)
	lf.player.attack()
end

-- the load id of the nearest living entity of @kind (an LfEntityKind nick), or nil
local function nearest_of_kind(kind)
	local best = nil
	local best_distance = nil
	for i = 0, lf.entity.count() - 1 do
		local id = lf.entity.id(i)
		if lf.entity.kind(id) == kind and not lf.entity.is_dead(id) then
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

-- the index of the container with load id @id, or nil
local function container_index(id)
	for i = 0, lf.items.containers() - 1 do
		if lf.items.container_id(i) == id then
			return i
		end
	end
	return nil
end

-- the player's inventory as "count/gold"
local function inventory_summary()
	return tostring(lf.items.count()) .. "/" .. tostring(lf.items.gold())
end

-- --- the state machine, one step per post-update tick ---

local target = nil
local second = nil
local saved = nil
-- every enemy killed so far (all must stay dead after the load)
local killed = {}

function tick(event)
	if state == "hunt" then
		-- the nearest living human opponent
		target = nearest_of_kind("class")
		lf.test.assert(target ~= nil, "a living class enemy to fight")
		lf.log("fighting", lf.entity.name(target), target, "health", lf.entity.health(target))
		lf.player.ready_weapon(true)
		lf.test.assert(lf.player.weapon_ready(), "the weapon is drawn")
		enter("fight")

	elseif state == "fight" then
		if lf.entity.is_dead(target) then
			killed[#killed + 1] = target
			lf.test.assert(lf.test.count("entity-died") >= #killed, "entity-died fired for every kill")
			lf.test.assert(lf.test.count("damage") >= 1, "the damage hook ran")
			lf.test.assert(not lf.player.dead(), "god mode kept the player alive")
			enter("loot")
			return
		end
		within_limit("the enemy dies to the player's weapon")
		fight(target)

	elseif state == "loot" then
		local corpse = container_index(target)
		lf.test.assert(corpse ~= nil, "the dead enemy left a corpse container")
		lf.test.assert_eq(lf.items.open(target), true, "the corpse opens")
		local stacks = lf.items.container_items(target)
		local before = lf.items.count()
		local gold = lf.items.gold()
		local picked = lf.test.count("item-picked-up")
		local changed = lf.test.count("inventory-changed")
		local taken = lf.items.take_all(target)
		lf.log("corpse of", lf.entity.name(target), target, "held", stacks, "gave", taken, "stacks")
		lf.test.assert_eq(taken, stacks, "take_all takes every stack the corpse held")
		if taken == 0 then
			-- this enemy carried nothing: the next one
			lf.test.assert(#killed < MAX_KILLS, "a corpse with loot within the kill limit")
			enter("hunt")
			return
		end
		lf.test.assert_eq(lf.items.container_items(target), 0, "the corpse is empty after take_all")
		lf.test.assert(lf.items.count() > before or lf.items.gold() > gold,
		               "the corpse's loot is in the inventory")
		lf.test.assert(lf.test.count("item-picked-up") > picked,
		               "item-picked-up fired for the corpse's loot")
		lf.test.assert(lf.test.count("inventory-changed") > changed,
		               "inventory-changed fired for the corpse's loot")
		enter("save")

	elseif state == "save" then
		lf.player.stop()
		saved = {
			x = lf.player.x(), y = lf.player.y(), z = lf.player.z(),
			inventory = inventory_summary(),
			health = lf.entity.health(target),
		}
		lf.test.assert_eq(lf.save.save("m3test"), true, "the game saves")
		lf.test.assert(lf.save.exists("m3test"), "the slot exists")
		lf.test.assert_eq(lf.test.count("save"), 1, "one save hook")
		lf.test.assert_eq(lf.test.count("save-slot-written"), 1, "one save-slot-written")
		enter("change")

	elseif state == "change" then
		-- kill a second enemy, drop an item, walk off
		second = lf.entity.nearest(true)
		lf.test.assert(second ~= nil and second ~= target, "a second living enemy")
		lf.entity.kill(second)
		lf.test.assert(lf.entity.is_dead(second), "the second enemy died")
		local uid = lf.items.uid(0)
		lf.test.assert(lf.items.drop(uid) ~= nil, "an item drops")
		lf.player.teleport(saved.x + 0.5, saved.y, saved.z)
		lf.test.assert(inventory_summary() ~= saved.inventory, "the inventory changed")
		enter("load")

	elseif state == "load" then
		lf.test.assert_eq(lf.save.load("m3test"), true, "the game loads")
		enter("check")

	elseif state == "check" then
		lf.test.assert_eq(lf.test.count("load"), 1, "one load hook")
		lf.test.assert_eq(lf.world.space(), "dungeon", "back in the dungeon")
		lf.test.assert_eq(lf.world.location(), "Privateer's Hold", "in Privateer's Hold")
		for _, id in ipairs(killed) do
			lf.test.assert(lf.entity.is_dead(id), "every enemy killed before the save is still dead")
		end
		lf.test.assert_eq(lf.items.container_items(target), 0, "the looted corpse is still empty")
		lf.test.assert(not lf.entity.is_dead(second), "the second enemy lives again")
		lf.test.assert_eq(inventory_summary(), saved.inventory, "the saved inventory and gold")
		local dx = lf.player.x() - saved.x
		local dy = lf.player.y() - saved.y
		local dz = lf.player.z() - saved.z
		lf.test.assert(math.sqrt(dx * dx + dy * dy + dz * dz) <= POSITION_TOLERANCE,
		               "the player stands where the save was made")
		lf.test.assert(not lf.player.dead(), "the loaded player is alive")
		lf.log("kills", #killed, "entity-died", lf.test.count("entity-died"), "item-picked-up",
		       lf.test.count("item-picked-up"), "inventory-changed",
		       lf.test.count("inventory-changed"), "damage", lf.test.count("damage"))
		lf.test.quit(0)
	end
end

lf.on("post-update", "tick")
