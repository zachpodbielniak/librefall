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
-- Windows hold the simulation, so the script advances from draw-hud.

local SHOT_LIMIT = 600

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
