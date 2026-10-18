-- m13-estate.lua - the property market, properties, business, ledger
-- windows and furniture in a bought house (M13, U13.5)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- window-start: --new-game --quick-start -s estate.enabled=true -s business.enabled=true -s invest.enabled=true
--
-- Run by `make test-window` (tests/window/README.org).  At noon in
-- Daggerfall with gold in the purse; one PNG per step:
--   01-market        the property market of Daggerfall (the city's
--                    listings, the market index and conditions)
--   02-properties    after buying the first sale: the properties
--   03-let           the property let to a tenant
--   04-business-new  a second property bought; the New tab
--   05-business      a shop opened there: hired, stocked (the Stock tab)
--   06-offers        the ledger window's offers
--   07-ledger        a deposit made: every ledger entry
--   08-furnished     inside the first property (evicted), a bed and a
--                    chest placed before the player
-- Windows hold the simulation, so the script advances from draw-hud.

local SHOT_LIMIT = 600

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)

-- the listings as {key, kind}
local function listings()
	local out = {}
	for line in string.gmatch(lf.estate.listings(), "[^\n]+") do
		local key, kind = string.match(line, "^(%d+)\t[^\t]*\t[^\t]*\t[^\t]*\t(%a+)")
		out[#out + 1] = { key = tonumber(key), kind = kind }
	end
	return out
end

local first_key = nil
local first_id = nil
local second_id = nil

local steps = {
	{ name = "01-market", wait = 90, act = function()
		lf.world.advance_to_hour(12)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
		lf.test.give_gold(500000)
	end, check = function() end },

	{ name = "01-market", wait = 20, act = function()
		lf.test.assert(lf.ui.open("property-market"), "the market opens")
		lf.test.assert(lf.ui.is_open("property-market"), "the market is open")
	end },

	{ name = "02-properties", wait = 20, act = function()
		for _, l in ipairs(listings()) do
			if l.kind == "sale" and first_key == nil then
				first_key = l.key
			end
		end
		lf.test.assert(first_key ~= nil, "something is for sale in Daggerfall")
		first_id = lf.estate.buy(first_key)
		lf.ui.click("PropertyMarketWindowProperties")
		lf.test.assert(lf.ui.is_open("properties"), "the properties window")
	end },

	{ name = "03-let", wait = 20, act = function()
		lf.ui.click("PropertiesWindowRow0A")
		lf.ui.click("PropertiesWindowTool1")
		lf.test.assert(string.find(lf.estate.property(first_id), "\tlet\t") ~= nil, "let")
	end },

	{ name = "04-business-new", wait = 20, act = function()
		for _, l in ipairs(listings()) do
			if l.kind == "sale" and second_id == nil then
				second_id = lf.estate.buy(l.key)
			end
		end
		lf.test.assert(second_id ~= nil, "a second property")
		lf.ui.click("PropertiesWindowBusiness")
		lf.ui.click("BusinessWindowTool5")
	end },

	{ name = "05-business", wait = 20, act = function()
		lf.ui.click("BusinessWindowRow0A")
		lf.test.assert(lf.business.list() ~= "", "a business opened")
		lf.ui.click("BusinessWindowTool2")
		lf.ui.click("BusinessWindowRow0A")
		lf.ui.click("BusinessWindowTool3")
		lf.ui.click("BusinessWindowRow2B")
	end, check = function()
		local id = tonumber(lf.business.list())
		lf.test.assert(string.find(lf.business.info(id), "\t50\t") ~= nil, "stocked 50 units")
	end },

	{ name = "06-offers", wait = 20, act = function()
		lf.ui.click("BusinessWindowLedger")
		lf.ui.click("LedgerWindowTool1")
	end },

	{ name = "07-ledger", wait = 20, act = function()
		lf.ui.click("LedgerWindowRow0A")
		lf.test.assert(lf.invest.holdings() ~= "", "a deposit")
		lf.ui.click("LedgerWindowTool2")
	end },

	{ name = "08-furnished", wait = 120, act = function()
		lf.ui.close("ledger")
		lf.estate.evict(first_id)
		local bx = math.floor(first_key / 65536)
		local by = math.floor(first_key / 256) % 256
		local record = first_key % 256
		lf.world.enter_building(bx, by, record)
	end, check = function() end },

	{ name = "08-furnished", wait = 30, act = function()
		lf.test.assert(lf.estate.here() == first_id, "inside the first property")
		local yaw = lf.player.yaw()
		lf.estate.furnish("bed")
		lf.player.look(yaw + 40, 0)
		lf.estate.furnish("chest")
		lf.player.look(yaw + 20, -30)
		lf.log("player", lf.player.x(), lf.player.y(), lf.player.z(), "furniture", lf.estate.furniture(first_id))
		lf.test.assert(lf.estate.drawn() == 2, "both pieces are drawn")
	end, check = function()
		lf.test.assert(select(2, string.gsub(lf.estate.furniture(first_id), "\n", "")) == 1, "two pieces")
	end },
}

local index = 1
local phase = "act"
local frames = 0

-- the quick start's message boxes: close them until none came for a second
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
		phase = "wait"
		frames = 0
	elseif phase == "wait" then
		while lf.ui.is_open("message-box") do
			lf.ui.close("message-box")
		end
		if frames >= step.wait then
			-- a step with its own check and no shot only waits
			local next_step = steps[index + 1]
			if next_step ~= nil and next_step.name == step.name then
				index = index + 1
				phase = "act"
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
