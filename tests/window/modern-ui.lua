-- window-start: --new-game --quick-start --modern-ui -s video.width=1920 -s video.height=1080
-- window-size: 1920x1117
-- modern-ui.lua - the modern UI's HUD with every piece up, none covering another
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  `--modern-ui`
-- (the plus skin, every modern HUD piece) at 1920x1080; the
-- modern-ui-*.lua scripts run these steps at the other window sizes and
-- in the classic skin.  God mode, the clock still.  One PNG per step:
--   01-dungeon          the Hold: unit frame, effects, compass, quest
--                       tracker, messages, action bars, crosshair
--   02-tooltip-plaque   before a treasure pile: the world tooltip and the
--                       quick-loot plaque beside the crosshair
--   03-combat-target    before the nearest foe, swinging: the target
--                       frame beside the unit frame, hit numbers
--   04-text-125 .. 06-text-200
--                       the same at HUD text sizes 1.25, 1.5 and 2
--   07-layout-editor    the layout editor: a box per piece where the
--                       regions put it, every known piece at once
--   08-town             noon in Daggerfall's streets
-- Every step asserts that no two laid-out pieces' rectangles intersect
-- (lf.hud.rect of the pieces lf.hud.laid_out() lists).

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)

local atan2 = math.atan2 or math.atan
local foe = nil
local pile = nil
local swings = 0
local backing = 0

local function full_container()
	for i = 0, lf.items.containers() - 1 do
		local id = lf.items.container_id(i)
		if lf.items.container_items(id) > 1 then
			return id
		end
	end
	return nil
end

local function face_point(x, y, z, lift)
	local dx, dz = x - lf.player.x(), z - lf.player.z()
	local flat = math.sqrt(dx * dx + dz * dz)
	local eye = lf.player.y() + 1.6
	lf.player.look(math.deg(atan2(dx, dz)), math.deg(atan2(y + lift - eye, flat)))
end

local function back_off_from(id)
	local x, y, z = lf.items.container_x(id), lf.items.container_y(id), lf.items.container_z(id)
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

local function stand_before(x, y, z, distance, lift)
	local dx, dz = lf.player.x() - x, lf.player.z() - z
	local length = math.sqrt(dx * dx + dz * dz)
	if length < 1e-3 then
		dx, dz, length = 0, 1, 1
	end
	lf.player.stop()
	lf.player.teleport(x + dx / length * distance, y, z + dz / length * distance)
	lf.player.look(math.deg(atan2(x - lf.player.x(), z - lf.player.z())), math.deg(atan2(lift - 1.6, distance)))
end

-- "x,y,w,h" -> numbers
local function rect_of(id)
	local text = lf.hud.rect(id)
	if text == nil then
		return nil
	end
	local x, y, w, h = string.match(text, "([^,]+),([^,]+),([^,]+),([^,]+)")
	return { tonumber(x), tonumber(y), tonumber(w), tonumber(h) }
end

-- no two laid-out pieces intersect; logs every piece's place
local function check_no_overlap(what)
	-- (a build before the HUD layout's regions has no lf.hud.laid_out)
	if lf.hud.laid_out == nil then
		return
	end
	local ids = {}
	for id in string.gmatch(lf.hud.laid_out(), "[^,]+") do
		local r = rect_of(id)
		if r ~= nil then
			ids[#ids + 1] = { id = id, r = r }
			lf.log(what, id, string.format("%.1f,%.1f %.1fx%.1f", r[1], r[2], r[3], r[4]))
		end
	end
	for i = 1, #ids do
		for j = i + 1, #ids do
			local a, b = ids[i].r, ids[j].r
			local hit = a[1] < b[1] + b[3] - 0.01 and b[1] < a[1] + a[3] - 0.01 and
			            a[2] < b[2] + b[4] - 0.01 and b[2] < a[2] + a[4] - 0.01
			lf.test.assert(not hit, what .. ": " .. ids[i].id .. " covers " .. ids[j].id)
		end
	end
	lf.log(what, "laid out", #ids, "dropped", lf.hud.dropped())
end

local function at_foe()
	lf.hud.look()
	if foe == nil or lf.hud.hits() > 0 then
		return true
	end
	swings = swings + 1
	if swings % 20 == 1 then
		stand_before(lf.entity.x(foe), lf.entity.y(foe), lf.entity.z(foe), 1.6, 1.0)
		lf.player.attack()
	end
	return swings > LOAD_LIMIT - 10
end

local steps = {
	{ name = "01-dungeon", wait = 30 },
	{ name = "02-tooltip-plaque", wait = 20, act = function()
		pile = full_container()
	end, ready = function()
		if pile == nil then
			return true
		end
		if not back_off_from(pile) then
			return false
		end
		lf.hud.look()
		return lf.hud.loot() ~= nil
	end },
	{ name = "03-combat-target", wait = 5, act = function()
		foe = lf.entity.nearest(true)
		if foe ~= nil then
			stand_before(lf.entity.x(foe), lf.entity.y(foe), lf.entity.z(foe), 1.6, 1.0)
			lf.player.ready_weapon(true)
		end
	end, ready = at_foe },
	{ name = "04-text-125", wait = 10, act = function() lf.hud.text_scale(1.25) end, ready = at_foe },
	{ name = "05-text-150", wait = 10, act = function() lf.hud.text_scale(1.5) end, ready = at_foe },
	{ name = "06-text-200", wait = 10, act = function() lf.hud.text_scale(2.0) end, ready = at_foe },
	{ name = "07-layout-editor", wait = 10, act = function()
		lf.hud.text_scale(1.0)
		lf.test.assert(lf.hud.edit(true), "the editor opens")
	end, check = function()
		lf.hud.edit(false)
	end },
	{ name = "08-town", wait = 120, act = function()
		if foe ~= nil then
			lf.entity.kill(foe)
		end
		lf.world.advance_to_hour(12)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
	end, ready = function()
		while lf.ui.is_open("message-box") do
			lf.ui.close("message-box")
		end
		return lf.world.building_door(0) ~= nil
	end }
}

local index = 1
local phase = "act"
local frames = 0
local quiet = 0
local settled = false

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
		-- the quest's boxes may come back: closed before the shot
		while lf.ui.is_open("message-box") do
			lf.ui.close("message-box")
		end
		if frames >= step.wait then
			check_no_overlap(step.name)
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

function frame(event)
	local ok, err = pcall(advance)
	if not ok then
		lf.test.assert(false, tostring(err))
	end
end

lf.on("draw-hud", "frame")
