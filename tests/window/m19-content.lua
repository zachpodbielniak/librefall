-- m19-content.lua - the big content drawn: a super dungeon's wing grown
-- from Daggerfall's blocks and its keeper, the sea serpent risen beside a
-- sloop with the herald's announcement, then hurt and enraged (M19, U19.4)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start,
-- god mode, the clock still at noon, bigcontent.enabled with
-- bigcontent.anywhere, sea.enabled and the herald (ui.quest-herald), a
-- level-12 character (lf.test.set_level).  One PNG per step:
--   01-super-wing      inside the Drowned Reliquary's first wing (real
--                      blocks, the run's own layout)
--   02-keeper          the wing's keeper, 4.5 m away
--   03-serpent-risen   from a sloop's deck at Daggerfall's harbour: the
--                      Tide Wyrm arched out of the water, green, its name
--                      and health on the HUD, the herald's announcement
--   04-serpent-enraged the same serpent after harpoons: red, enraged
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 1500
local UNITS = 40

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("bigcontent.enabled", true)
lf.config_set("bigcontent.anywhere", true)
lf.config_set("sea.enabled", true)
lf.config_set("ui.quest-herald", true)

local keeper = nil
local entered = false
local harbour = nil
local anchor_x, anchor_z, anchor_wx, anchor_wz = nil, nil, nil, nil

