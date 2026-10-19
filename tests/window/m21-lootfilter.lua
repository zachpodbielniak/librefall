-- m21-lootfilter.lua - the loot filter on screen: the loot window with the
-- filter off and on, the hidden items shown again, the filter editor
-- (M21, U21.4; the window script the M21 integration added)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start
-- in Privateer's Hold, god mode, the clock still.  The player stands by
-- the hold's fullest container (its treasure: gold, a plant, a shirt on
-- the real data), then a profile of two rules is loaded: clothes shown in
-- orange, arms and armour in blue, everything else hidden (gold is always
-- listed).  One PNG per
-- step:
--   01-loot-classic      the container's loot window with the filter off: every
--                        item listed, no colour
--   02-loot-filtered     the same window with the filter on: the shirt
--                        framed in orange, the plant hidden, "Show 1"
--                        under the buttons
--   03-show-hidden       "show hidden" on: the plant back ("Hide")
--   04-filter-editor     the Filter button: the editor over the game with
--                        the profile's two rules and the default action
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("loot.filter-enabled", false)

local pile = nil

local PROFILE = [[
version: 1
name: Window check
default: hide
rules:
  - name: Clothes
    action: show
    color: "#ff8000"
    when:
      kinds: [clothing]
  - name: Arms and armour
    action: show
    color: "#4080ff"
    when:
      kinds: [weapon, armor]
]]

-- the container of the hold with the most stacks (a treasure pile, a
-- chest), and the player before it
local function fullest_container()
	local best = nil
	local most = 0
	for i = 0, lf.items.containers() - 1 do
		local id = lf.items.container_id(i)
		local n = lf.items.container_items(id)
		if n > most then
			best = id
			most = n
		end
	end
	if best ~= nil then
		lf.player.teleport(lf.items.container_x(best) + 1.5, lf.items.container_y(best) + 0.2,
		                   lf.items.container_z(best))
		lf.player.look(-90, -20)
	end
	return best
end

local steps = {
	{ name = "01-loot-classic", wait = 10, act = function()
		lf.test.assert_eq(lf.world.space(), "dungeon", "the quick start is in the dungeon")
		pile = fullest_container()
		lf.test.assert(pile ~= nil, "a container with loot")
		lf.test.assert(lf.items.container_items(pile) >= 3, "the container holds several stacks")
		lf.test.assert(not lf.lootfilter.enabled(), "the filter starts off")
		lf.test.assert(lf.items.open(pile), "the pile's loot window")
	end },

	{ name = "02-loot-filtered", wait = 10, act = function()
		lf.ui.close("loot")
		lf.test.assert(lf.lootfilter.load_yaml(PROFILE), "the profile loads")
		lf.test.assert_eq(lf.lootfilter.rule_count(), 2, "two rules")
		lf.lootfilter.set_enabled(true)
		lf.test.assert(lf.items.open(pile), "the pile's loot window again")
	end },

	{ name = "03-show-hidden", wait = 10, act = function()
		lf.ui.close("loot")
		lf.lootfilter.set_show_hidden(true)
		lf.test.assert(lf.items.open(pile), "the window with the hidden items")
	end },

	{ name = "04-filter-editor", wait = 10, act = function()
		lf.lootfilter.set_show_hidden(false)
		lf.test.assert(lf.ui.click("LootWindowFilterButton"), "the Filter button")
	end, check = function()
		lf.test.assert(lf.ui.is_open("loot-filter"), "the editor is open")
		lf.ui.close("loot-filter")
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
