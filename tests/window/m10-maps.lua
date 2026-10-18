-- m10-maps.lua - the one map window, its tabs, the dungeon styles and the
-- held map in the game window (M10, U10.1)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start
-- in Privateer's Hold, god mode, the clock still, ui.map-window unified.
-- One PNG per step:
--   01-dungeon-classic   M: the map window on the dungeon tab, the classic
--                        3D render (the only tab offered inside)
--   02-dungeon-floor     Style: the 2D floor plan of the player's storey
--   03-dungeon-inked     Style: the level inked by hand, turned and tilted
--   04-held-dungeon      the held map raised: the floor plan in the hands
--   05-town              Daggerfall: the town tab, the city inked
--   06-region            the region tab: the Daggerfall region, its places
--   07-world             the world tab: the bay from the political map,
--                        Daggerfall selected, a script marker
--   08-world-temples     the filter on temples only (dungeons stay hidden
--                        until discovered)
--   09-world-roads       travel.roads on: U10.2's roads and tracks inked
--                        on the world tab (the U10.5 seam)
--   10-region-roads      the same roads on the Daggerfall region tab
--   11-held-town         the held map in the city
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("ui.map-window", "unified")

local steps = {
	{ name = "01-dungeon-classic", wait = 30, act = function()
		lf.test.assert_eq(lf.world.space(), "dungeon", "the quick start is in the dungeon")
		lf.automap.reveal_all()
		lf.test.assert(lf.map.open(), "the map window opens")
		lf.test.assert_eq(lf.map.tab(), "dungeon", "inside: the dungeon tab")
		lf.test.assert_eq(lf.map.tabs(), "dungeon", "inside is inside")
		lf.test.assert(not lf.map.click("World"), "no world tab inside")
	end },

	{ name = "02-dungeon-floor", wait = 20, act = function()
		lf.test.assert(lf.map.click("Style"), "the style button")
		lf.test.assert_eq(lf.map.style(), "floor", "the floor plan")
	end, check = function()
		lf.test.assert(lf.map.floors() >= 1, "storeys found")
		lf.log("floors:", lf.map.floors(), "shown:", lf.map.floor(), lf.map.status())
	end },

	{ name = "03-dungeon-inked", wait = 20, act = function()
		lf.test.assert(lf.map.click("Style"), "the style button")
		lf.test.assert_eq(lf.map.style(), "inked", "the inked map")
	end },

	{ name = "04-held-dungeon", wait = 40, act = function()
		lf.map.set_style("floor")
		lf.test.assert(lf.map.hold(true), "the held map")
		lf.test.assert(not lf.map.is_open(), "the window closes when the map is held")
	end, check = function()
		lf.test.assert(lf.map.held(), "held")
	end },

	{ name = "05-town", wait = 60, act = function()
		lf.map.hold(false)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
	end, ready = function()
		if lf.world.space() ~= "exterior" then
			return false
		end
		if not lf.map.is_open() then
			lf.test.assert(lf.map.open(), "the map window opens outside")
		end
		return true
	end, check = function()
		lf.test.assert_eq(lf.map.tab(), "town", "the town tab first")
	end },

	{ name = "06-region", wait = 20, act = function()
		lf.test.assert(lf.map.click("Region"), "the region tab")
	end, check = function()
		lf.test.assert(lf.map.places() > 0, "the region's places")
		lf.log("region:", lf.map.status())
	end },

	{ name = "07-world", wait = 20, act = function()
		lf.test.assert(lf.map.click("World"), "the world tab")
		lf.test.assert(lf.map.select("Daggerfall"), "Daggerfall selected")
		lf.map.add_marker("A camp", 230.5, 330.5)
	end, check = function()
		lf.test.assert(lf.map.markers("custom", "world") == 1, "the script marker")
		lf.log("world:", lf.map.status())
	end },

	{ name = "08-world-temples", wait = 20, act = function()
		local all = lf.map.places()
		lf.test.assert(lf.map.set_filter("temples"), "the filter")
		lf.test.assert(lf.map.places() < all, "fewer places")
		lf.test.assert(lf.map.places() > 0, "temples known")
	end },

	{ name = "09-world-roads", wait = 30, act = function()
		lf.map.set_filter("all")
		lf.config_set("travel.roads", true)
		lf.test.assert(lf.roads.build(), "the road network")
		lf.test.assert(lf.map.refresh(), "the map reads the roads")
		lf.test.assert(lf.map.click("World"), "the world tab")
	end, check = function()
		lf.test.assert(lf.roads.ready(), "the roads are built")
		lf.log("world with roads:", lf.map.status())
	end },

	{ name = "10-region-roads", wait = 20, act = function()
		lf.test.assert(lf.map.click("Region"), "the region tab")
		lf.map.zoom(2.0)
	end },

	{ name = "11-held-town", wait = 40, act = function()
		lf.test.assert(lf.map.close(), "closed")
		lf.test.assert(lf.map.hold(true), "the held map")
	end }
}

local index = 1
local phase = "act"
local frames = 0

-- the quick start's message boxes (the tutorial question, the quests'
-- letters) hide the view: close them until none came for a second
local quiet = 0

local function settle()
	if lf.ui.is_open("message-box") then
		local guard = 0
		while lf.ui.is_open("message-box") and guard < 16 do
			lf.ui.close("message-box")
			guard = guard + 1
		end
		quiet = 0
		return false
	end
	quiet = quiet + 1
	return quiet > 60
end

local settled = false

local function advance()
	if not settled then
		settled = settle()
		return
	end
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
		if frames >= step.wait then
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

-- a script error fails the run at once instead of timing out
function frame(event)
	local ok, err = pcall(advance)
	if not ok then
		lf.test.assert(false, tostring(err))
	end
end

lf.on("draw-hud", "frame")
