-- sandbox.lua - the game window under --sandbox (tooling lane)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- window-start: --new-game --quick-start --sandbox -s sandbox.write-paths=.
--
-- Run by `make test-window` (tests/window/README.org).  The quick start in
-- a sandboxed game: the sandbox locks in before the window opens, so the
-- window, the GPU, the sound and the input must all still work under it.
-- The working directory (the screenshot directory) is made writable with
-- sandbox.write-paths=. so the PNGs can be written; everything else but
-- the saves and the saved variables stays read-only.  One PNG per step:
--   01-sandboxed-dungeon   Privateer's Hold drawn by the sandboxed game
--   02-after-quicksave     the same view after a quicksave into the
--                          (writable) save directory
-- Advances from draw-hud (once per drawn frame), as m3-windows.lua.

local WAIT = 90
local SHOT_LIMIT = 600

lf.test.assert(lf.mod.sandboxed(), "the game runs sandboxed")
lf.config_set("debug.god-mode", true)

local function dismiss_messages()
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end

local steps = {
	{ name = "01-sandboxed-dungeon" },
	{
		name = "02-after-quicksave",
		act = function()
			lf.test.assert(lf.save.quicksave(), "a quicksave into the save directory works")
			lf.test.assert(lf.save.exists("quicksave"), "the quicksave exists")
		end,
	},
}

local index = 1
local phase = "act"
local frames = 0

function frame()
	frames = frames + 1
	local step = steps[index]
	if step == nil then
		return
	end
	if phase == "act" then
		dismiss_messages()
		lf.log("step", step.name)
		if step.act then
			step.act()
		end
		phase = "wait"
		frames = 0
	elseif phase == "wait" then
		dismiss_messages()
		if frames >= WAIT then
			lf.test.screenshot(step.name .. ".png")
			phase = "shot"
			frames = 0
		end
	elseif phase == "shot" then
		if lf.test.screenshot_done() then
			index = index + 1
			phase = "act"
			frames = 0
			if index > #steps then
				lf.log("all", #steps, "screenshots taken")
				lf.test.quit(0)
			end
		else
			lf.test.assert(frames < SHOT_LIMIT, step.name .. ": the screenshot is written")
		end
	end
end

lf.on("draw-hud", "frame")
