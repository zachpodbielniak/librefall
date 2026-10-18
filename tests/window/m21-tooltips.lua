-- m21-tooltips.lua - the WoW style item tooltips on screen (M21, U21.3)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start in
-- Privateer's Hold with ui.item-tooltips on (docs/items/tooltips.org).
-- One PNG per step:
--   01-tooltip     the inventory open (a dagger worn, a claymore carried), the pointer resting on a carried
--                  item: its tooltip beside the pointer
--   02-compare     the comparison held: the item's tooltip with the deltas
--                  and the worn item's tooltip beside it
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("ui.item-tooltips", true)

local steps = {
	{ name = "01-tooltip", wait = 20, act = function()
		lf.test.assert_eq(lf.world.space(), "dungeon", "the quick start is in the dungeon")
		-- a dagger worn, a claymore carried: the carried one's tooltip compares against the worn one
		local worn = lf.combat.give_weapon(113)
		local carried = lf.combat.give_weapon(122)
		lf.test.assert(worn ~= nil and carried ~= nil, "two weapons")
		lf.items.equip(worn)
		lf.test.assert(lf.ui.open("inventory"), "the inventory opens")
	end, ready = function()
		return lf.ui.is_open("inventory") and lf.ui.hover("InventoryWindowLocalItem0")
	end, during = function()
		lf.ui.hover("InventoryWindowLocalItem0")
	end, check = function()
		lf.test.assert(lf.ui.is_open("inventory"), "the inventory is still open")
	end },

	{ name = "02-compare", wait = 20, act = function()
		lf.tooltip.compare_held(true)
	end, ready = function()
		return lf.tooltip.compare_held() and lf.ui.hover("InventoryWindowLocalItem0")
	end, during = function()
		lf.ui.hover("InventoryWindowLocalItem0")
	end, check = function()
		lf.tooltip.compare_held(false)
		lf.ui.hover()
		lf.ui.close("inventory")
	end }
}

local index = 1
local phase = "act"
local frames = 0

-- the quick start's message boxes hide the view: close them until none came for a second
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
		if step.during then
			step.during()
		end
		if frames >= step.wait then
			lf.test.screenshot(step.name .. ".png")
			phase = "shot"
			frames = 0
		end
	elseif phase == "shot" then
		if step.during then
			step.during()
		end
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
