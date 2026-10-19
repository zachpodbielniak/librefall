-- gaps-living.lua - the G10 gaps pass's living-world marks in the game
-- window: the compass's offline marks of an open gate and a world boss,
-- and the burnt look of a raided town's wrecked buildings
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start
-- in Privateer's Hold, god mode, the clock still, no realm.  One PNG per
-- step:
--   01-gate-compass  a gate opened near the region's nearest town; the
--                    player 30 m from the portal, looking 40 degrees off
--                    it: the compass's red mark where the portal stands
--                    (lf.explore.raid_mark(), asserted against the bearing)
--   02-sigil-compass inside the gate's plane, looking 60 degrees off the
--                    sigil keep: the mark on the other side
--   03-boss-compass  the sigil taken (the gate closed, back in the street),
--                    the region's world boss 25 m away, the look 50
--                    degrees off it: the red mark where it stands
--   04-burnt-town    Daggerfall raided first (lf.living.damage(), as many
--                    buildings as a raid may take): the town built with
--                    the wrecks charred, the player before the door of a
--                    wrecked building (living.burnt-look, on by default)
--   05-standing-town living.burnt-look off and the town built again: the
--                    same building in its own colours
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 1800

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("gates.raid-hours", 0)

-- LuaJIT (Lua 5.1): math.atan takes one argument
local atan2 = math.atan2 or math.atan

local boss = nil
local wrecked_door = nil
local settle_frames = 0

-- the door of a wrecked building of the town in the active space, or nil
local function wrecked_building_door(town)
	local keys = {}
	for key in string.gmatch(lf.living.wrecked(town), "[^,]+") do
		keys[tonumber(key)] = true
	end
	local i = 0
	while true do
		local door = lf.world.building_door(i)
		if door == nil then
			return nil
		end
		local text = lf.world.object_building(door)
		if text ~= nil then
			local bx, by, rec = string.match(text, "^(%d+),(%d+),(%d+)")
			if bx ~= nil and keys[tonumber(bx) * 65536 + tonumber(by) * 256 + tonumber(rec)] then
				return door
			end
		end
		i = i + 1
	end
end

