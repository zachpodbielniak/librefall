-- gaps-poses.lua - the G10 gaps pass's photo poses on the Morrowind body
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  Needs your
-- Morrowind install (morrowind.bodies); without one it checks the game
-- stayed classic and ends.  Daggerfall at noon, the clock still, god
-- mode, photo mode's free camera three metres off the player's side.  One PNG per pose
-- of the photo panel's Pose row (lf_mw_body_pose_apply()):
--   01-stand   the idle
--   02-bow     bent from the waist, the arms hanging
--   03-sit     on the ground, the legs out, the hands behind
--   04-cheer   both arms up
--   05-slump   the back rounded, the head hung
--   06-wave    the right hand raised
--   07-lean    at ease, leaning back, the hands behind the back
-- Photo mode freezes the simulation, so the script advances from
-- draw-hud, which fires once per drawn frame.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("morrowind.bodies", true)

local POSES = { "Standing", "Bow", "Sitting", "Cheer", "Slump", "Wave", "At ease" }
local settle = 0
local classic = false

local steps = {
	{ name = "01-stand", wait = 60, act = function()
		lf.world.advance_to_hour(12)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
	end, ready = function()
		if lf.world.space() ~= "exterior" then
			return false
		end
		settle = settle + 1
		if settle == 120 then
			if lf.morrowind.error() ~= nil then
				lf.log("Morrowind layer off:", lf.morrowind.error())
				classic = true
				return true
			end
			lf.test.assert(lf.photo.enter(), "photo mode")
			-- the free camera three metres off the player's side, at chest height, looking at him
			local x, y, z = lf.player.x(), lf.player.y(), lf.player.z()
			local yaw = math.rad(lf.player.yaw() + 90)
			local cx, cz = x + math.sin(yaw) * 3.0, z + math.cos(yaw) * 3.0
			lf.test.assert(lf.photo.camera(cx, y + 1.1, cz, math.deg((math.atan2 or math.atan)(x - cx, z - cz)), 0),
			               "the camera beside the player")
		end
		return settle > 150
	end, check = function()
		if classic then
			lf.test.assert(not lf.morrowind.active(false), "no body without an install")
			lf.test.quit(0)
		end
		lf.test.assert(lf.morrowind.active(false), "the third-person body exists")
	end },
}

for i = 2, #POSES do
	local label = POSES[i]
	local names = { "02-bow", "03-sit", "04-cheer", "05-slump", "06-wave", "07-lean" }
	steps[#steps + 1] = { name = names[i - 1], wait = 20, act = function()
		lf.test.assert(lf.photo.step("pose", 1), "the next pose")
		lf.test.assert_eq(lf.photo.value("pose"), label, "the pose " .. label)
	end }
end

local index = 1
local phase = "act"
local frames = 0
local quiet = 0

local function settle_boxes()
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
		settled = settle_boxes()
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
				lf.photo.exit()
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
