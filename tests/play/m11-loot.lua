-- m11-loot.lua - M11 on real data: gear tiers, elites and champions, affixes, the loot beam (G9)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` (see tests/play/README.org) as
--   librefall --no-window --no-yaml-config --no-c-config --no-mods \
--             --new-game --seed 1 --fixed-dt 0.0166 --frames N \
--             --saves-dir DIR --script tests/play/m11-loot.lua
--
-- The quick-start character starts inside Privateer's Hold.  The script
-- turns on M11's loot and foes (loot.tiers, foes.elites, foes.champions,
-- a wide loot beam) and god mode, then:
--
-- 1. rolls a tier on the starting weapon (lf.gear.roll): it takes the
--    tier asked, an item level and affixes;
-- 2. makes the nearest foe an elite and the next a champion with two
--    powers (lf.foes.promote): their ranks, badges and powers;
-- 3. kills both with the player's own blows (closing in, facing,
--    lf.player.attack), as m12-tactics does;
-- 4. opens their bodies: a special foe carries a gear drop of its own,
--    so at least one piece in the two bodies is uncommon or better, with
--    its affixes, and a beam would stand over it (loot.beams, its width
--    loot.beam-width read back; the beam itself is drawn only in a
--    window, see tests/window/m11-tiers.lua).
--
-- It quits 0 when all of it held, and fails on the first broken step
-- or when a foe cannot be killed within its wait limit.

-- ticks one foe may take (90 s at 60 Hz)
local WAIT_LIMIT = 5400
-- closer than this the player swings, farther it moves in
local REACH = 1.6
-- tiers that make a beam
local BEAM_TIERS = { uncommon = true, rare = true, epic = true, legendary = true, artifact = true }

lf.test.watch("entity-died")
lf.test.watch("enemy-promoted")
lf.test.watch("loot-generated")
lf.test.watch("loot-tier")

lf.test.assert_eq(lf.world.space(), "dungeon", "a new game starts inside the dungeon")
lf.test.assert(lf.entity.count() > 1, "Privateer's Hold places enemies")
for _, key in ipairs({ "loot.tiers", "foes.elites", "foes.champions" }) do
	lf.test.assert_eq(tostring(lf.config_get(key)), "false", key .. " is off by default")
	lf.config_set(key, true)
end
lf.config_set("loot.beams", true)
-- the Hold's foes are rats and bats, whose creature theme carries no
-- gear: with the themes off a special foe's extra pieces roll as a boss's
lf.config_set("loot.creature-themes", false)
lf.config_set("loot.beam-width", 3.0)
lf.test.assert(math.abs(tonumber(lf.config_get("loot.beam-width")) - 3.0) < 1e-6, "the beam is three times as wide")
lf.config_set("debug.god-mode", true)
lf.test.assert(lf.gear.enabled(), "gear tiers are on")

-- --- 1. a tier on the starting weapon -----------------------------------
local weapon = lf.items.equipped("right-hand")
lf.test.assert(weapon ~= nil, "the quick start carries a weapon")
local took = lf.gear.roll(weapon, "rare", 12)
lf.test.assert_eq(took, "rare", "the weapon takes the rare tier")
lf.test.assert_eq(lf.items.tier(weapon), "rare", "its tier reads back")
lf.test.assert(lf.items.item_level(weapon) > 0, "it has an item level")
lf.test.assert(lf.items.affixes(weapon) ~= "", "a rare piece has affixes")
lf.log("m11-loot: weapon", lf.items.describe(weapon))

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

-- the nearest living plain foe the starting weapon can hurt, not @except
local function nearest_foe(except)
	local best = nil
	local best_distance = nil
	for i = 0, lf.entity.count() - 1 do
		local id = lf.entity.id(i)
		local kind = lf.entity.kind(id)
		if (kind == "class" or kind == "monster") and not lf.entity.is_dead(id) and id ~= except and
		   lf.entity.name(id) ~= "Imp" and lf.foes.rank(id) == "plain" then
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

-- --- 2. an elite and a champion -----------------------------------------
local elite = nearest_foe(nil)
lf.test.assert(elite ~= nil, "a foe to make an elite")
lf.test.assert(lf.foes.promote(elite, "elite"), "the foe becomes an elite")
lf.test.assert_eq(lf.foes.rank(elite), "elite", "the elite's rank")
lf.test.assert(string.find(lf.foes.badge(elite), "Elite ", 1, true) == 1, "the elite's badge")
local champion = nearest_foe(elite)
lf.test.assert(champion ~= nil, "a foe to make a champion")
lf.test.assert(lf.foes.promote(champion, "champion", "swift,shielding"), "the foe becomes a champion")
lf.test.assert_eq(lf.foes.rank(champion), "champion", "the champion's rank")
lf.test.assert(string.find(lf.foes.affixes(champion), "swift", 1, true) ~= nil, "the champion is swift")
lf.test.assert(string.find(lf.foes.badge(champion), "Shielding", 1, true) ~= nil, "its powers on the badge")
lf.test.assert(lf.test.count("enemy-promoted") >= 2, "enemy-promoted fired for both")
lf.log("m11-loot:", lf.entity.name(elite), "/", lf.foes.badge(elite), ";", lf.entity.name(champion), "/",
       lf.foes.badge(champion))

-- --- 4. the bodies -------------------------------------------------------
-- the bodies' stacks taken into the pack (the containers keep the foes'
-- load ids); the new stacks are what they held
local function check_bodies()
	local known = {}
	local best = nil
	local taken = 0
	for i = 0, lf.items.count() - 1 do
		known[lf.items.uid(i)] = true
	end
	for _, id in ipairs({ elite, champion }) do
		local found = false
		for i = 0, lf.items.containers() - 1 do
			if lf.items.container_id(i) == id then
				found = true
			end
		end
		lf.test.assert(found, "the body of " .. id .. " lies in the dungeon")
		lf.log("m11-loot: the body of", id, "holds", lf.items.container_items(id), "stacks")
		taken = taken + lf.items.take_all(id)
	end
	lf.log("m11-loot: loot-generated", lf.test.count("loot-generated"), "loot-tier", lf.test.count("loot-tier"))
	lf.test.assert(taken > 0, "the special foes' bodies held their drops")
	for i = 0, lf.items.count() - 1 do
		local uid = lf.items.uid(i)
		if not known[uid] then
			local tier = lf.items.tier(uid)
			lf.log("m11-loot: taken", lf.items.name(i), tier)
			if BEAM_TIERS[tier] then
				best = uid
				lf.log("m11-loot: a", tier, "piece:", lf.items.describe(uid))
				lf.test.assert(lf.items.affixes(uid) ~= "" or tier == "uncommon",
				               "a rare or better piece has affixes")
			end
		end
	end
	lf.test.assert(best ~= nil, "a special foe's body held an uncommon or better piece (a beam over it)")
end

-- --- 3. the fight ----------------------------------------------------------
local order = { elite, champion }
local current = 1
local since = lf.test.ticks()
lf.player.ready_weapon(true)

function tick(event)
	local target = order[current]
	if target == nil then
		return
	end
	if lf.entity.is_dead(target) then
		lf.log("m11-loot: killed", lf.entity.name(target), "after", lf.test.ticks() - since, "ticks")
		current = current + 1
		since = lf.test.ticks()
		if order[current] == nil then
			lf.test.assert(lf.test.count("entity-died") >= 2, "entity-died fired for both")
			check_bodies()
			lf.log("m11-loot: done")
			lf.test.quit(0)
		end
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
