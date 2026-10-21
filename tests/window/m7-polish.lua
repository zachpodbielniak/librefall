-- m7-polish.lua - every window and the HUD in the game window, opened
-- through the keys a player presses, and the people of a town, a tavern
-- and a shop framed by the camera (M7 polish, U7.4)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (see tests/window/README.org) with the
-- classic skin; m7-polish-modern.lua runs this same file with
-- ui.skin = modern.  From the quick start in Privateer's Hold it presses
-- the real keys through the game's input (lf.test.press_key(): the
-- bindings, the input-action hook, the game's routing) and keeps a PNG
-- of each step: the HUD, the third person view (F5), the inventory (I),
-- the character sheet (F7), the spellbook (B), the rest window (R), the
-- pause menu (Escape), the options, save and load windows, the automap
-- from the top and in 3D (M, its grid button) closed again with Escape; then
-- Daggerfall at noon: a townsperson in sight in front of the camera,
-- the travel map (M, then M), the town map (M, centred on the town, Escape closes), the quest
-- journal (L); a tavern keeper, a book dealer, the merchant popup and
-- its trade window (the books' prices are checked), the Mages Guild's
-- person and services; last a shoplifting attempt (lf.economy.steal).
-- Windows hold the simulation, so the script advances from draw-hud.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 1500
local SKIN = tostring(lf.config_get("ui.skin"))

-- A press is an edge. The poll that sees it leaves the action down until
-- a later poll sees it up, and draw-hud runs before that poll. Pressing
-- again on the same frame the previous press was consumed never makes a
-- new edge, so the second M (town map -> travel map) has to wait one
-- released frame.
local map_key_quiet = false

lf.config_set("world.time-scale", 0)
lf.log("skin", SKIN)

-- the quick start's quest message boxes, one queued box at a time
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

-- the key of the first building of the town whose name has @part
local function building_named(part)
	for bx = 0, 7 do
		for by = 0, 7 do
			for record = 0, 40 do
				local key = bx * 65536 + by * 256 + record
				local ok, name = pcall(lf.society.building_name, key)
				if ok and name ~= nil and string.find(name, part, 1, true) then
					return key, name
				end
			end
		end
	end
	return nil
end

local function enter(key)
	local bx, by, record = split(key)
	lf.world.enter_building(bx, by, record)
end

-- x, y, z of a person
local function position(id)
	local x, y, z = string.match(lf.npc.position(id), "([^,]+),([^,]+),([^,]+)")
	return tonumber(x), tonumber(y), tonumber(z)
end

-- the nearest person of @kind ("static", "mobile") offering @service
-- (nil: any), preferring people in sight between @near and @far metres
local function pick_person(kind, service, near, far)
	local best, best_d, fallback, fallback_d = nil, 0, nil, 0
	for i = 0, lf.npc.count() - 1 do
		local id = lf.npc.id(i)
		local k = lf.npc.kind(id)
		if (k == kind or (kind == "mobile" and k == "guard")) and
		   (service == nil or lf.npc.service(id) == service) then
			local d = lf.npc.distance(id)
			if d >= near and d <= far and lf.npc.in_sight(id) then
				if best == nil or d < best_d then
					best, best_d = id, d
				end
			elseif fallback == nil or d < fallback_d then
				fallback, fallback_d = id, d
			end
		end
	end
	return best, fallback
end

-- the person a step frames, chosen in its ready() and checked in aim()
local subject = nil
local approached = false
local closing = false

-- ready(): a person of @kind (and @service) in sight; walks towards the
-- nearest one first when none is
local function find_person(kind, service, near, far)
	return function()
		dismiss_messages()
		if lf.player.walking() then
			return false
		end
		local id, fallback = pick_person(kind, service, near, far)
		if id ~= nil then
			-- in sight but far: walk up to it first (a straight line)
			if lf.npc.distance(id) > 7.0 and not closing then
				closing = true
				local x, _, z = position(id)
				lf.player.walk_to(x, z, 4.0)
				return false
			end
			subject = id
			return true
		end
		if fallback ~= nil and not approached then
			approached = true
			local x, _, z = position(fallback)
			lf.log("walking to", lf.npc.name(fallback), string.format("%.1f m", lf.npc.distance(fallback)))
			lf.player.walk_to(x, z, near + 0.5)
		end
		return false
	end
end

-- aim(): look at the subject and require it in the middle of the view
local function frame_subject()
	lf.test.assert(subject ~= nil, "a person to photograph")
	lf.npc.face(subject)
	lf.test.assert(lf.npc.in_sight(subject), lf.npc.name(subject) .. " is in sight")
	lf.test.assert(math.abs(lf.npc.bearing(subject)) < 2.0, "the camera faces " .. lf.npc.name(subject))
	lf.log("framing", lf.npc.name(subject), lf.npc.kind(subject),
	       string.format("%.1f m", lf.npc.distance(subject)))
end

-- act(): presses @key; check(): @kind open
local function press(key)
	return function()
		dismiss_messages()
		lf.test.press_key(key)
	end
end

local function expect_open(kind, key)
	return function()
		lf.test.assert(lf.ui.is_open(kind), key .. " opens " .. kind)
	end
end

-- check(): closes @kind with @key (or lf.ui.close without a key)
local function close_with(kind, key)
	return function()
		lf.test.assert(lf.ui.is_open(kind), kind .. " is open")
		if key == nil then
			lf.ui.close(kind)
		end
	end
end

local shop_key = nil
local book_uid = nil
local walked_in = false
local quiet = 0

local steps = {
	-- --- Privateer's Hold ---
	{ name = "01-hud", wait = 10,
	  act = function() dismiss_messages() end,
	  -- the quests queue more boxes: wait until none came for a second
	  ready = function()
		if lf.ui.is_open("message-box") then
			dismiss_messages()
			quiet = 0
			return false
		end
		quiet = quiet + 1
		return quiet > 60
	  end },
	{ name = "02-third-person", wait = 30, act = press("F5"),
	  check = function() lf.test.press_key("F5") end },
	{ name = "03-inventory", wait = 20, act = press("I"),
	  check = function() expect_open("inventory", "I")(); lf.ui.close("inventory") end },
	{ name = "04-character-sheet", wait = 20, act = press("F7"),
	  check = function() expect_open("character-sheet", "F7")(); lf.ui.close("character-sheet") end },
	{ name = "05-spellbook", wait = 20, act = press("B"),
	  check = function() expect_open("spellbook", "B")(); lf.ui.close("spellbook") end },
	{ name = "06-rest", wait = 20, act = press("R"),
	  check = function()
		lf.log("rest key opened", tostring(lf.ui.is_open("rest")), "message box",
		       tostring(lf.ui.is_open("message-box")))
		lf.test.assert(lf.ui.any_open(), "R opens the rest window or its refusal")
		lf.ui.close("rest")
		dismiss_messages()
	  end },
	{ name = "07-pause", wait = 20,
	  act = function()
		dismiss_messages()
		lf.test.press_key("Escape")
	  end,
	  -- the first Escape may only free a captured pointer
	  ready = function()
		if not lf.ui.is_open("pause") and lf.test.keys_held() == 0 then
			lf.test.press_key("Escape")
		end
		return lf.ui.is_open("pause")
	  end,
	  check = function() lf.ui.close("pause") end },
	{ name = "08-options", wait = 20, act = function() lf.ui.open("options") end,
	  check = function() expect_open("options", "lf.ui.open")(); lf.ui.close("options") end },
	{ name = "09-save", wait = 20, act = function() lf.ui.open("save") end,
	  check = function() expect_open("save", "lf.ui.open")(); lf.ui.close("save") end },
	{ name = "10-load", wait = 20, act = function() lf.ui.open("load") end,
	  check = function() expect_open("load", "lf.ui.open")(); lf.ui.close("load") end },
	{ name = "11-automap-top", wait = 20, act = press("M"),
	  check = expect_open("automap", "M") },
	{ name = "12-automap-3d", wait = 15, act = function() lf.automap.click("Grid") end,
	  check = function()
		lf.automap.click("Grid")
		lf.test.press_key("Escape")
	  end },
	-- --- Daggerfall at noon ---
	{ name = "13-daggerfall-person", wait = 60,
	  act = function()
		lf.test.assert(not lf.ui.is_open("automap"), "Escape closes the automap")
		lf.world.advance_to_hour(12)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
		approached = false
		closing = false
	  end,
	  ready = function()
		dismiss_messages()
		if lf.world.building_door(0) == nil then
			return false
		end
		-- the arrival is outside the east gate: walk in first
		if not walked_in then
			walked_in = true
			lf.player.walk_to(lf.player.x() - 30, lf.player.z(), 1.0)
			return false
		end
		if lf.player.walking() or lf.npc.mobile_count() == 0 then
			return false
		end
		return find_person("mobile", nil, 4.0, 30.0)()
	  end,
	  aim = frame_subject },
	{ name = "14-travel-map", wait = 40,
	  act = function()
		map_key_quiet = false
		lf.test.press_key("M")
	  end,
	  ready = function()
		if lf.ui.is_open("travel-map") then
			return true
		end
		-- the dungeon map counts as the local map too: M steps from it
		-- to the travel map, the same as from the town map
		if not (lf.ui.is_open("exterior-automap") or lf.ui.is_open("automap")) then
			return false
		end
		if lf.test.keys_held() ~= 0 then
			map_key_quiet = false
			return false
		end
		if not map_key_quiet then
			map_key_quiet = true
			return false
		end
		lf.test.press_key("M")
		map_key_quiet = false
		return false
	  end,
	  check = function()
		expect_open("travel-map", "M")()
		lf.test.press_key("M")
	  end },
	{ name = "15-town-map", wait = 30,
	  act = function()
		lf.test.assert(not lf.ui.is_open("travel-map"), "M closes the travel map")
		map_key_quiet = false
	  end,
	  ready = function()
		if lf.ui.is_open("exterior-automap") then
			return true
		end
		if lf.test.keys_held() ~= 0 then
			map_key_quiet = false
			return false
		end
		if not map_key_quiet then
			map_key_quiet = true
			return false
		end
		lf.test.press_key("M")
		map_key_quiet = false
		return false
	  end,
	  check = function()
		expect_open("exterior-automap", "M")()
		lf.test.press_key("Escape")
	  end },
	{ name = "16-quest-journal", wait = 30,
	  act = function()
		lf.test.assert(not lf.ui.is_open("exterior-automap"), "Escape closes the town map")
		lf.test.press_key("L")
	  end,
	  check = function()
		expect_open("quest-journal", "L")()
		lf.ui.close("quest-journal")
	  end },
	{ name = "17-tavern-person", wait = 30,
	  act = function()
		local key = building_named("Mole and Mug")
		lf.test.assert(key ~= nil, "the Mole and Mug")
		enter(key)
		approached = false
		closing = false
	  end,
	  ready = function()
		if lf.world.space() ~= "interior" or lf.npc.count() == 0 then
			return false
		end
		return find_person("static", nil, 1.5, 20.0)()
	  end,
	  aim = frame_subject },
	{ name = "18-talk", wait = 20,
	  act = function()
		lf.npc.click(subject)
	  end,
	  check = function()
		lf.test.assert(lf.ui.any_open(), "clicking a person opens a window")
		lf.ui.close("talk")
		lf.ui.close("tavern")
		dismiss_messages()
		lf.world.exit()
	  end },
	{ name = "19-book-dealer", wait = 30,
	  act = function()
		local key, name = building_named("Book")
		lf.test.assert(key ~= nil, "a book dealer in Daggerfall")
		lf.log("shop", name)
		shop_key = key
		enter(key)
		approached = false
		closing = false
	  end,
	  ready = function()
		if lf.world.space() ~= "interior" or lf.npc.count() == 0 then
			return false
		end
		return find_person("static", "merchant", 1.5, 20.0)()
	  end,
	  aim = frame_subject,
	  check = function()
		dismiss_messages()
		-- one copy of every book costs a few hundred gold (DFU: 2.2 x
		-- the BOK file's 300 .. 800 at most, times the region)
		local books = 0
		for i = 0, lf.economy.stock_count(shop_key) - 1 do
			local uid = lf.economy.stock_uid(shop_key, i)
			if lf.economy.good_group(shop_key, uid) == "books" then
				local copies = lf.economy.good_count(shop_key, uid)
				local each = math.floor(lf.economy.price(shop_key, uid, "buy") / copies)
				books = books + 1
				book_uid = uid
				lf.test.assert(each > 0 and each < 2500, "a book costs " .. each .. " gold")
			end
		end
		lf.log("books on the shelves", books)
		lf.test.assert(books > 0, "the book dealer sells books")
	  end },
	{ name = "20-merchant", wait = 20,
	  act = function() lf.npc.click(subject) end,
	  check = function()
		expect_open("merchant-services", "a click")()
		lf.ui.click("MerchantServicesWindowSell")
	  end },
	{ name = "21-trade", wait = 20,
	  act = function()
		lf.test.assert(lf.ui.is_open("trade"), "Sell opens the trade window")
	  end,
	  check = function()
		lf.ui.close("trade")
		dismiss_messages()
	  end },
	{ name = "22-guild-person", wait = 30,
	  act = function()
		lf.world.exit()
		local key = building_named("Mages Guild")
		lf.test.assert(key ~= nil, "the Mages Guild")
		enter(key)
		approached = false
		closing = false
	  end,
	  ready = function()
		if lf.world.space() ~= "interior" or lf.npc.count() == 0 then
			return false
		end
		return find_person("static", "guild", 1.5, 20.0)()
	  end,
	  aim = frame_subject },
	{ name = "23-guild-window", wait = 20,
	  act = function() lf.npc.click(subject) end,
	  check = function()
		expect_open("guild-services", "a click")()
		lf.ui.close("guild-services")
		dismiss_messages()
	  end },
	-- last: a theft may call the watch
	{ name = "24-shoplifting", wait = 20,
	  act = function()
		lf.world.exit()
		enter(shop_key)
	  end,
	  ready = function()
		return lf.world.space() == "interior"
	  end,
	  check = function()
		local uid = lf.economy.stock_uid(shop_key, 0)
		local before = lf.items.count()
		local caught = lf.economy.steal(shop_key, uid)
		lf.log("shoplifting", caught and "seen" or "got away", "items", before, lf.items.count())
		if not caught then
			lf.test.assert(lf.items.count() >= before, "the stolen good is the player's")
		end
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
