-- m21-death.lua - the WoW style death in the window: the stone, the
-- corpse, the ghost's grey, the spirit healer (M21, U21.6)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start
-- in Privateer's Hold, the clock still, death.mode spirit.  One PNG per
-- step:
--   01-stone          a resurrection stone lit where the player stood,
--                     seen from a few steps back: the standing stone,
--                     glowing pale blue
--   02-corpse         dead and released: the ghost at the stone looks down
--                     at its own body on the floor, the world grey, the
--                     ghost banner over the view
--   03-ghost-grey     the ghost looks back along the hall: the grey grade
--                     over the dungeon (compare 01, alive)
--   04-healer         outside at noon, dead again and released: the spirit
--                     healer (the temple's robed elder, pale and shining)
--                     stands before the ghost at its graveyard, a column
--                     of light over it
--   05-corpse-outside the ghost, run back (a teleport along the way), a
--                     few strides from its body outside: the corpse in the
--                     grey snow under its pale column of light, the banner
--                     offering the resurrection at the corpse
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900

lf.config_set("world.time-scale", 0)
lf.config_set("death.mode", "spirit")
lf.config_set("debug.god-mode", true)

local atan2 = math.atan2 or math.atan

local function split(line)
	local parts = {}
	for field in string.gmatch(line .. "\t", "([^\t]*)\t") do
		parts[#parts + 1] = field
	end
	return parts
end

-- the sights of the active space by kind: { x, y, z, name, home }
local function sights()
	local found = {}
	local text = lf.spirit.sights()
	if text == nil or text == "" then
		return found
	end
	for line in string.gmatch(text .. "\n", "([^\n]*)\n") do
		local p = split(line)
		found[p[1]] = { x = tonumber(p[2]), y = tonumber(p[3]), z = tonumber(p[4]), name = p[5], home = p[6] == "true" }
	end
	return found
end

-- the player looks at a point (its eye 1.6 m over its feet)
local function look_at(x, y, z)
	local dx, dz = x - lf.player.x(), z - lf.player.z()
	local dy = y - (lf.player.y() + 1.6)
	lf.player.look(math.deg(atan2(dx, dz)), math.deg(atan2(dy, math.sqrt(dx * dx + dz * dz))))
end

local stone = nil
local out_frames, out_yaw = 0, 0

local steps = {
	{ name = "01-stone", wait = 70, act = function()
		lf.test.assert(lf.world.space() == "dungeon", "the quick start is in Privateer's Hold")
		lf.test.assert(lf.spirit.add_stone("Window stone"), "a stone lit where the player stands")
		stone = { x = lf.player.x(), y = lf.player.y(), z = lf.player.z() }
		-- a few steps back, looking at it
		lf.player.move(-1, 0)
	end, before_shot = function()
		lf.player.stop()
		look_at(stone.x, stone.y + 1.0, stone.z)
	end, check = function()
		lf.test.assert(sights().stone ~= nil, "the stone is a sight")
		lf.test.assert(sights().corpse == nil, "the living leave no corpse")
	end },

	{ name = "02-corpse", wait = 40, act = function()
		lf.test.assert(lf.entity.kill(lf.entity.player()), "the player dies")
	end, ready = function()
		if lf.spirit.state() ~= "dead" then
			return false
		end
		lf.test.assert(lf.spirit.release(), "the spirit is released")
		return true
	end, before_shot = function()
		local corpse = sights().corpse
		lf.test.assert(corpse ~= nil, "the body lies where the player fell")
		look_at(corpse.x, corpse.y + 0.2, corpse.z)
	end, check = function()
		lf.test.assert(lf.spirit.state() == "ghost", "a ghost")
		lf.test.assert(not lf.ui.is_open("death"), "the death screen closed with the release")
		lf.test.assert(lf.spirit.describe() ~= nil, "the ghost banner")
	end },

	{ name = "03-ghost-grey", wait = 20, act = function()
		lf.player.look(lf.player.yaw() + 180, 0)
	end },

	{ name = "04-healer", wait = 60, act = function()
		lf.test.assert(lf.spirit.resurrect_corpse() or lf.spirit.resurrect_healer(), "the ghost rises")
		lf.world.advance_to_hour(12)
		lf.world.exit()
	end, ready = function()
		if lf.world.space() ~= "exterior" then
			return false
		end
		if lf.spirit.state() == "alive" then
			-- a few strides from the dungeon's door into the open, then the death
			out_frames = out_frames + 1
			if out_frames == 1 then
				out_yaw = lf.player.yaw()
			end
			if out_frames < 90 then
				lf.player.look(out_yaw, 0)
				lf.player.move(1, 0)
				return false
			end
			lf.player.stop()
			lf.test.assert(lf.entity.kill(lf.entity.player()), "the player dies outside")
			return false
		end
		if lf.spirit.state() == "dead" then
			lf.test.assert(lf.spirit.release(), "the spirit is released to its healer")
			return false
		end
		return lf.spirit.state() == "ghost" and sights().healer ~= nil
	end, before_shot = function()
		local healer = sights().healer
		lf.log("the spirit healer of " .. healer.name)
		look_at(healer.x, healer.y + 1.1, healer.z)
	end, check = function()
		lf.test.assert(lf.spirit.can_healer(), "at the healer")
	end },

	{ name = "05-corpse-outside", wait = 90, act = function()
		local parts = split(lf.spirit.direction())
		lf.log("the corpse lies " .. parts[2] .. " m off at bearing " .. parts[1])
		-- the run back, shortened: 7 m from the body on the open way the
		-- player had walked out of the dungeon
		local corpse = sights().corpse
		lf.test.assert(corpse ~= nil, "the body lies outside, seen from afar")
		local r = math.rad(out_yaw)
		lf.player.teleport(corpse.x - math.sin(r) * 7, corpse.y + 2, corpse.z - math.cos(r) * 7)
	end, before_shot = function()
		local corpse = sights().corpse
		look_at(corpse.x, corpse.y + 0.3, corpse.z)
	end, check = function()
		lf.test.assert(lf.spirit.state() == "ghost", "still a ghost")
		lf.test.assert(lf.spirit.can_corpse(), "within reach of the body")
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
				frames = step.wait - 15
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
