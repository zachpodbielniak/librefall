-- m13-worldquests.lua - the world quest board, a rare mount, an escort on a road (M13, U13.2 + gaps)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org),
-- headless with --fixed-dt 0.0166.  With world quests and steeds on:
--
-- 1. out of the starting dungeon the player's region keeps a board; a
--    quest is taken up (the quest log, the hook) and finished: its gold
--    is paid, the emissary's count rises;
-- 2. a mod's template (a kill whose reward is the rare mount
--    night-palfrey, weighted to win its slot) rolls with the next
--    generation: finishing it puts a real rare horse in the stable
--    (steeds), not a recorded id;
-- 3. a mod's escort template rolls the same way: its anchor lies on one of
--    M10's roads or tracks (lf.roads), and the traveller walks along one
--    arm of that pixel's road, the straight way of the painted road, not a
--    north east stretch.  Quits 0.

local here = string.match(debug.getinfo(1, "S").source, "^@(.*)/[^/]*$") or "tests/play"
package.path = here .. "/../certify/?.lua;" .. package.path
local cert = require("lib.cert")

lf.config_set("worldquests.enabled", true)
lf.config_set("worldquests.auto-start", false)
lf.config_set("steeds.enabled", true)
lf.config_set("debug.god-mode", true)

started, completed = 0, 0
function on_started(event) started = started + 1 end
function on_completed(event) completed = completed + 1 end
lf.on("world-quest-started", "on_started")
lf.on("world-quest-completed", "on_completed")

local region, quest, gold_before = nil, nil, nil

-- the uid of the board's quest of a template, nil when none
local function find(template)
	for uid in string.gmatch(lf.worldquests.board(region), "[^,]+") do
		if lf.worldquests.info(uid, "template") == template then
			return uid
		end
	end
	return nil
end

local mount_yaml = [[
version: 1
templates:
  - id: play-mount
    kind: kill
    title: The Palfrey's Price
    text: Hunt %s for the rare mount
    target: Old Greymane
    weight: 100000
    hours: [4, 5]
    foes: [9]
    rewards:
      - { kind: gold, amount: 50 }
      - { kind: mount, id: night-palfrey }
]]

local escort_yaml = [[
version: 1
templates:
  - id: play-escort
    kind: escort
    title: The Long Walk
    text: Walk %s along the road
    target: Brannoc the Peddler
    weight: 100000
    hours: [4, 5]
    count: 1
    foes: [136]
    rewards:
      - { kind: gold, amount: 50 }
]]

-- the escort walk's bookkeeping
local anchor_pixel, p0, walked = nil, nil, 0

