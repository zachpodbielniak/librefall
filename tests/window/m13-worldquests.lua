-- m13-worldquests.lua - world quests on screen: the board, the quest
-- log's World Quests zone, the travel map's marks and the spot (M13, U13.2)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start,
-- then outside Daggerfall with world quests on (taken up from the board
-- only), the exact guidance with the tracker and the beacon, god mode,
-- the clock still.  One PNG per step:
--   01-outside        Daggerfall's exterior (its board rolls)
--   02-board          the world quest board of the Daggerfall region:
--                     its quests, kinds, times left, the first one's
--                     objective and rewards
--   03-board-taken    Take: the first quest under way (its mark "*")
--   04-quest-log      the quest log with the World Quests zone
--   05-travel-map     the travel map with the board's marks
--   06-at-spot        next to the quest's spot: its foes, people or
--                     nodes placed, the beacon over the target
-- Windows hold the simulation, so the script advances from draw-hud.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 1800

lf.config_set("worldquests.enabled", true)
lf.config_set("worldquests.auto-start", false)
lf.config_set("quests.guidance", "exact")
lf.config_set("ui.quest-tracker", true)
lf.config_set("ui.quest-beacon", true)
lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)

local uid = nil

local function dismiss_messages()
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end

local function close_all()
	dismiss_messages()
	for _, name in ipairs({ "world-quests", "quest-log", "travel-map" }) do
		if lf.ui.is_open(name) then
			lf.ui.close(name)
		end
	end
end

local steps = {
	{ name = "01-outside", wait = 120, act = function()
		lf.world.teleport_to("Daggerfall", "Daggerfall")
	end, ready = function()
		dismiss_messages()
		return lf.world.space() == "exterior"
	end, check = function()
		lf.test.assert(lf.worldquests.enabled(), "world quests are on")
	end },

	{ name = "02-board", wait = 30, act = function()
		dismiss_messages()
		lf.test.assert(lf.worldquests.open(), "the board opens")
	end, ready = function()
		return lf.ui.is_open("world-quests") and lf.worldquests.window_line(0) ~= nil
	end, check = function()
		for row = 0, 7 do
			local line = lf.worldquests.window_line(row)
			if line ~= nil then
				lf.log("board", row, line)
			end
		end
		lf.test.assert(lf.worldquests.window_line(0) ~= nil, "the region's board has quests")
	end },

	{ name = "03-board-taken", wait = 20, act = function()
		lf.test.assert(lf.worldquests.window_click("Take"), "Take")
	end, ready = function()
		return lf.worldquests.active() ~= ""
	end, check = function()
		uid = string.match(lf.worldquests.active(), "^(%d+)")
		lf.test.assert(uid ~= nil, "a quest under way")
		lf.log("taken", uid, lf.worldquests.info(uid, "title"), lf.worldquests.info(uid, "kind"),
		       lf.worldquests.info(uid, "objective"), lf.worldquests.info(uid, "rewards"))
		lf.test.assert(string.find(lf.worldquests.window_line(0), "*", 1, true) ~= nil, "its mark on the board")
	end },

	{ name = "04-quest-log", wait = 30, act = function()
		close_all()
		lf.ui.open("quest-log")
	end, ready = function()
		return lf.ui.is_open("quest-log")
	end, check = function()
		lf.test.assert(string.find(lf.guidance.tracked(), uid, 1, true) ~= nil, "the world quest is tracked")
	end },

	{ name = "05-travel-map", wait = 60, act = function()
		close_all()
		lf.ui.open("travel-map")
	end, ready = function()
		return lf.ui.is_open("travel-map")
	end, check = function()
		lf.test.assert(lf.ui.is_open("travel-map"), "the travel map opens outside")
	end },

	{ name = "06-at-spot", wait = 90, act = function()
		close_all()
		local target = lf.worldquests.target(uid)
		lf.test.assert(target ~= nil, "the spot has a position outside")
		local x, y, z = string.match(target, "([^,]+),([^,]+),([^,]+)")
		lf.player.teleport(tonumber(x) + 12, tonumber(y), tonumber(z) + 12)
		lf.player.look(225, -5)
	end, ready = function()
		close_all()
		local target = lf.worldquests.target(uid)
		if target == nil then
			return false
		end
		local x, _, z = string.match(target, "([^,]+),([^,]+),([^,]+)")
		local dx, dz = lf.player.x() - tonumber(x), lf.player.z() - tonumber(z)
		return math.sqrt(dx * dx + dz * dz) < 60
	end, check = function()
		lf.log("at spot", lf.worldquests.info(uid, "objective"), lf.worldquests.target(uid))
	end }
}

local index = 1
local phase = "act"
local frames = 0
local quiet = 0
local settled = false

local function settle()
	if lf.ui.is_open("message-box") then
		dismiss_messages()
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
