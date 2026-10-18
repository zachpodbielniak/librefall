-- m15-captain.lua - Captain's Sea: a detailed ship at night, the
-- harbourmaster's window, a cabin, and the Eltheric Ocean with an
-- island (M15, U15.3)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start,
-- then Daggerfall's harbour, god mode, the clock still, sea.enabled with
-- every U15.3 option on.  One PNG per step:
--   01-detailed-night    a carrack at her berth at night, seen from the
--                        shore beside the quay: rigging, shrouds and
--                        ratlines, gun ports and guns, pennants, her
--                        lanterns lit; the harbourmaster's hut nearby
--   02-harbourmaster     the harbourmaster's window: the board's contracts,
--                        the kingdom's letter of marque, the charts, the
--                        market
--   03-cabin             below in the carrack's cabin (anchored at her berth)
--   04-open-ocean        out past the western edge of the map at a
--                        caravel's helm: open water and a small island
--                        with its camp or ruin ahead
--   05-deck              stepped off the caravel's helm onto her
--                        quarterdeck, looking forward along her deck: the
--                        ship's model (planking, the painted wale,
--                        bulwarks with the entry ports, the hatch, the
--                        steps down) under her masts
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900
local UNITS = 40

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("sea.enabled", true)
lf.config_set("sea.captain", true)
lf.config_set("sea.cabins", true)
lf.config_set("sea.detailed-ships", true)
lf.config_set("sea.ocean-holes", true)
lf.config_set("sea.open-ocean", true)

local harbour = nil
local carrack = nil
local caravel = nil
local island = nil
local anchor_x, anchor_z, anchor_wx, anchor_wz = nil, nil, nil, nil