-- the yaw (lf.player.look's) from the player towards (@x, @z)
local function bearing_to(x, z)
	return math.deg(atan2(x - lf.player.x(), z - lf.player.z()))
end

-- the compass mark expected for a bearing while the player looks @yaw
-- (lf_ui_hud_marker_lerp(): headings grow to the right)
local function expected_mark(yaw, bearing)
	local right = math.fmod(yaw - bearing, 360)
	if right > 180 then
		right = right - 360
	elseif right < -180 then
		right = right + 360
	end
	return math.max(0, math.min(1, 0.5 + right / 180))
end

local look_yaw = 0
local look_bearing = 0

-- photo mode's free camera @distance from the door towards where the
-- player arrived and 18 m over it, looking down at it over the roofs
local function stand_before_door(door, distance)
	local x, y, z = lf.world.object_x(door), lf.world.object_y(door), lf.world.object_z(door)
	local dx, dz = lf.player.x() - x, lf.player.z() - z
	local length = math.sqrt(dx * dx + dz * dz)
	if length < 1e-3 then
		dx, dz, length = 0, 1, 1
	end
	local cx, cz = x + dx / length * distance, z + dz / length * distance
	-- photo mode's camera stays within photo.max-distance of the player
	lf.player.stop()
	lf.player.teleport(cx, y + 0.2, cz)
	if not lf.photo.active() then
		lf.test.assert(lf.photo.enter(), "photo mode for the view over the roofs")
	end
	lf.test.assert(lf.photo.camera(cx, y + 18, cz, math.deg(atan2(x - cx, z - cz)), -math.deg(atan2(16, distance))),
	               "the free camera")
end

local steps = {
	{ name = "01-gate-compass", wait = 40, act = function()
		lf.test.assert_eq(lf.world.space(), "dungeon", "the quick start is in the dungeon")
		lf.world.exit()
		lf.test.assert(lf.gates.open() == 1, "a gate opens near the region's nearest town")
		lf.world.teleport(lf.gates.map_x(), lf.gates.map_y())
	end, ready = function()
		if lf.gates.x() == nil then
			return false
		end
		-- 30 m from the portal, the look turned 40 degrees off it
		lf.player.stop()
		lf.player.teleport(lf.gates.x() - 18, lf.gates.y(), lf.gates.z() + 24)
		look_bearing = bearing_to(lf.gates.x(), lf.gates.z())
		look_yaw = look_bearing + 40
		lf.player.look(look_yaw, 0)
		return true
	end, check = function()
		local mark = lf.explore.raid_mark()
		local want = expected_mark(look_yaw, look_bearing)
		lf.log("gate mark", mark, "expected", want)
		lf.test.assert(mark >= 0, "the compass marks the open gate offline")
		lf.test.assert(math.abs(mark - want) < 0.05, "the mark stands where the portal is")
	end },

	{ name = "02-sigil-compass", wait = 40, act = function()
		lf.test.assert(lf.gates.enter(), "into the plane")
	end, ready = function()
		if lf.world.space() ~= "dungeon" or not lf.gates.in_plane() then
			return false
		end
		-- the look turned 60 degrees off the sigil keep
		look_bearing = bearing_to(lf.gates.sigil_x(), lf.gates.sigil_z())
		look_yaw = look_bearing - 60
		lf.player.look(look_yaw, 0)
		return true
	end, check = function()
		local mark = lf.explore.raid_mark()
		local want = expected_mark(look_yaw, look_bearing)
		lf.log("sigil mark", mark, "expected", want)
		lf.test.assert(mark >= 0, "the compass marks the sigil stone in the plane")
		lf.test.assert(math.abs(mark - want) < 0.05, "the mark stands where the sigil stone is")
	end },

	{ name = "03-boss-compass", wait = 40, act = function()
		lf.test.assert(lf.gates.take_sigil(), "the sigil stone taken")
		lf.config_set("world-bosses.enabled", true)
	end, ready = function()
		if lf.world.space() ~= "exterior" then
			return false
		end
		if boss == nil then
			boss = lf.bosses.spawn(7)
			lf.test.assert(boss ~= nil, "the region's world boss stands")
		end
		-- 25 m from the boss, the look turned 50 degrees off it
		lf.player.stop()
		lf.player.teleport(lf.entity.x(boss) - 25, lf.entity.y(boss), lf.entity.z(boss))
		look_bearing = bearing_to(lf.entity.x(boss), lf.entity.z(boss))
		look_yaw = look_bearing + 50
		lf.player.look(look_yaw, 0)
		return true
	end, check = function()
		local mark = lf.explore.raid_mark()
		local want = expected_mark(look_yaw, look_bearing)
		lf.log("boss mark", mark, "expected", want, lf.bosses.state())
		lf.test.assert_eq(lf.gates.in_plane(), false, "out of the plane")
		lf.test.assert(math.abs(mark - want) < 0.05, "the mark stands where the boss is")
	end },

	{ name = "04-burnt-town", wait = 60, act = function()
		lf.world.advance_to_hour(12)
		local wrecked = lf.living.damage("Daggerfall", 400, 0)
		lf.log("wrecked", wrecked)
		lf.test.assert(wrecked > 0, "Daggerfall's buildings are wrecked")
		lf.world.teleport_to("Daggerfall", "Daggerfall")
		settle_frames = 0
	end, ready = function()
		if lf.world.space() ~= "exterior" or lf.world.location() ~= "Daggerfall" then
			return false
		end
		settle_frames = settle_frames + 1
		if settle_frames < 120 then
			return false
		end
		if wrecked_door == nil then
			wrecked_door = wrecked_building_door("Daggerfall")
			lf.test.assert(wrecked_door ~= nil, "a wrecked building's door in the town")
			stand_before_door(wrecked_door, 30)
		end
		return settle_frames > 200
	end },

	{ name = "05-standing-town", wait = 60, act = function()
		lf.photo.exit()
		lf.config_set("living.burnt-look", false)
		-- built again: away to the wilderness and back
		lf.world.teleport(lf.world.map_x() + 6, lf.world.map_y())
		settle_frames = 0
	end, ready = function()
		settle_frames = settle_frames + 1
		if settle_frames == 120 then
			lf.world.teleport_to("Daggerfall", "Daggerfall")
		end
		if settle_frames < 240 or lf.world.location() ~= "Daggerfall" then
			return false
		end
		if settle_frames == 240 or settle_frames == 300 then
			stand_before_door(wrecked_door, 30)
		end
		return settle_frames > 360
	end, check = function()
		lf.photo.exit()
		lf.config_set("living.burnt-look", true)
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
		if frames >= step.wait then
			if step.before_shot then
				step.before_shot()
			end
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
