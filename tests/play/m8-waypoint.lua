-- m8-waypoint.lua - from Brisienna's letter to Castle Daggerfall by the waypoint alone (M8 exit)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org).
-- The roadmap's M8 exit check: once Lady Brisienna's letter is read, the
-- 3D waypoint alone (quests.guidance exact) leads the player to her and
-- on to Castle Daggerfall; nothing opens or reads the travel map, and no
-- quest place is looked up behind the guidance's back.
--
-- 1. The opening up to the letter is the harness' (the M8 guidance play
--    script covers it): Privateer's Hold, out, the trip to Daggerfall,
--    the letter's timer and its courier, reading it.
-- 2. The waypoint: lf.agent.goto_waypoint() walks the player along it
--    (the walk grid inside, avoiding obstacles outside, opening and
--    passing doors).  When its step is "travel" (another town), the trip
--    goes to the waypoint's own place (lf.guidance.place, the travel
--    step's destination) with lf.travel.go; that is fast travel, not the
--    map window.
-- 3. Brisienna: the walk ends next to her in her tavern (the "target"
--    step); she is clicked and speaks (_BRISIEN S.03, global 31).
-- 4. The story then asks for the royal families (S0000999): the guidance
--    reads its "when NPC is available" conditions as objectives at the
--    courts (lf_main_quest_get_court()) and follows the nearest, Queen
--    Aubk-i at Castle Daggerfall.  The walk leaves the tavern, the trip
--    goes to Daggerfall, the walk enters the castle by its entrance; the
--    waypoint inside is the Queen herself.
-- Quits 0 when the player is inside Castle Daggerfall with the waypoint
-- on Queen Aubk-i (her hall lies behind doors the story opens, lock
-- 255, which the walk does not pass).

local here = string.match(debug.getinfo(1, "S").source, "^@(.*)/[^/]*$") or "tests/play"
package.path = here .. "/../certify/?.lua;" .. package.path
local cert = require("lib.cert")

lf.config_set("quests.guidance", "exact")
lf.config_set("debug.god-mode", true)
lf.test.quest_watch()

-- Daggerfall's map pixel and Queen Aubk-i's faction (data/tables/main-quest.yaml courts)
local DAGGERFALL_X, DAGGERFALL_Y = 207, 213
local AUBK_I = 365

local brisien = nil
local royals = nil
local before_letter = nil
local letter = nil
local stats = { trips = 0, walks = 0, refused = 0 }

local function log_guidance(what, uid)
	lf.log("waypoint " .. what .. ": " .. tostring(lf.guidance.waypoint(uid)) .. " at " ..
	       tostring(lf.world.location()) .. " (" .. lf.world.space() .. ")")
end

--
-- follow(uid, arrived): a step function that follows the waypoint of
-- @uid until arrived() says so.  The agent walks each leg; a leg that
-- ends with "travel: <place>" is the travel step, done by a trip to the
-- waypoint's place.  A failed leg is retried a few times (a door that
-- did not open, a corner the walker got stuck on), then the run fails.
--
local function follow(uid_of, arrived, label)
	local started = false
	local failures = 0
	return function()
		local uid = uid_of()
		if lf.agent.busy() then
			return false
		end
		if started then
			started = false
			local status = lf.agent.status()
			local message = lf.agent.message() or ""
			lf.log(label .. ": leg " .. status .. " (" .. message .. ")")
			if arrived() then
				return true
			end
			if string.sub(message, 1, 7) == "travel:" then
				-- the travel step: a trip to the waypoint's place, by day
				local place = lf.guidance.place(uid)
				lf.test.assert(place ~= nil, label .. ": the travel step has a place")
				local x, y = string.match(place, "^(%-?%d+),(%-?%d+)$")
				x, y = tonumber(x), tonumber(y)
				lf.world.advance_to_hour(9)
				log_guidance(label .. " travel to " .. place, uid)
				local ok, err = pcall(lf.travel.go, x, y)
				stats.trips = stats.trips + 1
				if not ok then
					-- the travel map refuses with foes near (Daggerfall's
					-- ghosts); the harness carries the player to the same
					-- place the travel step names
					lf.log(label .. ": trip refused (" .. tostring(err) .. "): carried there")
					stats.refused = stats.refused + 1
					lf.world.teleport(x, y)
				end
				lf.test.assert_eq(lf.world.map_x(), x, label .. ": arrived at the place's map pixel x")
				lf.test.assert_eq(lf.world.map_y(), y, label .. ": arrived at the place's map pixel y")
				lf.world.advance_to_hour(11)
			elseif status ~= "done" then
				failures = failures + 1
				-- what the walk grid says between the feet and the waypoint
				local wx, wy, wz = string.match(lf.guidance.position(uid) or "", "([^,]+),([^,]+),([^,]+)")
				if wx ~= nil and lf.world.space() ~= "exterior" then
					local path = lf.nav.path(lf.player.x(), lf.player.y(), lf.player.z(), tonumber(wx),
					                         tonumber(wy), tonumber(wz), 1000000, true)
					lf.log(label .. ": feet " .. string.format("%.2f,%.2f,%.2f", lf.player.x(), lf.player.y(),
					       lf.player.z()) .. ", grid path " .. tostring(path) .. ", regions " ..
					       tostring(lf.nav.region(lf.player.x(), lf.player.y(), lf.player.z())) .. " / " ..
					       tostring(lf.nav.region(tonumber(wx), tonumber(wy), tonumber(wz))) .. ", target " ..
					       tostring(lf.guidance.target(uid)))
				end
				lf.test.assert(failures <= 6, label .. ": the waypoint is walkable (" .. message .. ")")
			end
			return false
		end
		if arrived() then
			return true
		end
		lf.test.assert(lf.guidance.waypoint(uid) ~= nil, label .. ": a waypoint to follow")
		log_guidance(label .. " leg", uid)
		lf.agent.set_running(true)
		lf.agent.set_timeout(600)
		lf.test.assert(lf.agent.goto_waypoint(uid), label .. ": the agent follows the waypoint")
		stats.walks = stats.walks + 1
		started = true
		return false
	end
