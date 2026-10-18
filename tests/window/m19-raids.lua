-- m19-raids.lua - an online Oblivion gate on a realm with its own
-- Daggerfall data: the portal in Daggerfall's street, its plane, the
-- sigil stone and its warden (M19, U19.3)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Needs a realm and a configuration that reaches it (features: online,
-- online.server, online.ca-file, online.auto-connect): a librefall-server
-- with an arena2 key, raids on, a town site at Daggerfall and a gate
-- opening there (tests/window/README.org, "m19-raids.lua", has the
-- commands).  Under `make test-window` (no configuration: the online
-- feature is off) the script logs that it was skipped and quits 0.
-- The quick start, god mode; the game connects as a guest.  One PNG per step:
--   01-portal   in Daggerfall's street fourteen metres south of the gate's
--               portal (the realm's raid-site news): the burning ring, its
--               column of light, the Daedra of its first wave and the town
--               watch as the realm's puppets, the compass's red raid mark
--   02-plane    through the portal: the plane the realm sent, built from the
--               player's own BLOCKS.BSA, its room run by the realm (its
--               Daedra are the realm's puppets)
--   03-sigil    before the sigil stone in the keep: the ember and its halo,
--               the warden standing before it
-- Windows hold the simulation, so the script advances from draw-hud.

local LOAD_LIMIT = 3600

lf.config_set("debug.god-mode", true)
lf.config_set("ui.target-frame", true)

-- LuaJIT (Lua 5.1): math.atan takes one argument
local atan2 = math.atan2 or math.atan

-- the raid mark: x, y, z and what it is, or nil
local function mark()
	local m = lf.online.raid_mark()
	if m == nil then
		return nil
	end
	local x, y, z, what = string.match(m, "([^,]+),([^,]+),([^,]+),([^,]+)")
	return tonumber(x), tonumber(y), tonumber(z), what
end

-- Online the realm checks every move: a jump of more than a couple of
-- metres in one frame is taken back (the prediction's correction), so
-- the script glides: half a metre a frame towards (@x, @y, @z); TRUE once there.
local function glide(x, y, z)
	local px, py, pz = lf.player.x(), lf.player.y(), lf.player.z()
	local dx, dz = x - px, z - pz
	local d = math.sqrt(dx * dx + dz * dz)
	lf.player.stop()
	if d <= 0.5 then
		lf.player.teleport(x, y, z)
		return true
	end
	lf.player.teleport(px + dx / d * 0.5, d < 3.0 and y or py, pz + dz / d * 0.5)
	return false
end

-- looks from where the player stands at the point @lift above (@x, @y, @z)
local function look_at(x, y, z, lift)
	local dx, dz = x - lf.player.x(), z - lf.player.z()
	local d = math.max(math.sqrt(dx * dx + dz * dz), 0.5)
	lf.player.look(math.deg(atan2(dx, dz)), math.deg(atan2(y + lift - (lf.player.y() + 1.6), d)))
end

local index = 1
local phase = "act"
local frames = 0

local steps = {
	{ name = "01-portal", wait = 60, act = function()
		lf.world.exit()
		lf.world.teleport_to("Daggerfall")
	end, ready = function()
		if lf.online.state() ~= "online" then
			return false
		end
		local x, y, z, what = mark()
		if x == nil or what ~= "gate" then
			return false
		end
		-- fourteen metres south of the portal (+Z), looking north at its middle
		if not glide(x, y, z + 14.0) then
			return false
		end
		look_at(x, y, z, 2.3)
		return true
	end, check = function()
		local x, y, z, what = mark()
		lf.log("realm", lf.online.realm(), "raids", lf.online.raids(), "mark", lf.online.raid_mark(), "pixel",
		       lf.world.map_x(), lf.world.map_y(), "near", lf.online.near())
		lf.test.assert(lf.online.raids() >= 1, "the realm's gate is known")
		lf.test.assert_eq(what, "gate", "the compass marks the gate's portal")
		lf.test.assert_eq(lf.world.space(), "exterior", "in Daggerfall's street")
	end },

	{ name = "02-plane", wait = 90, act = function()
	end, ready = function()
		if lf.world.space() == "exterior" then
			-- into the portal: walking in asks the realm for the plane (the game does)
			local x, y, z = mark()
			if x ~= nil and not glide(x, y, z) then
				return false
			end
		end
		if lf.world.space() ~= "dungeon" then
			-- asked again each second (the realm may not have the player's new place yet)
			if frames % 60 == 59 then
				lf.slash.run("/raids enter")
			end
			if frames % 600 == 300 then
				lf.log("waiting for the plane at", lf.player.x(), lf.player.y(), lf.player.z(), "mark",
				       lf.online.raid_mark())
			end
			return false
		end
		local x, y, z, what = mark()
		if x == nil or what ~= "sigil" then
			return false
		end
		-- level, towards the sigil keep
		lf.player.look(math.deg(atan2(x - lf.player.x(), z - lf.player.z())), 0)
		return true
	end, check = function()
		lf.log("plane", lf.online.raid_mark(), "near", lf.online.near())
		lf.test.assert_eq(lf.world.space(), "dungeon", "in the gate's plane")
	end },

	{ name = "03-sigil", wait = 90, act = function()
	end, ready = function()
		local x, y, z = mark()
		-- three metres before the stone, at its floor; a plane's walls may stop the glide
		-- (the realm checks each step): after fifteen seconds the shot is taken from there
		if not glide(x + 3.0, y - 1.0, z) and frames < 900 then
			return false
		end
		lf.log("before the sigil at", lf.player.x(), lf.player.y(), lf.player.z(), "the stone", x, y, z)
		look_at(x, y, z, 0.0)
		return true
	end, check = function()
		lf.log("sigil", lf.online.raid_mark(), "near", lf.online.near())
		lf.test.assert(lf.online.near() > 0, "the realm's warden and Daedra are near")
	end }
}

-- the quick start's message boxes hide the view: close them until none came for a second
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

function advance()
	if lf.online.state() == "disabled" then
		lf.log("m19-raids: skipped, the online feature is off (no realm configured)")
		lf.test.quit(0)
		return
	end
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
			if steps[index] == nil then
				lf.test.quit(0)
			end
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
