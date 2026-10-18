-- dfo-balance/main.lua - the place sets the threat; no kill from full health
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Ported from Daggerfall Online (Copyright (c) 2026 Lattymoy, MIT): the
-- Balance arc's BAL3 (src/systems/skillSoftcap.js PLACE_THREAT,
-- placeVeteran, foeShare and ENEMY_SCALING's veteran row;
-- src/systems/loot/lootRarity.js DUNGEON_RARITY_TIER) and FULL-GUARD
-- (characters/playerEntity.js hurtPlayer).  docs/mods/dfo-balance.org.
--
-- A place's tier: its dungeon's grade, the wilds 5 by day and 7 by
-- night, a town, a building and anything else 4 (nothing).  The place's
-- veteran is (tier - 4) / 14, clamped to 0 .. 1, times the foe's share
-- (a class foe in full, a monster by its base level from 4 to 12, so a
-- rat stays a rat); at a whole veteran a foe has twice the health, a
-- quarter more damage and ten more skill (to hit).

TIER = { [0] = 9, 9, 6, 5, 15, 4, 4, 13, 14, 10, 7, 6, 5, 8, 18, 11, 18, 5, 3 }
VETERAN = { health = 1.0, damage = 0.25, skill = 10 }

local function clamp01(x) return math.max(0, math.min(1, x)) end


-- the tier of where the player is now
function place_tier()
	local place = lf.rules.place()
	if place == "dungeon" then
		return TIER[lf.rules.dungeon_type()] or 4
	end
	if place == "exterior" and lf.world.location() == nil then
		local hour = lf.world.hour()
		if hour >= 6 and hour < 18 then return 5 end
		return 7
	end
	return 4
end

-- the foe's share of the place's veteran
function foe_share(id)
	local kind = lf.entity.kind(id)
	if kind == "class" then return 1 end
	if kind ~= "monster" then return 0 end
	return clamp01((lf.rules.mobile_level(lf.entity.mobile_id(id)) - 4) / 8)
end

-- M11 integration (U11.6): the Master Skills floor beside the place's
-- veteran (re-derived).  With progression.softcap (U11.4) a career
-- skill climbs past 100; the player's best permanent skill past 100
-- sets a floor under the place: a skill at 150 is half a veteran
-- anywhere, at the hard cap (200) a whole one.  Below 100, or with the
-- softcap off, the floor is 0 and the place alone decides.
SKILLS = { "medical", "etiquette", "streetwise", "jumping", "orcish", "harpy", "giantish",
	"dragonish", "nymph", "daedric", "spriggan", "centaurian", "impish", "lockpicking",
	"mercantile", "pickpocket", "stealth", "swimming", "climbing", "backstabbing", "dodging",
	"running", "destruction", "restoration", "illusion", "alteration", "thaumaturgy",
	"mysticism", "short-blade", "long-blade", "hand-to-hand", "axe", "blunt-weapon", "archery",
	"critical-strike" }

function mastery_floor()
	if not lf.mod.setting("mastery-threat") or not lf.progression.softcap() then return 0 end
	local best = 0
	for _, skill in ipairs(SKILLS) do
		best = math.max(best, lf.progression.base_skill(skill))
	end
	return clamp01((best - 100) / 100)
end

function veteran(id)
	local place = 0
	if lf.mod.setting("place-threat") then
		place = clamp01((place_tier() - 4) / 14)
	end
	return math.max(place, mastery_floor()) * foe_share(id)
end

-- a fresh foe takes the place's health (saved with it; a restored one
-- already has it)
function on_spawned(ev)
	if ev:get("restored") or ev:get("kind") == "player" then return end
	-- load ids pass 2^53: lf.rules.id() hands them over as text
	local id = lf.rules.id()
	local v = veteran(id)
	if v > 0 then
		lf.rules.scale_health(id, 1 + VETERAN.health * v)
	end
end

-- its blows: the skill to hit, the damage
function on_to_hit(ev)
	if ev:get("player") or ev:get("attacker-kind") == "player" then return end
	local v = veteran(lf.rules.id("attacker"))
	if v > 0 then
		ev:set("value", ev:get("value") + math.floor(VETERAN.skill * v + 0.5))
	end
end

function on_attack_damage(ev)
	if ev:get("player") or not ev:get("hit") then return end
	local v = veteran(lf.rules.id("attacker"))
	if v > 0 then
		ev:set("value", math.floor(ev:get("value") * (1 + VETERAN.damage * v) + 0.5))
	end
end

-- FULL-GUARD: one foe's blow never kills from full health
BLOWS = { melee = true, ["hand-to-hand"] = true, ranged = true }

function on_damage(ev)
	if not lf.mod.setting("full-guard") then return end
	if ev:get("target-kind") ~= "player" or not BLOWS[ev:get("source")] then return end
	if not ev:has("attacker-load-id") then return end
	local health = lf.player.health()
	if health >= lf.player.max_health() and ev:get("amount") >= health then
		ev:set("amount", health - 1)
	end
end

lf.on("entity-spawned", "on_spawned")
lf.on("formula-to-hit", "on_to_hit")
lf.on("formula-attack-damage", "on_attack_damage")
lf.on("damage", "on_damage", 1000)   -- after every other change to the blow
