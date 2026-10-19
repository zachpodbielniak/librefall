-- g2-poses.lua - a sleeper lying in bed, patrons sitting in a tavern (the gaps unit G2)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start,
-- god mode, living.schedules on, the clock held at 23:00 in Daggerfall.
-- The buildings of the streets around are entered one by one until one
-- has a sleeper on a bed (lf.living.posed("lying")) and one has seated
-- patrons (lf.living.posed("seated")); the player stands on the floor
-- a couple of metres from them (the walk grid), looking at them.  One PNG per step:
--   01-sleeper   a person lying on a bed: their own flat laid on the
--                bed's top (no new art), neither floating nor sunk
--   02-patrons   a tavern's patrons on its chairs and benches: the
--                billboards sunk into the seats, the legs behind them
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 3000

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("living.schedules", true)

local buildings = nil      -- "bx,by,record" of the buildings around, to try
local tried = 0
local arrived = 0
local found = { lying = nil, seated = nil }   -- building and the person's feet
local door = nil

local function parse(text)
	local x, y, z = string.match(text, "^([^,;]+),([^,;]+),([^,;]+)")
	return tonumber(x), tonumber(y), tonumber(z)
end

-- the buildings of the loaded streets (their doors)
local function list_buildings()
	local seen = {}
	local list = {}
	local i = 0
	while true do
		local id = lf.world.building_door(i)
		if id == nil then
			break
		end
		local b = lf.world.object_building(id)
		if b ~= nil then
			local bx, by, record = string.match(b, "^(%-?%d+),(%-?%d+),(%-?%d+)")
			local key = bx .. "," .. by .. "," .. record
			if not seen[key] then
				seen[key] = true
				list[#list + 1] = { tonumber(bx), tonumber(by), tonumber(record) }
			end
		end
		i = i + 1
	end
	return list
end

-- the length of a waypoint list "x,y,z,x,y,z,..." starting at (@x, @y, @z), and its points
local function path_length(text, x, y, z)
	local nums = {}
	for v in string.gmatch(text, "[^,]+") do
		nums[#nums + 1] = tonumber(v)
	end
	local len, px, pz = 0, x, z
	for k = 1, #nums - 2, 3 do
		len = len + math.sqrt((nums[k] - px) ^ 2 + (nums[k + 2] - pz) ^ 2)
		px, pz = nums[k], nums[k + 2]
	end
	return len, #nums / 3
end

-- stands on the floor 1.4 .. 2.8 m from @who in the same room (the walk
-- from there to the floor beside them is about the straight line: no
-- wall in between, nor the bed or the tables), eyes on @who at @height
-- above their feet; the door itself when no such floor
local function look_at(who, height)
	local x, y, z = parse(who)
	local px, py, pz = door[1], door[2], door[3]
	local near = lf.nav.project(x, y, z)
	local tx, ty, tz = x, y, z
	if near ~= nil then
		tx, ty, tz = parse(near)
	end
	local best = nil
	for _, r in ipairs({ 1.4, 1.8, 2.2, 2.8 }) do
		for a = 0, 15 do
			local ang = math.rad(a * 22.5)
			local p = lf.nav.project(x + r * math.sin(ang), y, z + r * math.cos(ang))
			if p ~= nil then
				local qx, qy, qz = parse(p)
				local straight = math.sqrt((qx - tx) ^ 2 + (qz - tz) ^ 2)
				local way = lf.nav.path(qx, qy, qz, tx, ty, tz, 40000, true)
				if math.abs(qy - y) < 0.6 and way ~= nil and lf.nav.path(door[1], door[2], door[3], qx, qy, qz, 40000, true) ~= nil then
					local len = path_length(way, qx, qy, qz)
					if len <= straight * 1.15 + 0.3 and best == nil then
						best = { qx, qy, qz }
					end
				end
			end
		end
		if best ~= nil then
			break
		end
	end
	if best ~= nil then
		px, py, pz = best[1], best[2], best[3]
	end
	lf.player.teleport(px, py + 0.05, pz)
	local dx, dz = x - px, z - pz
	local flat = math.sqrt(dx * dx + dz * dz)
	local eye = py + 1.6
	lf.player.look(math.deg(math.atan2(dx, dz)), math.deg(math.atan2(y + height - eye, math.max(flat, 0.1))))
end

-- closes the building's message (a shop's description) before a shot
local function close_boxes()
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end

-- one try: the next building entered; TRUE when it shows @pose
local function try_next(pose)
	if lf.world.space() == "interior" then
		lf.world.exit()
		return false
	end
	if lf.world.space() ~= "exterior" then
		return false
	end
	if buildings == nil then
		buildings = list_buildings()
		lf.log("g2-poses: " .. #buildings .. " buildings to try")
		lf.test.assert(#buildings > 0, "buildings around")
	end
	tried = tried + 1
	local b = buildings[tried]
	lf.test.assert(b ~= nil, "a building with someone " .. pose .. " among " .. #buildings)
	-- doors of the neighbouring pixels' blocks are not this town's: skipped
	if not pcall(lf.world.enter_building, b[1], b[2], b[3]) or lf.world.space() ~= "interior" then
		return false
	end
	local posed = lf.living.posed(pose)
	if posed ~= nil and posed ~= "" then
		door = { lf.player.x(), lf.player.y(), lf.player.z() }
		found[pose] = posed
		lf.log("g2-poses: " .. pose .. " in building " .. b[1] .. "," .. b[2] .. "," .. b[3] .. ": " .. posed)
		return true
	end
	return false
end

local steps = {
	{ name = "01-sleeper", wait = 120, act = function()
		lf.world.advance_to_hour(23)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
	end, ready = function()
		if found.lying ~= nil then
			return true
		end
		arrived = arrived + 1
		if arrived < 120 then
			return false
		end
		if try_next("lying") then
			look_at(found.lying, 0.5)
			return true
		end
		return false
	end },

	{ name = "02-patrons", wait = 120, act = function()
		tried = 0
	end, ready = function()
		if found.seated ~= nil then
			return true
		end
		if try_next("seated") then
			look_at(found.seated, 0.4)
			return true
		end
		return false
	end },
}

local index = 1
local phase = "act"
local frames = 0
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
		close_boxes()
		if frames >= step.wait then
			lf.test.screenshot(step.name .. ".png")
			phase = "shot"
			frames = 0
		end
	elseif phase == "shot" then
		if lf.test.screenshot_done() then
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
