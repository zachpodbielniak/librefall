-- m13-gates.lua - an Oblivion gate in the street, its plane's red look,
-- the sigil stone, a world boss (M13, U13.4)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start
-- in Privateer's Hold, god mode, the clock still, the target frame on.
-- The script opens a gate near the player's region's nearest town (the
-- scheduler is not waited for) and goes to it.  One PNG per step:
--   01-gate-street   in the town's street, a dozen metres south of the
--                    portal: the burning ring, its pillars and the red
--                    column of light above it
--   02-plane         inside its Oblivion plane: the player's own dungeon
--                    blocks through the red, burning grade
--   03-sigil         before the sigil stone in the keep, from the open
--                    floor before it (its warden and the Daedra near it
--                    slain): the ember and its halo
--   04-world-boss    back in the street (the sigil taken), the region's
--                    world boss standing in front of the player: its
--                    champion glow, its own name in the target frame
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 1800

lf.config_set("ui.target-frame", true)
lf.config_set("ui.world-tooltips", true)
lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("gates.raid-hours", 0)

-- LuaJIT (Lua 5.1): math.atan takes one argument
local atan2 = math.atan2 or math.atan

local boss = nil

-- stands @distance from (@x, @y, @z) towards (@dx, @dz), looking at its
-- point @lift above it
local function stand_before(x, y, z, dx, dz, distance, lift)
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

local index = 1
local phase = "act"
local frames = 0

local steps = {
	{ name = "01-gate-street", wait = 40, act = function()
		lf.test.assert_eq(lf.world.space(), "dungeon", "the quick start is in the dungeon")
		lf.world.exit()
		lf.test.assert(lf.gates.open() == 1, "a gate opens near the region's nearest town")
		lf.log("gate near", lf.gates.town(), lf.gates.map_x(), lf.gates.map_y())
		lf.world.teleport(lf.gates.map_x(), lf.gates.map_y())
	end, ready = function()
		if lf.gates.x() == nil then
			return false
		end
		-- south of the portal (+Z), looking north at its middle
		stand_before(lf.gates.x(), lf.gates.y(), lf.gates.z(), 0, 1, 14.0, 2.3)
		return true
	end, check = function()
		lf.log("portal", lf.gates.x(), lf.gates.y(), lf.gates.z(), lf.gates.announcement())
		lf.test.assert_eq(lf.world.space(), "exterior", "in the street")
		lf.test.assert(not lf.gates.in_plane(), "not in the plane yet")
	end },

	{ name = "02-plane", wait = 40, act = function()
		lf.test.assert(lf.gates.enter(), "into the plane")
	end, ready = function()
		if lf.world.space() ~= "dungeon" or not lf.gates.in_plane() then
			return false
		end
		-- level, towards the sigil keep: into the plane
		lf.player.look(math.deg(atan2(lf.gates.sigil_x() - lf.player.x(), lf.gates.sigil_z() - lf.player.z())), 0)
		return true
	end, check = function()
		lf.test.assert(lf.gates.in_plane(), "the plane")
		lf.test.assert(lf.gates.warden() ~= nil, "the warden stands")
	end },

	{ name = "03-sigil", wait = 30, act = function()
		lf.test.assert(lf.gates.sigil_x() ~= nil, "the sigil stone is known")
		lf.test.assert(lf.gates.approach_x() ~= nil, "the open floor before it is known")
		-- the keep cleared, its warden too, so nothing stands in the view
		local sx, sz = lf.gates.sigil_x(), lf.gates.sigil_z()
		for i = lf.entity.count() - 1, 0, -1 do
			local id = lf.entity.id(i)
			if id ~= lf.entity.player() and not lf.entity.is_dead(id) then
				local dx, dz = lf.entity.x(id) - sx, lf.entity.z(id) - sz
				if dx * dx + dz * dz < 30 * 30 then
					lf.entity.kill(id)
				end
			end
		end
		lf.player.stop()
		lf.player.teleport(lf.gates.approach_x(), lf.gates.approach_y(), lf.gates.approach_z())
	end, ready = function()
		local dx, dz = lf.gates.sigil_x() - lf.player.x(), lf.gates.sigil_z() - lf.player.z()
		local distance = math.sqrt(dx * dx + dz * dz)
		local pitch = math.deg(atan2(lf.gates.sigil_y() - (lf.player.y() + 1.6), math.max(distance, 0.5)))
		lf.player.look(math.deg(atan2(dx, dz)), pitch)
		return true
	end, check = function()
		lf.log("sigil", lf.gates.sigil_x(), lf.gates.sigil_y(), lf.gates.sigil_z(), "from", lf.gates.approach_x(),
		       lf.gates.approach_z(), lf.gates.announcement())
		lf.test.assert_eq(lf.gates.announcement(), "The warden has fallen: the sigil stone is unguarded",
		                  "the warden's fall is announced")
	end },

	{ name = "04-world-boss", wait = 30, act = function()
		lf.test.assert(lf.gates.take_sigil(), "the sigil stone taken")
		lf.test.assert_eq(lf.gates.closed(), 1, "one gate closed")
		lf.config_set("world-bosses.enabled", true)
	end, ready = function()
		if lf.world.space() ~= "exterior" then
			return false
		end
		if boss == nil then
			boss = lf.bosses.spawn(7)
		end
		local x, y, z = lf.entity.x(boss), lf.entity.y(boss), lf.entity.z(boss)
		stand_before(x, y, z, lf.player.x() - x, lf.player.z() - z, 6.0, 1.0)
		lf.hud.look()
		return lf.hud.target() ~= nil
	end, check = function()
		lf.log("boss", lf.entity.name(boss), lf.bosses.state(), "target", tostring((lf.hud.target())))
		lf.test.assert_eq(lf.bosses.state(), "standing", "the boss stands")
		lf.test.assert_eq(lf.foes.rank(boss), "champion", "a champion")
		lf.test.assert_eq(lf.entity.name(boss), lf.bosses.name(), "its own name")
	end }
}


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