cert.run({
	-- 1. the board
	{ "outside", function()
		if lf.world.space() ~= "exterior" then
			lf.world.exit()
			return false
		end
		return true
	end, 600 },

	{ "board", function()
		local regions = lf.worldquests.regions()
		if regions == "" then
			return false
		end
		region = tonumber(string.match(regions, "%d+"))
		local board = lf.worldquests.board(region)
		lf.test.assert(board ~= "", "the region has a board")
		quest = string.match(board, "%d+")
		lf.test.assert_eq(lf.worldquests.info(quest, "state"), "offered", "a quest is on offer")
		lf.log("board of region " .. region .. ": " .. board .. " first: " .. lf.worldquests.info(quest, "title"))
		return true
	end, 600 },

	{ "take-and-finish", function()
		lf.test.assert(lf.worldquests.start(quest), "the quest is taken up")
		lf.test.assert_eq(started, 1, "world-quest-started was emitted")
		lf.test.assert(string.find(lf.worldquests.active(), quest), "it is active")
		gold_before = lf.items.gold()
		lf.test.assert(lf.worldquests.complete(quest), "it is finished")
		lf.test.assert_eq(completed, 1, "world-quest-completed was emitted")
		lf.test.assert_eq(lf.worldquests.completed(), 1, "the count rises")
		lf.test.assert(lf.items.gold() > gold_before, "its gold was paid")
		return true
	end, 10 },

	-- 2. the rare mount
	{ "mount-template", function()
		lf.test.assert_eq(lf.worldquests.add_templates(mount_yaml), 1, "the mount template is added")
		lf.test.assert_eq(lf.steeds.count("horse"), 0, "no horse yet")
		return true
	end, 10 },

	{ "wait-for-the-roll", cert.skip_hours(13), 600 },

	{ "mount", function()
		lf.worldquests.update()
		quest = find("play-mount")
		if quest == nil then
			return false
		end
		lf.test.assert(lf.worldquests.start(quest), "the mount quest is taken up")
		lf.test.assert(lf.worldquests.complete(quest), "and finished")
		lf.log("rewards: " .. lf.worldquests.info(quest, "rewards") .. "; mounts: " .. lf.worldquests.mounts())
		lf.test.assert(string.find(lf.worldquests.mounts(), "night-palfrey", 1, true), "the mount is recorded")
		return true
	end, 600 },

	{ "stable", function()
		lf.worldquests.update()
		lf.test.assert_eq(lf.worldquests.pending_mounts(), "", "nothing waits: the steeds took the mount")
		lf.test.assert_eq(lf.steeds.count("horse"), 1, "a horse is in the stable")
		local id = tonumber(string.match(lf.steeds.list(), "%d+"))
		local info = lf.steeds.steed(id)
		lf.log("steed: " .. info)
		lf.test.assert(string.find(info, "Night Palfrey"), "named after the mount")
		lf.test.assert(string.find(info, "black"), "in its coat")
		lf.test.assert(lf.steeds.remove(id), "it is a horse like any other (sold)")
		return true
	end, 10 },

	-- 3. the escort on a road
	{ "escort-template", function()
		lf.test.assert(lf.worldquests.remove_templates() >= 1, "the mount template goes")
		lf.test.assert_eq(lf.worldquests.add_templates(escort_yaml), 1, "the escort template is added")
		return true
	end, 10 },

	{ "wait-for-the-escort", cert.skip_hours(13), 600 },

	{ "escort", function()
		lf.worldquests.update()
		quest = find("play-escort")
		if quest == nil then
			return false
		end
		local mx, my = string.match(lf.worldquests.info(quest, "map"), "(%d+),(%d+)")
		mx, my = tonumber(mx), tonumber(my)
		anchor_pixel = { mx, my }
		local kind = lf.roads.kind(mx, my)
		lf.log("escort at pixel " .. mx .. "," .. my .. " (" .. kind .. ", arms " .. lf.roads.mask(mx, my) .. ")")
		lf.test.assert(kind == "road" or kind == "track", "the escort starts on a road or a track")
		lf.test.assert(lf.worldquests.start(quest), "the escort is taken up")
		lf.test.assert(lf.world.teleport(mx, my), "to its pixel")
		return true
	end, 600 },

	{ "traveller", function()
		local at = lf.worldquests.target(quest)
		if at == nil then
			return false
		end
		local x, y, z = string.match(at, "([-%d.]+),([-%d.]+),([-%d.]+)")
		p0 = { tonumber(x), tonumber(y), tonumber(z) }
		walked = 0
		return true
	end, 1200 },

	{ "walk", function()
		local at = lf.worldquests.target(quest)
		if at == nil then
			return false
		end
		local x, y, z = string.match(at, "([-%d.]+),([-%d.]+),([-%d.]+)")
		x, z = tonumber(x), tonumber(z)
		-- the player stays beside the traveller (the escort walks while it is within 15 m)
		lf.player.teleport(x + 1.5, tonumber(y), z)
		walked = walked + 1
		local dx, dz = x - p0[1], z - p0[3]
		local dist = math.sqrt(dx * dx + dz * dz)
		if dist < 60.0 then
			return false
		end
		-- 60 m on: the displacement lies along one arm of the pixel's road
		local mask = lf.roads.mask(anchor_pixel[1], anchor_pixel[2])
		local arms = { { 128, 0, -1 }, { 64, 1, -1 }, { 32, 1, 0 }, { 16, 1, 1 }, { 8, 0, 1 },
		               { 4, -1, 1 }, { 2, -1, 0 }, { 1, -1, -1 } }   -- (bit, east, south) in engine X and Z
		local best = -1
		for _, arm in ipairs(arms) do
			-- Lua 5.1 has no bit operators: the bit is set when the quotient is odd
			if math.floor(mask / arm[1]) % 2 == 1 then
				local len = math.sqrt(arm[2] * arm[2] + arm[3] * arm[3])
				local cos = (dx * arm[2] + dz * arm[3]) / (dist * len)
				best = math.max(best, cos)
			end
		end
		lf.log("escort walked " .. string.format("%.1f", dist) .. " m in " .. walked .. " ticks, cos to the road " ..
		       string.format("%.3f", best))
		lf.test.assert(best > 0.98, "the traveller walks along an arm of the road")
		return true
	end, 60 * 120 },
})
