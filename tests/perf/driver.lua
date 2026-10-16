-- driver.lua - step driver of the perf scenes (appended after a steps table)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Each step: act() once, then after() until it returns true (or
-- WAIT_LIMIT frames), then wait frames, then a screenshot named after the
-- step unless shot = false.  Frames are drawn frames (draw-hud), so the
-- LIBREFALL_PERF_LOG averages of a held step cover what was drawn.
local WAIT_LIMIT = 4000
local SHOT_LIMIT = 600
idx = 1
phase = "act"
frames = 0

local function advance()
	idx = idx + 1
	phase = "act"
	frames = 0
	if idx > #steps then
		lf.log("PERF all steps done")
		lf.test.quit(0)
	end
end

function perf_frame(event)
	local s = steps[idx]
	if s == nil then
		return
	end
	frames = frames + 1
	if phase == "act" then
		lf.log("PERF step", s.name)
		if s.act then
			local ok, err = pcall(s.act)
			if not ok then lf.log("PERF act error", s.name, tostring(err)) end
		end
		phase = "after"
		frames = 0
	elseif phase == "after" then
		if s.after then
			local ok, r = pcall(s.after)
			if (not ok or not r) and frames <= WAIT_LIMIT then
				return
			end
			if not ok or not r then lf.log("PERF timeout", s.name) end
		end
		phase = "wait"
		frames = 0
	elseif phase == "wait" then
		if frames >= (s.wait or 10) then
			if s.shot == false then
				advance()
			else
				lf.test.screenshot(s.name .. ".png")
				phase = "shot"
				frames = 0
			end
		end
	elseif phase == "shot" then
		local ok, done = pcall(lf.test.screenshot_done)
		if (not ok) or done or frames > SHOT_LIMIT then
			advance()
		end
	end
end

lf.on("draw-hud", "perf_frame")
