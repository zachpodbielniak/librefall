-- m11-tiers.lua - gear tiers on screen: coloured lists, the info box, the
-- action bars, the loot beam, the loot window, the banner, the codex
-- (M11, U11.1)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start
-- in Privateer's Hold, god mode, the clock still, loot.tiers on.  The
-- player's carried weapons, armour and clothes take one tier each
-- (epic, rare, uncommon, poor, common in turn) and three legendaries
-- (Emberfang, Stormstride, the Sage's Loop) join them.  One PNG per
-- step:
--   01-inventory-tiers   the inventory's weapons and armour (taken off the
--                        doll), each framed in its tier's colour
--   02-info-box          the info box of the first piece: its name in its
--                        colour, the tier lines, the services' buttons
--   03-magic-tab         the magic items tab: the legendaries (enchanted,
--                        as Daggerfall files them) framed in orange
--   04-action-bars       the legendary and an epic piece on the first bar,
--                        framed in their colours
--   05-loot-beam         the epic piece dropped, the player stepped back: its
--                        purple beam of light over the pile
--   06-loot-window       the pile's loot window: the epic piece framed in
--                        the remote list
--   07-banner            the pickup banner of the legendary
--   08-codex             the loot codex window: tiers found, legendaries
--                        found and unknown, materials, essence
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("loot.tiers", true)
lf.config_set("ui.action-bars", true)

local TIERS = { "epic", "rare", "uncommon", "poor", "common" }
local legendary = nil
local epic = nil
local pile = nil

-- one tier for every eligible piece the player carries, round the ladder
local function tier_the_inventory()
	local n = 0
	for i = 0, lf.items.count() - 1 do
		local uid = lf.items.uid(i)
		if lf.items.tier(uid) == "none" then
			local tier = TIERS[(n % #TIERS) + 1]
			local took = lf.gear.roll(uid, tier, 8)
			if took ~= nil then
				n = n + 1
				-- off the doll and into the list, where the borders show
				lf.items.unequip(uid)
				lf.gear.codex_record(uid)
				if took == "epic" and epic == nil then
					epic = uid
				end
			end
		end
	end
	return n
end

local steps = {
	{ name = "01-inventory-tiers", wait = 20, act = function()
		lf.test.assert_eq(lf.world.space(), "dungeon", "the quick start is in the dungeon")
		lf.test.assert(lf.gear.enabled(), "loot.tiers is on")
		legendary = lf.gear.legendary("emberfang", 12)
		lf.gear.codex_record(legendary)
		lf.test.assert_eq(lf.items.tier(legendary), "legendary", "Emberfang is legendary")
		lf.test.assert(tier_the_inventory() >= 2, "the starting gear took tiers")
		-- two more legendaries for the codex
		lf.gear.codex_record(lf.gear.legendary("stormstride", 9))
		lf.gear.codex_record(lf.gear.legendary("sagesloop", 9))
		lf.test.assert(epic ~= nil, "an epic piece")
		lf.test.assert(lf.ui.open("inventory"), "the inventory opens")
	end },

	{ name = "02-info-box", wait = 10, act = function()
		lf.test.assert(lf.ui.click("InventoryWindowInfoButton"), "the info mode")
		-- the legendary is the last item carried: scroll to it
		local clicked = false
		for row = 0, 3 do
			if lf.ui.click("InventoryWindowLocalItem" .. row) then
				clicked = true
				break
			end
		end
		lf.test.assert(clicked, "an item row clicked")
	end, check = function()
		lf.log("legendary:", lf.items.describe(legendary))
	end },

	{ name = "03-magic-tab", wait = 10, act = function()
		-- a click closes the info box; then the legendaries' tab
		lf.ui.click("InventoryWindowLocalItem0")
		lf.test.assert(lf.ui.click("InventoryWindowTabMagicItems"), "the magic items tab")
	end },

	{ name = "04-action-bars", wait = 10, act = function()
		lf.ui.close("inventory")
		lf.test.assert(lf.actionbar.place(1, 1, "item", legendary), "Emberfang on the bar")
		lf.test.assert(lf.actionbar.place(1, 2, "item", epic), "the epic piece on the bar")
	end },

	{ name = "05-loot-beam", wait = 20, act = function()
		lf.actionbar.clear(1, 2)
		pile = lf.items.drop(epic)
		lf.test.assert(pile ~= nil, "the epic piece dropped")
		-- step back and look at the pile
		lf.player.teleport(lf.player.x() - 3, lf.player.y(), lf.player.z())
		lf.player.look(90, -10)
	end },

	{ name = "06-loot-window", wait = 10, act = function()
		lf.test.assert(lf.items.open(pile), "the pile's loot window")
	end },

	{ name = "07-banner", wait = 10, act = function()
		lf.ui.close("loot")
		lf.test.assert(lf.gear.show_banner(legendary), "the banner shows")
	end, check = function()
		lf.test.assert(lf.gear.banner() ~= nil, "the banner still shows")
	end },

	{ name = "08-codex", wait = 10, act = function()
		lf.test.assert(lf.gear.codex_open(), "the codex opens")
	end, check = function()
		lf.test.assert(string.find(lf.gear.codex_line(0), "Poor"), "the poor row")
		lf.test.assert(string.find(lf.gear.codex_line(5), "Legendary"), "the legendary row")
		lf.test.assert(string.find(lf.gear.codex_line(7), "found: 3 of"), "three legendaries found")
		lf.ui.close("loot-codex")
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
