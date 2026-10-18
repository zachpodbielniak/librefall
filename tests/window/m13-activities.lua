-- m13-activities.lua - things to do: the card table, the mill board, the
-- arena league and a bout, the family tree (M13, U13.9)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start,
-- then Daggerfall (a city) at noon, god mode, the clock still, the
-- activities on and allowed anywhere.  One PNG per step:
--   01-card-table   Twenty-One: a hand of 10 gold dealt (both hands, the
--                   patron's second card face down while it is the player's
--                   turn)
--   02-mill-board   the mill board after two stones each
--   03-arena        the arena league's ladder
--   04-arena-bout   the rank 10 champion in the street, hostile
--   05-family       the family tree
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("activities.tavern-games", true)
lf.config_set("activities.arena", true)
lf.config_set("activities.family-line", true)
lf.config_set("activities.anywhere", true)

local champion = nil

local function close_all()
	for _, kind in ipairs({ "card-game", "board-game", "arena", "family-line" }) do
		if lf.ui.is_open(kind) then
			lf.ui.close(kind)
		end
	end
end

local steps = {
	{ name = "01-card-table", wait = 240, act = function()
		lf.world.teleport_to("Daggerfall", "Daggerfall")
	end, ready = function()
		return lf.world.location() == "Daggerfall"
	end, before_shot = function()
		-- a hand still in play (a natural ends one at once)
		local tries = 0
		repeat
			lf.test.assert(lf.activities.deal(10), "a hand dealt")
			tries = tries + 1
		until lf.activities.outcome() == "none" or tries >= 10
		lf.test.assert(lf.activities.open("card-game"), "the card table asked for")
	end, check = function()
		lf.test.assert(lf.ui.is_open("card-game"), "the card table is open")
		lf.test.assert(lf.activities.total(false) > 0, "the player holds cards")
		if lf.activities.outcome() == "none" then
			lf.test.assert(lf.activities.stand(), "the player stands")
		end
	end },
	{ name = "02-mill-board", wait = 20, act = function()
		close_all()
		lf.test.assert(lf.activities.board_start(10), "the stones set out")
		lf.test.assert(lf.activities.board_move(-1, 4), "a stone on 4")
		lf.test.assert(lf.activities.board_move(-1, 19), "a stone on 19")
		lf.test.assert(lf.activities.open("board-game"), "the mill board asked for")
	end, check = function()
		lf.test.assert(lf.ui.is_open("board-game"), "the mill board is open")
		lf.test.assert(lf.activities.board_point(4) == "player", "the player's stone on 4")
	end },
	{ name = "03-arena", wait = 20, act = function()
		close_all()
		lf.activities.board_forfeit()
		lf.test.assert(lf.activities.open("arena"), "the arena asked for")
	end, check = function()
		lf.test.assert(lf.ui.is_open("arena"), "the arena is open")
		lf.test.assert(lf.activities.arena_rank() == 11, "unranked")
	end },
	{ name = "04-arena-bout", wait = 60, act = function()
		close_all()
		champion = lf.activities.arena_challenge()
		lf.test.assert(champion ~= nil, "the champion steps in")
	end, before_shot = function()
		-- face the champion (Lua 5.1 has atan2, 5.3 a two-argument atan)
		local atan2 = math.atan2 or math.atan
		local dx = lf.entity.x(champion) - lf.player.x()
		local dz = lf.entity.z(champion) - lf.player.z()
		lf.log("champion at", dx, lf.entity.y(champion) - lf.player.y(), dz, lf.entity.ai_state(champion), lf.entity.mobile_id(champion))
		lf.player.look(math.deg(atan2(dx, dz)), -5)
	end, check = function()
		local dx = lf.entity.x(champion) - lf.player.x()
		local dz = lf.entity.z(champion) - lf.player.z()
		lf.test.assert(dx * dx + dz * dz < 100, "the champion stands near the player")
		lf.test.assert(not lf.entity.is_dead(champion), "the champion stands")
		lf.test.assert(lf.activities.arena_forfeit(), "yielded")
	end },
	{ name = "05-family", wait = 20, act = function()
		close_all()
		lf.test.assert(lf.activities.open("family-line"), "the family tree asked for")
	end, check = function()
		lf.test.assert(lf.ui.is_open("family-line"), "the family tree is open")
		lf.test.assert(lf.activities.family() ~= "", "the player is in the tree")
	end },
}

local index = 1
local phase = "act"
local frames = 0

-- the quick start's message boxes hide the view: close them until none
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
