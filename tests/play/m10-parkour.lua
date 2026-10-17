-- m10-parkour.lua - M10 (U10.4) exit: climb a Daggerfall city wall and
-- cross three roofs, headless, on real data
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- The quick-start character, trained to Climbing and Jumping 100
-- (lf.test.set_skill) with parkour on (lf.parkour.set_enabled), goes to
-- Daggerfall and:
--
--   1. finds the city wall's outer face (level rays meeting a face as far
--      away at the knee as 6 up), squares up to it and holds Forward: the
--      free climb takes the 8 m wall, the steep coping at its top is held
--      (a hang) and clambered over onto the wall walk;
--   2. crosses the walk to its inner parapet and climbs over it into a
--      hang on its town side (lf.parkour.mantle_now: over a parapet into
--      a hang), then down the face (Back) to the ground inside the city;
--   3. finds the town's gently pitched roofs (down rays: a run 3 to 6.5
--      over the ground whose profile across X walks) and crosses the
--      three nearest one after another: up the building's end wall (the
--      free climb; under an eave the climber swings out into a hang under
--      its edge and climbs up onto the roof), over the ridge to the far
--      eave and off it (a drop of 3 never hurts).  The first roof is
--      reached along its street, the others from the open strip inside
--      the wall.
--
-- Every step asserts what the motor did; the run quits 0 on the ground
-- past the third roof (about 4700 ticks).  See docs/physics/parkour.org.

local WAIT = 3000         -- ticks a step (or a leg of a walk) may take

local state = "start"
local since = 0
local ground_y = nil
local wall = nil          -- the outer face: { x, z, yaw }
local walk_y = nil
local roofs = {}          -- { x, z0, z1 } along +Z
local roof = 0            -- the roof being crossed (1-based)
local top_y = nil
local route = {}
local leg = 1
local seen = {}

local function log(text)
	lf.log(text)
end

local function enter(next_state)
	log(string.format("step %s -> %s at %.2f %.2f %.2f (%s)", state, next_state, lf.player.x(),
	    lf.player.y(), lf.player.z(), lf.parkour.state()))
	state = next_state
	since = 0
end

local function ray(x, y, z, dx, dy, dz, max)
	return lf.parkour.ray(x, y, z, dx, dy, dz, max)
end

-- the surface under (x, z), looking down from y; nil for none within 60
local function floor_at(x, y, z)
	local d = ray(x, y, z, 0, -1, 0, 60)
	if d < 0 then
		return nil
	end
	return y - d
end

-- the roof across X at z: its west and east eaves and highest point, nil
-- unless every step of it is gentle enough to walk (under ~37 degrees)
local function roof_profile(xc, z)
	local west, east, prev, top = nil, nil, nil, 0
	for x = xc - 15, xc + 15, 0.5 do
		local f = floor_at(x, ground_y + 40, z)
		local h = f and (f - ground_y) or 0
		if h > 2.5 then
			if west == nil then
				west = x
			elseif prev ~= nil and math.abs(h - prev) > 0.38 then
				return nil
			end
			east = x
			top = math.max(top, h)
			prev = h
		elseif west ~= nil and x > xc then
			break
		else
			west, east, prev, top = nil, nil, nil, 0
		end
	end
	if west == nil or east - west < 4 or top > 7 then
		return nil
	end
	return { west = west, east = east, top = top }
end

-- the gentle roofs along the street x = x0 (runs of 3 to 6.5 over the
-- ground at least 6 long whose middle profile across X walks), along +Z
local function find_roofs(x0, z_from, z_to)
	local found = {}
	local start = nil
	for z = z_from, z_to, 0.5 do
		local f = floor_at(x0, ground_y + 40, z)
		local h = f and (f - ground_y) or 0
		if h > 3.0 and h < 6.5 then
			if start == nil then
				start = z
			end
		else
			if start ~= nil and z - start >= 6 then
				local zm = (start + z - 0.5) / 2
				local profile = roof_profile(x0, zm)
				if profile ~= nil then
					found[#found + 1] = { x = x0, z0 = start, z1 = z - 0.5, zm = zm,
					                      west = profile.west, east = profile.east }
				end
			end
			start = nil
		end
	end
	return found
end

lf.on("post-update", "tick")

