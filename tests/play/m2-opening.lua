-- m2-opening.lua - milestone 2 end to end: walk the opening
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` (see tests/play/README.org) as
--   librefall --no-window --no-yaml-config --no-c-config --no-mods \
--             --new-game --seed 1 --fixed-dt 0.0166 --frames N \
--             --script tests/play/m2-opening.lua
--
-- The default new game (start.in-dungeon=true, start cell 109,158) puts
-- the quick-start character inside Privateer's Hold.  The script then
--   1. checks the start: dungeon space, map pixel 109,158, the player
--      standing still near the start marker after a second of ticks;
--   2. stands next to the dungeon's exit door and activates it through
--      the real ray cast: the player is outside at map pixel 109,158;
--   3. teleports to the city of Daggerfall at noon, waits for its blocks
--      to stream in and activates the door of its first building the
--      building directory leaves unlocked (M6): interior;
--   4. activates the interior's exit door: back outside;
-- and quits 0.  Every check is an lf.test assertion: the first failure
-- ends the run with status 1, a step that never finishes fails on its
-- wait limit, and running out of frames fails with status 6.

-- ticks a step may wait for something to load (30 s at 60 Hz)
local WAIT_LIMIT = 1800
-- ticks the player stands at the start before the position is checked
local SETTLE_TICKS = 60
-- how far (engine units, 40 Daggerfall units each) the player may have
-- moved from the start marker while settling
local START_TOLERANCE = 1.0

-- the building door nearest the player (so in the city the player stands
-- in, not a neighbouring pixel's location) whose building the directory
-- leaves unlocked (M6: lf.society.building_locked), nil when none
local function unlocked_door()
	local best = nil
	local best_distance = nil
	local i = 0
	while true do
		local door = lf.world.building_door(i)
		if door == nil then
			return best
		end
		local dx = lf.world.object_x(door) - lf.player.x()
		local dz = lf.world.object_z(door) - lf.player.z()
		local distance = dx * dx + dz * dz
		if best_distance == nil or distance < best_distance then
			local bx, by, record = string.match(lf.world.object_building(door), "^(%d+),(%d+),(%d+),")
			local key = tonumber(bx) * 65536 + tonumber(by) * 256 + tonumber(record)
			local ok, locked = pcall(lf.society.building_locked, key)
			if ok and not locked then
				best = door
				best_distance = distance
			end
		end
		i = i + 1
	end
end

lf.test.watch("space-changed")
lf.test.watch("dungeon-exit")
lf.test.watch("interior-enter")
lf.test.watch("interior-exit")

-- --- the start, checked at the top level (right after world-ready) ---

lf.test.assert_eq(lf.world.space(), "dungeon", "a new game starts inside the dungeon")
lf.test.assert_eq(lf.world.location(), "Privateer's Hold", "the start location")
lf.test.assert_eq(lf.world.map_x(), 109, "start map pixel x")
lf.test.assert_eq(lf.world.map_y(), 158, "start map pixel y")
lf.test.assert(lf.player.name() ~= nil, "a quick-start character exists")

local start_x = lf.player.x()
local start_z = lf.player.z()

-- --- the state machine, one step per post-update tick ---

local state = "settle"
local since = lf.test.ticks()

local function enter(next_state)
	lf.log("step", state, "->", next_state, "at tick", lf.test.ticks())
	state = next_state
	since = lf.test.ticks()
end

local function waited()
	return lf.test.ticks() - since
end

-- stands next to a door and activates it like a player would
local function use_door(door, expected, what)
	lf.test.assert(door ~= nil, what .. ": door found")
	lf.player.approach(door)
	lf.test.assert_eq(lf.player.activate(), expected, what)
end

local function near_pixel(x, y)
	return math.abs(lf.world.map_x() - x) <= 1 and math.abs(lf.world.map_y() - y) <= 1
end

function tick(event)
	if state == "settle" then
		-- gravity and the floor settle the player at the start marker
		if waited() < SETTLE_TICKS then
			return
		end
		local dx = lf.player.x() - start_x
		local dz = lf.player.z() - start_z
		lf.test.assert(math.sqrt(dx * dx + dz * dz) <= START_TOLERANCE,
		               "the player stays at the start marker")
		lf.test.assert(lf.player.grounded(), "the player stands on the dungeon floor")
		lf.test.assert_eq(lf.world.space(), "dungeon", "still inside")
		use_door(lf.world.nearest("static-door"), "exited", "the dungeon exit door")
		enter("outside")

	elseif state == "outside" then
		lf.test.assert_eq(lf.world.space(), "exterior", "out of the dungeon")
		lf.test.assert(near_pixel(109, 158), "outside Privateer's Hold (map pixel 109,158)")
		lf.test.assert_eq(lf.test.count("dungeon-exit"), 1, "one dungeon-exit")
		-- by day: since M6 the building directory locks doors by the
		-- buildings' opening hours and residences' rules
		lf.world.advance_to_hour(12)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
		lf.test.assert_eq(lf.world.location(), "Daggerfall", "teleported to the city")
		enter("find-door")

	elseif state == "find-door" then
		-- the city's blocks stream in over the next ticks
		if lf.world.building_door(0) == nil then
			lf.test.assert(waited() < WAIT_LIMIT, "a building door of Daggerfall streams in")
			return
		end
		local door = unlocked_door()
		lf.test.assert(door ~= nil, "an unlocked building of Daggerfall")
		use_door(door, "entered-building", "the door of Daggerfall's first open building")
		enter("inside")

	elseif state == "inside" then
		lf.test.assert_eq(lf.world.space(), "interior", "inside the building")
		lf.test.assert_eq(lf.test.count("interior-enter"), 1, "one interior-enter")
		use_door(lf.world.nearest("static-door"), "exited", "the interior's exit door")
		enter("back-out")

	elseif state == "back-out" then
		lf.test.assert_eq(lf.world.space(), "exterior", "back outside")
		lf.test.assert_eq(lf.test.count("interior-exit"), 1, "one interior-exit")
		lf.test.assert_eq(lf.world.location(), "Daggerfall", "in front of the building")
		lf.log("hooks:", lf.test.log())
		lf.test.quit(0)
	end
end

lf.on("post-update", "tick")
