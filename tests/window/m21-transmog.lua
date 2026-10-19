-- m21-transmog.lua - the appearance collection and transmog on screen:
-- the collections window by slot and filter with a preview on the paper
-- doll, the transmog window, the doll showing a transmogrified weapon,
-- a hidden helm (M21, U21.2)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start
-- in Privateer's Hold, god mode, the clock still, transmog.anywhere on
-- (the Hold has no tailor).  One PNG per step:
--   01-collections        the Weapons page, Collected: the katana, the
--                         longsword and the saber (and the starting
--                         weapon), the first one picked and previewed on
--                         the doll
--   02-collections-all    the same page, All: the weapons not collected
--                         yet as [ ] rows, the counters
--   03-transmog           the transmog window: the worn katana and helm,
--                         the looks the katana could take, the saber
--                         picked with its cost
--   04-transmogrified     applied: the katana starred, the gold spent
--   05-inventory-doll     the inventory: the paper doll holds the saber's
--                         picture for the katana in the right hand
--   06-hidden-helm        the helm made invisible: the doll without it
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("transmog.anywhere", true)

local KATANA, LONGSWORD, SABER, HELM = 121, 120, 119, 107
local DAEDRIC_PLATE = 521

local katana_uid, helm_uid = nil, nil
local quiet = 0

-- the quick start's message boxes hide the view: close them until none
-- came for a second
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

local function row_with(window, part, text, count)
	for row = 0, count - 1 do
		local line = lf.transmog.line(window, part, row)
		if line ~= nil and string.find(line, text, 1, true) then
			return row
		end
	end
	return nil
end

local steps = {
	{ name = "01-collections", wait = 10, act = function()
		katana_uid = lf.rules.give(KATANA, 3)
		lf.rules.give(LONGSWORD, 5)
		lf.rules.give(SABER, 7)
		helm_uid = lf.rules.give(HELM, DAEDRIC_PLATE)
		lf.test.assert(lf.items.equip(katana_uid) ~= nil, "the katana is wielded")
		lf.test.assert(lf.items.equip(helm_uid) ~= nil, "the helm is worn")
		lf.test.give_gold(2000)
		lf.test.assert(lf.transmog.enabled(), "transmog is on")
		lf.test.assert(lf.transmog.count() >= 4, "the pack's looks are collected")
		lf.test.assert(lf.transmog.open_collections(), "the collection opens")
		lf.test.assert(lf.transmog.collections_set("right-hand", "collected"), "the weapons page")
		lf.test.assert(lf.transmog.collections_select(0), "a row is picked")
	end, check = function()
		local count = lf.transmog.line("collections", "count")
		local slot = lf.transmog.line("collections", "slot")
		lf.log("collections", count, slot, lf.transmog.line("collections", "row", 0))
		lf.test.assert(string.find(count, "Collected", 1, true), "the counter")
		lf.test.assert(string.find(lf.transmog.line("collections", "row", 0), "[x]", 1, true), "a collected row")
		lf.test.assert(lf.transmog.line("collections", "row", 2) ~= nil, "the weapons given are listed")
		lf.test.assert(lf.transmog.line("collections", "row", 9) == nil, "a short page")
	end },

	{ name = "02-collections-all", wait = 10, act = function()
		lf.test.assert(lf.transmog.collections_set("right-hand", "all"), "all of the page")
	end, check = function()
		local missing = row_with("collections", "row", "[ ]", 10)
		lf.log("collections", "first missing row", missing)
		lf.test.assert(missing ~= nil, "weapons not collected yet are listed")
		lf.ui.close("collections")
	end },

	{ name = "03-transmog", wait = 10, act = function()
		lf.test.assert(lf.transmog.open(true), "the transmog window opens")
		local row = row_with("transmog", "item", "atana", 13)
		lf.test.assert(row ~= nil, "the worn katana is listed")
		lf.test.assert(lf.transmog.select_item(row), "the katana is picked")
		local look = row_with("transmog", "look", "abre", 7)
		if look == nil then
			look = row_with("transmog", "look", "aber", 7)
		end
		lf.test.assert(look ~= nil, "the saber is a look the katana could take")
		lf.test.assert(lf.transmog.select_look(look), "the saber is picked")
	end, check = function()
		local cost = lf.transmog.line("transmog", "cost")
		lf.log("transmog", cost)
		lf.test.assert(cost ~= nil and string.find(cost, "gold", 1, true), "its cost is shown")
	end },

	{ name = "04-transmogrified", wait = 10, act = function()
		local candidates = lf.transmog.candidates(katana_uid)
		local saber = nil
		for id in string.gmatch(candidates, "[^\n]+") do
			if string.find(id, ".t" .. SABER .. ".", 1, true) then
				saber = id
			end
		end
		lf.test.assert(saber ~= nil, "the saber's look is a candidate")
		lf.test.assert(lf.transmog.apply(katana_uid, saber), "the look is applied")
		lf.test.assert_eq(lf.transmog.look(katana_uid), saber, "the katana is drawn as the saber")
	end, check = function()
		local row = row_with("transmog", "item", " *", 13)
		lf.test.assert(row ~= nil, "the katana carries its star")
	end },

	{ name = "05-inventory-doll", wait = 10, act = function()
		lf.ui.close("transmog")
		lf.test.assert(lf.ui.open("inventory"), "the inventory opens")
	end, check = function()
		lf.test.assert(lf.ui.is_open("inventory"), "the inventory is open")
	end },

	{ name = "06-hidden-helm", wait = 10, act = function()
		lf.test.give_gold(20000)
		lf.test.assert(lf.transmog.apply(helm_uid, "hidden.head"), "the helm is hidden")
		lf.test.assert_eq(lf.transmog.look(helm_uid), "hidden.head", "the helm's look")
		lf.ui.close("inventory")
		lf.test.assert(lf.ui.open("inventory"), "the inventory opens again")
	end, check = function()
		lf.ui.close("inventory")
	end }
}

local index = 1
local phase = "act"
local frames = 0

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
