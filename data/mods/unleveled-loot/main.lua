-- unleveled-loot/main.lua - materials by Luck, shop and dungeon, not by level
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Ported from Unleveled Loot 1.1.2 for Daggerfall Unity (Copyright (C)
-- 2020 Ralzar, MIT; UnleveledLoot.cs): its RandomMaterial and
-- RandomArmorMaterial overrides on formula-loot-material, its
-- OnEnemyDeath arm on loot-generated (bodies).  The mod's ten switch
-- keys are one "swap a material" pair here.  Every draw is the
-- session's seeded random (lf.rules.range: Unity's Random.Range, the
-- maximum exclusive).  docs/mods/unleveled-loot.org.

MATERIALS = { "iron", "steel", "silver", "elven", "dwarven", "mithril", "adamantium", "ebony", "orcish", "daedric" }
ORSINIUM = 26        -- the region index
ORC_STRONGHOLD = 1   -- DungeonTypes
CHAIN = 0x0100
PLATE = 0x0200

local luck_mod = 0
local mat_roll = 0

-- Dice100.SuccessRoll(chance)
local function success(chance)
	return lf.rules.range(1, 101) <= chance
end

-- dungeonQuality(): the DungeonTypes ladder
local function dungeon_quality(kind)
	if kind == 7 or kind == 16 then return 21 end
	if kind == 4 or kind == 14 then return 18 end
	if kind == 8 or kind == 15 then return 15 end
	if kind == 0 or kind == 1 then return 12 end
	if kind == 9 or kind == 10 then return 10 end
	if kind == 13 then return 5 end
	if kind == 2 or kind == 3 or kind == 11 then return math.min(lf.entity.level(), 15) end
	return 0
end

-- ShopLevel(): the building's quality in five steps
local function shop_level(quality)
	if quality > 16 then return 5 end
	if quality > 12 then return 4 end
	if quality > 8 then return 3 end
	if quality > 4 then return 2 end
	return 1
end

-- RandomHighTier()
local function high_tier()
	local n = lf.rules.range(0, 201)
	if n > 199 then return 9 end
	if n > 192 then return 8 end
	if n > 180 then return 7 end
	if n > 100 then return 6 end
	return 5
end

-- RandomMat(): the world's ladder
local function random_mat()
	local dungeon = lf.rules.dungeon_type()
	if dungeon >= 0 then
		mat_roll = mat_roll - 15 + dungeon_quality(dungeon)
	else
		mat_roll = mat_roll - lf.rules.range(10, 20)
	end
	if success(luck_mod * 2) then
		if (lf.rules.region() == ORSINIUM or dungeon == ORC_STRONGHOLD) and success(luck_mod) then
			return 8
		end
		mat_roll = mat_roll + luck_mod * 4
	end
	if mat_roll > 90 then
		if success(luck_mod * 3) then return high_tier() end
		return 4
	end
	if mat_roll > 83 then return 3 end
	if mat_roll > 75 then return 2 end
	if mat_roll > 35 then return 1 end
	return 0
end

-- ShopMat(): the shelf's ladder
local function shop_mat(quality)
	mat_roll = mat_roll - 35 + shop_level(quality) * 8
	if lf.rules.region() == ORSINIUM and mat_roll > 70 and lf.rules.range(0, 90) + luck_mod > 90 then
		return 8
	end
	if mat_roll > 99 then return 7 end
	if mat_roll > 97 then return 6 end
	if mat_roll > 94 then return 5 end
	if mat_roll > 88 then return 4 end
	if mat_roll > 80 then return 3 end
	if mat_roll > 70 then return 2 end
	if mat_roll < 10 then return 0 end
	return 1
end

-- MaterialSwitch()
local function switch(material)
	local from = lf.mod.setting("switch-from")
	if from ~= "none" and MATERIALS[material + 1] == from then
		for i, name in ipairs(MATERIALS) do
			if name == lf.mod.setting("switch-to") then return i - 1 end
		end
	end
	return material
end

-- WpnMatSelector()
local function weapon_material()
	local quality = lf.rules.shop_quality()
	if quality >= 0 then return switch(shop_mat(quality)) end
	return switch(random_mat())
end

-- ArmMatSelector(): over 80 plate of the weapon's ladder, over 50 chain
local function armor_material()
	local roll = lf.rules.range(1, 91) + luck_mod
	local lift = 0
	local quality = lf.rules.shop_quality()
	if quality >= 0 then
		lift = quality * 6
	elseif lf.rules.dungeon_type() >= 0 then
		lift = dungeon_quality(lf.rules.dungeon_type())
	end
	if roll + lift > 50 then
		if roll + lift > 80 then return PLATE + weapon_material() end
		return CHAIN
	end
	return 0
end

function on_material(ev)
	-- the mod reads the player: without one the classic roll stands
	local ok, luck = pcall(lf.entity.attribute, "luck")
	if not ok then return end
	luck_mod = math.floor(luck / 10)
	mat_roll = lf.rules.range(0, 92) + luck_mod
	if ev:get("kind") == "armor" then
		ev:set("value", armor_material())
	else
		ev:set("value", weapon_material())
	end
end

-- ---- OnEnemyDeath: Daedra and orcs, and the body's gold

DAEDRA = { [31] = 70, [29] = 75, [26] = 80, [25] = 80, [27] = 80 }   -- lord, seducer, fire, frost, daedroth
ORCS = { [24] = 80, [21] = 90, [12] = 95, [7] = 98 }                 -- warlord, shaman, sergeant, orc
SEDUCER = 29

local function drop(weapon_metal, armor_metal)
	local condition = 0.3 + lf.rules.range(0, 46) / 100
	if weapon_metal ~= nil then
		lf.rules.loot_add(lf.rules.range(113, 131), weapon_metal, condition)
	else
		lf.rules.loot_add(lf.rules.range(102, 109), armor_metal, condition)
	end
end

function on_loot(ev)
	if ev:get("kind") ~= "corpse" then return end
	local ok, luck = pcall(lf.entity.attribute, "luck")
	if not ok then return end
	luck_mod = math.floor(luck / 10)
	local mobile = ev:get("mobile-id")
	if DAEDRA[mobile] and lf.mod.setting("daedric-drops") then
		if lf.rules.range(0, 101) + (luck_mod - 5) > DAEDRA[mobile] then
			if lf.rules.range(0, 100) > 50 or mobile == SEDUCER then drop(9, nil) else drop(nil, PLATE + 9) end
		end
	elseif ORCS[mobile] and lf.mod.setting("orcish-drops") then
		if lf.rules.range(0, 101) + (luck_mod - 5) > ORCS[mobile] then
			if lf.rules.range(0, 100) > 50 then drop(8, nil) else drop(nil, PLATE + 8) end
		end
	end
	if lf.mod.setting("corpse-gold") then
		local gold = lf.rules.loot_gold()
		if gold > 0 then
			gold = math.max(1, math.floor(gold / math.max(1, lf.entity.level())))
			lf.rules.loot_gold(gold * lf.rules.range(1, luck_mod + 1))
		end
	end
end

lf.on("formula-loot-material", "on_material")
lf.on("loot-generated", "on_loot")
