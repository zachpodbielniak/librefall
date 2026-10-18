-- m10-ride.lua - ride from Daggerfall to Wayrest on the autopilot at x100 (M10 exit)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org).
-- The roadmap's M10 exit check for U10.2: the road network is built (or
-- read from the cache) from the player's own MAPS.BSA and WOODS.WLD and
-- painted into the terrain; the player, teleported out to Daggerfall,
-- rides a real-time journey to Wayrest along the roads at x100.  Every
-- stop on the way (a place, a foe, a camp ambush) is answered by going
-- on (god mode keeps the rider alive and whole).  On arrival the clock
-- must have moved by exactly the journey's own game seconds - the
-- seconds on the move (x100 on the road, x60 off it, the session's own
-- ticks included) plus the nights at inns and in camp - and the
-- seconds on the move must be what the distance takes at the horse's
-- pace: a hundredth of the real seconds of a ride at normal speed.

local WAIT_LIMIT = 200000

lf.config_set("debug.god-mode", true)
lf.config_set("travel.roads", true)
lf.test.watch("travel-started")
lf.test.watch("travel-stopped")

local state = "start"
local since = lf.test.ticks()
local clock0 = nil
local stops = {}
local rate_seen = 0

local function enter(next_state)
	state = next_state
	since = lf.test.ticks()
end

function tick(ev)
	lf.test.assert(lf.test.ticks() - since < WAIT_LIMIT, "step " .. state .. " in time")
	if state == "start" then
		lf.world.teleport_to("Daggerfall", "Daggerfall")
		enter("outside")
	elseif state == "outside" then
		lf.test.assert(lf.travel.can_travel(), "travel from Daggerfall")
		lf.test.assert(lf.roads.build(), "the road network")
		lf.test.assert(lf.roads.painted(), "the roads are painted into the terrain")
		lf.test.assert(lf.roads.kind(lf.travel.x(), lf.travel.y()) ~= "none", "a road at Daggerfall")
		local route = lf.roads.route(lf.travel.x(), lf.travel.y(), 859, 244)
		lf.test.assert(route ~= nil, "a route to Wayrest")
		lf.log("route: " .. route)
		clock0 = lf.travel.clock()
		local ok = lf.travel.realtime_to("Wayrest", "ride")
		lf.test.assert(ok == true, "set out: " .. tostring(ok))
		lf.test.assert(lf.travel.journey() == "travelling", "travelling")
		enter("riding")
	elseif state == "riding" then
		local j = lf.travel.journey()
		if j == "travelling" then
			if lf.travel.rate() > rate_seen then
				rate_seen = lf.travel.rate()
			end
			return
		end
		if j == "stopped" then
			local why = lf.travel.stopped_by()
			stops[why] = (stops[why] or 0) + 1
			lf.test.assert(why == "place" or why == "encounter" or why == "ambush",
			               "a stop on the way: " .. why)
			local ok = lf.travel.resume()
			lf.test.assert(ok == true, "go on after " .. why .. ": " .. tostring(ok))
			return
		end
		lf.test.assert(j == "arrived", "arrived: " .. j)
		lf.test.assert(lf.travel.stopped_by() == "arrived", "the journey ended at its destination")
		lf.test.assert(lf.travel.x() == 859 and lf.travel.y() == 244, "at Wayrest's pixel")
		lf.test.assert(lf.world.location() == "Wayrest", "beside Wayrest")
		lf.test.assert(rate_seen == 100, "x100 on the road (saw " .. rate_seen .. ")")
		local elapsed = lf.travel.clock() - clock0
		local journey = lf.travel.travelled() + lf.travel.rested()
		lf.log(string.format("ride: %.0f m, clock %+.0f s, on the move %.0f s, rested %.0f s, nights %s",
		                     lf.travel.distance(), elapsed, lf.travel.travelled(), lf.travel.rested(),
		                     lf.travel.nights()))
		for why, n in pairs(stops) do
			lf.log("  stopped " .. n .. " x " .. why)
		end
		lf.test.assert(math.abs(elapsed - journey) < 60, "the clock moved by the journey's seconds")
		-- a horse of Speed s walks (s + 375) / 39.5 m/s; the rate is 100 on
		-- the road and 60 off it, so the seconds on the move lie between
		-- distance / speed * 12 * 60 and * 100 (the world's time scale 12)
		local speed = lf.travel.speed("ride")
		local base = lf.travel.distance() / speed * 12
		lf.test.assert(lf.travel.travelled() >= base * 0.99, "not faster than x100 riding")
		lf.test.assert(lf.travel.travelled() <= base * 100 / 60 * 1.05 + 3600, "not slower than x60 riding")
		lf.test.assert(lf.test.count("travel-started") >= 1, "travel-started fired")
		lf.test.assert(lf.test.count("travel-stopped") >= 1, "travel-stopped fired")
		lf.test.quit(0)
	end
end

lf.on("post-update", "tick")