local function split(text, sep)
	local out = {}
	for part in string.gmatch(text, "([^" .. sep .. "]+)") do
		out[#out + 1] = tonumber(part) or part
	end
	return out
end

local function engine(wx, wz)
	return anchor_x + (wx - anchor_wx) / UNITS, anchor_z - (wz - anchor_wz) / UNITS
end

local function mark()
	local w = split(lf.sea.world(), ",")
	anchor_x, anchor_z = lf.player.x(), lf.player.z()
	anchor_wx, anchor_wz = w[1], w[2]
end

local atan2 = math.atan2 or math.atan

-- from where the player stands, look at the serpent (a little above the water)
local function look_at_serpent()
	mark()
	local p = split(lf.bigcontent.serpent_position(), ",")
	local tx, tz = engine(p[1], p[2])
	local x, y, z = lf.player.x(), lf.player.y() + 1.6, lf.player.z()
	local d = math.sqrt((tx - x) ^ 2 + (tz - z) ^ 2)
	lf.player.look(math.deg(atan2(tx - x, tz - z)), math.deg(atan2(lf.sea.sea_level() + 3 - y, d)))
	lf.log(string.format("the serpent at %.1f %.1f, %.1f m away", tx, tz, d))
end

local steps = {
	{ name = "01-super-wing", wait = 240, act = function()
		lf.world.advance_to_hour(12)
		lf.test.assert(lf.test.set_level(12) == 12, "level 12")
		-- the quick start stands in Privateer's Hold: a wing is entered from the street
		lf.world.teleport_to("Daggerfall", "Daggerfall")
	end, ready = function()
		if not entered then
			if lf.world.space() ~= "exterior" then
				return false
			end
			local ok, err = pcall(lf.bigcontent.enter_super, "drowned-reliquary", 0)
			lf.test.assert(ok and err, "the first wing: " .. tostring(err))
			entered = true
			return false
		end
		if lf.world.space() ~= "dungeon" then
			return false
		end
		keeper = lf.bigcontent.keeper()
		return keeper ~= nil
	end, check = function()
		lf.test.assert(lf.bigcontent.super_run() == "drowned-reliquary", "the run")
		lf.test.assert(lf.entity.count() > 1, "the wing has foes")
	end },

	{ name = "02-keeper", wait = 30, act = function()
		-- a spot 4.5 m from the keeper with a floor under it and nothing
		-- between (lf.parkour.ray), facing the keeper
		local kx, ky, kz = lf.entity.x(keeper), lf.entity.y(keeper), lf.entity.z(keeper)
		local px, pz = nil, nil
		for i = 0, 15 do
			local a = math.rad(i * 22.5)
			local dx, dz = math.sin(a), math.cos(a)
			local wall = lf.parkour.ray(kx, ky + 1, kz, dx, 0, dz, 5)
			local floor = lf.parkour.ray(kx + dx * 4.5, ky + 1, kz + dz * 4.5, 0, -1, 0, 3)
			if wall < 0 and floor >= 0 then
				px, pz = kx + dx * 4.5, kz + dz * 4.5
				break
			end
		end
		lf.test.assert(px ~= nil, "room beside the keeper")
		lf.player.teleport(px, ky + 0.3, pz)
		lf.player.look(math.deg(atan2(kx - px, kz - pz)), 0)
	end, before_shot = function()
		-- it may have stepped: face it again
		local kx, kz = lf.entity.x(keeper), lf.entity.z(keeper)
		lf.player.look(math.deg(atan2(kx - lf.player.x(), kz - lf.player.z())), 0)
	end, check = function()
		lf.test.assert(not lf.entity.is_dead(keeper), "the keeper stands")
	end },

	{ name = "03-serpent-risen", wait = 90, act = function()
		lf.world.teleport_to("Daggerfall", "Daggerfall")
	end, ready = function()
		if lf.world.space() ~= "exterior" then
			return false
		end
		if harbour == nil then
			harbour = lf.sea.harbour_at(lf.travel.x(), lf.travel.y())
			lf.test.assert(harbour ~= nil, "Daggerfall has a harbour")
			lf.test.give_gold(10000)
			lf.test.assert(lf.sea.go_to(harbour, "shipyard"), "at the shipyard")
			lf.test.assert(lf.sea.take("shipyard", 1), "a sloop bought")
			lf.test.assert(lf.sea.go_to(harbour, "crew-hall"), "at the crew hall")
			lf.test.assert(lf.sea.take("crew-hall", 1), "hands hired")
			lf.test.assert(lf.sea.go_to(harbour, "quay"), "at the quay")
			lf.test.assert(lf.sea.board(), "at the sloop's helm")
			lf.test.assert(lf.bigcontent.summon_serpent("tide-wyrm"), "the Tide Wyrm rises")
			mark()
		end
		return true
	end, before_shot = function()
		look_at_serpent()
	end, check = function()
		lf.test.assert(lf.bigcontent.serpent() == "tide-wyrm", "the serpent is up")
		lf.test.assert(lf.bigcontent.announcement() ~= nil, "the herald's news")
	end },

	{ name = "04-serpent-enraged", wait = 60, act = function()
		-- harpoons (and the crew's) until it is enraged; the ship is struck back
		local guard = 0
		while lf.bigcontent.serpent_phase() ~= "enraged" and guard < 400 do
			lf.bigcontent.update(1.3)
			pcall(lf.bigcontent.harpoon)
			guard = guard + 1
		end
		lf.test.assert(lf.bigcontent.serpent_phase() == "enraged", "enraged")
	end, before_shot = function()
		look_at_serpent()
	end, check = function()
		lf.test.assert(lf.bigcontent.serpent_health() > 0, "still alive")
	end }
}

local index = 1
local phase = "act"
local frames = 0

-- the quick start's message boxes hide the view: close them until none
-- came for a second
local quiet = 0

local function settle()
	if lf.ui.is_open("message-box") then
		local guard = 0
		while lf.ui.is_open("message-box") and guard < 16 do
			lf.ui.close("message-box")
			guard = guard + 1
		end
		quiet = 0
		return false
	end
	quiet = quiet + 1
	return quiet > 60
end

local settled = false

local function advance()
	if not settled then
		settled = settle()
		return
	end
	local step = steps[index]
	if step == nil then
		return
	end
	-- the level the script gives opens the character sheet (a level up): out of the view
	if lf.ui.is_open("character-sheet") then
		lf.ui.close("character-sheet")
	end
	frames = frames + 1
	if phase == "act" then
		lf.log("step", step.name)
		if step.act then
			step.act()
		end
		phase = "ready"
		frames = 0
	elseif phase == "ready" then
		if step.ready and not step.ready() then
			lf.test.assert(frames < LOAD_LIMIT, step.name .. ": ready in time")
			return
		end
		phase = "wait"
		frames = 0
	elseif phase == "wait" then
		if frames >= step.wait then
			if step.before_shot then
				step.before_shot()
				step.before_shot = nil
				frames = step.wait - 30
				return
			end
			lf.test.screenshot(step.name .. ".png")
			phase = "shot"
			frames = 0
		end
	elseif phase == "shot" then
		if lf.test.screenshot_done() then
			if step.check then
				step.check()
			end
			index = index + 1
			phase = "act"
			if index > #steps then
				lf.test.quit(0)
			end
		else
			lf.test.assert(frames < SHOT_LIMIT, step.name .. ": the screenshot is written")
		end
	end
end

-- a script error fails the run at once instead of timing out
function frame(event)
	local ok, err = pcall(advance)
	if not ok then
		lf.test.assert(false, tostring(err))
	end
end

lf.on("draw-hud", "frame")
