-- m8-guidance.lua - the quest guidance in the real opening (M8, U8.2)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org).
-- With quests.guidance exact, the opening's quests are followed by the
-- waypoint alone (lf.guidance.*), never the travel map's window:
--
-- 1. In Privateer's Hold the log lists Brisienna's letter quest
--    (_BRISIEN, tracked); the waypoint of a quest elsewhere leads out:
--    the "exit" step at the Hold's exit door, along the walk grid.
-- 2. Out through that door, then to the city of Daggerfall (the harness'
--    trip; the waypoint does not cross the Iliac Bay on foot).
-- 3. Time passes until the letter arrives and it is read: the log shows
--    "Speak with ..." Brisienna at her tavern (the Hold's "go to" is
--    done); the waypoint is the "travel" step to her town, which the
--    travel map marks.  The harness travels there (lf.travel.go_to on
--    the waypoint's label); outside, the waypoint is the "enter" step
--    at that tavern's door.
-- 4. The player walks towards the door (lf.player.walk_to, the
--    waypoint's position each second); the distance shrinks.
-- 5. In through that very door (the activation of the door the waypoint
--    named): the waypoint becomes the "target" step on Brisienna herself
--    (her NPC's position), with a distance.
-- 6. Clicking her finishes the step: her task is set and the objective
--    leaves the log; the next objectives are logged for the record.
-- Abandon is refused for the story quest; repair reports.  Quits 0.

local here = string.match(debug.getinfo(1, "S").source, "^@(.*)/[^/]*$") or "tests/play"
package.path = here .. "/../certify/?.lua;" .. package.path
local cert = require("lib.cert")

lf.config_set("quests.guidance", "exact")
lf.config_set("debug.god-mode", true)
lf.test.quest_watch()

-- x, y, z of an "x,y,z" string
local function xyz(text)
	local x, y, z = string.match(text or "", "([^,]+),([^,]+),([^,]+)")
	return tonumber(x), tonumber(y), tonumber(z)
end

local function flat_distance(ax, az, bx, bz)
	return math.sqrt((ax - bx) * (ax - bx) + (az - bz) * (az - bz))
end

local brisien = nil
local before_letter = nil
local letter = nil
local walked_from = nil
local walk_ticks = 0
local town = nil
local tavern_x, tavern_y, tavern_name = nil, nil, nil

local function log_guidance(what)
	lf.log("guidance " .. what .. ": log=[" .. lf.guidance.log("all") .. "]")
	if brisien ~= nil then
		lf.log("  objectives=[" .. lf.guidance.objectives(brisien) .. "]")
		local w = lf.guidance.waypoint(brisien)
		lf.log("  waypoint=" .. tostring(w))
	end
end

cert.run({
	-- 1. the Hold: the letter quest in the log, tracked
	{ "in-the-hold", function()
		brisien = cert.uid("_BRISIEN")
		if brisien == nil then
			return false
		end
		log_guidance("hold")
		lf.test.assert_eq(lf.guidance.tier(), "exact", "the exact tier")
		lf.test.assert(string.find(lf.guidance.log("all"), tostring(brisien) .. "|", 1, true) ~= nil,
		               "_BRISIEN is in the quest log")
		lf.test.assert(string.find("," .. lf.guidance.tracked() .. ",", "," .. brisien .. ",", 1, true) ~= nil,
		               "_BRISIEN is tracked")
		lf.test.assert(not lf.guidance.abandon(brisien), "the story's letter quest cannot be abandoned")
		return true
	end, 600 },

	-- _BRISIEN notices the Hold ("pc at"): that objective is done
	{ "brisien-at-the-hold", function()
		if not lf.test.quest_task_seen("_BRISIEN", "S.05") then
			return false
		end
		lf.test.assert(string.find(lf.guidance.objectives(brisien), "go-to|", 1, true) == nil,
		               "being at the Hold finished its objective")
		return true
	end, 600 },

	-- 2. out through the exit door, then to Daggerfall
	{ "exit-the-hold", function()
		local door = lf.world.nearest("static-door")
		lf.test.assert(door ~= nil, "the Hold's exit door")
		lf.player.approach(door)
		lf.test.assert_eq(lf.player.activate(), "exited", "the exit door lets the player out")
		lf.test.assert_eq(lf.world.space(), "exterior", "outside")
		return true
	end },
	{ "travel-to-daggerfall", function()
		local interrupted = lf.travel.go_to("Daggerfall", "Daggerfall")
		lf.test.assert(not interrupted, "the trip was not interrupted")
		lf.test.assert_eq(lf.world.location(), "Daggerfall", "in the city of Daggerfall")
		before_letter = cert.items()
		return true
	end },

	-- 3. the letter: the timer, the courier, reading it
	{ "wait-for-the-timer", (function()
		local skip = cert.skip_hours(24 * 15)
		return function()
			if lf.test.quest_task_seen("_BRISIEN", "S.00") then
				return true
			end
			lf.test.assert(not skip(), "the letter's timer fires within fifteen days")
			return false
		end
	end)(), 200 },
	{ "wait-for-the-courier", function()
		if lf.quest.has_item(brisien, "I.00") then
			return true
		end
		local hour = lf.world.hour()
		if hour < 8 or hour >= 17 then
			lf.world.advance_to_hour(9)
		end
		return false
	end, 6000 },
	{ "read-the-letter", function()
		for uid, item_name in pairs(cert.items()) do
			if before_letter[uid] == nil and string.find(item_name, "Arrow", 1, true) == nil then
				letter = uid
			end
		end
		lf.test.assert(letter ~= nil, "the letter is in the inventory")
		lf.test.assert(lf.quest.use_item(letter), "the letter is read")
		return true
	end },
	{ "the-letter-read", function()
		return lf.test.quest_message_seen("_BRISIEN", 1020)
	end, 120 },

	-- the waypoint leads to Brisienna's town: she waits in a tavern the
	-- quest chose, in another town of the region
	{ "waypoint-to-her-town", function()
		lf.world.advance_to_hour(9)
		log_guidance("after the letter")
		local objectives = lf.guidance.objectives(brisien)
		lf.test.assert(string.find(objectives, "talk-to|Speak with", 1, true) ~= nil,
		               "the objective: speak with Brisienna")
		lf.test.assert(string.find(objectives, "go-to|", 1, true) == nil,
		               "the Hold, reached at the start, is no objective any more")
		local site = lf.quest.site(brisien, "dirtypit")
		lf.test.assert(site ~= nil, "the tavern is bound")
		tavern_x, tavern_y, tavern_name = string.match(site, "^[^:]*:(%d+),(%d+):[^:]*:(.*)$")
		tavern_x, tavern_y = tonumber(tavern_x), tonumber(tavern_y)
		lf.test.assert(string.find(lf.guidance.marks(), tavern_x .. "," .. tavern_y .. ":", 1, true) ~= nil,
		               "the travel map marks her town")
		if lf.world.map_x() == tavern_x and lf.world.map_y() == tavern_y then
			lf.log("Brisienna waits in this very town")
			return true
		end
		lf.test.assert_eq(lf.guidance.step(brisien), "travel", "the waypoint is her town")
		town = lf.guidance.label(brisien)
		lf.test.assert(town ~= nil and town ~= "", "the town is named")
		lf.log("Brisienna waits in " .. town .. " (" .. tavern_x .. "," .. tavern_y .. "), " ..
		       string.format("%.0f m", lf.guidance.distance(brisien)))
		return true
	end },
	{ "travel-to-her-town", function()
		if lf.world.map_x() == tavern_x and lf.world.map_y() == tavern_y then
			return true
		end
		-- the trip to the waypoint's town (its map pixel); the travel map
		-- refuses with enemies near (Daggerfall's ghosts): the harness
		-- carries the player then, as lf.test.quest_goto() does
		local ok, err = pcall(lf.travel.go, tavern_x, tavern_y)
		if not ok then
			lf.log("trip refused (" .. tostring(err) .. "): teleporting")
			lf.world.teleport(tavern_x, tavern_y)
		end
		lf.test.assert_eq(lf.world.map_x(), tavern_x, "her town's map pixel x")
		lf.test.assert_eq(lf.world.map_y(), tavern_y, "her town's map pixel y")
		return true
	end },
	{ "waypoint-to-the-tavern", function()
		lf.world.advance_to_hour(18)
		log_guidance("in her town")
		lf.test.assert_eq(lf.world.space(), "exterior", "outside in her town")
		lf.test.assert_eq(lf.guidance.step(brisien), "enter", "the waypoint is the tavern's door")
		lf.test.assert_eq(lf.guidance.label(brisien), tavern_name, "the door is the tavern's")
		lf.test.assert(lf.guidance.position(brisien) ~= nil, "the door has a position")
		return true
	end },

	-- 4. walking towards the door: the distance shrinks
	{ "walk-to-the-door", function()
		local d = lf.guidance.distance(brisien)
		if walked_from == nil then
			walked_from = d
			lf.log("walking to the tavern door from " .. string.format("%.1f m", d))
		end
		walk_ticks = walk_ticks + 1
		if walk_ticks % 60 == 1 then
			local x, _, z = xyz(lf.guidance.position(brisien))
			lf.player.walk_to(x, z, 2.0)
		end
		-- close enough, or a wall stopped the straight walk after a fair try
		if d < 4.0 or (walk_ticks > 1800 and d < walked_from - 5.0) then
			lf.player.stop()
			lf.log("walked to " .. string.format("%.1f m", d) .. " of the door")
			lf.test.assert(d < walked_from, "the walk brought the door closer")
			return true
		end
		lf.test.assert(walk_ticks < 3000, "the walk gets somewhere")
		return false
	end, 3100 },

	-- 5. in through the door the waypoint named, then Brisienna herself
	{ "enter-the-tavern", function()
		local before = lf.world.space()
		local x, y, z = xyz(lf.guidance.position(brisien))
		-- stand two metres before the door the waypoint points at, facing it
		local px, _, pz = lf.player.x(), lf.player.y(), lf.player.z()
		local d = flat_distance(px, pz, x, z)
		if d > 2.0 then
			lf.player.teleport(x + (px - x) / d * 2.0, lf.player.y(), z + (pz - z) / d * 2.0)
		end
		lf.player.look(math.deg(math.atan2(x - lf.player.x(), z - lf.player.z())), 0)
		local outcome = lf.player.activate()
		lf.log("door: " .. tostring(outcome) .. " from " .. before)
		if lf.world.space() ~= "interior" then
			-- the harness takes the player in (a door the ray missed)
			lf.test.assert(lf.test.quest_goto(brisien, "dirtypit"), "into Brisienna's tavern")
		end
		lf.test.assert_eq(lf.world.space(), "interior", "inside the tavern")
		return true
	end },
	{ "waypoint-to-brisienna", function()
		log_guidance("in the tavern")
		lf.test.assert_eq(lf.guidance.step(brisien), "target", "the waypoint is Brisienna")
		local person = lf.quest.person(brisien, "P.00")
		lf.test.assert(person ~= nil, "Brisienna stands here")
		local nx, _, nz = xyz(lf.npc.position(person))
		local tx, _, tz = xyz(lf.guidance.target(brisien))
		lf.test.assert(tx ~= nil and flat_distance(nx, nz, tx, tz) < 0.1, "the target is her position")
		lf.test.assert(lf.guidance.distance(brisien) >= 0, "a distance to her")
		return true
	end },

	-- 6. clicking her finishes the step
	{ "meet-brisienna", function()
		lf.test.assert(lf.test.quest_meet(brisien, "P.00"), "Brisienna is clicked")
		return true
	end },
	{ "brisienna-talked", function()
		if not lf.test.quest_task_seen("_BRISIEN", "S.03") then
			return false
		end
		log_guidance("after meeting her")
		lf.test.assert(string.find(lf.guidance.objectives(brisien), "talk-to|", 1, true) == nil,
		               "speaking with her finished the objective")
		lf.log("repair: " .. lf.guidance.repair())
		lf.log("marks: " .. lf.guidance.marks())
		return true
	end, 120 },
})