local function split(text, sep)
	local out = {}
	for part in string.gmatch(text, "([^" .. sep .. "]+)") do
		out[#out + 1] = tonumber(part) or part
	end
	return out
end

local function place(name, index)
	local p = split(lf.sea.place_of(harbour, name, index or 0), ",")
	return p[1], p[2], p[3]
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

local function look_from(x, y, z, wx, wz, ty)
	local tx, tz = engine(wx, wz)
	lf.player.teleport(x, y, z)
	local yaw = math.deg(atan2(tx - x, tz - z))
	local d = math.sqrt((tx - x) ^ 2 + (tz - z) ^ 2)
	lf.player.look(yaw, math.deg(atan2(ty - y, d)))
end

local steps = {
	{ name = "01-detailed-night", wait = 240, act = function()
		lf.world.advance_to_hour(22)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
	end, ready = function()
		if lf.world.space() ~= "exterior" then
			return false
		end
		if harbour == nil then
			harbour = lf.sea.harbour_at(lf.travel.x(), lf.travel.y())
			lf.test.assert(harbour ~= nil, "Daggerfall has a harbour")
			carrack = lf.sea.add("carrack", "Lantern")
			lf.test.assert(lf.sea.berth(carrack, harbour, 0), "the carrack at her berth")
			lf.sea.set_crew(carrack, 30)
			caravel = lf.sea.add("caravel", "Far Seeker")
			lf.test.assert(lf.sea.go_to(harbour, "quay"), "at the quay")
			mark()
		end
		return true
	end, before_shot = function()
		-- a clear night; from the deck of the caravel at anchor 60 m out
		-- beyond the berth, looking back at the carrack's rigging and lanterns
		lf.weather.set("sunny")
		mark()
		local bx, bz = place("berth", 0)
		local qx, qz = place("quay")
		local d = math.sqrt((bx - qx) ^ 2 + (bz - qz) ^ 2)
		local sx, sz = bx + (bx - qx) / d * 60 * UNITS, bz + (bz - qz) / d * 60 * UNITS
		-- her bow towards the carrack (a heading of 0 sails south, 90 east)
		local heading = math.deg(atan2(bx - sx, -(bz - sz))) % 360
		lf.test.assert(lf.sea.place(caravel, sx, sz, heading), "the caravel off the berth")
		local px, pz = engine(sx, sz)
		lf.player.teleport(px, lf.sea.sea_level() - 1, pz)
		lf.test.assert(lf.sea.board(caravel), "the caravel's helm")
		lf.sea.anchor(true)
		local tx, tz = engine(bx, bz)
		local yaw = math.deg(atan2(tx - lf.player.x(), tz - lf.player.z()))
		local dist = math.sqrt((tx - lf.player.x()) ^ 2 + (tz - lf.player.z()) ^ 2)
		lf.player.look(yaw, math.deg(atan2(lf.sea.sea_level() + 9 - lf.player.y(), dist)))
	end, check = function()
		lf.test.assert(lf.captain.enabled("detailed-ships"), "detailed ships on")
	end },

	{ name = "02-harbourmaster", wait = 20, act = function()
		lf.test.give_gold(3000)
		lf.sea.anchor(false)
		lf.test.assert(lf.sea.leave(), "off the caravel")
		lf.test.assert(lf.captain.go_to_post(harbour), "at the harbourmaster's post")
		lf.test.assert(lf.captain.open(), "the harbourmaster's window")
	end, check = function()
		lf.test.assert(lf.ui.is_open("harbourmaster"), "the window is open")
		local lines = lf.captain.window_lines()
		lf.test.assert(string.find(lines, "Sea chart") ~= nil, "a chart offered")
		lf.test.assert(string.find(lines, "Buy ") ~= nil, "the market")
	end },

	{ name = "03-cabin", wait = 60, act = function()
		lf.ui.close("harbourmaster")
		lf.world.advance_to_hour(12)
		if lf.sea.helm() ~= 0 then
			lf.sea.leave()
		end
		lf.test.assert(lf.sea.go_to(harbour, "quay"), "at the quay")
		lf.test.assert(lf.sea.board(carrack), "the carrack's helm")
		lf.test.assert(lf.sea.anchor(true), "anchored")
		lf.test.assert(lf.captain.enter_cabin(), "below")
	end, ready = function()
		return lf.world.space() == "interior"
	end, check = function()
		lf.test.assert(lf.captain.cabin() == carrack, "in the carrack's cabin")
	end },

	{ name = "04-open-ocean", wait = 240, act = function()
		lf.test.assert(lf.captain.leave_cabin(), "back up")
		lf.sea.anchor(false)
		lf.test.assert(lf.sea.leave(), "left the helm")
		lf.world.teleport(0, 250)
	end, ready = function()
		if lf.world.space() ~= "exterior" or lf.sea.world() == nil then
			return false
		end
		if island == nil then
			mark()
			local w = split(lf.sea.world(), ",")
			local list = lf.captain.islands(-2 * 32768, w[2], 20000)
			lf.test.assert(list ~= "", "an island off the map")
			island = split(list:match("^[^\n]+"), "\t")
			-- the caravel 260 m east of the island, her bow to it
			local sx, sz = island[3] + 260 * UNITS, island[4]
			lf.test.assert(lf.sea.place(caravel, sx, sz, 270), "the caravel out there")
			local px, pz = engine(sx, sz)
			lf.player.teleport(px, lf.sea.sea_level() - 1, pz)
			lf.test.assert(lf.sea.board(caravel), "the caravel's helm")
			lf.sea.anchor(true)
		end
		return true
	end, before_shot = function()
		local f = split(lf.sea.ship(caravel), "\t")
		local px, pz = engine(f[7], f[8])
		look_from(px, lf.sea.sea_level() + 4, pz, island[3], island[4], lf.sea.sea_level() + island[6] * 0.5)
	end, check = function()
		lf.test.assert(lf.captain.ocean(), "out on the Eltheric Ocean")
	end },

	{ name = "05-deck", wait = 90, act = function()
		lf.test.assert(lf.captain.step_on_deck(), "onto the caravel's deck")
	end, ready = function()
		return lf.captain.deck() == caravel
	end, before_shot = function()
		-- her heading is the yaw that looks along her bow
		local f = split(lf.sea.ship(caravel), "\t")
		lf.player.look(f[9], -12)
	end, check = function()
		lf.test.assert(lf.captain.deck() == caravel, "still on her deck")
		lf.test.assert(lf.captain.decks() >= 1, "her deck is walkable")
	end }
}

local index = 1
local phase = "act"
local frames = 0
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

function frame(event)
	local ok, err = pcall(advance)
	if not ok then
		lf.test.assert(false, tostring(err))
	end
end

lf.on("draw-hud", "frame")
