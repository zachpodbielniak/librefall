-- m12-revenants.lua - a returned revenant on screen: its taunt, its name
-- and badge in the target frame, a grade-three return with its band
-- (M12, U12.3)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start
-- in Privateer's Hold, god mode, the clock still, the target frame on,
-- revenants on (their return chance 0: only the script stands them).
-- One PNG per step:
--   01-revenant-taunt  a foe of the Hold that "got away" stands again as
--                      a revenant 3 m ahead: its taunt among the HUD
--                      messages, its name in blood red in the target
--                      frame and the badge "Revenant I: Elite <kind>"
--   02-revenant-band   the same revenant raised to the third grade
--                      returns as a champion with a band of two: the
--                      badge "Revenant III: Champion <kind>: <powers>"
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900

lf.config_set("ui.target-frame", true)
lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("foes.revenants", true)
lf.config_set("foes.revenant-return-chance", 0)
lf.config_set("foes.revenant-flee-chance", 0)
lf.config_set("foes.min-level", 1)

-- LuaJIT (Lua 5.1): math.atan takes one argument
local atan2 = math.atan2 or math.atan

local revenant = nil
local foe = nil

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

-- a living enemy of the space, the nearest first
local function living_foe()
	local near = lf.entity.nearest(true)
	if near ~= nil and near ~= lf.entity.player() then
		return near
	end
	for i = 0, lf.entity.count() - 1 do
		local id = lf.entity.id(i)
		if id ~= lf.entity.player() and not lf.entity.is_dead(id) then
			return id
		end
	end
	return nil
end

local function face(id, distance)
	stand_before(lf.entity.x(id), lf.entity.y(id), lf.entity.z(id), distance or 2.5, 0.35)
	lf.hud.look()
end

local steps = {
	{ name = "01-revenant-taunt", wait = 30, act = function()
		lf.test.assert_eq(lf.world.space(), "dungeon", "the quick start is in the dungeon")
		local source = living_foe()
		lf.test.assert(source ~= nil, "a living foe in the Hold")
		revenant = lf.revenants.record(source, "fled")
		lf.test.assert(revenant ~= nil, "the foe that got away is a revenant")
		foe = lf.revenants.stand(revenant, 3)
		lf.test.assert(foe ~= nil, "the revenant stands")
		face(foe)
	end, ready = function()
		face(foe)
		return lf.hud.target() ~= nil and lf.hud.target() == lf.entity.name(foe)
	end, check = function()
		local badge = lf.revenants.badge(foe)
		lf.log("revenant", lf.entity.name(foe), badge, lf.revenants.taunt(revenant))
		lf.test.assert_eq(lf.revenants.of(foe), revenant, "the foe stands as the revenant")
		lf.test.assert_eq(lf.revenants.get(revenant, "state"), "out", "it stands")
		lf.test.assert(string.find(badge, "Revenant I: Elite ", 1, true) == 1, "the revenant's badge")
		lf.test.assert(string.find(lf.entity.name(foe), " the ", 1, true), "its name, Given the Epithet")
	end },

	{ name = "02-revenant-band", wait = 4, act = function()
		-- it gets away twice more: the third grade
		lf.revenants.record(foe, "fled")
		lf.revenants.record(foe, "fled")
		lf.test.assert_eq(lf.revenants.get(revenant, "grade"), 3, "the third grade")
		lf.test.assert(lf.revenants.release(revenant), "it leaves")
		foe = lf.revenants.stand(revenant, 4)
		face(foe, 1.6)
	end, ready = function()
		-- close in, so that its band (round it) stays out of the aim
		face(foe, 1.6)
		return lf.hud.target() ~= nil and lf.hud.target() == lf.entity.name(foe)
	end, check = function()
		local badge = lf.revenants.badge(foe)
		lf.test.assert_eq(lf.hud.target(), lf.entity.name(foe), "the target frame names the revenant")
		lf.log("revenant", lf.entity.name(foe), badge, "band", lf.revenants.band(revenant))
		lf.test.assert(string.find(badge, "Revenant III: Champion ", 1, true) == 1, "a champion now")
		lf.test.assert_eq(lf.revenants.band(revenant), 2, "its band of two")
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
