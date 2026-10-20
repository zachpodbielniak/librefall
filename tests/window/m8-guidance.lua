-- m8-guidance.lua - the quest log and the guidance in the game window (M8, U8.2)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start
-- with quests.guidance exact and every guidance piece of the HUD on
-- (ui.quest-tracker, ui.quest-beacon, ui.quest-herald).  Brisienna's
-- letter quest is moved on to its letter at once (lf.quest.set_task on
-- its timer's task, a shortcut: the timer waits one to two weeks), so it
-- has a person to lead to.  One PNG per step:
--   01-hold-tracker    the Hold: the HUD tracker lists the tracked quests
--   02-quest-log       J: the quest log (zones, objectives, buttons)
--   03-quest-log-abandoned  the filter on "abandoned" (empty), then back
--   04-letter-tracker  the letter's task ran: the tracker names Brisienna
--   05-exit-beacon     the waypoint is the Hold's exit: the beacon there
--   06-travel-map      outside: the quest log's Map button, the travel map
--                      on the quest's place with its mark
--   07-door-beacon     in Brisienna's town: the beacon on her tavern's
--                      door, the label with the distance
--   08-edge-arrow      turned away: the label pinned to the screen edge
--   09-town-map        M: the town map with the tavern's quest diamond
--   10-brisienna-beacon  inside the tavern: the beacon over Brisienna
--   11-journal         L: the journal (its entries open the travel map)
--   12-herald          Brisienna clicked: "Journal updated" announced
-- Windows hold the simulation, so the script advances from draw-hud.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 1500

lf.config_set("quests.guidance", "exact")
lf.config_set("ui.quest-tracker", true)
lf.config_set("ui.quest-beacon", true)
lf.config_set("ui.quest-herald", true)
lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)

local brisien = nil

local function dismiss_messages()
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end

-- the uid of the newest active run of quest @name
local function uid_of(name)
	local found = nil
	for entry in string.gmatch(lf.quest.list(), "[^,]+") do
		local uid, quest, status = string.match(entry, "^(%d+):([^:]*):(.*)$")
		if quest == name and status == "active" then
			found = tonumber(uid)
		end
	end
	return found
end

local function xyz(text)
	local x, y, z = string.match(text or "", "([^,]+),([^,]+),([^,]+)")
	return tonumber(x), tonumber(y), tonumber(z)
end

-- looks at a point from the eye (feet + 1.6)
local function look_at(x, y, z)
	local px, py, pz = lf.player.x(), lf.player.y(), lf.player.z()
	local dx, dz = x - px, z - pz
	local yaw = math.deg(math.atan2(dx, dz))
	local pitch = math.deg(math.atan2(y - (py + 1.6), math.sqrt(dx * dx + dz * dz)))
	lf.player.look(yaw, pitch)
end

local quiet = 0
local tavern_x, tavern_y = nil, nil
local pressed_j = false
local walked = 0

