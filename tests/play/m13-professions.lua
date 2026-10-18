-- m13-professions.lua - gathering, crafting, meals with timed buffs, arrows (M13, U13.1 + gaps)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org),
-- headless with --fixed-dt 0.0166.  With professions on (stations
-- anywhere, no timing acts: the script is the crafter):
--
-- 1. mining is learned and an iron vein gathered into the materials bag
--    (the gather hook reports the yield); blacksmithing smelts the ore
--    with coal into an ingot, its skill rising;
-- 2. cooking turns a river trout into grilled fish; eating it gives the
--    timed buff of the M13 gaps unit (Endurance +3, an hour) on top of the
--    healing; hunter's stew replaces it (Strength and Endurance +5, two
--    hours): one meal's buffs at a time; three game hours later the buff
--    has run out on the game clock;
-- 3. arrows have one source: the fletch-arrows action only cuts wood into
--    timber and feathers; the fletching profession saws planks, whittles
--    shafts and makes iron arrows that land in the inventory.  Quits 0.

local here = string.match(debug.getinfo(1, "S").source, "^@(.*)/[^/]*$") or "tests/play"
package.path = here .. "/../certify/?.lua;" .. package.path
local cert = require("lib.cert")

lf.config_set("professions.enabled", true)
lf.config_set("professions.stations-anywhere", true)
lf.config_set("professions.timing-acts", false)
lf.config_set("arrows.fletching", true)
lf.config_set("debug.god-mode", true)

gathered, crafted = 0, 0
function on_gathered(event)
	gathered = gathered + 1
end
function on_crafted(event)
	crafted = crafted + 1
end
lf.on("profession-gathered", "on_gathered")
lf.on("profession-crafted", "on_crafted")

local endurance, strength = nil, nil

local function arrows_carried()
	local n = 0
	for i = 0, lf.items.count() - 1 do
		if string.find(string.lower(lf.items.name(i)), "arrow") then
			n = n + 1
		end
	end
	return n
end

cert.run({
	{ "learn", function()
		lf.test.assert(lf.professions.enabled(), "professions are on")
		for _, p in ipairs({ "mining", "blacksmithing", "cooking", "fletching" }) do
			lf.test.assert(lf.professions.learn(p), p .. " learned")
		end
		endurance = lf.entity.attribute("endurance")
		strength = lf.entity.attribute("strength")
		return true
	end, 10 },

	-- 1. gather and smelt
	{ "gather", function()
		local units = lf.professions.gather("iron-vein")
		lf.test.assert(units > 0, "the vein yields ore")
		lf.test.assert(gathered > 0, "profession-gathered was emitted")
		lf.test.assert(lf.professions.bag("iron-ore") > 0, "the ore is in the bag")
		return true
	end, 10 },

	{ "smelt", function()
		local skill = lf.professions.skill("blacksmithing")
		-- a vein gives one or two ore a stroke: enough for four ingots is added
		lf.professions.bag_add("iron-ore", 8)
		lf.professions.bag_add("coal", 4)
		lf.test.assert_eq(lf.professions.can_craft("smelt-iron"), true, "smelting is possible anywhere")
		for _ = 1, 4 do
			lf.professions.craft("smelt-iron")
		end
		lf.test.assert(lf.professions.bag("iron-ingot") > 0, "ingots in the bag")
		lf.test.assert(crafted >= 4, "profession-crafted was emitted per craft")
		lf.test.assert(lf.professions.skill("blacksmithing") >= skill, "the skill never falls")
		return true
	end, 10 },

	-- 2. the meals
	{ "grilled-fish", function()
		lf.professions.bag_add("river-trout", 1)
		lf.professions.craft("grill-fish")
		lf.test.assert(lf.professions.bag("grilled-fish") >= 1, "grilled fish cooked")
		lf.test.assert_eq(lf.entity.attribute("endurance"), endurance, "no buff before eating")
		lf.professions.eat("grilled-fish")
		lf.test.assert_eq(lf.entity.attribute("endurance"), endurance + 3, "grilled fish fortifies Endurance by 3")
		lf.test.assert_eq(lf.entity.attribute("strength"), strength, "and nothing else")
		return true
	end, 10 },

	{ "stew", function()
		-- the stew is the trainer's: the skill it asks for (30) is set, the recipe learned free
		lf.test.assert(lf.professions.train("cooking", true), "cooking trained to the next rank (free)")
		lf.professions.set_skill("cooking", 30)
		lf.test.assert(lf.professions.learn_recipe("hunters-stew", true), "the stew is learned")
		lf.professions.bag_add("cap-mushroom", 2)
		lf.professions.bag_add("mudfish", 1)
		lf.professions.bag_add("wild-berries", 1)
		lf.professions.craft("hunters-stew")
		lf.test.assert(lf.professions.bag("hunters-stew") >= 1, "the stew is cooked")
		lf.professions.eat("hunters-stew")
		lf.test.assert_eq(lf.entity.attribute("strength"), strength + 5, "stew: Strength +5")
		lf.test.assert_eq(lf.entity.attribute("endurance"), endurance + 5, "stew replaces the fish's buff, never stacks")
		return true
	end, 10 },

	{ "wait-3h", cert.skip_hours(3), 600 },

	{ "buff-ended", function()
		-- hunter's stew lasts two hours (a better tier a quarter longer a tier: still under three)
		lf.test.assert_eq(lf.entity.attribute("strength"), strength, "the stew's Strength is gone after three hours")
		lf.test.assert_eq(lf.entity.attribute("endurance"), endurance, "and its Endurance")
		return true
	end, 10 },

	-- 3. arrows have one source
	{ "wood", function()
		local before = arrows_carried()
		lf.combat.give_weapon(115)           -- a staff
		local made = lf.combat.fletch()
		lf.test.assert(made > 0, "the wood is cut")
		lf.test.assert_eq(arrows_carried(), before, "fletch-arrows makes no arrow with the professions on")
		lf.test.assert_eq(lf.professions.bag("rough-timber"), 3, "a staff is three rough timber")
		return true
	end, 10 },

	{ "arrows", function()
		local before = arrows_carried()
		-- iron arrows ask fletching 5: the skill is set (the starter recipes come with it)
		lf.professions.set_skill("fletching", 5)
		-- the bench: planks from timber, shafts from a plank, arrows from shafts, feathers and iron
		lf.professions.craft("saw-planks")
		lf.test.assert(lf.professions.bag("plank") >= 1, "a plank")
		lf.professions.craft("whittle-shafts")
		lf.test.assert(lf.professions.bag("arrow-shaft") >= 10, "ten shafts")
		lf.professions.bag_add("feather", 5)
		lf.professions.bag_add("iron-ingot", 1)
		lf.professions.craft("iron-arrows")
		lf.test.assert(arrows_carried() > before, "the fletcher's arrows are in the inventory")
		lf.log("arrows: " .. arrows_carried() .. " stacks, bag " .. lf.professions.bag_list())
		return true
	end, 10 },
})