end

-- the waypoint's step is "target" and the player stands next to the
-- target itself (lf.guidance.distance is to the path's next corner)
local function at_target(uid, reach)
	if lf.guidance.step(uid) ~= "target" then
		return false
	end
	local tx, ty, tz = string.match(lf.guidance.target(uid) or "", "([^,]+),([^,]+),([^,]+)")
	if tx == nil then
		return false
	end
	local dx, dz = tonumber(tx) - lf.player.x(), tonumber(tz) - lf.player.z()
	return math.sqrt(dx * dx + dz * dz) <= reach and math.abs(tonumber(ty) - lf.player.y()) < 2.0
end

cert.run({
	-- 1. the opening up to the letter (the harness)
	{ "in-the-hold", function()
		brisien = cert.uid("_BRISIEN")
		return brisien ~= nil and lf.test.quest_task_seen("_BRISIEN", "S.05")
	end, 600 },
	{ "out-and-to-daggerfall", function()
		lf.player.approach(lf.world.nearest("static-door"))
		lf.test.assert_eq(lf.player.activate(), "exited", "out of Privateer's Hold")
		local interrupted = lf.travel.go_to("Daggerfall", "Daggerfall")
		lf.test.assert(not interrupted, "the trip to Daggerfall was not interrupted")
		before_letter = cert.items()
		return true
	end },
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

	-- 2. and 3. the waypoint to Brisienna, then her click
	{ "to-brisienna", (function()
		local step = follow(function() return brisien end, function()
			return lf.world.space() == "interior" and at_target(brisien, 2.0)
		end, "brisienna")
		return function()
			lf.guidance.focus(brisien)
			return step()
		end
	end)(), 60000 },
	{ "meet-brisienna", function()
		log_guidance("at brisienna", brisien)
		lf.test.assert(lf.test.quest_meet(brisien, "P.00"), "Brisienna is clicked")
		return true
	end },
	{ "brisienna-spoke", function()
		return lf.test.quest_task_seen("_BRISIEN", "S.03") and lf.quest.global(31)
	end, 300 },

	-- 4. the royal families: the court nearest to her town is Daggerfall's
	{ "the-royal-families", function()
		royals = cert.uid("S0000999")
		lf.test.assert(royals ~= nil, "S0000999 runs")
		lf.guidance.track(royals, true)
		lf.test.assert(lf.guidance.focus(royals), "the royal families are the focus")
		lf.log("royal families: [" .. lf.guidance.objectives(royals) .. "]")
		lf.test.assert(string.find(lf.guidance.objectives(royals), "Speak with", 1, true) ~= nil,
		               "the royals are objectives")
		lf.test.assert_eq(lf.guidance.place(royals), DAGGERFALL_X .. "," .. DAGGERFALL_Y,
		                  "the waypoint leads to Daggerfall's court")
		log_guidance("royal families", royals)
		return true
	end },
	{ "to-castle-daggerfall", follow(function() return royals end, function()
		return lf.world.space() == "dungeon" and lf.world.map_x() == DAGGERFALL_X and
		       lf.world.map_y() == DAGGERFALL_Y and lf.guidance.step(royals) == "target"
	end, "castle"), 120000 },
	{ "in-castle-daggerfall", function()
		log_guidance("in the castle", royals)
		lf.test.assert_eq(lf.guidance.label(royals), "Queen Aubk-i", "the waypoint's target is the Queen")
		local queen = nil
		for i = 0, lf.npc.count() - 1 do
			local id = lf.npc.id(i)
			if lf.npc.faction(id) == AUBK_I then
				queen = id
			end
		end
		lf.test.assert(queen ~= nil, "Queen Aubk-i holds court in this castle")
		-- her hall lies behind doors only the story opens (lock 255), so
		-- the walk goes as far as the open doors allow; the distance is
		-- logged, not asserted
		lf.log(string.format("in Castle Daggerfall, %.1f m from %s; followed %d legs, %d trips " ..
		                     "(%d carried after a refusal)", lf.npc.distance(queen),
		                     tostring(lf.npc.name(queen)), stats.walks, stats.trips, stats.refused))
		return true
	end },
})
