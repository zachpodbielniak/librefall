-- m23-deaths.lua - one dramatic fall, then the corpse (M23, U23.2)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window`.  God mode, dramatic deaths and both blood
-- options.  An imp is spawned above the player, struck, and pushed.
-- The first shot is the body still alive; the second is the corpse
-- after it has landed.  Screenshots are not committed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 600

lf.config_set("world.time-scale", 0)
lf.config_set("debug.god-mode", true)
lf.config_set("combat.dramatic-deaths", true)
lf.config_set("video.blood-decals", true)
lf.config_set("video.blood-fall", true)

local imp = nil

local steps = {
	{ name = "01-falling", wait = 1, act = function()
		local player = lf.entity.player()
		imp = lf.entity.spawn(1,
			lf.entity.x(player) + 1.5,
			lf.entity.y(player) + 3,
			lf.entity.z(player))
		lf.test.assert(imp ~= nil, "an imp spawned above the player")
		lf.entity.damage(imp, 99999)
		lf.entity.knockback(imp, 6, 1, 0, 0)
		lf.test.assert(not lf.entity.is_dead(imp), "the killing blow has not made the corpse")
		lf.test.assert(lf.entity.health(imp) == 0, "the imp is at 0 health and still up")
	end },
	{ name = "02-corpse", wait = 1, ready = function()
		return lf.entity.is_dead(imp)
	end, check = function()
		lf.test.assert(lf.entity.is_dead(imp), "the body stopped and the corpse is there")
	end },
}

local index = 1
local phase = "act"
local frames = 0
local quiet = 0
local settled = false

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

function frame(event)
	local ok, err = pcall(advance)
	if not ok then
		lf.test.assert(false, tostring(err))
	end
end

lf.on("draw-hud", "frame")
