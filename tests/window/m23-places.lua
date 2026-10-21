-- m23-places.lua - the U23.4 options, then one shot of the start (M23)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window`.  Turns the airship, air traffic, sit and
-- chalk options on and photographs the opening.  There is no script
-- API to buy a ship, place a seat or drop a chalk mark, so this shot
-- does not show a deck, a seated player or a mark.  Those are
-- tests/test-airship.c, tests/test-seat.c and tests/test-chalk.c.
-- Screenshots are not committed.

local SHOT_LIMIT = 600

lf.config_set("travel.airships", true)
lf.config_set("travel.air-traffic", true)
lf.config_set("rest.sit", true)
lf.config_set("items.chalk", true)

local steps = {
	{ name = "01-start", wait = 1 },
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
