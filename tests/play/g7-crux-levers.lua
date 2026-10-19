-- g7-crux-levers.lua - the Mantellan Crux's levers searched, then crossed without a carry (G7, U8.8)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play-crux` (not by `make test-play`: about eight minutes)
-- against the user's data (tests/play/README.org),
-- or alone:
--   build/release/librefall --no-window --no-yaml-config --no-c-config --no-mods \
--     --new-game --seed 1 --fixed-dt 0.0166 --frames 2000000 \
--     --saves-dir "$(mktemp -d)" --script tests/play/g7-crux-levers.lua
-- CRUX_SEARCH_BUDGET (maps, default 120: about 130000 ticks, within
-- make test-play's 216000 frames), CRUX_SEARCH_DEPTH (pulls, 8) and
-- CRUX_SEARCH_FLY=0 tune the search; CRUX_PLAN="id,id,..." skips it and
-- walks that order.
--
-- The certification crosses the Crux at the end of the whole main quest;
-- this script goes there at once: S0000016 is started on a new game and
-- takes the player into the Mantellan Crux.  Then:
--
-- 1. crux.search() (tests/certify/lib/crux.lua): the levers'
--    arrangements searched without walking (each candidate pulled by
--    the levers' own activation from a save, the walk grid baked again,
--    the player's reach on foot read) for one in which the start reaches
--    the Crux's last object on foot, pulling only levers the player
--    reaches on the way.
-- 2. Found: crux.lever_plan holds the pulls, and crux.walk() crosses as
--    a player does: each lever reached on foot and pulled by the
--    player's own activation, then the route to the last object.  The
--    script asserts the crossing set global 36 with no carry.
-- 3. Not found: the walk pulls the order that opened the widest part of
--    the Crux first and carries where it must; with every reachable node
--    expanded that is the proof the levers cannot join the start to the
--    last object, else (the budget ran out) the script asserts it carries
--    no more often than the walk did before G7 (4 carries).

local here = string.match(debug.getinfo(1, "S").source, "^@(.*)/[^/]*$") or "tests/play"
package.path = here .. "/../certify/?.lua;" .. package.path
local crux = require("lib.crux")

lf.config_set("debug.god-mode", true)
crux.lever_search = false

-- the crossing's carries without the search: four before G7 (gaps.org);
-- crux.walk alone from the entry now carries three, after a search's
-- loads four (the walk starts from where the save put the player)
local CARRIES_BEFORE = 4

local phase = "start"
local step = nil
local waited = 0

function tick()
	if phase == "start" then
		lf.log("g7-crux: S0000016 started, uid " .. tostring(lf.quest.start("S0000016")))
		phase = "enter"
		return
	end
	if phase == "enter" then
		waited = waited + 1
		lf.test.assert(waited < 3000, "S0000016 took the player into the Mantellan Crux")
		if lf.world.location() == "Mantellan Crux" and lf.world.space() == "dungeon" then
			phase = "settle"
			waited = 0
		end
		return
	end
	if phase == "settle" then
		waited = waited + 1
		if waited > 120 and lf.player.grounded() then
			phase = "search"
		end
		return
	end
	if phase == "search" and os.getenv("CRUX_PLAN") ~= nil then
		-- a known order (a search run before): the walk alone
		crux.lever_plan = {}
		for id in string.gmatch(os.getenv("CRUX_PLAN"), "[^,%s>]+") do
			crux.lever_plan[#crux.lever_plan + 1] = id
		end
		crux.search_result = { found = false, exhausted = false, reads = 0, expanded = 0, widest = 0 }
		lf.log("g7-crux: the order of CRUX_PLAN, " .. #crux.lever_plan .. " pulls")
		phase = "cross"
		return
	end
	if phase == "search" then
		step = step or crux.search(36)
		local r = step()
		if r == nil then
			return
		end
		lf.test.assert(r == "done", "the lever search ran")
		lf.test.assert(crux.search_result.widest > 0, "the search read the Crux")
		local res = crux.search_result
		lf.log(string.format("g7-crux: search found=%s reads=%d nodes=%d exhausted=%s seconds=%d",
		                     tostring(res.found), res.reads, res.expanded, tostring(res.exhausted), res.seconds))
		-- the pulls to make first: the route's, else the order that opened the
		-- widest part of the Crux (the walk then carries where it must)
		local pulls = res.found and res.seq or res.widest_seq
		lf.log(string.format("g7-crux: pulling %d levers first (%s), the widest reach %d regions",
		                     #pulls, table.concat(pulls, " > "), res.widest))
		crux.lever_plan = {}
		for i, id in ipairs(pulls) do
			crux.lever_plan[i] = id
		end
		step = nil
		phase = "cross"
		return
	end
	if phase == "cross" then
		step = step or crux.walk(36)
		if step() then
			local s = crux.stats
			lf.log(string.format("g7-crux: crossed: walked %.0f m, %d levers, %d teleporters, %d flights, %d carries",
			                     s.walked, s.levers, s.teleports, s.flights, s.carries))
			lf.test.assert(lf.quest.global(36), "the Crux's last object set global 36")
			if crux.search_result.found then
				lf.test.assert_eq(s.carries, 0, "the searched lever order crosses the Crux without a carry")
			elseif crux.search_result.exhausted then
				lf.log("g7-crux: proof: no order of the levers the player reaches joins the start to the last object")
			else
				lf.log(string.format("g7-crux: no carry-free order within %d maps (%d nodes); %d carries with the widest order",
				                     crux.search_result.reads, crux.search_result.expanded, s.carries))
				lf.test.assert(s.carries <= CARRIES_BEFORE, "the searched order carries no more than the walk alone")
			end
			lf.test.quit(0)
		end
	end
end

lf.on("post-update", "tick")
