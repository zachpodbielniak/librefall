-- pack-crops.lua - the classic crops in winter and summer (crops-parity)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start,
-- god mode, the clock still.  The new game starts in winter (the 4th of
-- Morning Star).  One PNG per step:
--   01-winter-crops   a field of Daggerfall's classic crops (TEXTURE.301)
--                     in winter: with DET Harvestable Crops installed each
--                     crop is the small snowy plant (TEXTURE.505 record 26)
--   02-summer-crops   the same field 161 days on, at Midyear: the crops
-- The packs load from assets.dir, which the harness's fresh XDG
-- directories hide: run it by hand with --assets-dir and without
-- --no-mods to see the pack's winter plants (docs/items/harvesting.org,
-- "Checking it in the window"); under `make test-window` no crop field
-- streams in without the packs, and the script logs that it was skipped
-- and quits 0.  Windows hold the simulation, so the script
-- advances from draw-hud.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 1200

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)

-- the nearest crop flat: x, y, z of its base, or nil
local function nearest_crop()
	local text = lf.world.nearest_flat(301)
	if text == nil then
		return nil
	end
	local x, y, z = string.match(text, "^([^,]+),([^,]+),([^,]+),")
	return tonumber(x), tonumber(y), tonumber(z)
end

-- stands the player a few metres south of the crop at (x, y, z),
-- looking north and down at it
local function face_crop(x, y, z)
	lf.player.teleport(x + 0.6, y + 0.2, z + 4.5)
	lf.player.look(180, -18)
end

-- the quick start's letters keep coming: close them
local function close_boxes()
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end

local crop_x = nil
local crop_y = nil
local crop_z = nil
local days = 0
local waited = 0
local faced = false

-- once outside and streamed in: stands at the nearest crop and holds
-- until the player is there (the teleport and the floating origin
-- settle over a few frames)
local function at_crop()
	if lf.world.space() ~= "exterior" then
		return false
	end
	waited = waited + 1
	if waited < 120 then
		return false
	end
	if not faced then
		crop_x, crop_y, crop_z = nearest_crop()
		if crop_x == nil then
			if waited > 600 then
				-- no classic crop streamed in: the packs that lay
				-- Daggerfall's fields are not installed (the harness's
				-- fresh XDG directories hide them)
				lf.log("pack-crops: skipped, no crop field around Daggerfall (asset packs not installed)")
				lf.test.quit(0)
			end
			return false
		end
		face_crop(crop_x, crop_y, crop_z)
		faced = true
		return false
	end
	local x, y, z = nearest_crop()
	local dx = x - lf.player.x()
	local dz = z - lf.player.z()
	if dx * dx + dz * dz > 49 then
		lf.log("crop", x, y, z, "player", lf.player.x(), lf.player.y(), lf.player.z(), "aimed at", crop_x, crop_z)
		-- moved (the origin shifted): face it again
		faced = false
		return false
	end
	lf.player.look(180, -18)
	return true
end

local steps = {
	{ name = "01-winter-crops", wait = 90, act = function()
		lf.world.advance_to_hour(12)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
		waited = 0
		faced = false
	end, ready = at_crop, check = function()
		lf.log("winter: crop at", crop_x, crop_y, crop_z, "player", lf.player.x(), lf.player.y(), lf.player.z())
	end },

	{ name = "02-summer-crops", wait = 90, act = function()
		days = 0
		waited = 0
		faced = false
	end, ready = function()
		-- five days a frame up to Midyear (161 days on), at noon
		if days < 161 then
			local k
			for k = 1, 5 do
				if days < 161 then
					lf.world.advance_to_hour(0)
					lf.world.advance_to_hour(12)
					days = days + 1
				end
			end
			if days >= 161 then
				-- away and back: the ground streams in again for summer
				lf.world.teleport(lf.world.map_x() + 8, lf.world.map_y())
				waited = -120
			end
			return false
		end
		if waited == -1 then
			lf.world.teleport_to("Daggerfall", "Daggerfall")
		end
		return at_crop()
	end, check = function()
		lf.log("summer: days on", days, "crop at", crop_x, crop_y, crop_z)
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
		close_boxes()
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
	if phase ~= "shot" then
		close_boxes()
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
