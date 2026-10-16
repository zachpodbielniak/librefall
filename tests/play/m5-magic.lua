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
--      user's Balyna's Balm, Light, Fireball and Recall are learnt;
--   2. cost: casting the Balm takes spell points (then
--      debug.unlimited-magicka keeps the rest affordable);
--   3. a caster spell: Light lights the player;
--   4. a missile: Fireball plays the cast animation, releases a missile
--      that flies and bursts;
--   5. a choice: Recall waits for "Anchor" / "Teleport"; both answers
--      are taken;
--   6. potions and magic items: a potion of the first recipe is given
--      and drunk; a MAGIC.DEF item and Azura's Star are given;
--   7. saves: the Light effect is saved, expires, and is back after the
--      load;
--   8. enemy spells: an imp spawned in front of the player casts at it;
-- and quits 0.  A step that never finishes fails on its wait limit.

-- ticks a step may take (60 s at 60 Hz)
local WAIT_LIMIT = 3600

-- the user's SPELLS.STD ids
local SPELL_LIGHT = 5
local SPELL_FIREBALL = 14
local SPELL_RECALL = 94
local SPELL_BALM = 97

-- the imp's mobile id (DFU MonsterCareers)
local IMP = 1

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

local imp = nil
local hits_before = 0

-- --- the steps, one per tick ---

function tick()
	if state == "spells" then
		-- 1. starting spells, then the user's standard spells
		lf.test.assert(lf.magic.spell_count() >= 1, "the class starts with spells")
		for _, id in ipairs({ SPELL_BALM, SPELL_LIGHT, SPELL_FIREBALL, SPELL_RECALL }) do
			lf.test.assert(lf.magic.learn(id) >= 0, "spell " .. id .. " is learnt")
		end
		clear_enemies()
		enter("cost")

	elseif state == "cost" then
		-- 2. the Balm costs spell points
		local before = lf.magic.magicka()
		lf.test.assert(lf.magic.cast("Balyna's Balm"), "the Balm is cast")
		lf.test.assert(lf.magic.magicka() < before, "the Balm took spell points")
		lf.test.assert(lf.test.count("spell-cast") >= 1, "spell-cast fired")
		lf.config_set("debug.unlimited-magicka", true)
		enter("light")

	elseif state == "light" then
		-- 3. Light on the caster
		lf.test.assert(lf.magic.cast("Light"), "Light is cast")
		lf.test.assert(lf.magic.has_effect("Light"), "the Light effect runs")
		enter("fireball")

	elseif state == "fireball" then
		-- 4. the animated Fireball: the hands play, then the missile goes
		lf.player.look(lf.player.yaw(), 0)
		lf.test.assert(lf.magic.cast("Fireball", true), "Fireball is cast")
		lf.test.assert(lf.magic.casting(), "the cast animation plays")
		enter("fireball-flight")

	elseif state == "fireball-flight" then
		within_limit("the Fireball's release")
		if lf.magic.missiles() > 0 then
			lf.test.assert(lf.magic.missile_position(0) ~= nil, "the missile has a position")
			enter("fireball-burst")
		end

	elseif state == "fireball-burst" then
		within_limit("the Fireball's burst")
		if lf.magic.missiles() == 0 or lf.magic.missile_impacted(0) then
			enter("recall")
		end

	elseif state == "recall" then
		-- 5. Recall waits for the anchor / teleport choice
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
		-- 6. a potion is drunk; magic items and an artifact are given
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
		-- 7. the Light effect survives a save and load
		lf.test.assert(lf.magic.cast("Light"), "Light is cast for the save")
		lf.test.assert(lf.save.save("m5magic"), "the game is saved")
		lf.magic.run_rounds(600)
		lf.test.assert(not lf.magic.has_effect("Light"), "Light expired after ten hours")
		lf.test.assert(lf.save.load("m5magic"), "the game is loaded")
		lf.test.assert(lf.magic.has_effect("Light"), "Light is back after the load")
		enter("imp")

	elseif state == "imp" then
		-- 8. an imp in front of the player casts at it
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
