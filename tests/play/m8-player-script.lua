-- m8-player-script.lua - a script plays the opening by itself (M8, U8.7)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org).
-- The new game starts in Privateer's Hold.  "Play itself" hands the game
-- to one script task (lf.player.play_itself), which only does what a
-- player does, through lf.agent (nothing is teleported):
--
-- 1. a thief (a class foe, who carries things) is let loose near the
--    player (lf.entity.spawn, on the walk grid's floor):
--    lf.agent.fight() runs to it and swings until it dies, and fights
--    the Hold's own vermin that join in (flyers it cannot reach are
--    given up on after a while);
-- 2. lf.agent.loot() walks to the bodies and treasure around and takes
--    what they hold: the thief's belongings at least;
-- 3. out of the Hold: when a tracked quest's waypoint is the "exit"
--    step (the exact tier: the Hold's exit door along the walk grid),
--    lf.agent.goto_waypoint() walks there, opens the exit and goes
--    through (outside the waypoint is the "travel" step and the walk
--    ends as done, "travel: ..."); while no quest leads out yet (the
--    letter comes later), lf.agent.exit() finds the exit door itself;
-- 4. the player is outside the Hold, on foot; "play itself" ended with
--    the task ("finished") and the player has the game again.
-- Quits 0.

lf.config_set("quests.guidance", "exact")
lf.config_set("debug.god-mode", true)
lf.test.watch("autoplay-changed")
lf.test.watch("entity-died")

local outcome = nil     -- set by the task: "ok" or why it stopped
local notes = {}
local started_at = nil
used_waypoint = false

local function note(text)
	notes[#notes + 1] = text
	lf.log("m8-player-script: " .. text)
end

-- a floor point about @distance metres from the player, on the walk grid
local function floor_near(distance)
	local x, y, z = lf.player.x(), lf.player.y(), lf.player.z()
	for i = 0, 15 do
		local a = math.rad(i * 22.5)
		local d = distance + (i >= 8 and -1 or 0)
		local p = lf.nav.project(x + d * math.sin(a), y, z + d * math.cos(a))
		if p ~= nil then
			local px, py, pz = string.match(p, "([^,]+),([^,]+),([^,]+)")
			px, py, pz = tonumber(px), tonumber(py), tonumber(pz)
			if math.abs(py - y) < 0.5 and lf.nav.path(x, y, z, px, py, pz) ~= nil then
				return px, py, pz
			end
		end
	end
	return nil
end

local function play()
	lf.agent.set_timeout(600)

	-- 1. a fight
	local rx, ry, rz = floor_near(4)
	if rx == nil then
		outcome = "no floor near the start for the rat"
		return
	end
	-- mobile 138: the thief (Daggerfall's class enemies are 128 .. 145)
	local rat = lf.entity.spawn(138, rx, ry, rz)
	note("thief " .. tostring(rat) .. " at " .. string.format("%.1f,%.1f,%.1f", rx, ry, rz))
	if not lf.agent.fight(12) then
		outcome = "fight: " .. tostring(lf.agent.status()) .. " " .. tostring((lf.agent.message()))
		return
	end
	if not lf.entity.is_dead(rat) then
		outcome = "the thief is still alive after the fight"
		return
	end
	note("fight done, kills " .. lf.agent.kills())

	-- 2. the loot around
	if not lf.agent.loot(15) then
		outcome = "loot: " .. tostring(lf.agent.status()) .. " " .. tostring((lf.agent.message()))
		return
	end
	note("loot done, stacks " .. lf.agent.looted())
	if lf.agent.looted() < 1 then
		outcome = "nothing was looted from the thief"
		return
	end

	-- 3. the guidance's waypoint of a tracked quest (Brisienna's letter)
	-- that leads out of the Hold
	local quest = nil
	lf.wait_until(function()
		for uid in string.gmatch(lf.guidance.tracked() or "", "[^,]+") do
			if lf.guidance.step(uid) == "exit" then
				quest = uid
				return true
			end
		end
		return false
	end, 30)
	note("tracked [" .. tostring((lf.guidance.tracked())) .. "] exit waypoint of " .. tostring(quest))
	if quest ~= nil then
		note("waypoint " .. tostring((lf.guidance.waypoint(quest))))
		if not lf.agent.goto_waypoint(quest) then
			outcome = "goto_waypoint: " .. tostring(lf.agent.status()) .. " " .. tostring((lf.agent.message()))
			return
		end
		note("waypoint walk done: " .. tostring((lf.agent.message())))
		used_waypoint = true
	else
		-- no quest leads out yet (the letter has not come): the agent
		-- finds the Hold's exit door itself
		if not lf.agent.exit() then
			outcome = "exit: " .. tostring(lf.agent.status()) .. " " .. tostring((lf.agent.message()))
			return
		end
		note("exit walk done")
	end
	outcome = "ok"
end

function on_tick(ev)
	if started_at == nil then
		started_at = lf.test.ticks()
		lf.test.assert_eq(lf.world.space(), "dungeon", "the new game starts in the Hold")
		lf.player.play_itself(play)
		lf.test.assert(lf.player.autoplay(), "play itself is on")
		return
	end
	if outcome == nil then
		return
	end
	-- the task returned: play itself ends with it
	if lf.player.autoplay() then
		return
	end
	lf.test.assert_eq(outcome, "ok", "the script played the opening")
	lf.test.assert_eq(lf.world.space(), "exterior", "out of the Hold on foot")
	lf.test.assert(lf.test.count("entity-died") >= 1, "the thief died")
	lf.test.assert(lf.test.count("autoplay-changed") >= 2, "play itself started and ended")
	if used_waypoint then
		lf.test.assert(string.find(tostring((lf.agent.message())), "travel", 1, true) ~= nil,
		               "outside, the waypoint leads across the map")
	end
	lf.log("m8-player-script: done in " .. (lf.test.ticks() - started_at) .. " ticks: " ..
	       table.concat(notes, "; "))
	lf.test.quit(0)
end

lf.on("post-update", "on_tick")
