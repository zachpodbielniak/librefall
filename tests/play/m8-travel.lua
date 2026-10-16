-- m8-travel.lua - the M8 travel lane: fast travel and weather, headless
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Written by the travel lane (docs/design/lane-requests/travel.org),
-- added by the M6 contract once the session owns the travel and the
-- weather.  The quick start in Privateer's Hold: travel is refused
-- inside; the script teleports out to Daggerfall, travels to Wayrest
-- (the hook fires, the clock moves days, the player arrives at
-- Wayrest's pixel), lets a tick roll the new day's weathers, forces
-- another weather on the pixel's climate slot (applied at the next tick
-- with weather-changed) and quits 0.

local WAIT_LIMIT = 600

lf.test.watch("travel-request")
lf.test.watch("weather-changed")

local state = "start"
local since = lf.test.ticks()
local forced = nil

local function enter(next_state)
	state = next_state
	since = lf.test.ticks()
end

function tick(ev)
	lf.test.assert(lf.test.ticks() - since < WAIT_LIMIT, "step " .. state .. " in time")
	if state == "start" then
		lf.test.assert(lf.weather.current() ~= nil, "a weather")
		lf.test.assert(not lf.travel.can_travel(), "no travel from inside the Hold")
		lf.world.teleport_to("Daggerfall", "Daggerfall")
		enter("outside")
	elseif state == "outside" then
		lf.test.assert(lf.travel.can_travel(), "travel from Daggerfall")
		local days = lf.travel.days(859, 244)
		lf.test.assert(days >= 3 and days <= 40, "Wayrest is days away")
		lf.travel.owns_ship(true)
		lf.test.assert_eq(lf.travel.go_to("Wayrest", "Wayrest"), false, "no ambush")
		lf.test.assert_eq(lf.travel.x(), 859, "at Wayrest's pixel (x)")
		lf.test.assert_eq(lf.travel.y(), 244, "at Wayrest's pixel (y)")
		lf.test.assert_eq(lf.test.count("travel-request"), 1, "travel-request fired once")
		lf.test.assert_eq(lf.world.location(), "Wayrest", "beside Wayrest")
		enter("arrived")
	elseif state == "arrived" then
		-- the tick after the trip rolled the new day's weathers
		local wet = lf.weather.current() == "rain" and "snow" or "rain"
		lf.weather.set_slot(lf.weather.climate(), wet)
		forced = wet
		enter("weather")
	elseif state == "weather" then
		if lf.weather.current() ~= forced then
			return
		end
		lf.test.assert(lf.test.count("weather-changed") >= 1, "weather-changed fired")
		lf.test.quit(0)
	end
end

lf.on("post-update", "tick")
