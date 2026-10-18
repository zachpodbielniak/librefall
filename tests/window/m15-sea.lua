-- m15-sea.lua - the sea: Daggerfall's harbour, ships at their berths and
-- at sea, the helm, the shipyard window, a lighthouse at night and the
-- seabed (M15, U15.1)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start,
-- then Daggerfall's port (the city stands inland; its harbour is on the
-- nearest coast) at noon, god mode, the clock still, sea.enabled (deep
-- water, harbours and lighthouses on by default).  One PNG per step:
--   01-quay              the quay running out to sea, a carrack and a cog
--                        at its berths, the shipyard's and crew hall's huts
--   02-ship-at-sea       a caravel at anchor out at sea (her canvas furled),
--                        seen from the lighthouse's foot
--   03-helm              at the carrack's helm under way: her deck, masts
--                        and sails ahead, the helm's line on the HUD
--   04-shipyard          the shipyard's window: the five types and the
--                        owned ships' repairs, refits and sales
--   05-lighthouse-night  the harbour's lighthouse at night, its lamp and
--                        its beam lit
--   06-seabed            under water: the seabed below the berths
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900
local UNITS = 40

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("sea.enabled", true)

local harbour = nil
local carrack = nil
local caravel = nil
-- an engine position and the world coordinates it stands at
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

-- world X, Z -> engine X, Z (from the anchor the player stood at)
local function engine(wx, wz)
	return anchor_x + (wx - anchor_wx) / UNITS, anchor_z - (wz - anchor_wz) / UNITS
end

-- remembers where the player stands, in both spaces
local function mark()
	local w = split(lf.sea.world(), ",")
	anchor_x, anchor_z = lf.player.x(), lf.player.z()
	anchor_wx, anchor_wz = w[1], w[2]
end

local atan2 = math.atan2 or math.atan

-- stands at engine (x, y, z) looking at the world point (wx, wz) at height ty
local function look_from(x, y, z, wx, wz, ty)
	local tx, tz = engine(wx, wz)
	lf.player.teleport(x, y, z)
	local yaw = math.deg(atan2(tx - x, tz - z))
	local d = math.sqrt((tx - x) ^ 2 + (tz - z) ^ 2)
	lf.player.look(yaw, math.deg(atan2(ty - y, d)))
end

-- from the shore 20 m beside the quay's foot, looking at a world point
function side_view(wx, wz, ty)
	lf.test.assert(lf.sea.go_to(harbour, "quay"), "at the quay")
	mark()
	local qx, qz, yaw = place("quay")
	local r = math.rad(yaw - 90)
	local px, pz = engine(qx + math.sin(r) * 20 * UNITS, qz - math.cos(r) * 20 * UNITS)
	look_from(px, lf.player.y() + 1.5, pz, wx, wz, ty)
end

local steps = {
	{ name = "01-quay", wait = 240, act = function()
		lf.world.advance_to_hour(12)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
	end, ready = function()
		if lf.world.space() ~= "exterior" then
			return false
		end
		if harbour == nil then
			harbour = lf.sea.harbour_at(lf.travel.x(), lf.travel.y())
			lf.test.assert(harbour ~= nil, "Daggerfall has a harbour")
			-- the purse the three ships cost (coins weigh: more would
			-- sink a swimmer)
			lf.test.give_gold(57200)
			lf.test.assert(lf.sea.go_to(harbour, "shipyard"), "at the shipyard")
			lf.test.assert(lf.sea.take("shipyard", 4), "a carrack bought")
			lf.test.assert(lf.sea.take("shipyard", 2), "a cog bought")
			lf.test.assert(lf.sea.take("shipyard", 3), "a caravel bought")
			carrack, caravel = 1, 3
			lf.test.assert(lf.sea.go_to(harbour, "quay"), "at the quay")
			mark()
		end
		return true
	end, before_shot = function()
		-- from the shore beside the quay's foot, looking out along it
		local hx, hz = place("berth", 0)
		side_view(hx, hz, lf.sea.sea_level() + 3)
	end },

	{ name = "02-ship-at-sea", wait = 60, act = function()
		-- the caravel out at sea, all canvas set, seen from the shore
		local hx, hz, yaw = place("berth", 0)
		local r = math.rad(yaw)
		local sx, sz = hx + math.sin(r) * 90 * UNITS, hz - math.cos(r) * 90 * UNITS
		lf.test.assert(lf.sea.place(caravel, sx, sz, (yaw + 70) % 360), "the caravel at sea")
		lf.sea.set_wind((yaw + 160) % 360, 8)
		-- from the lighthouse's foot, dry ground on the coast
		lf.test.assert(lf.sea.go_to(harbour, "lighthouse"), "at the lighthouse")
		mark()
		local lx, lz = place("lighthouse")
		local r = math.atan2 and math.atan2(sx - lx, -(sz - lz)) or math.atan(sx - lx, -(sz - lz))
		local px, pz = engine(lx + math.sin(r) * 4 * UNITS, lz - math.cos(r) * 4 * UNITS)
		look_from(px, lf.player.y() + 1, pz, sx, sz, lf.sea.sea_level() + 6)
	end, check = function()
		local f = split(lf.sea.ship(caravel), "\t")
		lf.test.assert(lf.sea.region(f[7], f[8]) ~= "land", "the caravel is at sea")
	end },

	{ name = "03-helm", wait = 120, act = function()
		lf.test.assert(lf.sea.go_to(harbour, "quay"), "back at the quay")
		lf.test.assert(lf.sea.board(carrack), "the carrack's helm")
		lf.test.assert(lf.sea.sail(1) == 1, "all sail")
		lf.player.look(select(3, place("quay")), -4)
	end, check = function()
		lf.test.assert(lf.sea.describe() ~= nil, "the helm's line")
	end },

	{ name = "04-shipyard", wait = 10, act = function()
		lf.sea.sail(0)
		lf.test.assert(lf.sea.leave(), "left the helm")
		lf.test.assert(lf.sea.go_to(harbour, "shipyard"), "at the shipyard")
		lf.test.assert(lf.sea.open("shipyard"), "the shipyard's window")
	end, check = function()
		lf.test.assert(lf.ui.is_open("harbour"), "the harbour window is open")
		lf.test.assert(string.find(lf.sea.window_lines(), "Carrack") ~= nil, "the carrack listed")
	end },

	{ name = "05-lighthouse-night", wait = 120, act = function()
		lf.ui.close("harbour")
		lf.world.advance_to_hour(23)
		lf.test.assert(lf.sea.lit(), "the lighthouses burn")
		lf.test.assert(lf.sea.go_to(harbour, "lighthouse"), "at the lighthouse")
		mark()
	end, before_shot = function()
		local lx, lz, yaw = place("lighthouse")
		local r = math.rad(yaw + 180)
		local px, pz = engine(lx + math.sin(r) * 70 * UNITS, lz - math.cos(r) * 70 * UNITS)
		look_from(px, lf.player.y() + 6, pz, lx, lz, lf.player.y() + 18)
	end },

	{ name = "06-seabed", wait = 60, act = function()
		lf.world.advance_to_hour(12)
		lf.test.assert(lf.sea.go_to(harbour, "berth", 1), "at a berth")
		lf.player.teleport(lf.player.x(), lf.sea.sea_level() - 3, lf.player.z())
		lf.player.look(select(3, place("quay")), -35)
	end, check = function()
		lf.test.assert(lf.sea.depth() > 4, "deep water under the berth")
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
