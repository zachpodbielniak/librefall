-- tab-targeting.lua - tab targeting in the window: the target frame with
-- its level, health and keys, the ring under the target, the focus frame
-- and ring, the target-of-target, auto-attack's line
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start in
-- Privateer's Hold with combat.tab-targeting on and god mode (the foes
-- may come at the player; the shots come quickly).  One PNG per step:
--   01-tab       Tab picked the nearest foe in front: the target frame at
--                the top (name and level, the health bar, "[Tab] next
--                [M2] attack"), a red ring under the foe
--   02-focus     the target became the focus and Tab moved on: the focus
--                frame at the top left, the violet ring under the focus,
--                the red ring under the new target
--   03-attack    auto-attack on the target: "Attacking" on the frame's line
--   04-cleared   Escape's clear: no target frame, no ring; the focus stays

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900

lf.config_set("debug.god-mode", true)
lf.config_set("ui.target-frame", true)
lf.config_set("combat.tab-targeting", true)

local first = nil

-- two-argument arctangent (LuaJIT's math.atan takes one)
local atan2 = math.atan2 or math.atan

-- keeps the view on the target (or @unit) so the shot shows it and its ring
local function face_target(unit)
	local id = lf.target.id(unit)
	if id == "" then
		return
	end
	local dx = lf.entity.x(id) - lf.player.x()
	local dz = lf.entity.z(id) - lf.player.z()
	local dy = (lf.entity.y(id) + 0.4) - (lf.player.y() + 1.6)
	lf.player.look(math.deg(atan2(dx, dz)), math.deg(atan2(dy, math.sqrt(dx * dx + dz * dz))))
end

local steps = {
	{ name = "01-tab", wait = 30, act = function()
		lf.test.assert(lf.target.enabled(), "tab targeting is on")
	end, ready = function()
		return lf.target.next()
	end, each = function()
		face_target()
	end, check = function()
		first = lf.target.id()
		lf.test.assert(first ~= "", "a target")
		lf.test.assert(string.find(lf.target.describe(), "\thostile\t", 1, true) ~= nil, "a hostile one")
	end },

	{ name = "02-focus", wait = 30, act = function()
		lf.test.assert(lf.target.focus(), "the target became the focus")
		lf.target.next()
	end, each = function()
		face_target()
	end, check = function()
		lf.test.assert(lf.target.describe("focus") ~= "", "the focus stays")
		lf.test.assert_eq(lf.target.id("focus"), first, "the focus is the first target")
	end },

	{ name = "03-attack", wait = 20, act = function()
		lf.player.ready_weapon(true)
		lf.test.assert(lf.target.start_attack(), "auto-attack on")
	end, each = function()
		face_target()
	end, check = function()
		lf.target.stop_attack()
	end },

	{ name = "04-cleared", wait = 20, act = function()
		lf.test.assert(lf.target.clear(), "the target cleared")
	end, check = function()
		lf.test.assert_eq(lf.target.describe(), "", "no target")
		lf.test.assert(lf.target.describe("focus") ~= "", "the focus stays")
	end }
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
		if step.each then
			step.each()
		end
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
