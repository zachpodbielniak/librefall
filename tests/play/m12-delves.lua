-- m12-delves.lua - a tier 1 and a tier 8 delve cleared with a companion (M12 exit, U12.5)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org).
-- The roadmap's M12 exit check for delves: a play script clears a tier 1
-- and a tier 8 delve with a companion.
--
-- 1. delves.enabled (god mode, as the other play scripts: the character
--    is level 1 and a tier 8 delve's foes stand at level 6 and more);
--    the board's delves of the start region (lf.delves.sites()), the
--    first one entered at tier 1 (lf.delves.start, as the window's Enter
--    does): the instance, the companion at the player's side.
-- 2. "Play itself" (lf.player.play_itself) clears it the way a player
--    would, through lf.agent: walk to the nearest living foe
--    (lf.agent.go_to on the walk grid), fight what is near
--    (lf.agent.fight), until the objective brings the keeper; then the
--    keeper the same way.  A foe the walk cannot reach (behind a door
--    the story opens, a flyer over water) is given up on; when only such
--    foes stand between the player and the objective, the harness slays
--    the nearest one (logged and counted; at most a third of the kills);
--    once the keeper is up and out of reach, the keeper itself.
-- 3. The keeper's fall completes the run: rewards, journey and companion
--    experience.  The agent walks out (lf.agent.exit, the delve's exit
--    door; lf.delves.leave if the door is out of reach).
-- 4. Tiers 2 .. 7 opened by script (lf.delves.set_best_tier(7): the exit
--    asks for tier 8, not for six more runs), the same delve at tier 8:
--    elites, champions, the week's two affixes; cleared as above.
-- Quits 0 when both runs completed with the companion there throughout.

lf.config_set("delves.enabled", true)
lf.config_set("delves.companion", true)
lf.config_set("debug.god-mode", true)
lf.test.watch("delve-started")
lf.test.watch("delve-completed")

local outcome = nil
local started_at = nil
local site = nil
local stats = { assisted = 0, kills = 0, given_up = 0, runs = {}, tried = 0 }
local board = nil

local function note(text)
	lf.log("m12-delves: " .. text)
end

-- the nearest living foe of the run that is not the companion and not
-- given up on, with its distance
local function nearest_foe(skip)
	local companion = lf.delves.companion()
	local px, py, pz = lf.player.x(), lf.player.y(), lf.player.z()
	local best, best_d = nil, nil
	for i = 0, lf.entity.count() - 1 do
		local id = lf.entity.id(i)
		if id ~= companion and not lf.entity.is_dead(id) and not skip[id] and
		   lf.entity.ai_state(id) ~= nil then
			local dx, dy, dz = lf.entity.x(id) - px, lf.entity.y(id) - py, lf.entity.z(id) - pz
			local d = math.sqrt(dx * dx + dy * dy + dz * dz)
			if best_d == nil or d < best_d then
				-- only walkers the walk grid reaches (skip.any: any foe);
				-- a flyer above its floor is fought when it comes down
				local floor = lf.nav.project(lf.entity.x(id), lf.entity.y(id), lf.entity.z(id))
				local fy = floor ~= nil and tonumber(string.match(floor, "^[^,]+,([^,]+),")) or nil
				local grounded = fy ~= nil and math.abs(fy - lf.entity.y(id)) < 1.5
				if skip.any or grounded and lf.nav.path(px, py, pz, lf.entity.x(id), lf.entity.y(id), lf.entity.z(id),
				                           1000000, true) ~= nil then
					best, best_d = id, d
				end
			end
		end
	end
	return best, best_d
end

-- clears the run under way; returns nil or why it failed
local function clear_run(label)
	local skip = {}
	local tries = {}
	local companion_seen = 0
	local guard = 0
	while not lf.delves.complete() do
		guard = guard + 1
		if guard > 400 then
			return label .. ": no completion after 400 rounds (kills " .. lf.delves.kills() ..
			       " of " .. lf.delves.objective() .. ", keeper " .. tostring((lf.delves.keeper())) .. ")"
		end
		if not lf.delves.in_run() then
			return label .. ": the run ended before its keeper fell (now in " .. lf.world.space() .. ")"
		end
		if guard % 10 == 1 then
			note(label .. ": round " .. guard .. ", kills " .. lf.delves.kills() .. " of " .. lf.delves.objective() ..
			     ", keeper " .. tostring((lf.delves.keeper())) .. ", " .. string.format("%.0f s", lf.test.time()))
		end
		if lf.delves.companion() ~= nil then
			companion_seen = companion_seen + 1
		end
		local foe, distance = nearest_foe(skip)
		if foe == nil then
			-- every foe left is out of reach: the harness slays the nearest
			-- one so the objective (and then the keeper) can come
			local any = nearest_foe({ any = true })
			if any == nil then
				return label .. ": no foe left and no completion"
			end
			-- first what comes down to the player (bats, ghosts)
			local before = lf.delves.kills()
			lf.agent.fight(20)
			if lf.delves.kills() == before and not lf.delves.complete() and lf.delves.in_run() then
				-- once the keeper is up only it stands between the player
				-- and the end: an out-of-reach keeper (one that dropped off
				-- a ledge to a floor the walk grid cannot reach) is the one
				-- slain, not the foes beside the way
				local keeper = lf.delves.keeper()
				if keeper ~= nil and not lf.entity.is_dead(keeper) then
					any = keeper
				else
					any = nearest_foe({ any = true })
				end
				if any ~= nil then
					note(label .. ": assisted kill of " .. lf.entity.name(any) .. " (out of reach)")
					lf.entity.kill(any)
					stats.assisted = stats.assisted + 1
				end
			end
			skip = {}
			lf.wait(0.2)
		else
			if distance > 3.0 then
				local ok = lf.agent.go_to(lf.entity.x(foe), lf.entity.y(foe), lf.entity.z(foe), 2.0)
				if lf.world.space() ~= "dungeon" then
					return label .. ": the walk to a foe left the delve (" .. lf.world.space() .. ", " ..
					       tostring((lf.agent.message())) .. ")"
				end
				if not ok and not lf.entity.is_dead(foe) then
					local d2 = select(2, nearest_foe({ any = true }))
					if d2 == nil or d2 > 6.0 then
						note(label .. ": gave up on " .. lf.entity.name(foe) .. " (" .. tostring((lf.agent.message())) .. ")")
						skip[foe] = true
						stats.given_up = stats.given_up + 1
					end
				end
			end
			if not lf.entity.is_dead(foe) then
				lf.agent.fight(14)
				if lf.world.space() ~= "dungeon" then
					return label .. ": the fight left the delve (" .. lf.world.space() .. ")"
				end
				-- a foe still standing after two tries is given up on
				if not lf.entity.is_dead(foe) then
					tries[foe] = (tries[foe] or 0) + 1
					if tries[foe] >= 2 and not skip[foe] then
						note(label .. ": gave up on " .. lf.entity.name(foe) .. " after two tries")
						skip[foe] = true
						stats.given_up = stats.given_up + 1
					end
				end
			end
		end
	end
	note(label .. ": complete, " .. tostring((lf.delves.rewards())) .. "; companion there " ..
	     companion_seen .. " of " .. guard .. " rounds")
	if companion_seen < guard then
		return label .. ": the companion was missing in " .. (guard - companion_seen) .. " rounds"
	end
	return nil
end

-- one run: start, clear, leave
local function run(tier)
	local label = "tier " .. tier
	local ok, err = pcall(lf.delves.start, site.region, site.location, tier)
	if not ok then
		return label .. ": start refused: " .. tostring(err)
	end
	note(label .. ": in " .. site.name .. " (" .. lf.world.space() .. "), " .. lf.delves.foes() ..
	     " foes (" .. lf.delves.reachable() .. " reachable), objective " .. lf.delves.objective() .. ", affixes [" .. lf.delves.run_affixes() ..
	     "], companion " .. tostring((lf.delves.companion())) .. " (" .. lf.delves.role() .. ")")
	if lf.delves.companion() == nil then
		return label .. ": no companion at the start"
	end
	local kills_before = lf.delves.completions(0)
	local done, failure = pcall(clear_run, label)
	if not done then
		return label .. ": the script failed: " .. tostring(failure)
	end
	if failure ~= nil then
		return failure
	end
	stats.kills = stats.kills + lf.delves.kills()
	stats.runs[#stats.runs + 1] = label .. " in " .. string.format("%.0f", lf.test.time()) .. " s"
	if lf.delves.completions(tier) < 1 or lf.delves.completions(0) ~= kills_before + 1 then
		return label .. ": not counted as completed"
	end
	-- out through the exit door, or by the delve's own way out
	if not lf.agent.exit() then
		note(label .. ": exit walk " .. tostring((lf.agent.status())) .. " (" .. tostring((lf.agent.message())) .. "), leaving")
		lf.delves.leave()
	end
	lf.wait(0.5)
	if lf.delves.in_run() then
		return label .. ": still in the delve after leaving"
	end
	return nil
end

-- the board's first delve whose entrance reaches enough walking foes:
-- Daggerfall's blocks hide many foes behind levers, secret walls and
-- water, and some delves are mostly bats
local function choose_site()
	for entry in string.gmatch(board, "[^;]+") do
		local region, location, bountiful, name = string.match(entry, "^(%-?%d+),(%-?%d+),(%d),(.*)$")
		local candidate = { region = tonumber(region), location = tonumber(location), name = name }
		local ok, err = pcall(lf.delves.start, candidate.region, candidate.location, 1)
		if ok then
			local reachable = lf.delves.reachable()
			note("candidate " .. name .. ": " .. lf.delves.foes() .. " foes, " .. reachable .. " reachable")
			lf.delves.leave()
			lf.wait(0.5)
			stats.tried = stats.tried + 1
			if reachable >= 8 then
				return candidate
			end
		else
			note("candidate " .. name .. ": " .. tostring(err))
		end
	end
	return nil
end

local function play()
	lf.agent.set_timeout(240)
	lf.agent.set_running(true)
	site = choose_site()
	if site == nil then
		outcome = "no delve of the board reaches eight foes from its entrance"
		return
	end
	local failure = run(1)
	if failure ~= nil then
		outcome = failure
		return
	end
	lf.test.assert(lf.delves.best_tier() == 1, "tier 1 completed")
	lf.test.assert(lf.delves.companion_xp() > 0, "the companion gained experience")
	lf.test.assert(lf.delves.journey_xp() > 0, "the journey grew")

	lf.config_set("delves.grant-tiers", true)
	lf.delves.set_best_tier(7)
	failure = run(8)
	if failure ~= nil then
		outcome = failure
		return
	end
	lf.test.assert(lf.delves.best_tier() == 8, "tier 8 completed")
	outcome = "ok"
end

function on_tick(ev)
	if started_at == nil then
		started_at = lf.test.ticks()
		lf.test.assert(lf.delves.enabled(), "delves are on")
		-- the board's delves of the start region
		local sites = lf.delves.sites()
		note("board: " .. tostring(sites))
		lf.test.assert(sites ~= nil and sites ~= "", "the start region has delves")
		board = sites
		local region, location = string.match(sites, "^(%-?%d+),(%-?%d+),")
		note("layout of the first: " .. tostring((lf.delves.layout(tonumber(region), tonumber(location)))))
		lf.player.play_itself(play)
		return
	end
	if outcome == nil then
		return
	end
	if lf.player.autoplay() then
		return
	end
	note("runs: " .. table.concat(stats.runs, ", ") .. "; kills " .. stats.kills .. ", assisted " ..
	     stats.assisted .. ", given up " .. stats.given_up .. "; keys " .. lf.delves.keys() ..
	     ", journey " .. lf.delves.journey_level() .. ", companion level " .. lf.delves.companion_level())
	lf.test.assert_eq(outcome, "ok", "both delves cleared")
	lf.test.assert_eq(lf.test.count("delve-started"), stats.tried + 2, "the candidates and two runs started")
	lf.test.assert_eq(lf.test.count("delve-completed"), 2, "two runs completed")
	lf.test.assert(stats.assisted * 3 <= stats.kills + stats.assisted,
	               "the agent slew at least two thirds of the foes itself")
	lf.test.quit(0)
end

lf.on("post-update", "on_tick")
