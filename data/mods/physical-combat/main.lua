-- physical-combat/main.lua - armour as damage reduction (re-derived)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- librefall's own rules after the idea of the Physical Combat and Armor
-- Overhaul (Kirk.O) for Daggerfall Unity; nothing of its code is used.
--
-- The classic game adds the struck part's armour value to the chance to
-- hit (100 bare, lower with armour) and never reduces a blow.  Here a
-- person's armour (the player, class foes) stops counting against the
-- chance to hit (formula-armor reads 100, as bare) and instead soaks
-- the blow: every point the part's value lies under 100 (its armour
-- bonus) takes "soak" hundredths of the damage away, at most
-- "max-soak".  What covers the part bends it: a blunt weapon goes
-- through plate and mail (a third less soaked), an edge or an arrow is
-- turned by plate (a sixth more), a fist by any metal (a quarter more);
-- each material step a weapon stands above a plate's metal takes a
-- twentieth off the soak, each step below adds one.  A monster's hide
-- stays the classic chance to hit and soaks nothing.  With "strength",
-- a two-handed weapon adds its wielder's classic damage modifier once
-- more.  docs/mods/physical-combat.org.

BARE = 100

local function person(kind)
	return kind == "player" or kind == "class"
end

function on_armor(ev)
	if person(ev:get("kind")) then
		ev:set("value", BARE)
	end
end

-- the share of a blow the struck part soaks, 0 .. max-soak
function soak_share(ev)
	local bonus = BARE - (ev:get("armor") or BARE)
	if bonus <= 0 then return 0 end
	local share = bonus * lf.mod.setting("soak") / 100
	if lf.mod.setting("materials") then
		local cover = ev:get("armor-material")
		local skill = ev:get("weapon-skill")
		local metal = cover == "plate" or cover == "chain"
		if skill == "blunt-weapon" and metal then
			share = share * (2 / 3)
		elseif skill == "hand-to-hand" and metal then
			share = share * 1.25
		elseif cover == "plate" then
			share = share * (7 / 6)
		end
		local weapon = ev:get("weapon-material") or -1
		local plate = ev:get("armor-metal") or -1
		if weapon >= 0 and plate >= 0 then
			share = share * (1 - (weapon - plate) / 20)
		end
	end
	return math.max(0, math.min(share, lf.mod.setting("max-soak")))
end

function on_attack_damage(ev)
	if not ev:get("hit") then return end
	local damage = ev:get("value")
	if damage <= 0 then return end
	if lf.mod.setting("strength") and ev:get("two-handed") then
		damage = damage + (ev:get("damage-modifier") or 0)
	end
	if person(ev:get("target-kind")) then
		damage = damage * (1 - soak_share(ev))
		-- a blow that lands always hurts a little
		damage = math.max(1, math.floor(damage + 0.5))
	end
	ev:set("value", math.max(0, damage))
end

lf.on("formula-armor", "on_armor")
lf.on("formula-attack-damage", "on_attack_damage")
