-- m13-professions.lua - professions on screen: the professions window, the
-- recipes window with the timing act, the materials bag, the gather nodes
-- and the fishing HUD (M13, U13.1)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start,
-- god mode, the clock still, professions and fishing on, crafting
-- anywhere.  One PNG per step:
--   01-professions     the professions window: learned professions with
--                      their ranks and skills, the rest dimmed; the
--                      selection's details and the specialisation buttons
--   02-recipes-act     the blacksmith's recipes in their skill colours,
--                      unknown ones dimmed with their gold; a craft's timing
--                      act running (the zone, its gold centre, the marker)
--   03-materials-bag   the bag's stacks in their tiers' colours, the weight
--                      and the bait
--   04-gather-nodes    Maorn's Guard: an ore vein (or moss, mushrooms) the
--                      professions placed, drawn as its flat, in front
--   05-fishing-hud     at the flooded hall's water: a bite, the HUD's line
--                      and the act's bar
-- Windows hold the simulation, so the script advances from draw-hud.

local SHOT_LIMIT = 600
local BITE_LIMIT = 1200

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("professions.enabled", true)
lf.config_set("professions.stations-anywhere", true)
lf.config_set("fishing.enabled", true)
lf.config_set("fishing.repeat", "off")

local function dismiss_messages()
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end

local function close_all()
	for _, kind in ipairs({ "professions", "recipes", "materials-bag" }) do
		if lf.ui.is_open(kind) then
			lf.ui.close(kind)
		end
	end
	dismiss_messages()
end

-- learned professions at a few skills, a stocked bag
local function set_up()
	for _, entry in ipairs({ { "mining", 42 }, { "blacksmithing", 30 }, { "fishing", 12 }, { "alchemy", 8 },
	                         { "herbalism", 25 } }) do
		lf.professions.learn(entry[1])
		lf.professions.set_skill(entry[1], math.min(entry[2], lf.professions.max_skill(entry[1])))
	end
	lf.professions.train("blacksmithing", true)
	lf.professions.set_skill("blacksmithing", 30)
	lf.professions.learn_recipe("iron-longsword", true)
	local stock = {
		{ "iron-ore", 14, "common" }, { "iron-ore", 3, "uncommon" }, { "coal", 9, "common" },
		{ "iron-ingot", 4, "rare" }, { "silver-ore", 2, "epic" }, { "frostpetal", 6, "uncommon" },
		{ "cave-moss", 5, "common" }, { "grubs", 8, "common" }, { "river-trout", 2, "common" },
		{ "scrap-metal", 3, "poor" }, { "rough-ruby", 1, "legendary" }, { "leather", 2, "common" }
	}
	for _, s in ipairs(stock) do
		lf.professions.bag_add(s[1], s[2], s[3])
	end
	lf.professions.bait("grubs")
end

local steps = {
	{ name = "01-professions", wait = 3,
	  act = function()
		set_up()
		lf.test.assert(lf.professions.open("professions"), "the professions window opens")
		lf.test.assert(lf.professions.select("professions", 6), "blacksmithing selected")
		lf.test.assert(string.find(lf.professions.line("professions", 6), "Blacksmithing", 1, true) ~= nil,
		               "its row names it")
		lf.test.assert_eq(lf.professions.line("professions", 100), "Blacksmithing", "its details")
	  end },
	{ name = "02-recipes-act", wait = 20,
	  act = function()
		close_all()
		lf.test.assert(lf.professions.open("recipes", "blacksmithing"), "the recipes window opens")
		lf.test.assert(lf.professions.select("recipes", 0), "a recipe selected")
		lf.test.assert(lf.professions.begin("smelt-iron"), "a craft begins")
		lf.test.assert(lf.professions.act() ~= nil, "its timing act runs")
	  end },
	{ name = "03-materials-bag", wait = 3,
	  act = function()
		lf.professions.strike()
		close_all()
		lf.test.assert(lf.professions.open("materials-bag"), "the bag opens")
		lf.test.assert(lf.professions.line("materials-bag", 0) ~= nil, "it lists stacks")
	  end },
	{ name = "04-gather-nodes", wait = 30,
	  act = function()
		close_all()
		lf.world.enter_dungeon("Maorn's Guard", "Alik'r Desert")
		lf.test.assert(lf.professions.nodes() > 0, "the dungeon grew gather nodes")
		local id, x, y, z = string.match(lf.professions.node(0), "^(%S+) (%S+) (%S+) (%S+)")
		x, y, z = tonumber(x), tonumber(y), tonumber(z)
		lf.log("node 0: " .. id)
		-- two metres south of it, looking at it
		lf.player.teleport(x, y + 0.2, z - 2.0)
		lf.player.look(0, -10)
	  end },
	{ name = "05-fishing-hud", wait = 1, until_bite = true,
	  act = function()
		close_all()
		lf.player.teleport(2.5, 6.2 - 1.0, -29.7)
		lf.player.look(0, -20)
		lf.test.assert_eq(lf.fish.water(), "dungeon", "the water is within reach")
		lf.test.assert(lf.fish.cast(), "the line goes out")
	  end },
}

local index = 1
local phase = "act"
local frames = 0

function frame(event)
	local step = steps[index]
	if step == nil then
		return
	end
	frames = frames + 1
	if phase == "act" then
		dismiss_messages()
		lf.log("step", step.name)
		step.act()
		phase = "wait"
		frames = 0
	elseif phase == "wait" then
		if lf.ui.is_open("message-box") then
			dismiss_messages()
		end
		if step.until_bite and lf.fish.state() ~= "bite" then
			lf.test.assert(frames < BITE_LIMIT, step.name .. ": a fish bites")
			return
		end
		if frames >= step.wait then
			lf.test.screenshot(step.name .. ".png")
			phase = "shot"
			frames = 0
		end
	elseif phase == "shot" then
		if lf.test.screenshot_done() then
			index = index + 1
			phase = "act"
			frames = 0
			if index > #steps then
				lf.log("all", #steps, "screenshots taken")
				lf.test.quit(0)
			end
		else
			lf.test.assert(frames < SHOT_LIMIT, step.name .. ": the screenshot is written")
		end
	end
end

lf.on("draw-hud", "frame")
