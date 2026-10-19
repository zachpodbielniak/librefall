-- m14-morrowind.lua - U14.4 in the game window: the Morrowind layer's
-- first-person arms and weapon, the third-person body walking, the
-- mapped armour, the sheathed weapon and a cast's effect
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (see tests/window/README.org).  Needs the
-- player's own Morrowind install (LIBREFALL_MORROWIND or autodetected);
-- without one the layer reports why and the script ends successfully
-- after checking the game stayed classic.  One PNG per step:
--   01-arms-idle       first person, the weapon drawn: Morrowind arms
--                      and the mapped weapon model instead of the sprite
--   02-arms-chop       mid-way through a downward swing (chop)
--   03-arms-slash      a sideways swing (slash)
--   04-body-walking    third person, walking forward: the skinned body
--                      of the player's race, dressed in the mapped
--                      armour and clothing of the quick start's gear
--   05-body-sheathed   third person, the weapon put away: it rides the
--                      hip (one-handed) or the back
--   06-body-turned     the camera turned to look at the body's front
--   07-townsfolk       morrowind.npc-bodies: Daggerfall's street at noon
--                      in third person, the townspeople walking as
--                      Morrowind bodies
-- Windows hold the simulation, so the script advances from draw-hud.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 1500
local walked_in = false

local function dismiss_messages()
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end

lf.config_set("debug.god-mode", true)
lf.config_set("morrowind.bodies", true)
lf.config_set("morrowind.first-person", true)
lf.config_set("morrowind.sheathing", true)
lf.config_set("morrowind.spell-effects", true)

local classic = false

local steps = {
	{ name = "01-arms-idle", wait = 90,
	  act = function()
		dismiss_messages()
		lf.set_camera_mode("first-person")
		lf.player.ready_weapon(true)
	  end,
	  check = function()
		if lf.morrowind.error() ~= nil then
			lf.log("Morrowind layer off:", lf.morrowind.error())
			lf.test.assert(not lf.morrowind.active(true), "no arms without an install")
			classic = true
			return
		end
		lf.test.assert(lf.morrowind.active(true), "the first-person arms exist")
		lf.test.assert(lf.morrowind.parts(true) >= 2, "the arms have parts")
		lf.test.assert(lf.morrowind.drawn(true), "the weapon is drawn")
		lf.log("arms", lf.morrowind.parts(true), "parts, group", lf.morrowind.group(true),
		       "stance", lf.morrowind.stance(true))
	  end },
	{ name = "02-arms-chop", wait = 8,
	  act = function()
		dismiss_messages()
		lf.player.attack("down")
	  end,
	  check = function()
		if classic then return end
		lf.log("chop group", lf.morrowind.group(true), "motion", lf.morrowind.motion(true))
	  end },
	{ name = "03-arms-slash", wait = 50,
	  act = function()
		dismiss_messages()
		lf.player.attack("left")
	  end },
	{ name = "04-body-walking", wait = 60,
	  act = function()
		dismiss_messages()
		lf.set_camera_mode("third-person")
		lf.player.move(1, 0)
	  end,
	  check = function()
		lf.player.stop()
		if classic then return end
		lf.test.assert(lf.morrowind.active(false), "the third-person body exists")
		lf.test.assert(lf.morrowind.parts(false) >= 10, "the body has parts")
		lf.log("body", lf.morrowind.parts(false), "parts, group", lf.morrowind.group(false),
		       "cuirass", lf.morrowind.slot(false, "cuirass"), lf.morrowind.kind(false, "cuirass"),
		       "greaves", lf.morrowind.slot(false, "right-upper-leg"), lf.morrowind.kind(false, "right-upper-leg"),
		       "feet", lf.morrowind.slot(false, "right-foot"), lf.morrowind.kind(false, "right-foot"))
	  end },
	{ name = "05-body-sheathed", wait = 40,
	  act = function()
		dismiss_messages()
		lf.player.ready_weapon(false)
	  end,
	  check = function()
		if classic then return end
		lf.test.assert(not lf.morrowind.drawn(false), "the weapon is put away")
	  end },
	{ name = "06-body-turned", wait = 40,
	  act = function()
		dismiss_messages()
		lf.player.look(lf.player.yaw() + 150, 0)
	  end },
	{ name = "07-townsfolk", wait = 60,
	  act = function()
		dismiss_messages()
		lf.config_set("world.time-scale", 0)
		lf.config_set("morrowind.npc-bodies", true)
		lf.set_camera_mode("third-person")
		lf.world.advance_to_hour(12)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
	  end,
	  ready = function()
		dismiss_messages()
		if lf.world.building_door(0) == nil then
			return false
		end
		-- the arrival is outside the east gate: walk in along the street
		if not walked_in then
			walked_in = true
			lf.player.walk_to(lf.player.x() - 30, lf.player.z(), 1.0)
			return false
		end
		if lf.player.walking() or lf.npc.mobile_count() == 0 then
			return false
		end
		-- look at the nearest townsperson further than 4 m
		local nearest, best = nil, 0
		for i = 0, lf.npc.count() - 1 do
			local id = lf.npc.id(i)
			local kind = lf.npc.kind(id)
			if kind == "mobile" or kind == "guard" then
				local d = lf.npc.distance(id)
				if d > 3 and d < 20 and (nearest == nil or d < best) then
					nearest, best = id, d
				end
			end
		end
		if nearest == nil then
			return false
		end
		lf.npc.face(nearest)
		-- the layer builds the townspeople's bodies over several frames
		-- (models load in the background): under the load of other
		-- windows that takes longer than the shot's wait, so the step
		-- waits for the first body here, bounded by LOAD_LIMIT
		return lf.morrowind.npc_bodies() > 0
	  end,
	  check = function()
		lf.log("townsfolk", lf.npc.mobile_count(), "as bodies", lf.morrowind.npc_bodies())
		lf.test.assert(lf.morrowind.npc_bodies() > 0, "townspeople are drawn as Morrowind bodies")
	  end },
}

local index = 1
local phase = "act"
local frames = 0

function frame(event)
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
		phase = "wait"
		frames = 0
	elseif phase == "wait" then
		if step.ready and not step.done then
			lf.test.assert(frames < LOAD_LIMIT, step.name .. ": ready in time")
			if step.ready() then
				step.done = true
				frames = 0
			end
		elseif frames >= step.wait then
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
			if index > #steps or classic then
				lf.log("all", index - 1, "screenshots taken")
				lf.test.quit(0)
			end
		else
			lf.test.assert(frames < SHOT_LIMIT, step.name .. ": the screenshot is written")
		end
	end
end

lf.on("draw-hud", "frame")
