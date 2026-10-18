-- m19-pvp.lua - the PvP match maps' halls, built from the player's own
-- BLOCKS.BSA, with their points on the hall's walkable floor (M19, U19.2)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start,
-- god mode, the clock still.  For each map its points are laid out on the
-- hall's floor (lf.pvp.layout), then the hall is entered offline
-- (lf.pvp.preview) and the player stands on the first side's base,
-- looking at the other's.  One PNG per map:
--   01-arena             The Pit (a fighters' hall)
--   02-capture-the-flag  Two Banners (a castle's hall)
--   03-resource-control  The Three Wells (a temple)
--   04-iliac-siege       The Iliac Bay Siege (a palace)
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)

local maps = { "arena", "capture-the-flag", "resource-control", "iliac-siege" }
local wanted = { arena = 2, ["capture-the-flag"] = 4, ["resource-control"] = 5, ["iliac-siege"] = 5 }

-- "kind:team:x:y:z;..." -> a list of points
local function points_of(text)
	local list = {}
	for kind, team, x, y, z in string.gmatch(text, "([%a-]+):(-?%d+):(-?[%d.]+):(-?[%d.]+):(-?[%d.]+)") do
		list[#list + 1] = { kind = kind, team = tonumber(team), x = tonumber(x), y = tonumber(y), z = tonumber(z) }
	end
	return list
end

local steps = {}
for i, map in ipairs(maps) do
	local points = nil
	steps[#steps + 1] = { name = string.format("%02d-%s", i, map), wait = 90, act = function()
		points = points_of(lf.pvp.layout(map))
		lf.log("pvp", map .. ": " .. #points .. " points on the floor")
		lf.test.assert_eq(#points, wanted[map], map .. ": every point laid out")
		lf.test.assert(lf.pvp.preview(map), map .. ": the hall entered")
	end, ready = function()
		return lf.world.space() == "interior"
	end, before_shot = function()
		local a = points[1]
		local b = points[2]
		lf.test.assert(a.kind == "base" and b.kind == "base", map .. ": the bases first")
		lf.player.teleport(a.x, a.y + 0.2, a.z)
		local atan2 = math.atan2 or math.atan
		lf.player.look(math.deg(atan2(b.x - a.x, b.z - a.z)), -4)
	end }
end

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
		step.act()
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
				step.before_shot = nil
				frames = step.wait - 20
				return
			end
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
