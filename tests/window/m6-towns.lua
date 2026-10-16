-- m6-towns.lua - the towns of M6 in the game window: people, the town
-- map's names and the service windows a click opens
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (see tests/window/README.org).  From the
-- quick start the script goes to Daggerfall at noon (the clock stands
-- still), walks in through the east gate, lets the townsfolk come out,
-- and keeps one PNG per step: the street inside the walls, the town map with its name plates, the Mole and Mug's
-- people, then the windows a person's click opens through the real
-- routing (LfNpcManager::npc-activated): talk, the tavern, the bank,
-- a shop's services and its trade window (over the shop quality box),
-- the Mages Guild's services; then the court window
-- an arrest opens, and the quest journal with the quick start's quests.
-- Windows hold the simulation, so the script advances from draw-hud.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 1200
local walked_in = false

lf.config_set("world.time-scale", 0)

-- closes the quest message boxes (the tutorial's question, letters) that
-- the quick start's quests open over the world, one queued box at a time
local function dismiss_messages()
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end

-- block x, block y and record of a packed building key
local function split(key)
	return math.floor(key / 65536), math.floor(key / 256) % 256, key % 256
end

-- enters the named building of the town
local function enter_named(name)
	local key = lf.society.building(name)
	lf.test.assert(key ~= nil and key >= 0, "the directory knows " .. name)
	local bx, by, record = split(key)
	lf.world.enter_building(bx, by, record)
	return key
end

-- the first person of the space offering @service, nil when none
local function person_with(service)
	for i = 0, lf.npc.count() - 1 do
		local id = lf.npc.id(i)
		if lf.npc.kind(id) == "static" and lf.npc.service(id) == service then
			return id
		end
	end
	return nil
end

-- the first open shop of the town (not a hall or a temple)
local function open_shop()
	for bx = 0, 7 do
		for by = 0, 7 do
			for record = 0, 40 do
				local key = bx * 65536 + by * 256 + record
				local ok, name = pcall(lf.society.building_name, key)
				local ok_open, open = pcall(lf.economy.open, key)
				if ok and name ~= nil and ok_open and open and not string.find(name, "Guild") and
				   not string.find(name, "Temple") and not string.find(name, "Order") and
				   not string.find(name, "Bank") then
					return key, name
				end
			end
		end
	end
	return nil
end

-- clicks the first person offering @service and expects window @kind
local function click_for(service, kind)
	return function()
		local id = person_with(service)
		lf.test.assert(id ~= nil, "someone offers " .. service)
		lf.npc.click(id)
		lf.test.assert(lf.ui.is_open(kind), "a " .. service .. " person opens " .. kind)
	end
end

-- closes every window and leaves the building
local function close_and_exit(kind)
	return function()
		lf.ui.close(kind)
		lf.test.assert(not lf.ui.any_open(), kind .. " closed")
		lf.world.exit()
	end
end

local steps = {
	{ name = "01-daggerfall-noon", wait = 240,
	  act = function()
		lf.world.advance_to_hour(12)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
	  end,
	  ready = function()
		-- the quick start's quest boxes hold the game: close them first
		dismiss_messages()
		if lf.world.building_door(0) == nil then
			return false
		end
		-- the arrival is outside the east gate: walk 30 m west through
		-- it into the city's street, looking along it
		if not walked_in then
			walked_in = true
			lf.player.walk_to(lf.player.x() - 30, lf.player.z(), 1.0)
			return false
		end
		return not lf.player.walking() and lf.npc.mobile_count() > 0
	  end,
	  -- right before the shot: look at the nearest townsperson
	  aim = function()
		local nearest = nil
		local best = 0
		for i = 0, lf.npc.count() - 1 do
			local id = lf.npc.id(i)
			local kind = lf.npc.kind(id)
			if kind == "mobile" or kind == "guard" then
				local d = lf.npc.distance(id)
				if d > 10 and (nearest == nil or d < best) then
					nearest = id
					best = d
				end
			end
		end
		lf.test.assert(nearest ~= nil, "a townsperson in the city")
		lf.npc.face(nearest)
		lf.log("looking at", lf.npc.name(nearest), string.format("%.1f m", best))
	  end,
	  check = function()
		lf.log("townsfolk", lf.npc.mobile_count())
		dismiss_messages()
	  end },
	{ name = "02-town-map", wait = 60,
	  act = function()
		lf.automap.open()
	  end,
	  check = function()
		lf.test.assert(lf.ui.is_open("exterior-automap"), "the town map opens")
		lf.automap.close()
	  end },
	{ name = "03-tavern-people", wait = 60,
	  act = function()
		enter_named("The Mole and Mug")
	  end,
	  ready = function()
		return lf.world.space() == "interior" and lf.npc.count() > 0
	  end },
	{ name = "04-talk", wait = 30, act = click_for("talk", "talk"),
	  check = function() lf.ui.close("talk") end },
	{ name = "05-tavern", wait = 30, act = click_for("tavern", "tavern"),
	  check = close_and_exit("tavern") },
	{ name = "06-bank", wait = 30,
	  act = function()
		enter_named("The Bank of Daggerfall")
	  end,
	  ready = function()
		return lf.world.space() == "interior" and person_with("bank") ~= nil
	  end,
	  check = function() end },
	{ name = "07-bank-window", wait = 30, act = click_for("bank", "bank"),
	  check = close_and_exit("bank") },
	{ name = "08-shop", wait = 30,
	  act = function()
		local key, name = open_shop()
		lf.test.assert(key ~= nil, "an open shop")
		lf.log("shop", name)
		local bx, by, record = split(key)
		lf.world.enter_building(bx, by, record)
	  end,
	  ready = function()
		return lf.world.space() == "interior" and person_with("merchant") ~= nil
	  end },
	-- the shop quality box (ui.shop-quality = popup) is still up: the
	-- services popup and the trade window must draw above it
	{ name = "09-merchant", wait = 30, act = click_for("merchant", "merchant-services"),
	  check = function()
		lf.ui.click("MerchantServicesWindowSell")
	  end },
	{ name = "10-trade", wait = 30,
	  act = function()
		lf.test.assert(lf.ui.is_open("trade"), "Sell opens the trade window")
	  end,
	  check = function()
		lf.ui.close("trade")
		dismiss_messages()
		lf.test.assert(not lf.ui.any_open(), "trade closed")
		lf.world.exit()
	  end },
	{ name = "11-mages-guild", wait = 30,
	  act = function()
		enter_named("The Mages Guild")
	  end,
	  ready = function()
		return lf.world.space() == "interior" and person_with("guild") ~= nil
	  end },
	{ name = "12-guild-window", wait = 30, act = click_for("guild", "guild-services"),
	  check = close_and_exit("guild-services") },
	{ name = "13-court", wait = 30,
	  act = function()
		lf.crime.commit("theft")
		lf.test.assert(lf.crime.arrest(), "the guards take the player")
	  end,
	  check = function()
		lf.test.assert(lf.ui.is_open("court"), "the arrest opens the court")
		lf.ui.close("court")
	  end },
	{ name = "14-quest-journal", wait = 30,
	  act = function()
		lf.ui.open("quest-journal")
	  end,
	  check = function()
		lf.test.assert(lf.ui.is_open("quest-journal"), "the quest journal opens")
		lf.ui.close("quest-journal")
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
		lf.log("step", step.name)
		if step.act then
			step.act()
		end
		phase = "ready"
		frames = 0
	elseif phase == "ready" then
		if step.ready and not step.ready() then
			lf.test.assert(frames < LOAD_LIMIT, step.name .. ": ready in time")
			return
		end
		phase = "wait"
		frames = 0
	elseif phase == "wait" then
		if frames == step.wait and step.aim then
			step.aim()
		elseif frames > step.wait or (frames == step.wait and not step.aim) then
			lf.test.screenshot(step.name .. ".png")
			phase = "shot"
			frames = 0
		end
	elseif phase == "shot" then
		if lf.test.screenshot_done() then
			if step.check then
				step.check()
			end
			index = index + 1
			phase = "act"
			if index > #steps then
				lf.test.quit(0)
			end
		else
			lf.test.assert(frames < SHOT_LIMIT, step.name .. ": the screenshot is written")
		end
	end
end

lf.on("draw-hud", "frame")
