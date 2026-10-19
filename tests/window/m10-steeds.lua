-- m10-steeds.lua - steeds and wagons: a following horse and caravan, the
-- coats, the yard window, the holdings tabs, the caravan's inside (M10,
-- U10.3)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start,
-- then Daggerfall at noon, god mode, the clock still.  One PNG per step:
--   01-following         a black horse and the caravan (our own model, a rope harness)
--                        that followed the player, seen from ahead
--   01b-cart-ridden      in cart mode, third person: the caravan behind the
--                        player, its traces on the horse under them (gaps G8)
--   01c-cart-walk        back on foot (no screenshot worth keeping)
--   02-coats             two more horses in their coats (palomino, grey)
--                        beside the black one: palette recolours
--   03-yard-stable       the stable's window: three horses for sale, the
--                        owned horses' feed, stable and sell lines
--   04-yard-bought       a horse bought through the window: the note line
--   05-holdings          the holdings window's Steeds tab
--   06-holdings-cargo    its Cargo tab (the caravan and its load)
--   07-caravan           inside the caravan (Daggerfall's ship's hold)
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("steeds.enabled", true)

local horse = nil
local wagon = nil

-- "x,y,z" -> three numbers
local function xyz(text)
	local x, y, z = string.match(text, "^([^,]+),([^,]+),([^,]+)$")
	return tonumber(x), tonumber(y), tonumber(z)
end

-- stands @distance away from the steed @id and looks at it
local function look_at(id, distance, side)
	local where = lf.steeds.position(id)
	lf.test.assert(where ~= nil, "the steed is outside")
	local x, y, z = xyz(where)
	local px = x + (side or 0)
	local pz = z + distance
	lf.player.teleport(px, y + 0.2, pz)
	-- Lua 5.1 has atan2, 5.3 a two-argument atan
	local atan2 = math.atan2 or math.atan
	local yaw = math.deg(atan2(x - px, z - pz))
	lf.player.look(yaw, -8)
end

local steps = {
	{ name = "01-following", wait = 240, act = function()
		lf.world.advance_to_hour(12)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
	end, ready = function()
		if lf.world.space() ~= "exterior" then
			return false
		end
		if horse == nil then
			horse = lf.steeds.add_horse("Shadow", "black")
			wagon = lf.steeds.add_wagon("large")
			lf.test.assert(lf.steeds.active("horse") == horse, "the horse rides")
			lf.test.assert(lf.steeds.active("wagon") == wagon, "the caravan is the wagon")
			-- walk ahead: they follow
			lf.player.teleport(lf.player.x() + 12, lf.player.y(), lf.player.z())
		end
		return true
	end, before_shot = function()
		lf.test.assert(lf.steeds.near(horse, 8), "the horse followed")
		lf.test.assert(lf.steeds.near(wagon, 14), "the caravan followed")
		look_at(horse, 9, 3)
	end },

	-- gaps G8: in cart mode, seen from behind, the ridden caravan follows
	-- the player with its harness on the horse under them
	{ name = "01b-cart-ridden", wait = 40, act = function()
		lf.steeds.place_beside(horse)
		lf.steeds.place_beside(wagon)
		lf.steeds.ride("cart")
		lf.set_camera_mode("third-person")
		-- drive on 6 m northward, then look back over the caravan
		lf.player.teleport(lf.player.x(), lf.player.y() + 0.2, lf.player.z() - 6)
	end, before_shot = function()
		lf.player.look(20, -18)
		lf.test.assert(lf.steeds.steed(wagon):find("\tridden\t") ~= nil, "the caravan is ridden")
	end },
	{ name = "01c-cart-walk", wait = 10, act = function()
		lf.steeds.ride("foot")
		lf.set_camera_mode("first-person")
	end },

	{ name = "02-coats", wait = 30, act = function()
		lf.steeds.add_horse("Sun", "palomino")
		lf.steeds.add_horse("Ash", "grey")
		lf.test.assert_eq(lf.steeds.count("horse"), 3, "three horses")
		look_at(horse, 14, 4)
	end },

	{ name = "03-yard-stable", wait = 10, act = function()
		lf.test.give_gold(20000)
		lf.test.assert(lf.steeds.open_yard("stable"), "the stable's window")
	end, check = function()
		lf.test.assert(lf.ui.is_open("steed-yard"), "the yard window is open")
	end },

	{ name = "04-yard-bought", wait = 10, act = function()
		lf.test.assert(lf.steeds.yard_take(0), "a horse bought")
		lf.test.assert_eq(lf.steeds.count("horse"), 4, "four horses")
	end },

	{ name = "05-holdings", wait = 10, act = function()
		lf.ui.close("steed-yard")
		lf.test.assert(lf.steeds.open_holdings(), "the holdings window")
	end, check = function()
		local lines = lf.steeds.holdings_lines()
		lf.test.assert(lines ~= nil and string.find(lines, "Caravan") ~= nil, "the caravan listed")
	end },

	{ name = "06-holdings-cargo", wait = 10, act = function()
		lf.test.assert(lf.steeds.open_holdings(true), "the cargo tab")
	end, check = function()
		lf.test.assert(string.find(lf.steeds.holdings_lines(), "1500") ~= nil, "the caravan's capacity")
	end },

	{ name = "07-caravan", wait = 60, act = function()
		lf.ui.close("holdings")
		look_at(wagon, 3, 0)
		lf.test.assert(lf.steeds.enter_caravan(), "into the caravan")
	end, ready = function()
		return lf.world.space() == "interior"
	end, check = function()
		lf.test.assert(lf.steeds.in_caravan(), "inside the caravan")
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
				frames = step.wait - 20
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
