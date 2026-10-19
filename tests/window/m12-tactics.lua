-- m12-tactics.lua - a foe's wound-up blow and its weapon technique on
-- screen (M12, U12.2; G9's techniques and tell)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start
-- in Privateer's Hold, god mode, the clock still, the target frame on,
-- the M12 tactics on (ai.tactics, combat.telegraphs, combat.poise) with
-- G9's enemy techniques (combat.enemy-techniques).  One PNG per step:
--   01-tactics-face     the nearest foe of the Hold 2.5 m ahead, named
--                       in the target frame, coming at the player
--   02-tactics-windup   a moment later: its blow wound up (the tell: the
--                       pose held and the outline) before it lands
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900

lf.config_set("ui.target-frame", true)
lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
for _, key in ipairs({ "ai.tactics", "combat.telegraphs", "combat.poise", "combat.enemy-techniques" }) do
	lf.config_set(key, true)
	lf.test.assert_eq(tostring(lf.config_get(key)), "true", key .. " turns on")
end

-- LuaJIT (Lua 5.1): math.atan takes one argument
local atan2 = math.atan2 or math.atan

-- stands @distance from (@x, @y, @z) on the player's side, looking at
-- its point @lift above the floor
local function stand_before(x, y, z, distance, lift)
	local dx, dz = lf.player.x() - x, lf.player.z() - z
	local length = math.sqrt(dx * dx + dz * dz)
	if length < 1e-3 then
		dx, dz, length = 0, -1, 1
	end
	lf.player.stop()
	lf.player.teleport(x + dx / length * distance, y, z + dz / length * distance)
	local eye = 1.6
	local pitch = math.deg(atan2(lift - eye, distance))
	lf.player.look(math.deg(atan2(x - lf.player.x(), z - lf.player.z())), pitch)
end

local foe = nil
local health = nil

local function face(id, distance)
	stand_before(lf.entity.x(id), lf.entity.y(id), lf.entity.z(id), distance or 2.5, 0.6)
	lf.hud.look()
end

local steps = {
	{ name = "01-tactics-face", wait = 20, act = function()
		lf.test.assert_eq(lf.world.space(), "dungeon", "the quick start is in the dungeon")
		-- the nearest living foe that walks (a bat's flight leaves the view)
		local best = nil
		for i = 0, lf.entity.count() - 1 do
			local id = lf.entity.id(i)
			local kind = lf.entity.kind(id)
			if (kind == "class" or kind == "monster") and not lf.entity.is_dead(id) and
			   string.find(lf.entity.name(id), "Bat", 1, true) == nil and lf.entity.name(id) ~= "Imp" then
				local dx, dz = lf.entity.x(id) - lf.player.x(), lf.entity.z(id) - lf.player.z()
				local d = dx * dx + dz * dz
				if best == nil or d < best then
					best = d
					foe = id
				end
			end
		end
		lf.test.assert(foe ~= nil, "a living foe that walks in the Hold")
		face(foe)
	end, ready = function()
		face(foe)
		return lf.hud.target() ~= nil and lf.hud.target() == lf.entity.name(foe)
	end, check = function()
		lf.test.assert(not lf.entity.is_dead(foe), "the foe stands")
		lf.log("tactics: facing", lf.entity.name(foe))
		health = lf.player.health()
	end },

	{ name = "02-tactics-windup", wait = 45, act = function()
		face(foe, 1.8)
	end, ready = function()
		face(foe, 1.8)
		return lf.hud.target() ~= nil
	end, check = function()
		lf.test.assert(not lf.player.dead(), "god mode keeps the player standing")
		lf.log("tactics: health", health, "->", lf.player.health())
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
