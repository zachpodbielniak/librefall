-- m11-foes.lua - elite and champion foes on screen: the glow, the name
-- and the badge in the target frame (M11, U11.2)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start
-- in Privateer's Hold, god mode, the clock still, the target frame on,
-- elites and champions on (their chances 0: only the script promotes).
-- One PNG per step:
--   01-elite-badge     before the nearest foe made an elite: its gold
--                      glow, its name "Given the Epithet" in gold in the
--                      target frame and the badge "Elite <kind>"
--   02-champion-badge  before another foe made a champion (fire aura,
--                      shielding): its glow, the badge naming its powers
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900

lf.config_set("ui.target-frame", true)
lf.config_set("ui.world-tooltips", true)
lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("foes.elites", true)
lf.config_set("foes.champions", true)
lf.config_set("foes.elite-chance", 0)
lf.config_set("foes.champion-chance", 0)

-- LuaJIT (Lua 5.1): math.atan takes one argument
local atan2 = math.atan2 or math.atan

local elite = nil
local champion = nil

-- a living enemy of the space other than @other, the nearest first
local function living_foe(other)
	local near = lf.entity.nearest(true)
	if near ~= nil and near ~= other and near ~= lf.entity.player() then
		return near
	end
	for i = 0, lf.entity.count() - 1 do
		local id = lf.entity.id(i)
		if id ~= other and id ~= lf.entity.player() and not lf.entity.is_dead(id) then
			return id
		end
	end
	return nil
end

-- stands @distance from the foe on the horizontal bearing @angle (degrees,
-- atan2(dx, dz)), looking at a point @lift above its feet.  The eye matches
-- the standing motor (1.8 - 0.09), so the ray crosses the foe at @lift.
local EYE = 1.71
local function stand_at(id, distance, angle, lift)
	local x = lf.entity.x(id)
	local y = lf.entity.y(id)
	local z = lf.entity.z(id)
	local rad = math.rad(angle)
	local ox = math.sin(rad) * distance
	local oz = math.cos(rad) * distance
	lf.player.stop()
	lf.player.teleport(x + ox, y, z + oz)
	lf.player.look(math.deg(atan2(-ox, -oz)), math.deg(atan2(lift - EYE, distance)))
	lf.hud.look()
end

-- One line back toward the player can run through a Hold wall, and then
-- every height misses.  Sweep the open neighbours (the way the player
-- approached, then the compass) and several heights until the target
-- frame names this foe, then stay there for the shot.
local LIFTS = { 0.35, 0.15, 0.6, 1.0 }
local RANGES = { 1.2, 1.8, 2.6, 3.5 }
local TURNS = { 0, 45, 90, 135, 180, 225, 270, 315 }
local face_for = nil
local face_locked = false
local face_base = 0
local sweep = 0
local function face(id)
	local tip
	local range
	local angle
	local lift
	local dx
	local dz
	if face_for ~= id then
		dx = lf.player.x() - lf.entity.x(id)
		dz = lf.player.z() - lf.entity.z(id)
		face_for = id
		face_locked = false
		sweep = 0
		if dx * dx + dz * dz < 1e-4 then
			face_base = 0
		else
			face_base = math.deg(atan2(dx, dz))
		end
	end
	if face_locked then
		lf.hud.look()
		return
	end
	range = RANGES[(sweep % #RANGES) + 1]
	angle = face_base + TURNS[(math.floor(sweep / #RANGES) % #TURNS) + 1]
	lift = LIFTS[(math.floor(sweep / (#RANGES * #TURNS)) % #LIFTS) + 1]
	sweep = sweep + 1
	stand_at(id, range, angle, lift)
	tip = lf.hud.tooltip_kind()
	-- the frame keeps a foe it has already seen; only a look that hits
	-- this one, right now, is a place to stand
	if tip == "enemy" and lf.hud.target() == lf.entity.name(id) then
		face_locked = true
		lf.log("faced", lf.entity.name(id), "range", range, "turn", angle - face_base,
			"lift", lift, "tip", tip or "-")
	elseif sweep == 1 or sweep == 32 or sweep == 128 or sweep == 256 then
		lf.log("face miss", sweep, lf.entity.name(id), "tip", tip or "-",
			string.format("yaw %.1f d %.2f", lf.player.yaw(),
				math.sqrt((lf.player.x() - lf.entity.x(id)) ^ 2 +
					(lf.player.z() - lf.entity.z(id)) ^ 2)))
	end
end

local steps = {
	{ name = "01-elite-badge", wait = 20, act = function()
		lf.test.assert_eq(lf.world.space(), "dungeon", "the quick start is in the dungeon")
		elite = living_foe(nil)
		lf.test.assert(elite ~= nil, "a living foe in the Hold")
		lf.test.assert(lf.foes.promote(elite, "elite"), "the foe becomes an elite")
		face(elite)
	end, ready = function()
		face(elite)
		return face_locked and lf.hud.target() == lf.entity.name(elite)
	end, check = function()
		lf.log("elite", lf.entity.name(elite), lf.foes.badge(elite), "target", tostring((lf.hud.target())))
		lf.test.assert(string.find(lf.entity.name(elite), " the ", 1, true), "the elite's name")
		lf.test.assert(string.find(lf.foes.badge(elite), "Elite ", 1, true) == 1, "the elite's badge")
		lf.test.assert(lf.hud.target() ~= nil, "the target frame names the elite")
	end },

	{ name = "02-champion-badge", wait = 20, act = function()
		champion = living_foe(elite)
		lf.test.assert(champion ~= nil, "a second living foe")
		lf.test.assert(lf.foes.promote(champion, "champion", "fire-aura,shielding"), "the foe becomes a champion")
		face(champion)
	end, ready = function()
		face(champion)
		return face_locked and lf.hud.target() == lf.entity.name(champion)
	end, check = function()
		lf.log("champion", lf.entity.name(champion), lf.foes.badge(champion))
		lf.test.assert_eq(lf.foes.rank(champion), "champion", "the champion's rank")
		lf.test.assert(string.find(lf.foes.badge(champion), "Shielding, Fire aura", 1, true), "its powers on the badge")
	end }
}

local index = 1
local phase = "act"
local frames = 0

-- the quick start's message boxes (the tutorial question, the quests'
-- letters) hide the view: close them until none came for a second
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