local steps = {
	{ name = "01-hold-tracker", wait = 20,
	  ready = function()
		if lf.ui.is_open("message-box") then
			dismiss_messages()
			quiet = 0
			return false
		end
		quiet = quiet + 1
		brisien = uid_of("_BRISIEN")
		return quiet > 60 and brisien ~= nil
	  end,
	  check = function()
		lf.test.assert(string.find(lf.guidance.tracked(), tostring(brisien), 1, true) ~= nil,
		               "_BRISIEN is tracked")
	  end },
	{ name = "02-quest-log", wait = 20,
	  act = function() dismiss_messages(); lf.test.press_key("J") end,
	  check = function() lf.test.assert(lf.ui.is_open("quest-log"), "J opens the quest log") end },
	{ name = "03-quest-log-abandoned", wait = 20,
	  act = function()
		lf.ui.click("QuestLogWindowFilter")
		lf.ui.click("QuestLogWindowFilter")
	  end,
	  check = function()
		lf.ui.click("QuestLogWindowFilter")
		lf.ui.click("QuestLogWindowFilter")
		lf.test.press_key("J")
	  end },
	-- the letter now (a shortcut over the one to two weeks of its timer)
	{ name = "04-letter-tracker", wait = 20,
	  act = function()
		-- the key pressed after the last shot took effect since
		lf.test.assert(not lf.ui.is_open("quest-log"), "J closes the quest log")
		lf.quest.set_task(brisien, "S.00", true)
	  end,
	  -- the task places Brisienna in her tavern (the letter itself waits
	  -- for a town by day): the tracker now names her and her place
	  ready = function()
		dismiss_messages()
		return lf.guidance.step(brisien) == "exit" and not lf.ui.any_open()
	  end },
	{ name = "05-exit-beacon", wait = 30,
	  act = function()
		-- a few metres into the Hold, so the beacon on the exit shows
		lf.player.look(lf.player.yaw() + 180, 0)
		lf.player.move(1, 0)
	  end,
	  ready = function()
		dismiss_messages()
		walked = walked + 1
		if walked < 90 then
			return false
		end
		lf.player.stop()
		return lf.guidance.step(brisien) == "exit" and lf.guidance.position(brisien) ~= nil
	  end,
	  aim = function()
		local x, y, z = xyz(lf.guidance.position(brisien))
		look_at(x, y + 1.5, z)
	  end },
	{ name = "06-travel-map", wait = 30,
	  act = function()
		local door = lf.world.nearest("static-door")
		lf.player.approach(door)
		lf.test.assert_eq(lf.player.activate(), "exited", "out of the Hold")
	  end,
	  ready = function()
		if lf.world.space() ~= "exterior" then
			return false
		end
		dismiss_messages()
		-- the quest log's Map button: the travel map on the quest's place
		if not lf.ui.is_open("quest-log") then
			if not pressed_j then
				lf.test.press_key("J")
				pressed_j = true
			end
			return false
		end
		-- Brisienna's quest: the row after its zone's header
		lf.ui.click("QuestLogWindowRow1")
		lf.ui.click("QuestLogWindowMap")
		return true
	  end,
	  check = function()
		lf.test.assert(lf.ui.is_open("travel-map"), "the Map button opens the travel map")
		lf.test.press_key("RightShift")
		lf.test.press_key("V")
	  end },
	{ name = "07-door-beacon", wait = 40,
	  act = function()
		local site = lf.quest.site(brisien, "dirtypit")
		tavern_x, tavern_y = string.match(site, "^[^:]*:(%d+),(%d+):")
		lf.world.teleport(tonumber(tavern_x), tonumber(tavern_y))
	  end,
	  ready = function()
		dismiss_messages()
		return lf.world.space() == "exterior" and lf.guidance.step(brisien) == "enter"
	  end,
	  aim = function()
		local x, y, z = xyz(lf.guidance.position(brisien))
		local px, pz = lf.player.x(), lf.player.z()
		local d = math.sqrt((px - x) * (px - x) + (pz - z) * (pz - z))
		if d > 30.0 then
			-- walked up the street: 30 m before the door
			lf.player.teleport(x + (px - x) / d * 30.0, lf.player.y(), z + (pz - z) / d * 30.0)
		end
		look_at(x, y + 6.0, z)
	  end },
	{ name = "08-edge-arrow", wait = 10,
	  act = function()
		lf.player.look(lf.player.yaw() + 150, 0)
	  end },
	{ name = "09-town-map", wait = 30,
	  act = function() lf.test.press_key("M") end,
	  check = function()
		lf.test.assert(lf.ui.any_open(), "M opens the town map")
		lf.test.press_key("M")
	  end },
	{ name = "10-brisienna-beacon", wait = 40,
	  act = function()
		lf.test.assert(lf.test.quest_goto(brisien, "dirtypit"), "into the tavern")
	  end,
	  ready = function()
		dismiss_messages()
		return lf.world.space() == "interior" and lf.guidance.step(brisien) == "target"
	  end,
	  aim = function()
		local x, y, z = xyz(lf.guidance.target(brisien))
		look_at(x, y + 1.0, z)
	  end },
	{ name = "11-journal", wait = 20,
	  act = function() lf.test.press_key("L") end,
	  check = function()
		lf.test.assert(lf.ui.is_open("quest-journal"), "L opens the journal")
		lf.test.press_key("L")
	  end },
	-- meeting her logs a journal step: the herald announces it
	{ name = "12-herald", wait = 30,
	  act = function()
		lf.test.assert(lf.test.quest_meet(brisien, "P.00"), "Brisienna is clicked")
	  end,
	  ready = function()
		dismiss_messages()
		return lf.test.quest_task_seen("_BRISIEN", "S.03") and not lf.ui.any_open()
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
		-- aimed at once and again half way, so the HUD's label (one frame
		-- behind the view) and the 3D pass agree at the shot
		if step.aim then
			step.aim()
		end
	elseif phase == "wait" then
		if step.aim and frames == math.floor(step.wait / 2) then
			step.aim()
		elseif frames >= step.wait then
			lf.log(step.name, "waypoint", tostring(lf.guidance.waypoint(brisien) or "-"))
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
