-- m13-law.lua - the law page and a guard's challenge (M13, U13.8)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- window-start: --new-game --quick-start -s law.enabled=true -s law.services-anywhere=true
--
-- Run by `make test-window` (tests/window/README.org).  The script gives
-- the quick-start character a bounty where it stands and a banishment
-- from another region, then photographs, one PNG per step:
--   01-law-page      the law page: the region (here), its laws and
--                    fines, the bounty, the other region's banishment
--                    and its pardon price, the services (anywhere)
--   02-penance       after the Deed button (eight hours of work at the
--                    temple): the status line, the bounty halved
--   03-challenge     a guard's challenge: the pay / come quietly /
--                    resist box over the view
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)

local steps = {
	{ name = "01-law-page", wait = 10, act = function()
		lf.law.add_bounty(400, "theft")
		lf.law.banish(12, 2)
		lf.test.assert(lf.law.bounty() == 400, "the bounty")
		lf.test.assert(lf.law.open(), "the law page")
	end, check = function()
		lf.test.assert(lf.ui.is_open("law"), "the law page is open")
		lf.test.assert(string.find(lf.law.lines(), "Bounty: 400 gold", 1, true) ~= nil, "the bounty line")
	end },

	{ name = "02-penance", wait = 10, act = function()
		lf.test.assert(lf.ui.click("LawWindowDeed"), "the Deed button")
	end, check = function()
		lf.test.assert(lf.law.bounty() == 200, "the bounty halved")
	end },

	{ name = "03-challenge", wait = 10, act = function()
		lf.ui.close("law")
		lf.test.assert(lf.law.challenge(), "the guard stops the player")
	end, check = function()
		lf.test.assert(lf.ui.is_open("message-box"), "the challenge box")
		-- the quick start's character cannot pay: the box offers come
		-- quietly and resist; resisting is a witnessed conspiracy
		lf.test.assert(lf.law.answer("resist"), "resisted")
		lf.test.assert(lf.crime.current() == "criminal-conspiracy", "the watch comes")
	end },
}

local index = 1
local phase = "act"
local frames = 0

-- the quick start's message boxes: close them until none came for a second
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
