-- m8-hud.lua - the camera zoom and the modern HUD pieces (M8, U8.4)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start
-- in Privateer's Hold with every HUD piece of U8.4 switched on by its
-- own option, god mode, the clock still.  One PNG per step:
--   01-tooltip-plaque   before a treasure pile, looking at it: the
--                       world tooltip (name, "E  Search", the items) and
--                       the quick-loot plaque with its keys
--   02-plaque-cycled    the plaque's selection moved down one
--   03-pickup-feed      everything taken: the pickup feed
--   04-target-numbers   before the nearest foe: the target frame and,
--                       after the player's swings landed, hit numbers
--   05-damage-flash     the player hurt: the red edges
--   06-mode-wheel       the interaction mode wheel open, talk pointed at
--   07-zoom-third       zoomed out of first person: the third-person
--                       camera at its far end
--   08-zoom-near        zoomed in to the near end of the arm
--   09-zoom-first       one notch more: first person again
--   10-text-scale       ui.hud-text-scale 1.5 on the tooltip and plaque
--   11-layout-editor    the HUD layout editor: a box over every piece
--   12-layout-moved     the compass and the target frame dragged, the
--                       editor closed: the pieces where they were put
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900

lf.config_set("ui.world-tooltips", true)
lf.config_set("ui.quick-loot", true)
lf.config_set("ui.target-frame", true)
lf.config_set("ui.pickup-feed", true)
lf.config_set("ui.hit-numbers", true)
lf.config_set("ui.damage-flash", true)
lf.config_set("ui.mode-wheel", true)
lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)

-- LuaJIT (Lua 5.1): math.atan takes one argument
local atan2 = math.atan2 or math.atan

local pile = nil
local foe = nil
local swings = 0

-- the first container that still holds something, or nil
local function full_container()
	for i = 0, lf.items.containers() - 1 do
		local id = lf.items.container_id(i)
		if lf.items.container_items(id) > 1 then
			return id
		end
	end
	return nil
end

-- the position of a container (the floor under it)
local function container_position(id)
	return lf.items.container_x(id), lf.items.container_y(id), lf.items.container_z(id)
end

-- stands @distance from (@x, @y, @z) on the player's side, looking at
-- its point @lift above the floor
local function stand_before(x, y, z, distance, lift)
	local dx, dz = lf.player.x() - x, lf.player.z() - z
	local length = math.sqrt(dx * dx + dz * dz)
	if length < 1e-3 then
		dx, dz, length = 0, 1, 1
	end
	lf.player.stop()
	lf.player.teleport(x + dx / length * distance, y, z + dz / length * distance)
	local eye = 1.6
	local pitch = math.deg(atan2(lift - eye, distance))
	lf.player.look(math.deg(atan2(x - lf.player.x(), z - lf.player.z())), pitch)
end

-- looks from the eye at (@x, @y + @lift, @z)
local function face_point(x, y, z, lift)
	local dx, dz = x - lf.player.x(), z - lf.player.z()
	local flat = math.sqrt(dx * dx + dz * dz)
	local eye = lf.player.y() + 1.6
	lf.player.look(math.deg(atan2(dx, dz)), math.deg(atan2(y + lift - eye, flat)))
end

-- stands on the pile, then backs away from it through the room (the
-- motor stops at walls) for some frames, then turns to it
local backing = 0
local function back_off_from(id)
	local x, y, z = container_position(id)
	if backing == 0 then
		lf.player.stop()
		lf.player.teleport(x, y, z)
		lf.player.look(lf.player.yaw(), 0)
		lf.player.move(-1, 0)
	end
	backing = backing + 1
	if backing < 25 then
		return false
	end
	lf.player.stop()
	face_point(x, y, z, 0.15)
	backing = 0
	return true
end

