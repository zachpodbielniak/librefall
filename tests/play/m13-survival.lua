-- m13-survival.lua - hunger, thirst, sleep, a fire and a camp (M13, U13.7)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org),
-- headless with --fixed-dt 0.0166.  With survival on (the character is
-- not starved to death: survival.damage off):
--
-- 1. the starting pack is added; a day of wandering makes the player
--    hungry, thirsty and sleepless, each need passing its stages (the
--    needs' status line);
-- 2. a ration and a draught of water answer hunger and thirst; the pack
--    counts down; a meal from the professions' bag (grilled fish) also
--    answers hunger (the integration seam with M13's cooking);
-- 3. a campfire is lit a pace ahead (firewood and the tinderbox): the
--    fire warms the spot (heat) and goes into the list of fires; a camp
--    of eight hours with the bedroll pays the sleep debt back and passes
--    the clock; a tavern's menu is bought from (the meal answers
--    hunger).  Quits 0.

local here = string.match(debug.getinfo(1, "S").source, "^@(.*)/[^/]*$") or "tests/play"
package.path = here .. "/../certify/?.lua;" .. package.path
local cert = require("lib.cert")

lf.config_set("survival.enabled", true)
lf.config_set("survival.damage", false)
lf.config_set("survival.auto-consume", false)    -- the script eats and drinks itself
lf.config_set("professions.enabled", true)
lf.config_set("debug.god-mode", true)

local hunger, thirst, sleep = nil, nil, nil

cert.run({
	{ "outside", function()
		if lf.world.space() ~= "exterior" then
			lf.world.exit()
			return false
		end
		return true
	end, 600 },

	{ "pack", function()
		lf.test.assert(lf.survival.enabled(), "survival is on")
		lf.survival.set("hunger", 0)
		lf.survival.set("thirst", 0)
		lf.survival.set("sleep", 0)
		lf.test.assert(lf.survival.starting_pack(), "the starting pack is added")
		lf.test.assert_eq(lf.survival.count("rations"), 3, "three rations")
		lf.test.assert_eq(lf.survival.count("water"), 8, "eight water")
		lf.log("provisions: " .. lf.survival.provisions())
		return true
	end, 10 },

	-- 1. a day without
	{ "a-day", function()
		lf.log("before: " .. lf.survival.status())
		lf.survival.advance(24 * 60)
		hunger, thirst, sleep = lf.survival.get("hunger"), lf.survival.get("thirst"), lf.survival.get("sleep")
		lf.log("after a day: " .. lf.survival.status())
		lf.test.assert(hunger > 400, "a day makes the player hungry")
		lf.test.assert(thirst > 10, "and thirsty")
		lf.test.assert(sleep > 4, "and short of sleep")
		lf.test.assert(lf.survival.stage("hunger") ~= "sated", "the hunger stage moved on")
		return true
	end, 10 },

	-- 2. eating and drinking
	{ "eat-and-drink", function()
		lf.test.assert(lf.survival.eat("rations"), "a ration is eaten")
		lf.test.assert_eq(lf.survival.count("rations"), 2, "the pack counts down")
		lf.test.assert(lf.survival.get("hunger") < hunger, "hunger is answered")
		lf.test.assert(lf.survival.drink(), "a waterskin's draught is drunk")
		lf.test.assert(lf.survival.get("thirst") < thirst, "thirst is answered")
		return true
	end, 10 },

	{ "bag-meal", function()
		lf.test.assert(lf.professions.learn("cooking"), "cooking learned")
		lf.professions.bag_add("grilled-fish", 1)
		local before = lf.survival.get("hunger")
		lf.professions.eat("grilled-fish")
		lf.test.assert(lf.survival.get("hunger") < before, "a cooked meal from the bag answers hunger too")
		return true
	end, 10 },

	-- 3. a fire and a camp
	{ "campfire", function()
		lf.test.assert_eq(lf.survival.fires(), 0, "no fire yet")
		lf.test.assert(lf.survival.campfire(), "a fire is lit a pace ahead")
		lf.test.assert_eq(lf.survival.fires(), 1, "one fire burns")
		local x, y, z = string.match(lf.survival.fire(0), "([-%d.]+) ([-%d.]+) ([-%d.]+)")
		lf.test.assert(lf.survival.heat(tonumber(x), tonumber(y), tonumber(z)) > 0, "the fire warms its spot")
		lf.test.assert(lf.survival.heat(tonumber(x) + 50, tonumber(y), tonumber(z)) == 0, "and not a place fifty metres off")
		lf.test.assert_eq(lf.survival.count("firewood"), 0, "the firewood is burning")
		return true
	end, 10 },

	{ "camp", function()
		local before = lf.survival.get("sleep")
		local hour = lf.world.hour()
		lf.test.assert(lf.survival.camp(8), "a camp is made for eight hours")
		return true
	end, 10 },

	{ "slept", function()
		-- the rest runs on the game clock; wait for it to end
		if lf.survival.rest_kind() ~= nil and lf.survival.rest_kind() ~= "none" and lf.survival.rest_kind() ~= "" then
			return false
		end
		lf.log("after the camp: " .. lf.survival.status())
		lf.test.assert(lf.survival.get("sleep") < sleep, "the camp paid the sleep debt back")
		return true
	end, 60 * 120 },

	-- a tavern's menu
	{ "town", function()
		lf.world.advance_to_hour(11)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
		return true
	end, 10 },

	{ "tavern", cert.enter_building("The Mole and Mug"), 60 * 60 },

	{ "menu", function()
		lf.test.give_gold(100)
		local menu = lf.survival.menu()
		lf.test.assert(menu ~= nil, "a menu is read at the place")
		local rows = lf.survival.menu_rows(menu)
		lf.test.assert(rows ~= nil and rows ~= "", "the menu has rows: " .. tostring(rows))
		lf.survival.set("hunger", 600)
		local gold = lf.items.gold()
		lf.test.assert(lf.survival.buy(menu, 0), "a dish is bought")
		lf.test.assert(lf.items.gold() < gold, "for gold")
		lf.log("menu: " .. rows)
		return true
	end, 10 },
})
