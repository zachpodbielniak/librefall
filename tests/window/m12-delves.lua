-- m12-delves.lua - the placed delve board, the delve window, a run's
-- hand-made keeper and its reward chest (M12, U12.5; G9)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- window-start: --new-game --quick-start -s delves.enabled=true
--
-- Run by `make test-window` (tests/window/README.org).  The quick start,
-- god mode, the clock still at noon, delves on (with G9's placed board,
-- hand-made keepers and reward chest at their defaults).  One PNG per step:
--   01-delve-board    Daggerfall's streets: the delve board beside the
--                     town's bulletin board, 2.5 m ahead
--   02-delve-window   activating the board: the delve window, the
--                     region's delves, tier 1
--   03-delve-keeper   a tier 1 run entered, its foes slain until the
--                     keeper comes: the hand-made keeper named in the
--                     target frame
--   04-delve-chest    the keeper slain: the reward chest where it fell
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 1800

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("ui.target-frame", true)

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

local board = nil
local keeper = nil

local function parse(spot)
	local x, y, z = string.match(spot, "^(%S+) (%S+) (%S+)$")
	return tonumber(x), tonumber(y), tonumber(z)
end

-- a living hostile foe of the run that is not the companion
local function run_foe()
	for i = 0, lf.entity.count() - 1 do
		local id = lf.entity.id(i)
		local kind = lf.entity.kind(id)
		if (kind == "class" or kind == "monster") and not lf.entity.is_dead(id) and id ~= lf.delves.companion() then
			return id
		end
	end
	return nil
end

local steps = {
	{ name = "01-delve-board", wait = 30, act = function()
		lf.test.assert(lf.delves.enabled(), "delves are on")
		lf.world.teleport_to("Daggerfall", "Daggerfall")
	end, ready = function()
		if lf.world.space() ~= "exterior" then
			return false
		end
		board = lf.delves.board_spot(0)
		if board == nil then
			return false
		end
		local x, y, z = parse(board)
		stand_before(x, y, z, 2.5, 1.0)
		return true
	end, check = function()
		lf.log("delves: the board at", board)
	end },

	{ name = "02-delve-window", wait = 10, act = function()
		local x, y, z = parse(board)
		stand_before(x, y, z, 2.0, 1.0)
		lf.player.activate()
	end, ready = function()
		return lf.ui.is_open("delves")
	end, check = function()
		lf.test.assert(lf.ui.is_open("delves"), "the board opened the delve window")
		lf.log("delves: window", tostring(lf.delves.board_line(0)))
	end },

	{ name = "03-delve-keeper", wait = 20, act = function()
		lf.ui.close("delves")
		local site = string.match(lf.delves.sites(), "^([^;]+)")
		local region, location = string.match(site, "^(%d+),(%d+),")
		lf.test.assert(lf.delves.start(tonumber(region), tonumber(location), 1), "a tier 1 run")
	end, ready = function()
		if not lf.delves.in_run() then
			return false
		end
		if lf.delves.keeper() == nil then
			local foe = run_foe()
			if foe ~= nil then
				lf.entity.kill(foe)
			end
			return false
		end
		keeper = lf.delves.keeper()
		stand_before(lf.entity.x(keeper), lf.entity.y(keeper), lf.entity.z(keeper), 3.0, 0.8)
		lf.hud.look()
		return lf.hud.target() ~= nil and lf.hud.target() == lf.entity.name(keeper)
	end, check = function()
		lf.log("delves: keeper", lf.entity.name(keeper))
		lf.test.assert(string.find(lf.entity.name(keeper), "Keeper of the Delve", 1, true) ~= nil, "the keeper's name")
	end },

	{ name = "04-delve-chest", wait = 20, act = function()
		lf.entity.kill(keeper)
	end, ready = function()
		return lf.delves.complete()
	end, check = function()
		lf.log("delves: rewards", lf.delves.rewards())
		lf.test.assert(string.find(lf.delves.rewards(), "in the reward chest", 1, true) ~= nil, "the reward chest")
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
