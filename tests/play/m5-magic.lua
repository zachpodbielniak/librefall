-- m5-magic.lua - milestone 5 magic, headless
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` (see tests/play/README.org) as
--   librefall --no-window --no-yaml-config --no-c-config --no-mods \
--             --new-game --seed 1 --fixed-dt 0.0166 --frames N \
--             --saves-dir DIR --script tests/play/m5-magic.lua
--
-- The quick-start character in Privateer's Hold plays milestone 5's
-- magic on the real data (SPELLS.STD, MAGIC.DEF, the CIF animations):
--   1. spells: the class's starting spells are in the spellbook; the
--      user's Balyna's Balm, Light, Ice Bolt, Fireball and Recall are
--      learnt;
--   2. cost and healing: the wounded player casts the Balm; its spell
--      points drop by exactly DFU's FormulaHelper cost, computed here
--      from the spell's own settings (lf.magic.spell_effect) and the
--      live Restoration skill, and health rises by the magnitude the
--      settings allow (then debug.unlimited-magicka keeps the rest
--      affordable);
--   3. a caster spell: Light lights the player;
--   4. target at range: an Ice Bolt aimed at a spawned imp flies, hits
--      it (spell-hit) and takes its health;
--   5. area at range: the animated Fireball plays the cast animation,
--      releases a missile at a second imp that bursts on it and takes
--      its health;
--   6. a choice: Recall waits for "Anchor" / "Teleport"; both answers
--      are taken;
--   7. potions and magic items: a potion of the first recipe is given
--      and drunk; a MAGIC.DEF item and Azura's Star are given;
--   8. saves: the Light effect is quicksaved, expires, and is back after
--      the quickload;
--   9. enemy spells: an imp spawned in front of the player casts at it;
-- and quits 0.  A step that never finishes fails on its wait limit.

-- ticks a step may take (60 s at 60 Hz)
local WAIT_LIMIT = 3600

-- the user's SPELLS.STD ids
local SPELL_LIGHT = 5
local SPELL_FIREBALL = 14
local SPELL_ICE_BOLT = 16
local SPELL_RECALL = 94
local SPELL_BALM = 97

-- the imp's mobile id (DFU MonsterCareers)
local IMP = 1

-- DFU HealHealth.cs: MagnitudeCosts = MakeEffectCosts(20, 28)
local HEAL_HEALTH_COST_A = 20
local HEAL_HEALTH_COST_B = 28

-- DFU FormulaHelper castCostFloor
local CAST_COST_FLOOR = 5

-- ticks to let a spawned enemy settle before aiming at it
local SETTLE_TICKS = 5

-- a hit target rolls DFU's saving throw (FormulaHelper.SavingThrow):
-- a full save leaves it unharmed, so a missile that hit without damage
-- is cast again, at most this many times
local MAX_CASTS = 8

-- ticks a hit may take to show as lost health
local DAMAGE_TICKS = 30

lf.test.watch("spell-cast")
lf.test.watch("spell-hit")
lf.test.watch("effect-started")
lf.test.watch("effect-ended")
lf.test.watch("magic-round")

lf.test.assert_eq(lf.world.location(), "Privateer's Hold", "the quick start is in Privateer's Hold")

-- --- helpers ---

local state = "spells"
local since = lf.test.ticks()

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

-- kills every living enemy of the space, so nothing interferes
local function clear_enemies()
	local player = lf.entity.player()
	for i = 0, lf.entity.count() - 1 do
		local id = lf.entity.id(i)
		if id ~= player and not lf.entity.is_dead(id) then
			lf.entity.kill(id)
		end
	end
end

-- the settings of effect i of a spellbook spell (lf.magic.spell_effect)
local function spell_effect(spell, i)
	local text = lf.magic.spell_effect(spell, i)
	if text == nil then
		return nil
	end
	local f = {}
	for field in string.gmatch(text, "[^,]+") do
		f[#f + 1] = field
	end
	local n = function(k) return tonumber(f[k]) end
	return {
		key = f[1], target = f[2],
		duration_base = n(3), duration_plus = n(4), duration_per_level = n(5),
		chance_base = n(6), chance_plus = n(7), chance_per_level = n(8),
		magnitude_base_min = n(9), magnitude_base_max = n(10),
		magnitude_plus_min = n(11), magnitude_plus_max = n(12),
		magnitude_per_level = n(13),
	}
end

-- integer division toward zero (C#'s int / int)
local function idiv(a, b)
	local q = a / b
	return q >= 0 and math.floor(q) or math.ceil(q)
end

-- DFU FormulaHelper.CalculateEffectCosts for a magnitude-only effect
-- with the given cost constants: GetEffectComponentCosts on the
-- averaged magnitude, then spell points = gold * (110 - skill) / 400,
-- the caster target multiplier (1) and the cast cost floor
local function magnitude_spell_points(e, cost_a, cost_b, skill)
	local base = idiv(e.magnitude_base_min + e.magnitude_base_max, 2)
	local plus = idiv(e.magnitude_plus_min + e.magnitude_plus_max, 2)
	local gold = math.floor(cost_a * base + cost_b * idiv(plus, math.max(e.magnitude_per_level, 1)))
	local points = idiv(gold * (110 - skill), 400)
	return math.max(points, CAST_COST_FLOOR), gold
end

-- LuaJIT / 5.1 have math.atan2 (math.atan ignores a second argument);
-- Lua 5.3+ only has the two-argument math.atan
local atan2 = math.atan2 or math.atan

-- turns the player to look at the middle of an entity
local function aim_at(id)
	local dx = lf.entity.x(id) - lf.player.x()
	local dz = lf.entity.z(id) - lf.player.z()
	local dy = (lf.entity.y(id) + 0.8) - (lf.player.y() + 1.6)
	local yaw = math.deg(atan2(dx, dz))
	local pitch = math.deg(atan2(dy, math.sqrt(dx * dx + dz * dz)))
	lf.player.look(yaw, pitch)
end

-- spawns an imp `distance` units ahead of the player
local function spawn_imp(distance)
	local yaw = math.rad(lf.player.yaw())
	local x = lf.player.x() + math.sin(yaw) * distance
	local z = lf.player.z() + math.cos(yaw) * distance
	local id = lf.entity.spawn(IMP, x, lf.player.y() + 0.5, z)
	lf.test.assert(id ~= nil, "an imp is spawned")
	return id
end

local imp = nil
local imp_health = 0
local hits_before = 0
local casts = 0
local hit_at = nil

-- --- the steps, one per tick ---

function tick()
	if state == "spells" then
		-- 1. starting spells, then the user's standard spells
		lf.test.assert(lf.magic.spell_count() >= 1, "the class starts with spells")
		for _, id in ipairs({ SPELL_BALM, SPELL_LIGHT, SPELL_ICE_BOLT, SPELL_FIREBALL, SPELL_RECALL }) do
			lf.test.assert(lf.magic.learn(id) >= 0, "spell " .. id .. " is learnt")
		end
		clear_enemies()
		enter("cost")

	elseif state == "cost" then
		-- 2. the Balm costs DFU's formula and heals the wounded player
		local balm = spell_effect("Balyna's Balm", 0)
		lf.test.assert(balm ~= nil, "the Balm has an effect")
		lf.test.assert_eq(balm.key, "Heal-Health", "the Balm heals health")
		lf.test.assert_eq(balm.target, "caster", "the Balm targets the caster")
		lf.test.assert_eq(spell_effect("Balyna's Balm", 1), nil, "the Balm has one effect")
		local skill = lf.entity.skill("restoration")
		local cost, gold = magnitude_spell_points(balm, HEAL_HEALTH_COST_A, HEAL_HEALTH_COST_B, skill)
		lf.log("Balm: gold", gold, "spell points", cost, "at restoration", skill)

		lf.entity.damage(lf.entity.player(), 20)
		local health = lf.player.health()
		local max_health = lf.player.max_health()
		lf.test.assert(health < max_health and not lf.player.dead(), "the player is wounded")
		local before = lf.magic.magicka()
		lf.test.assert(before >= cost, "the Balm is affordable")
		lf.test.assert(lf.magic.cast("Balyna's Balm"), "the Balm is cast")
		lf.test.assert_eq(before - lf.magic.magicka(), cost, "the Balm took DFU's spell point cost")
		lf.test.assert(lf.test.count("spell-cast") >= 1, "spell-cast fired")

		-- DFU GetMagnitude: base + plus * floor(level / per level)
		local steps = math.floor(lf.entity.level() / math.max(balm.magnitude_per_level, 1))
		local low = balm.magnitude_base_min + balm.magnitude_plus_min * steps
		local high = balm.magnitude_base_max + balm.magnitude_plus_max * steps
		local healed = lf.player.health() - health
		lf.log("Balm: health", health, "->", lf.player.health(), "magnitude", low, "..", high)
		lf.test.assert(healed > 0, "the Balm raised health")
		lf.test.assert(healed >= math.min(low, max_health - health) and healed <= high,
		               "the Balm healed by its magnitude")
		lf.config_set("debug.unlimited-magicka", true)
		enter("light")

	elseif state == "light" then
		-- 3. Light on the caster
		lf.test.assert(lf.magic.cast("Light"), "Light is cast")
		lf.test.assert(lf.magic.has_effect("Light"), "the Light effect runs")
		enter("bolt")

	elseif state == "bolt" then
		-- 4. a target-at-range Ice Bolt at an imp
		lf.test.assert_eq(spell_effect("Ice Bolt", 0).target, "target-at-range",
		                  "the Ice Bolt is a target-at-range spell")
		clear_enemies()
		imp = spawn_imp(5)
		enter("bolt-aim")

	elseif state == "bolt-aim" then
		-- the previous bolt's impact must be gone, so missiles() counts
		-- this cast's own
		within_limit("the previous missile's end")
		if waited() >= SETTLE_TICKS and lf.magic.missiles() == 0 then
			aim_at(imp)
			imp_health = lf.entity.health(imp)
			hits_before = lf.test.count("spell-hit")
			hit_at = nil
			casts = casts + 1
			lf.test.assert(imp_health > 0, "the imp is alive")
			lf.test.assert(lf.magic.cast("Ice Bolt"), "the Ice Bolt is cast")
			lf.test.assert(lf.magic.missiles() > 0, "the Ice Bolt flies")
			enter("bolt-flight")
		end

	elseif state == "bolt-flight" then
		within_limit("the Ice Bolt's hit")
		if lf.entity.is_dead(imp) or lf.entity.health(imp) < imp_health then
			lf.log("Ice Bolt", casts, ": imp health", imp_health, "->", lf.entity.health(imp))
			lf.test.assert(lf.test.count("spell-hit") > hits_before, "spell-hit fired for the bolt")
			casts = 0
			enter("fireball")
		elseif lf.test.count("spell-hit") > hits_before then
			-- hit: the damage shows at once unless the imp saved
			hit_at = hit_at or lf.test.ticks()
			if lf.test.ticks() - hit_at > DAMAGE_TICKS then
				lf.log("Ice Bolt", casts, "hit; the imp saved")
				lf.test.assert(casts < MAX_CASTS, "an Ice Bolt hurt the imp within " .. MAX_CASTS .. " casts")
				since = lf.test.ticks() - SETTLE_TICKS
				state = "bolt-aim"
			end
		end

	elseif state == "fireball" then
		-- 5. the animated area-at-range Fireball at a second imp: the
		-- hands play, then the missile goes and bursts on it
		lf.test.assert_eq(spell_effect("Fireball", 0).target, "area-at-range",
		                  "the Fireball is an area-at-range spell")
		clear_enemies()
		imp = spawn_imp(5)
		enter("fireball-aim")

	elseif state == "fireball-aim" then
		within_limit("the previous missile's end")
		if waited() >= SETTLE_TICKS and not lf.magic.casting() and lf.magic.missiles() == 0 then
			aim_at(imp)
			imp_health = lf.entity.health(imp)
			hits_before = lf.test.count("spell-hit")
			hit_at = nil
			casts = casts + 1
			lf.test.assert(imp_health > 0, "the second imp is alive")
			lf.test.assert(lf.magic.cast("Fireball", true), "Fireball is cast")
			lf.test.assert(lf.magic.casting(), "the cast animation plays")
			enter("fireball-flight")
		end

	elseif state == "fireball-flight" then
		within_limit("the Fireball's release")
		-- the release takes the look direction of its frame
		if not lf.entity.is_dead(imp) then
			aim_at(imp)
		end
		if lf.magic.missiles() > 0 then
			lf.test.assert(lf.magic.missile_position(0) ~= nil, "the missile has a position")
			enter("fireball-burst")
		end

	elseif state == "fireball-burst" then
		within_limit("the Fireball's burst")
		if lf.entity.is_dead(imp) or lf.entity.health(imp) < imp_health then
			lf.log("Fireball", casts, ": imp health", imp_health, "->", lf.entity.health(imp))
			lf.test.assert(lf.test.count("spell-hit") > hits_before, "spell-hit fired for the burst")
			clear_enemies()
			enter("recall")
		elseif lf.test.count("spell-hit") > hits_before then
			hit_at = hit_at or lf.test.ticks()
			if lf.test.ticks() - hit_at > DAMAGE_TICKS then
				lf.log("Fireball", casts, "burst on the imp; it saved")
				lf.test.assert(casts < MAX_CASTS, "a Fireball hurt the imp within " .. MAX_CASTS .. " casts")
				since = lf.test.ticks() - SETTLE_TICKS
				state = "fireball-aim"
			end
		end

	elseif state == "recall" then
		-- 6. Recall waits for the anchor / teleport choice (once the
		-- Fireball's cast animation is over: a spell cannot be cast
		-- while one plays)
		within_limit("the end of the cast animation")
		if lf.magic.casting() then
			return
		end
		lf.test.assert(lf.magic.cast("Recall"), "Recall is cast")
		lf.test.assert_eq(lf.magic.choice_key(), "Teleport-Effect", "Recall asks")
		lf.test.assert_eq(lf.magic.choice_count(), 2, "anchor or teleport")
		lf.test.assert(lf.magic.choose(0), "the anchor is set")
		lf.test.assert_eq(lf.magic.choice_key(), nil, "the choice is answered")
		lf.test.assert(lf.magic.cast("Recall"), "Recall is cast again")
		lf.test.assert_eq(lf.magic.choice_key(), "Teleport-Effect", "Recall asks again")
		lf.test.assert(lf.magic.choose(1), "the player returns to the anchor")
		enter("items")

	elseif state == "items" then
		-- 7. a potion is drunk; magic items and an artifact are given
		local recipes = lf.magic.recipes()
		lf.test.assert(recipes ~= "", "potion recipes are registered")
		local key = tonumber(string.match(recipes, "^(-?%d+)"))
		local potion = lf.magic.give_potion(key, 1)
		lf.test.assert(potion ~= nil, "a potion is given")
		lf.test.assert(lf.magic.use_item(potion), "the potion is drunk")
		lf.test.assert(lf.magic.give_magic_item(0) ~= nil, "a MAGIC.DEF item is given")
		lf.test.assert(lf.magic.give_artifact("Azura's Star") ~= nil, "Azura's Star is given")
		enter("save")

	elseif state == "save" then
		-- 8. the Light effect survives a quicksave and quickload
		lf.test.assert(lf.magic.cast("Light"), "Light is cast for the save")
		lf.test.assert(lf.save.quicksave(), "the game is quicksaved")
		lf.magic.run_rounds(600)
		lf.test.assert(not lf.magic.has_effect("Light"), "Light expired after ten hours")
		lf.test.assert(lf.save.quickload(), "the game is quickloaded")
		lf.test.assert(lf.magic.has_effect("Light"), "Light is back after the quickload")
		enter("imp")

	elseif state == "imp" then
		-- 9. an imp in front of the player casts at it
		clear_enemies()
		local yaw = math.rad(lf.player.yaw())
		local x = lf.player.x() + math.sin(yaw) * 4
		local z = lf.player.z() + math.cos(yaw) * 4
		imp = lf.entity.spawn(IMP, x, lf.player.y() + 0.5, z)
		lf.test.assert(imp ~= nil, "the imp is spawned")
		hits_before = lf.test.count("spell-hit")
		enter("imp-casts")

	elseif state == "imp-casts" then
		within_limit("the imp's spell", WAIT_LIMIT * 2)
		if lf.magic.missiles() > 0 or lf.test.count("spell-hit") > hits_before then
			lf.log("the imp cast after", waited(), "ticks")
			lf.test.quit(0)
		end
	end
end

lf.on("post-update", "tick")