function tick(ev)
	since = since + 1
	lf.test.assert(since < WAIT, "step " .. state .. " in time")
	seen[lf.parkour.state()] = true

	if state == "start" then
		lf.test.assert_eq(lf.test.set_skill("climbing", 100), 100, "Climbing 100")
		lf.test.assert_eq(lf.test.set_skill("jumping", 100), 100, "Jumping 100")
		lf.test.assert(lf.parkour.set_enabled(true) and lf.parkour.enabled(), "parkour on")
		lf.world.teleport_to("Daggerfall", "Daggerfall")
		enter("stream")

	elseif state == "stream" then
		-- the blocks stream in over the following ticks
		if since < 300 then
			return
		end
		lf.test.assert_eq(lf.world.location(), "Daggerfall", "beside Daggerfall")
		local x, y, z = lf.player.x(), lf.player.y(), lf.player.z()
		ground_y = y
		local best = nil
		for a = 0, 355, 5 do
			local r = math.rad(a)
			local dx, dz = math.sin(r), math.cos(r)
			local d1 = ray(x, y + 0.5, z, dx, 0, dz, 60)
			local d6 = ray(x, y + 6, z, dx, 0, dz, 60)
			if d1 > 0 and d6 > 0 and math.abs(d1 - d6) < 0.05 and (best == nil or d1 < best.d) then
				best = { d = d1, dx = dx, dz = dz, yaw = a }
			end
		end
		lf.test.assert(best ~= nil, "the city wall in sight")
		wall = { x = x + best.dx * (best.d - 1.5), z = z + best.dz * (best.d - 1.5), yaw = best.yaw }
		lf.player.teleport(wall.x, y + 0.5, wall.z)
		lf.player.look(wall.yaw, 0)
		enter("approach")

	elseif state == "approach" then
		if since < 30 then
			return
		end
		-- square to the face: the yaw of the nearest point is its normal
		local x, y, z = lf.player.x(), lf.player.y(), lf.player.z()
		local near = nil
		for a = wall.yaw - 40, wall.yaw + 40, 1 do
			local r = math.rad(a)
			local d = ray(x, y + 0.5, z, math.sin(r), 0, math.cos(r), 10)
			if d > 0 and (near == nil or d < near.d) then
				near = { d = d, yaw = a % 360 }
			end
		end
		wall.yaw = near.yaw
		log(string.format("the wall's face %.2f away at yaw %d", near.d, wall.yaw))
		lf.player.look(wall.yaw, 0)
		lf.player.move(1, 0)
		enter("climb-wall")

	elseif state == "climb-wall" then
		-- the free climb, the coping held, then over it onto the walk
		if lf.parkour.state() == "none" and since == 60 then
			lf.test.assert_eq(lf.parkour.sense(), "no-lip", "at the wall: a sheer face too high to reach")
		end
		if lf.parkour.state() == "hang" then
			lf.test.assert(lf.parkour.holding(), "holding the coping")
		end
		if lf.parkour.state() == "none" and seen["clamber"] and lf.player.grounded() then
			walk_y = lf.player.y()
			lf.player.stop()
			lf.test.assert(seen["climb"], "the wall was free-climbed")
			lf.test.assert(seen["hang"], "the coping was held")
			lf.test.assert(walk_y - ground_y > 5, "up on the wall walk")
			log(string.format("on the wall walk %.2f over the ground", walk_y - ground_y))
			enter("on-walk")
		end

	elseif state == "on-walk" then
		-- across the walk to its inner parapet (the city side)
		local x, y, z = lf.player.x(), lf.player.y(), lf.player.z()
		local r = math.rad(wall.yaw)
		local fx, fz = math.sin(r), math.cos(r)
		local inner = ray(x, y + 0.3, z, fx, 0, fz, 20)
		lf.test.assert(inner > 2, "the walk's inner parapet across it")
		lf.player.walk_to(x + fx * (inner - 0.6), z + fz * (inner - 0.6), 0.15)
		enter("to-inner-edge")

	elseif state == "to-inner-edge" then
		if lf.player.walking() then
			return
		end
		lf.player.stop()
		lf.player.look(wall.yaw, 0)
		enter("over-parapet")

	elseif state == "over-parapet" then
		if since < 5 then
			return
		end
		if lf.parkour.state() == "none" then
			-- over the parapet and down into a hang on its town side
			lf.test.assert_eq(lf.parkour.sense(), "lip", "the inner parapet's top")
			lf.test.assert(lf.parkour.ledge_height() > 1 and not lf.parkour.ledge_stand(), "a parapet to climb over")
			lf.test.assert(lf.parkour.mantle_now(), "over the inner parapet")
			return
		end
		if lf.parkour.state() == "hang" then
			lf.test.assert(seen["clamber"] and seen["lower"], "over the parapet and lowered into a hang")
			-- down the face from the hang
			lf.player.move(-1, 0)
			enter("down-wall")
		end

	elseif state == "down-wall" then
		if lf.parkour.state() == "none" and lf.player.grounded() then
			lf.player.stop()
			lf.test.assert(math.abs(lf.player.y() - ground_y) < 1.5, "down inside the city")
			-- the gentle roofs around: every street line, one entry a building
			local all = {}
			local px, pz = lf.player.x(), lf.player.z()
			for dx = -160, -10, 1.5 do
				for _, r in ipairs(find_roofs(px + dx, pz - 200, pz + 200)) do
					local same = false
					for _, o in ipairs(all) do
						if math.abs(o.zm - r.zm) < 3 and math.abs(o.west - r.west) < 1.5 then
							same = true
						end
					end
					if not same then
						all[#all + 1] = r
					end
				end
			end
			lf.test.assert(#all >= 3, "three gentle roofs in town")
			-- the three nearest, crossed nearest first
			table.sort(all, function(a, b)
				return (a.west - px) ^ 2 + (a.zm - pz) ^ 2 < (b.west - px) ^ 2 + (b.zm - pz) ^ 2
			end)
			for i = 1, 3 do
				roofs[i] = all[i]
				log(string.format("roof %d: x %.1f .. %.1f, z %.1f", i, all[i].west, all[i].east, all[i].zm))
			end
			roof = 1
			enter("plan-roof")
		end

	elseif state == "plan-roof" then
		-- the way to the roof's end wall: the first roof from the west
		-- (the street it lies on), the others from the open strip inside
		-- the city wall (east); round the last building's end first
		local r = roofs[roof]
		local strip = 712
		route = {}
		if roof == 1 then
			r.dir = 1
			route[#route + 1] = { x = r.west - 2.0, z = r.zm }
		else
			local last = roofs[roof - 1]
			r.dir = -1
			if last.dir < 0 then
				-- off the last roof on its west side: round its south end to the strip
				route[#route + 1] = { x = last.west - 2.0, z = last.z1 + 2.5 }
				route[#route + 1] = { x = strip, z = last.z1 + 2.5 }
			else
				route[#route + 1] = { x = strip, z = lf.player.z() }
			end
			route[#route + 1] = { x = strip, z = r.zm }
			route[#route + 1] = { x = r.east + 2.0, z = r.zm }
		end
		log(string.format("roof %d: x %.2f .. %.2f at z %.1f, crossed %s", roof, r.west, r.east, r.zm,
		    r.dir > 0 and "eastwards" or "westwards"))
		leg = 1
		lf.player.walk_to(route[1].x, route[1].z, 0.3)
		lf.player.run(true)
		enter("to-roof")

	elseif state == "to-roof" then
		if lf.player.walking() then
			return
		end
		if leg < #route then
			leg = leg + 1
			since = 0
			log(string.format("  leg %d to %.1f %.1f", leg, route[leg].x, route[leg].z))
			lf.player.walk_to(route[leg].x, route[leg].z, 0.3)
			return
		end
		-- square to the roof's end wall, then up it
		lf.player.run(false)
		lf.player.look(roofs[roof].dir > 0 and 90 or 270, 0)
		lf.player.move(1, 0)
		enter("up-roof")

	elseif state == "up-roof" then
		if lf.parkour.state() == "hang" then
			-- held under the eave: Forward climbs up
			lf.player.move(1, 0)
		end
		if lf.parkour.state() == "none" and lf.player.grounded() and lf.player.y() > ground_y + 2.5 then
			top_y = lf.player.y()
			log(string.format("on roof %d, %.2f over the ground", roof, top_y - ground_y))
			lf.player.move(1, 0)
			enter("across")
		end

	elseif state == "across" then
		-- over the roof's ridge to its east eave, and off it (a 3 m drop never hurts)
		local x, y, z = lf.player.x(), lf.player.y(), lf.player.z()
		if lf.player.grounded() then
			lf.test.assert(y > ground_y + 2.5 or x > roofs[roof].east or x < roofs[roof].west, "still on roof " .. roof)
			top_y = math.max(top_y, y)
		end
		local r = roofs[roof]
		if (r.dir > 0 and x > r.east + 0.5) or (r.dir < 0 and x < r.west - 0.5) then
			lf.test.assert(top_y > ground_y + 3.5, "over roof " .. roof .. "'s ridge")
			enter("drop")
		end

	elseif state == "drop" then
		if lf.parkour.state() == "none" and lf.player.grounded() and lf.player.y() < ground_y + 1.5 then
			lf.player.stop()
			log(string.format("crossed roof %d", roof))
			if roof == 3 then
				lf.test.assert(seen["lower"], "climbed down off the wall")
				lf.test.quit(0)
				return
			end
			roof = roof + 1
			enter("plan-roof")
		end
	end
end