local steps = {
	{ name = "01-tooltip-plaque", wait = 20, act = function()
		pile = full_container()
		lf.test.assert(pile ~= nil, "the Hold has a treasure pile")
	end, ready = function()
		if not back_off_from(pile) then
			return false
		end
		lf.hud.look()
		return lf.hud.loot() ~= nil
	end, check = function()
		lf.log("tooltip", tostring((lf.hud.tooltip())), tostring((lf.hud.tooltip_action())),
		       tostring((lf.hud.tooltip_detail())))
		lf.test.assert_eq(lf.hud.tooltip_kind(), "loot", "the tooltip names the pile")
		lf.test.assert_eq(lf.hud.tooltip_action(), "Search", "activating searches it")
		lf.test.assert(lf.hud.loot_selected() == 1, "the plaque selects the first item")
	end },

	{ name = "02-plaque-cycled", wait = 10, act = function()
		lf.hud.loot_cycle(1)
	end, check = function()
		lf.test.assert_eq(lf.hud.loot_selected(), 2, "one down")
	end },

	{ name = "03-pickup-feed", wait = 15, act = function()
		lf.test.assert(lf.hud.loot_take_all() > 0, "the plaque takes everything")
	end, check = function()
		lf.log("feed", lf.hud.feed())
		lf.test.assert(string.find(lf.hud.feed(), "+ ", 1, true) == 1, "the feed lists the take")
		lf.test.assert(lf.hud.loot() == nil, "the emptied pile has no plaque")
	end },

	{ name = "04-target-numbers", wait = 5, act = function()
		foe = lf.entity.nearest(true)
		lf.test.assert(foe ~= nil, "a living foe in the Hold")
		stand_before(lf.entity.x(foe), lf.entity.y(foe), lf.entity.z(foe), 1.6, 1.0)
		lf.player.ready_weapon(true)
	end, ready = function()
		-- swing until a hit lands (the foe may dodge); the frame shows at once
		lf.hud.look()
		if lf.hud.hits() > 0 then
			return true
		end
		swings = swings + 1
		if swings % 20 == 1 then
			stand_before(lf.entity.x(foe), lf.entity.y(foe), lf.entity.z(foe), 1.6, 1.0)
			lf.player.attack()
		end
		if swings > LOAD_LIMIT - 10 then
			lf.log("no hit landed in time; the shot shows the target frame alone")
			return true
		end
		return false
	end, check = function()
		lf.log("target", tostring((lf.hud.target())), lf.hud.target_health(), "hits", lf.hud.hits())
		lf.test.assert(lf.hud.target() ~= nil, "the target frame names the foe")
	end },

	{ name = "05-damage-flash", wait = 2, act = function()
		lf.config_set("debug.god-mode", false)
		lf.entity.damage(lf.entity.player(), 3)
		lf.config_set("debug.god-mode", true)
	end, check = function()
		lf.log("flash", lf.hud.flash())
	end },

	{ name = "06-mode-wheel", wait = 10, act = function()
		lf.test.assert(lf.hud.wheel_open(), "the wheel opens")
		lf.test.assert_eq(lf.hud.wheel_point(-30, 0), "talk", "pointing left is talk")
	end, check = function()
		lf.test.assert_eq(lf.hud.wheel_close(true), "talk", "letting go chooses talk")
		lf.hud.wheel_open()
		lf.hud.wheel_point(30, 0)
		lf.hud.wheel_close(true)
	end },

	{ name = "07-zoom-third", wait = 60, act = function()
		lf.entity.kill(foe)
		lf.test.assert_eq(lf.camera.mode(), "first-person", "the quick start is in first person")
		lf.test.assert(lf.camera.zoom(-12), "zooming out")
	end, check = function()
		lf.test.assert_eq(lf.camera.mode(), "third-person", "out of first person")
		lf.log("distance", lf.camera.distance(), lf.camera.limits())
		lf.test.assert(lf.camera.distance() > 7.5, "at the far end")
	end },

	{ name = "08-zoom-near", wait = 60, act = function()
		for _ = 1, 12 do
			lf.camera.zoom(0.75)
		end
	end, check = function()
		lf.test.assert_eq(lf.camera.mode(), "third-person", "still third person at the near end")
		lf.test.assert(lf.camera.distance() < 2.0, "at the near end")
	end },

	{ name = "09-zoom-first", wait = 20, act = function()
		lf.camera.zoom(1)
	end, ready = function()
		return lf.camera.mode() == "first-person"
	end, check = function()
		lf.test.assert_eq(lf.camera.distance(), 0, "in the eye")
	end },

	{ name = "10-text-scale", wait = 10, act = function()
		lf.hud.text_scale(1.5)
		pile = nil
		for i = 0, lf.items.containers() - 1 do
			local id = lf.items.container_id(i)
			if lf.items.container_items(id) > 0 then
				pile = id
			end
		end
	end, ready = function()
		if pile == nil then
			return true
		end
		return back_off_from(pile)
	end, check = function()
		lf.test.assert_eq(lf.hud.text_scale(), 1.5, "the HUD text size")
		lf.log("tooltip", tostring((lf.hud.tooltip())))
		lf.hud.text_scale(1)
	end },

	{ name = "11-layout-editor", wait = 10, act = function()
		lf.test.assert(lf.hud.edit(true), "the editor opens")
	end, check = function()
		lf.test.assert(lf.ui.is_open("hud-layout"), "the editor is open")
		lf.log("compass", tostring((lf.hud.rect("compass"))))
	end },

	{ name = "12-layout-moved", wait = 15, act = function()
		lf.test.assert(lf.hud.drag("compass", -120, -60), "the compass dragged")
		lf.test.assert(lf.hud.layout_set("target-frame", "bottom-left", 6, -40), "the target frame placed")
		lf.test.assert(lf.hud.edit(false), "the editor closes")
		foe = lf.entity.nearest(true)
		if foe ~= nil then
			stand_before(lf.entity.x(foe), lf.entity.y(foe), lf.entity.z(foe), 2.5, 0.2)
		end
	end, check = function()
		lf.test.assert(lf.hud.modified("compass"), "the compass is placed")
		lf.log("compass", tostring((lf.hud.rect("compass"))), lf.hud.layout_get("compass"))
		lf.hud.reset()
		lf.test.assert(not lf.hud.modified("compass"), "reset")
	end }
}

local index = 1
local phase = "act"
local frames = 0

-- the quick start's message boxes hide the HUD: close them until none
-- came for a second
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
