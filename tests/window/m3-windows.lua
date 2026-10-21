-- m3-windows.lua - milestone 3 as the player sees it: a windowed run
-- that photographs the dungeon, the weapon, an enemy, every built-in
-- window, the exterior and the death screen
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- window-start: --new-game --quick-start -s start.tutorial=false
--
-- Run by `make test-window` (see tests/window/README.org) from inside the
-- screenshot directory as
--   librefall --no-sound --no-yaml-config --no-c-config --no-mods --seed 1 \
--             --new-game --quick-start -s start.tutorial=false \
--             --saves-dir DIR --script tests/window/m3-windows.lua
--
-- The tutorial quest's Yes/No opens over the dungeon exit and holds the
-- simulation, so the latched walk never covers a metre. This run does
-- not start that quest.
--
-- Unlike tests/play this needs a display: it opens the game window and
-- writes one PNG per step (lf.test.screenshot) into the working
-- directory.  The script asserts what it can (the windows open and
-- close, the space changes, the player dies); the PNGs are the record of
-- what was drawn, for a person (or an agent) to look at: geometry the
-- right way out, walls and floors textured, sprites standing on the
-- floor, the weapon at the bottom of the view, windows centred on the
-- 320x200 canvas.
--
-- Built-in windows hold the simulation, so post-update stops while one
-- is open; the script therefore advances from draw-hud, which fires once
-- per drawn frame.  A step runs its action, waits its frames, takes the
-- screenshot, waits for the file and runs its check.

-- drawn frames a step may wait for its screenshot before failing
local SHOT_LIMIT = 600

lf.test.watch("player-died")
lf.test.watch("dungeon-exit")

lf.test.assert_eq(lf.world.space(), "dungeon", "a new game starts inside the dungeon")
lf.config_set("debug.god-mode", true)

-- LuaJIT (Lua 5.1): math.atan takes one argument; see m3-fight-loot-save.lua
local atan2 = math.atan2 or math.atan

-- the load id of the nearest living enemy, or nil
local function nearest_enemy()
	return lf.entity.nearest(true)
end

-- stands @distance from entity @id on the side the player is on, facing it
local function stand_before(id, distance)
	local ex, ey, ez = lf.entity.x(id), lf.entity.y(id), lf.entity.z(id)
	local dx, dz = lf.player.x() - ex, lf.player.z() - ez
	local length = math.sqrt(dx * dx + dz * dz)
	if length < 1e-3 then
		dx, dz, length = 0, 1, 1
	end
	lf.player.stop()
	lf.player.teleport(ex + dx / length * distance, ey, ez + dz / length * distance)
	lf.player.look(math.deg(atan2(ex - lf.player.x(), ez - lf.player.z())), 0)
end

-- the first container that still holds something, or nil
local function full_container()
	for i = 0, lf.items.containers() - 1 do
		local id = lf.items.container_id(i)
		if lf.items.container_items(id) > 0 then
			return id
		end
	end
	return nil
end

-- the quick start's quest message boxes (since M6 the quests greet the
-- player in Privateer's Hold) are closed before the window checks
local function dismiss_messages()
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end

-- what a step's check compares with (set by its act)
turned_to = nil
backed_from = nil

