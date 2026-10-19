-- m17-bots.lua - the player and two bot companions in Privateer's Hold (M17, U17.2)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org).
-- The new game starts in Privateer's Hold.  Everything is played by bot
-- brains (src/bots/), the same code online bots run:
--
-- 1. two companions are recruited (lf.bots.spawn): a tank (a knight)
--    and a healer; the player's own character gets a damage brain
--    (lf.bots.attach_player) with the "attack" command;
-- 2. two thieves (class foes) are let loose on the walk grid near the
--    party; the brains fight them (the tank taunts, the healer heals
--    whoever falls low) together with the Hold's own vermin until the
--    thieves are dead;
-- 3. the player steps to the first body and the companions loot what is
--    near (the gaps unit G2: their loot rule
--    is "all", the thieves' bodies hold only cheap clothes and tools the
--    default "valuables" rule leaves; at least one stack must be taken),
--    then the player's brain is taken off and lf.agent.exit() walks the
--    player out of the Hold: the companions follow into the exterior
--    (they get bodies there);
-- 4. both companions are alive outside.
-- Quits 0.

lf.config_set("bots.companions", true)
lf.config_set("bots.enabled", true)
lf.config_set("debug.god-mode", true)
lf.test.watch("entity-died")
lf.test.watch("bot-chat")

local phase = "start"
local started_at = nil
local phase_at = nil
local tank, healer, player_bot = nil, nil, nil
local thieves = {}
local notes = {}

local function note(text)
	notes[#notes + 1] = text
	lf.log("m17-bots: " .. text)
end

-- a floor point about @distance metres from the player, on the walk grid
local function floor_near(distance, first)
	local x, y, z = lf.player.x(), lf.player.y(), lf.player.z()
	for i = first, first + 15 do
		local a = math.rad(i * 22.5)
		local p = lf.nav.project(x + distance * math.sin(a), y, z + distance * math.cos(a))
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

local function all_dead()
	for _, id in ipairs(thieves) do
		if not lf.entity.is_dead(id) then
			return false
		end
	end
	return true
end

-- a fallen companion leaves the party (its id is gone)
local function companions_alive()
	local ok_tank, tank_state = pcall(lf.bots.behaviour, tank)
	local ok_healer, healer_state = pcall(lf.bots.behaviour, healer)
	return ok_tank and ok_healer and tank_state ~= "dead" and healer_state ~= "dead"
end

local function next_phase(name)
	phase = name
	phase_at = lf.test.ticks()
	note("phase " .. name .. " at " .. (lf.test.ticks() - started_at) .. " ticks")
end

local function seconds_in_phase()
	return (lf.test.ticks() - phase_at) * 0.0166
end

function on_tick(ev)
	if phase == "start" then
		started_at = lf.test.ticks()
		lf.test.assert_eq(lf.world.space(), "dungeon", "the new game starts in the Hold")
		tank = lf.bots.spawn("tank", "hard", "chatty")
		healer = lf.bots.spawn("healer", "hard")
		player_bot = lf.bots.attach_player("damage")
		lf.bots.difficulty(player_bot, "expert")
		lf.bots.loot_rule(tank, "all")
		lf.bots.loot_rule(healer, "all")
		lf.bots.command(player_bot, "attack")
		lf.test.assert_eq(lf.bots.count(), 3, "two companions and the player's brain")
		note("tank " .. lf.bots.name(tank) .. ", healer " .. lf.bots.name(healer))
		for i = 1, 2 do
			local x, y, z = floor_near(5, i * 5)
			if x ~= nil then
				-- mobile 138: the thief (class enemies are 128 .. 145)
				thieves[#thieves + 1] = lf.entity.spawn(138, x, y, z)
			end
		end
		lf.test.assert(#thieves >= 1, "a thief near the start")
		note(#thieves .. " thieves")
		next_phase("fight")
		return
	end

	if phase == "fight" then
		if all_dead() then
			note("thieves dead: tank kills " .. lf.bots.kills(tank) .. ", taunts " .. lf.bots.taunts(tank) ..
			     ", healer heals " .. lf.bots.heals(healer) .. ", player kills " .. lf.bots.kills(player_bot))
			-- the leader stands by the first body (the brains loot within
			-- 15 m of their leader: G2)
			lf.player.teleport(lf.entity.x(thieves[1]), lf.entity.y(thieves[1]), lf.entity.z(thieves[1]))
			next_phase("loot")
			return
		end
		lf.test.assert(companions_alive(), "the companions live through the fight")
		lf.test.assert(seconds_in_phase() < 240, "the party kills the thieves in time")
		return
	end

	if phase == "loot" then
		lf.test.assert(companions_alive(), "the companions live through the loot")
		-- the party finishes off the Hold's vermin near, then the companions
		-- loot (G2): up to two minutes for a stack taken
		if seconds_in_phase() < 15 or
		   (lf.bots.looted(tank) + lf.bots.looted(healer) == 0 and seconds_in_phase() < 120) then
			return
		end
		note("looted: tank " .. lf.bots.looted(tank) .. ", healer " .. lf.bots.looted(healer) ..
		     ", player " .. lf.bots.looted(player_bot))
		lf.test.assert(lf.bots.looted(tank) + lf.bots.looted(healer) > 0, "the companions looted the bodies")
		lf.bots.remove(player_bot)
		lf.test.assert_eq(lf.bots.count(), 2, "the player's brain is off")
		lf.agent.set_timeout(600)
		lf.test.assert(lf.agent.exit(), "the walk out starts")
		next_phase("exit")
		return
	end

	if phase == "exit" then
		if lf.agent.busy() then
			lf.test.assert(seconds_in_phase() < 600, "out of the Hold in time")
			return
		end
		lf.test.assert_eq(lf.agent.status(), "done", "the walk out of the Hold")
		next_phase("outside")
		return
	end

	if phase == "outside" then
		if seconds_in_phase() < 3 then
			return
		end
		lf.test.assert_eq(lf.world.space(), "exterior", "out of the Hold on foot")
		lf.test.assert(companions_alive(), "both companions came along")
		lf.test.assert(lf.bots.entity(tank) ~= nil and lf.bots.entity(healer) ~= nil,
		               "the companions have bodies outside")
		lf.test.assert(lf.test.count("entity-died") >= #thieves, "the thieves died")
		lf.log("m17-bots: done in " .. (lf.test.ticks() - started_at) .. " ticks: " .. table.concat(notes, "; "))
		lf.test.quit(0)
	end
end

lf.on("post-update", "on_tick")
