-- m17-realm-combat.lua - server combat in a realm-run room (the gaps
-- unit; M17 U17.4, U17.5)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- window-realm: --set arena2=@ARENA2@ --set bots-enabled=true
-- window-accounts: wren
--
-- Run by `make test-window` (tests/window/README.org).  run-window.sh
-- starts an isolated realm with its own copy of the game data
-- (arena2=@ARENA2@), so the realm builds Privateer's Hold from ARENA2 and
-- runs its foes (U17.1); the quick start logs in as wren and fights them
-- there: every blow is a strike the realm judges with the classic
-- formulas (U17.5), every hit and death is the realm's.  One PNG per step:
--   01-realm-room  logged in: the Hold's foes are the realm's puppets
--                  (replicated objects near the player)
--   02-strike      the weapon skills set to 100 and /realm import (the
--                  realm character takes this one's skills and gear),
--                  walked up to the nearest living foe and struck until
--                  the realm reported a hit: the target frame's bar down
--                  (the realm's health in percent), or "You slay" when one
--                  blow did it
--   03-killed      struck until the realm said it died: the puppet left
--                  (its body is the realm's container)
--   04-bots        /bots fill 2 tank healer (U17.3): two of the realm's
--                  bots join wren's party: their party frames and the
--                  realm's notice
-- Advances from draw-hud (once per drawn frame), as sandbox.lua.

local WAIT = 60
local READY_LIMIT = 1500
local SHOT_LIMIT = 600

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("ui.target-frame", true)

-- LuaJIT (Lua 5.1): math.atan takes one argument; see m3-fight-loot-save.lua
local atan2 = math.atan2 or math.atan

local foe = nil
local imported_at = nil
local swing_cooldown = 0

local function dismiss_messages()
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end

-- looks at the foe's middle (a rat is low: the swing goes down to it)
local function face(id)
	local dx, dz = lf.entity.x(id) - lf.player.x(), lf.entity.z(id) - lf.player.z()
	local flat = math.max(math.sqrt(dx * dx + dz * dz), 0.1)
	local rise = lf.entity.y(id) + 0.3 - (lf.player.y() + 1.5)
	lf.player.look(math.deg(atan2(dx, dz)), math.deg(atan2(rise, flat)))
end

local function distance(id)
	local dx, dz = lf.entity.x(id) - lf.player.x(), lf.entity.z(id) - lf.player.z()
	return math.sqrt(dx * dx + dz * dz)
end

-- keeps close to the foe and swings at it: the realm judges each blow
-- the realm's dead foe leaves the session (its body is a realm container)
local function gone(id)
	local ok, dead = pcall(lf.entity.is_dead, id)
	return not ok or dead
end

local function fight()
	if foe == nil or gone(foe) then
		return
	end
	face(foe)
	if distance(foe) > 1.6 then
		if not lf.player.walking() then
			lf.player.walk_to(lf.entity.x(foe), lf.entity.z(foe), 1.2)
		end
		return
	end
	if swing_cooldown > 0 then
		swing_cooldown = swing_cooldown - 1
		return
	end
	if lf.player.attack("down") then
		swing_cooldown = 20
	end
end

local steps = {
	{
		name = "01-realm-room",
		act = function()
			lf.test.assert(lf.online.log_in(), "the log-in starts")
		end,
		ready = function()
			local state = lf.online.state()
			lf.test.assert(state ~= "refused" and state ~= "failed", "the realm takes wren: " .. lf.online.status())
			return state == "online" and lf.online.near() >= 1 and lf.entity.nearest(true) ~= nil
		end,
	},
	{
		name = "02-strike",
		act = function()
			imported_at = nil
		end,
		ready = function()
			-- the realm character takes this one's skills and gear once (/realm
			-- import): a master's, so a classic body's misses do not decide the
			-- run's time (as the raids tests' guests)
			if imported_at == nil then
				for _, skill in ipairs({ "long-blade", "short-blade", "blunt-weapon", "axe",
				                         "hand-to-hand", "critical-strike" }) do
					lf.test.set_skill(skill, 100)
				end
				lf.test.assert(lf.macro.execute("/realm import"), "/realm import is sent")
				imported_at = 0
			end
			imported_at = imported_at + 1
			if imported_at < 180 then
				return false
			end
			if foe == nil then
				foe = lf.entity.nearest(true)
				lf.test.assert(foe ~= nil, "a living foe of the realm")
				lf.log("m17-realm-combat: fighting", lf.entity.name(foe), lf.entity.health(foe), "/",
					lf.entity.max_health(foe))
				lf.player.ready_weapon(true)
			end
			fight()
			return gone(foe) or lf.entity.health(foe) < lf.entity.max_health(foe)
		end,
	},
	{
		name = "03-killed",
		ready = function()
			fight()
			return gone(foe)
		end,
	},
	{
		name = "04-bots",
		act = function()
			lf.test.assert(not pcall(lf.macro.execute, "/bots fill 2 tank wizard"), "a bad role is refused here")
			lf.test.assert(lf.macro.execute("/bots fill 2 tank healer"), "/bots fill is sent")
		end,
		ready = function()
			return lf.party.in_group() and lf.party.frames() >= 2
		end,
	},
}

local index = 1
local phase = "act"
local frames = 0

local function advance()
	local step = steps[index]
	frames = frames + 1
	if step == nil then
		return
	end
	if phase == "act" then
		dismiss_messages()
		lf.log("step", step.name)
		if step.act then
			step.act()
		end
		phase = "ready"
		frames = 0
	elseif phase == "ready" then
		if step.ready == nil or step.ready() then
			lf.player.stop()
			phase = "settle"
			frames = 0
		else
			lf.test.assert(frames < READY_LIMIT, step.name .. ": the realm answers")
		end
	elseif phase == "settle" then
		if frames >= WAIT then
			lf.test.screenshot(step.name .. ".png")
			phase = "shot"
			frames = 0
		end
	elseif phase == "shot" then
		if lf.test.screenshot_done() then
			index = index + 1
			phase = "act"
			frames = 0
			if index > #steps then
				lf.log("all", #steps, "screenshots taken")
				lf.test.quit(0)
			end
		else
			lf.test.assert(frames < SHOT_LIMIT, step.name .. ": the screenshot is written")
		end
	end
end

-- a failing step ends the run at once
function frame()
	local ok, err = pcall(advance)
	if not ok then
		lf.log("m17-realm-combat: FAILED: " .. tostring(err))
		lf.test.quit(1)
	end
end

lf.on("draw-hud", "frame")

