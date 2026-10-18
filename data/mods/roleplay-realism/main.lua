-- roleplay-realism/main.lua - Roleplay & Realism's rules on the formula hooks
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Ported from Roleplay & Realism 1.8 and Roleplay & Realism: Items 1.3
-- for Daggerfall Unity (Copyright (c) 2020-2024 Hazelnut & Ralzar, MIT;
-- RoleplayRealism.cs, RoleplayRealismItemsMod.cs).  Each module is one
-- handler; every handler reads its setting when it runs, so a change on
-- the Mods page applies at the next formula.  docs/mods/roleplay-realism.org.

local on = function(name) return lf.mod.setting(name) end

-- ---- advancedArchery (AdjustWeaponHitChanceMod / AdjustWeaponAttackDamage)
-- "anim-time" is how long the bow was drawn, in milliseconds.

local function archery_to_hit(chance, draw)
	if draw < 200 then return chance - 40 end
	if draw < 500 then return chance - 10 end
	if draw < 1000 then return chance end
	if draw < 2000 then return chance + 10 end
	-- the mod's ladder: past five seconds -10 (its "past eight seconds
	-- -20" arm sits behind this one and never runs; kept as written)
	if draw > 5000 then return chance - 10 end
	return chance
end

local function archery_damage(damage, draw)
	if draw < 800 then return math.floor(damage * draw / 800) end
	if draw < 5000 then return damage end
	if draw < 6000 then return math.floor(damage * 0.85) end
	if draw < 8000 then return math.floor(damage * 0.75) end
	if draw < 9000 then return math.floor(damage * 0.5) end
	return math.floor(damage * 0.25)
end

-- ---- weaponMaterials (CalculateWeaponToHit): the material x3, not x10

function on_to_hit(ev)
	if not ev:get("player") then return end
	local chance = ev:get("value")
	if on("weapon-materials") then
		local share = ev:get("material-to-hit") or 0
		if share ~= 0 then
			chance = chance - share + (share / 10) * 3
		end
	end
	if on("archery") and ev:get("bow") and (ev:get("anim-time") or 0) > 0 then
		chance = archery_to_hit(chance, ev:get("anim-time"))
	end
	ev:set("value", chance)
end

function on_attack_damage(ev)
	if not on("archery") or not ev:get("player") or not ev:get("bow") then return end
	local draw = ev:get("anim-time") or 0
	if draw > 0 and ev:get("value") > 0 then
		ev:set("value", archery_damage(ev:get("value"), draw))
	end
end

-- ---- encumbranceEffects (EncumbranceEffects_OnNewMagicRound)
-- Past three quarters of the weight carried without being slowed, twice
-- the excess (capped at 120%) is the share of the permanent Speed taken
-- off the live one for the round (never below 2) and the fatigue spent.

ENC_SCALE = 2

function on_magic_round(ev)
	if not on("encumbrance") then return end
	local ok, carried = pcall(lf.rules.carried)
	if not ok then return end
	local limit = lf.rules.max_carry()
	local share = limit > 0 and carried / limit or 0
	if share > 1.2 then share = 1.2 end
	local over = math.max(share - 0.75, 0) * ENC_SCALE
	if over <= 0 then return end
	local live = lf.entity.attribute("speed")
	local slow = math.min(live - 2, math.floor(lf.rules.permanent("speed") * over))
	if slow > 0 then
		lf.rules.stat_mod("speed", -slow)
	end
	-- raw fatigue units (64 a point, as DFU's); the mod's own arithmetic
	-- goes negative under 100 fatigue and then gives some back, which
	-- this port leaves out
	local tire = math.min(lf.rules.fatigue() - 100, math.floor(over * 100))
	if tire > 0 then
		lf.rules.spend_fatigue(tire)
	end
end

-- ---- climbingRestriction (CalculateClimbingChance): not with a weapon out

local last_refusal = -10

function on_climb(ev)
	if not on("climbing") then return end
	if lf.player.weapon_ready() and lf.items.equipped("right-hand") ~= nil then
		ev:set("value", 0)
		local now = lf.test.time()
		if now - last_refusal > 2 then
			last_refusal = now
			lf.rules.message("You can't climb whilst holding your weapon.")
		end
	end
end

-- ---- bandaging (Items: UseBandage): Medical / 3, at most 40% of health

BANDAGE = 249   -- UselessItems2 Bandage

function on_item_used(ev)
	if not on("bandaging") or ev:get("template") ~= BANDAGE then return false end
	local health = lf.player.health()
	local most = lf.player.max_health()
	if health >= most then
		lf.rules.message("You are not hurt.")
		return true
	end
	local heal = math.floor(math.min(math.floor(lf.entity.skill("medical") / 3), most * 0.4))
	lf.rules.heal(math.max(heal, 1))
	lf.rules.consume(ev:get("uid"))
	lf.rules.message("You bind your wounds.")
	return true
end

-- ---- bedSleeping (BedActivation): a bed opens the rest window

BEDS = { [41000] = true, [41001] = true, [41002] = true }

function on_activate(ev)
	if not on("bed-sleeping") or not BEDS[ev:get("model-id") or -1] then return false end
	-- headless there is no window: the activation goes on as classic
	return pcall(lf.ui.open, "rest")
end

-- ---- the new items (Items: newWeapons, newArmor in the loot)

NEW_ITEMS = { "woodsmans-axe", "hand-flail", "ring-shirt", "ring-leggings", "left-ring-mantle",
              "right-ring-mantle", "ring-boots", "padded-jerkin", "padded-leggings" }

function on_loot(ev)
	if not on("new-items") then return end
	local kind = ev:get("kind")
	if kind ~= "corpse" and kind ~= "random-treasure" and kind ~= "fixed-treasure" then return end
	-- a monster's body carries no smithing; class foes and piles do
	if kind == "corpse" and ev:get("mobile-id") < 128 then return end
	if lf.rules.range(0, 100) >= lf.mod.setting("item-chance") then return end
	local id = NEW_ITEMS[lf.rules.range(1, #NEW_ITEMS + 1)]
	if id == "woodsmans-axe" or id == "hand-flail" then
		-- iron or steel, as the mod's weapons start
		lf.rules.loot_add(id, lf.rules.range(0, 2), 0.3 + lf.rules.range(0, 46) / 100)
	else
		lf.rules.loot_add(id, nil, 0.3 + lf.rules.range(0, 46) / 100)
	end
end

lf.on("formula-to-hit", "on_to_hit")
lf.on("formula-attack-damage", "on_attack_damage")
lf.on("magic-round", "on_magic_round")
lf.on("formula-climb", "on_climb")
lf.on("item-used", "on_item_used")
lf.on("activate", "on_activate")
lf.on("loot-generated", "on_loot")
