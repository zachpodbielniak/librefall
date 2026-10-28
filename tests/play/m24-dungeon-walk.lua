-- m24-dungeon-walk.lua - the agent walks real dungeons: to every corner of the start's part and out (M24)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org).
-- The brain's player walks dungeons through lf.agent (follow-waypoint,
-- walk-to, exit); this is its walker on the navigation mesh
-- (ai.navigation navmesh, the brain's runs' option) in Privateer's Hold
-- and The Jubanxia Cavern (docs/mods/agent.org, "Walking a dungeon"):
--
-- 1. The foes are killed (god mode) where they stand; their bodies and
--    the floor beside every action door are the targets.  Only targets
--    in the start's region of the mesh count (lf.nav.region): the rest
--    of these dungeons lies behind a lift or the border blocks' gaps.
-- 2. Each target is walked to from the start (lf.agent.go_to, 1 m,
--    180 s), every n-th of them up to WALKS: doors on the way are
--    opened before the walker reaches them, a lesser lock is picked or
--    bashed (the one beside The Jubanxia Cavern's entrance), corners are
--    turned once the next one is in the capsule's sight.  At most one
--    walk a dungeon may fail (Privateer's Hold's long stair: its side's
--    45 degree stringer is floor to the mesh, not to the motor).
-- 3. From the farthest point reached, lf.agent.exit() walks out of the
--    dungeon through its exit door.
-- Quits 0 when both dungeons were walked and left.

local WALKS = 12
local DUNGEONS = { "Privateer's Hold", "The Jubanxia Cavern" }

lf.config_set("debug.god-mode", true)
lf.config_set("ai.navigation", "navmesh")

local function flat(a, b)
	return math.sqrt((a.x - b.x) ^ 2 + (a.z - b.z) ^ 2)
end

-- the targets of the start's region: bodies, then the floor beside doors
local function targets_of(region)
	local list = {}

	for i = 0, lf.entity.count() - 1 do
		local id = lf.entity.id(i)
		if id ~= lf.entity.player() then
			local t = { x = lf.entity.x(id), y = lf.entity.y(id), z = lf.entity.z(id) }
			if lf.nav.region(t.x, t.y, t.z) == region then
				list[#list + 1] = t
			end
		end
	end
	for i = 0, lf.world.object_count("door") - 1 do
		local id = lf.world.object_id(i, "door")
		local x, y, z = lf.world.object_x(id), lf.world.object_y(id), lf.world.object_z(id)
		for _, d in ipairs({ { 1.2, 0 }, { -1.2, 0 }, { 0, 1.2 }, { 0, -1.2 } }) do
			local p = (lf.nav.project(x + d[1], y + 0.2, z + d[2]))
			if p then
				local px, py, pz = string.match(p, "([^,]+),([^,]+),([^,]+)")
				local t = { x = tonumber(px), y = tonumber(py), z = tonumber(pz) }
				if lf.nav.region(t.x, t.y, t.z) == region then
					list[#list + 1] = t
				end
				break
			end
		end
	end
	return list
end

local function walk_dungeon(name)
	local start
	local region
	local list
	local step
	local walked = 0
	local reached = {}

	if lf.world.location() ~= name or lf.world.space() ~= "dungeon" then
		lf.test.assert(lf.world.enter_dungeon(name), "entered " .. name)
		lf.wait(2)
	end
	-- the start dungeon was baked before this script set the option
	lf.nav.rebake()
	lf.test.assert_eq(lf.nav.kind(), "navmesh", name .. ": the navigation mesh")
	start = { x = lf.player.x(), y = lf.player.y(), z = lf.player.z() }
	region = lf.nav.region(start.x, start.y, start.z)
	lf.test.assert(region ~= 0, name .. ": the start is on the mesh")

	for i = 0, lf.entity.count() - 1 do
		local id = lf.entity.id(i)
		if id ~= lf.entity.player() and not lf.entity.is_dead(id) then
			lf.entity.kill(id)
		end
	end
	lf.wait(1)

	list = targets_of(region)
	lf.test.assert(#list >= WALKS, name .. ": " .. #list .. " targets in the start's region")
	step = math.max(1, math.floor(#list / WALKS))
	lf.agent.set_timeout(180)
	for i = 1, #list, step do
		local t = list[i]
		local ok

		if walked >= WALKS then
			break
		end
		lf.player.teleport(start.x, start.y + 0.05, start.z)
		lf.wait(0.2)
		ok = lf.agent.go_to(t.x, t.y, t.z, 1.0)
		walked = walked + 1
		lf.log(string.format("walk: %s %d (%.1f,%.1f,%.1f): %s %s", name, walked, t.x, t.y, t.z,
		                     ok and "reached" or "FAILED", tostring((lf.agent.message()))))
		if ok then
			reached[#reached + 1] = t
		end
	end
	lf.log(string.format("walk: %s reached %d of %d", name, #reached, walked))
	lf.test.assert(#reached >= walked - 1, name .. ": reached " .. #reached .. " of " .. walked)

	-- out from the farthest point reached
	table.sort(reached, function(a, b) return flat(a, start) > flat(b, start) end)
	lf.player.teleport(reached[1].x, reached[1].y + 0.05, reached[1].z)
	lf.wait(0.3)
	lf.test.assert(lf.agent.exit(), name .. ": out from " .. string.format("%.0f m", flat(reached[1], start)) ..
	               " (" .. tostring((lf.agent.message())) .. ")")
	lf.test.assert_eq(lf.world.space(), "exterior", name .. ": outside")
end

lf.spawn(function()
	lf.wait(1)
	for _, name in ipairs(DUNGEONS) do
		walk_dungeon(name)
	end
	lf.test.quit(0)
end)
