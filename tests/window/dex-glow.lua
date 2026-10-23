-- dex-glow.lua - an enemy pack's emission maps: the glow where the map
-- says, the rest of the sprite lit like any other (enemy-expansion parity)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start
-- in Privateer's Hold, god mode, the clock still at night.  With
-- Daggerfall Enemy Expansion on (foes.expansion) a will-o'-wisp (283,
-- archive 1610) and a hell hound (264, archive 1614), whose frames carry
-- _Emission maps, stand in front of the player.  One PNG per step:
--   01-glow          both, five paces off, in the dark of the hold: the
--                    glow layer over the lit sprite
--   02-glow-near     the same, the player a pace nearer
-- The pack loads from assets.dir, which the harness's fresh XDG
-- directories hide, and foes.expansion is off there: run it by hand with
-- --assets-dir, without --no-mods and with -s foes.expansion=true to see
-- them (docs/entity/enemy-expansion.org, "Sprites"); under
-- `make test-window` the script logs that it was skipped and quits 0.
-- Windows hold the simulation, so the script advances from draw-hud.

local SHOT_LIMIT = 600
local WISP = 283
local HOUND = 264

lf.config_set("world.time-scale", 0)
lf.config_set("debug.god-mode", true)

local wisp = nil
local hound = nil

-- the player's look as a direction on the ground (yaw: atan2(dx, dz))
local function ahead(distance, side)
	local yaw = math.rad(lf.player.yaw())
	local fx = math.sin(yaw)
	local fz = math.cos(yaw)
	local player = lf.entity.player()
	return lf.entity.x(player) + fx * distance + fz * side,
		lf.entity.y(player),
		lf.entity.z(player) + fz * distance - fx * side
end

-- spawns @mobile @distance ahead, @side to the side; nil when the
-- catalog has no such enemy (the pack is not on)
local function spawn_ahead(mobile, distance, side)
	local x, y, z = ahead(distance, side)
	local ok, id = pcall(lf.entity.spawn, mobile, x, y, z)
	if not ok then
		lf.log("dex-glow: no enemy", mobile, tostring(id))
		return nil
	end
	return id
end

local function sprite_archive(id)
	local text = lf.entity.sprite(id)
	if text == nil then
		return nil
	end
	return tonumber(string.match(text, "^[^,]*,([^,]*),"))
end

local steps = {
	{ name = "01-glow", wait = 3, act = function()
		lf.world.advance_to_hour(23)
		lf.player.look(lf.player.yaw(), -4)
		wisp = spawn_ahead(WISP, 5.0, -1.0)
		hound = spawn_ahead(HOUND, 5.0, 1.0)
		lf.test.assert(wisp ~= nil and hound ~= nil, "the wisp and the hound stand ahead")
	end, check = function()
		lf.test.assert(sprite_archive(wisp) == 1610, "the wisp draws archive 1610")
		lf.test.assert(sprite_archive(hound) == 1614, "the hound draws archive 1614")
		lf.log("dex-glow: wisp", lf.entity.sprite(wisp), "hound", lf.entity.sprite(hound),
			"hour", lf.world.hour())
	end },
	{ name = "02-glow-near", wait = 3, act = function()
		local x, y, z = ahead(1.5, 0)
		lf.player.teleport(x, y, z)
	end },
}

local index = 1
local phase = "act"
local frames = 0
local quiet = 0
local settled = false
local done = false

-- the quick start's message boxes: closed until none came for a second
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

-- the pack is on: the option (the spawn then needs the pack's enemies)
local function pack_on()
	return lf.config_get("foes.expansion") == "true"
end

local function advance()
	if done then
		return
	end
	if not settled then
		settled = settle()
		if settled and not pack_on() then
			lf.log("dex-glow: skipped, the enemy expansion is off or not installed")
			done = true
			lf.test.quit(0)
		end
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
				done = true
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