-- every step: name (the PNG), act (once), wait (frames before the shot), check (after)
local steps = {
	{ name = "01-dungeon-start", wait = 90 },
	{ name = "02-weapon-drawn", wait = 45,
	  act = function()
		lf.player.ready_weapon(true)
	  end,
	  check = function()
		lf.test.assert(lf.player.weapon_ready(), "the weapon is drawn")
	  end },
	{ name = "03-dungeon-turned", wait = 10,
	  act = function()
		turned_to = (lf.player.yaw() + 180) % 360
		lf.player.look(turned_to, 0)
	  end,
	  check = function()
		-- the window's camera took the script's look (and kept it)
		local off = math.abs(lf.player.yaw() - turned_to) % 360
		lf.test.assert(math.min(off, 360 - off) < 1, "lf.player.look turned the windowed view")
	  end },
	{ name = "04-enemy", wait = 20,
	  act = function()
		local id = nearest_enemy()
		lf.test.assert(id ~= nil, "a living enemy to look at")
		lf.log("enemy", lf.entity.name(id), id)
		stand_before(id, 2.5)
	  end },
	{ name = "05-inventory", wait = 3,
	  act = function()
		dismiss_messages()
		lf.test.assert_eq(lf.ui.open("inventory"), true, "the inventory opens")
		lf.test.assert(lf.ui.is_open("inventory"), "the inventory is shown")
	  end,
	  check = function()
		lf.test.assert_eq(lf.ui.close("inventory"), true, "the inventory was open")
		dismiss_messages()
		lf.test.assert(not lf.ui.any_open(), "no window left open")
	  end },
	{ name = "06-loot", wait = 3,
	  act = function()
		local id = full_container()
		lf.test.assert(id ~= nil, "a treasure pile with items")
		lf.test.assert_eq(lf.items.open(id), true, "the pile opens")
		lf.test.assert(lf.ui.is_open("loot"), "the loot window is shown")
	  end,
	  check = function()
		lf.test.assert_eq(lf.ui.close("loot"), true, "the loot window was open")
	  end },
	{ name = "07-pause", wait = 3,
	  act = function()
		lf.test.assert_eq(lf.ui.open("pause"), true, "the pause menu opens")
	  end,
	  check = function()
		lf.test.assert_eq(lf.ui.close("pause"), true, "the pause menu was open")
	  end },
	{ name = "08-save", wait = 3,
	  act = function()
		lf.test.assert_eq(lf.save.save("window-test", "Window test"), true, "a slot to list")
		lf.test.assert_eq(lf.ui.open("save"), true, "the save window opens")
	  end },
	{ name = "09-load", wait = 3,
	  act = function()
		lf.test.assert_eq(lf.ui.open("load"), true, "the load window opens")
		lf.test.assert(not lf.ui.is_open("save"), "load replaced save")
	  end,
	  check = function()
		lf.test.assert_eq(lf.ui.close("load"), true, "the load window was open")
		dismiss_messages()
		lf.test.assert(not lf.ui.any_open(), "no window left open")
	  end },
	{ name = "10-exterior", wait = 120,
	  act = function()
		lf.world.exit()
	  end,
	  check = function()
		lf.test.assert_eq(lf.world.space(), "exterior", "outside Privateer's Hold")
		lf.test.assert_eq(lf.test.count("dungeon-exit"), 1, "one dungeon-exit")
	  end },
	{ name = "11-exterior-entrance", wait = 150,
	  act = function()
		-- a letter opened on the way out would hold the simulation
		dismiss_messages()
		-- face the entrance the player came out of and back away from it
		lf.player.look(lf.player.yaw() + 180, 5)
		backed_from = { lf.player.x(), lf.player.z() }
		lf.player.move(-1, 0)
	  end,
	  check = function()
		lf.player.stop()
		-- the latched move survived the window's per-frame keyboard input
		local dx, dz = lf.player.x() - backed_from[1], lf.player.z() - backed_from[2]
		lf.test.assert(math.sqrt(dx * dx + dz * dz) > 1, "lf.player.move walked in the window")
	  end },
	{ name = "12-death", wait = 300,
	  act = function()
		lf.config_set("debug.god-mode", false)
		lf.entity.kill(lf.entity.player())
	  end,
	  check = function()
		lf.test.assert(lf.player.dead(), "the player died")
		lf.test.assert_eq(lf.test.count("player-died"), 1, "one player-died")
		lf.test.assert(lf.ui.is_open("death"), "the death screen is shown")
	  end },
}

local index = 1
local phase = "act"
local frames = 0

function frame(event)
	local step = steps[index]
	if step == nil then
		-- done: the quit closes the window after this frame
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
			if index > #steps then
				lf.log("all", #steps, "screenshots taken")
				lf.test.quit(0)
			end
		else
			lf.test.assert(frames < SHOT_LIMIT, step.name .. ": the screenshot is written")
		end
	end
end

lf.on("draw-hud", "frame")
