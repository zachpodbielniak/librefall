-- g8-mw-gear.lua - gaps G8 in the game window: the Morrowind body's
-- weapon while walking, the bow with its nocked arrow and our own
-- quiver, the shield raised, and a spell effect's particles
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (see tests/window/README.org).  Needs the
-- player's own Morrowind install (LIBREFALL_MORROWIND or autodetected);
-- without one the layer reports why and the script ends successfully.
-- Daggerfall's street at noon, the clock still, god mode, third person;
-- each pose is frozen by photo mode and seen from a camera placed beside
-- the player.  One PNG per step:
--   01-sword-walk-side   walking forward with a one-handed sword drawn,
--                        seen from the right: the blade held as
--                        Morrowind's walk holds it
--   02-sword-walk-front  the same from the front
--   03-bow-quiver        a long bow drawn and arrows carried: the quiver
--                        on the right thigh with arrows fanned in it,
--                        seen from behind and to the right
--   04-bow-nocked        mid-draw: the arrow on the bow
--   05-shield-raised     a kite shield and the sword, the player struck:
--                        the shield raised over the walk
--   06-spell-particles   an Ice Bolt cast: the frost cast effect's
--                        particles at the hand
-- Windows hold the simulation, so the script advances from draw-hud.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 1500

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("morrowind.bodies", true)
lf.config_set("morrowind.sheathing", true)
lf.config_set("morrowind.spell-effects", true)

local classic = false
local bow_uid, arrows_uid, sword_uid, shield_uid = nil, nil, nil, nil

local function dismiss_messages()
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end

-- a camera @distance metres from the player along the direction
-- @angle degrees clockwise from his forward, looking back at him
local function look_from(angle, distance, height)
	local yaw = lf.player.yaw() + angle
	local r = math.rad(yaw)
	local x = lf.player.x() + math.sin(r) * distance
	local z = lf.player.z() + math.cos(r) * distance
	lf.photo.camera(x, lf.player.y() + height, z, yaw + 180, -8)
end

local function equip_template(template)
	local uid = lf.combat.give_weapon(template)
	lf.test.assert(uid ~= nil, "weapon template " .. template .. " given")
	lf.items.equip(uid)
	return uid
end

local steps = {
	{ name = "00-street", wait = 30,
	  act = function()
		dismiss_messages()
		lf.set_camera_mode("third-person")
		lf.world.advance_to_hour(12)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
	  end,
	  ready = function()
		dismiss_messages()
		return lf.world.space() == "exterior" and lf.world.building_door(0) ~= nil
	  end,
	  check = function()
		if lf.morrowind.error() ~= nil then
			lf.log("Morrowind layer off:", lf.morrowind.error())
			classic = true
		end
	  end },
	{ name = "01-sword-walk-side", wait = 40, angle = 90,
	  act = function()
		dismiss_messages()
		sword_uid = equip_template(120)
		lf.player.ready_weapon(true)
		lf.player.move(1, 0)
	  end,
	  check = function()
		lf.log("walk group", lf.morrowind.group(false), "stance", lf.morrowind.stance(false))
		lf.test.assert(lf.morrowind.drawn(false), "the sword is drawn")
	  end },
	{ name = "02-sword-walk-front", wait = 20, angle = 0,
	  act = function() lf.player.move(1, 0) end },
	{ name = "03-bow-quiver", wait = 40, angle = 150,
	  act = function()
		lf.player.stop()
		for _ = 1, 8 do
			arrows_uid = lf.combat.give_weapon(131)
		end
		bow_uid = equip_template(130)
		lf.player.ready_weapon(true)
		lf.player.move(1, 0)
	  end,
	  check = function()
		lf.log("bow group", lf.morrowind.group(false), "stance", lf.morrowind.stance(false),
		       "quiver", lf.morrowind.quiver(false))
		lf.test.assert(lf.morrowind.stance(false) == "bow", "the bow stance")
		lf.test.assert(lf.morrowind.quiver(false) > 0, "arrows in the quiver")
	  end },
	{ name = "04-bow-nocked", wait = 0, angle = 70,
	  act = function()
		lf.player.stop()
		lf.player.attack()
	  end,
	  ready = function()
		-- the arrow comes from behind the shoulder at "shoot attach" and
		-- is on the string, the bow bent, near the release (1.47 s)
		return lf.morrowind.nocked(false) and lf.morrowind.played(false) >= 1.15
	  end,
	  check = function()
		lf.log("bow attack group", lf.morrowind.group(false), "motion", lf.morrowind.motion(false),
		       "nocked", lf.morrowind.nocked(false))
		lf.test.assert(lf.morrowind.nocked(false), "an arrow on the bow")
	  end },
	{ name = "05-shield-raised", wait = 6, angle = 30,
	  act = function()
		shield_uid = lf.fx.give_shield("kite")
		lf.items.equip(shield_uid)
		lf.items.equip(sword_uid)
		lf.player.ready_weapon(true)
		lf.player.move(1, 0)
	  end,
	  ready = function()
		-- struck once the shield is worn and the sword out
		if lf.morrowind.slot(false, "shield") == nil or not lf.morrowind.drawn(false) then
			return false
		end
		lf.config_set("debug.god-mode", false)
		lf.entity.damage(lf.entity.player(), 1)
		lf.config_set("debug.god-mode", true)
		return true
	  end,
	  check = function()
		lf.log("shield", lf.morrowind.slot(false, "shield"), "blocking", lf.morrowind.blocking(false))
		lf.test.assert(lf.morrowind.blocking(false), "the shield is raised")
	  end },
	{ name = "06-spell-particles", wait = 20, angle = 45,
	  act = function()
		lf.player.stop()
		lf.player.ready_weapon(false)
		lf.config_set("debug.unlimited-magicka", true)
		lf.magic.learn(16)
		lf.test.assert(lf.magic.cast("Ice Bolt"), "Ice Bolt is cast")
	  end,
	  check = function()
		lf.log("effect", lf.morrowind.effect(false))
		lf.test.assert(lf.morrowind.effect(false) > 0, "the cast's effect shows")
	  end },
}

local index = 1
local phase = "act"
local frames = 0
local done = {}

function frame(event)
	local step = steps[index]
	if step == nil then
		return
	end
	frames = frames + 1
	if phase == "act" then
		lf.log("step", step.name)
		if classic then
			lf.test.quit(0)
			return
		end
		if step.act then
			step.act()
		end
		phase = "wait"
		frames = 0
	elseif phase == "wait" then
		if step.ready and not done[index] then
			lf.test.assert(frames < LOAD_LIMIT, step.name .. ": ready in time")
			if step.ready() then
				done[index] = true
				frames = 0
			end
		elseif frames >= step.wait then
			if step.angle ~= nil then
				lf.photo.enter()
				look_from(step.angle, 2.6, 1.1)
				phase = "pose"
			else
				lf.test.screenshot(step.name .. ".png")
				phase = "shot"
			end
			frames = 0
		end
	elseif phase == "pose" then
		if frames >= 6 then
			lf.test.screenshot(step.name .. ".png")
			phase = "shot"
			frames = 0
		end
	elseif phase == "shot" then
		if lf.test.screenshot_done() then
			-- checked while photo mode still holds the pose
			if step.check then
				step.check()
			end
			if lf.photo.active() then
				lf.photo.exit()
			end
			index = index + 1
			phase = "act"
			if index > #steps then
				lf.log("all", index - 1, "screenshots taken")
				lf.test.quit(0)
			end
		else
			lf.test.assert(frames < SHOT_LIMIT, step.name .. ": the screenshot is written")
		end
	end
end

lf.on("draw-hud", "frame")
