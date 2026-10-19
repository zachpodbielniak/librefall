-- m18-realm.lua - the M18 windows against a live realm (the gaps unit)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- window-start: --new-game --quick-start --set professions.enabled=true
-- window-realm:
-- window-accounts: wren
--
-- Run by `make test-window` (tests/window/README.org).  run-window.sh
-- starts an isolated librefall-server with the account wren; the quick
-- start logs in with lf.online.log_in() (the password comes from the
-- runner, never through the script) and drives the realm's auction
-- house, the crafting orders' notice board and the realty window, each
-- filled by the realm's own answers.  One PNG per step:
--   01-online          logged in: the HUD's online indicator, the realm
--   02-auction-house   500 gold in the realm purse, an item listed on the
--                      realm's house: Browse shows it with its price
--   03-my-auctions     the Mine tab: the player's own listing
--   04-notice-board    a crafting order (Smelt Iron) posted: the board
--   05-realty          the realty window's holdings (none yet)
--   06-realty-market   its Market tab: the realm's offers (none)
-- Advances from draw-hud (once per drawn frame), as sandbox.lua.

local WAIT = 60
local READY_LIMIT = 1800
local SHOT_LIMIT = 600

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)

local listed_uid = nil
local posted = nil

local function dismiss_messages()
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end

-- the last carried item that is not gold, taken off when worn: what goes on the house
local function sellable_uid()
	for i = lf.items.count() - 1, 0, -1 do
		local uid = lf.items.uid(i)
		local name = lf.items.name(i) or ""
		if uid ~= nil and not string.find(name, "Gold") then
			pcall(lf.items.unequip, uid)
			return uid, name
		end
	end
	return nil, nil
end

local steps = {
	{
		name = "01-online",
		act = function()
			lf.test.assert(lf.online.state() == "offline", "offline before the log-in")
			lf.test.assert(lf.online.log_in(), "the log-in starts")
		end,
		ready = function()
			local state = lf.online.state()
			lf.test.assert(state ~= "refused" and state ~= "failed",
				"the realm takes the log-in: " .. lf.online.status())
			return state == "online"
		end,
		check = function()
			lf.test.assert(lf.online.realm() == "Window Realm", "the realm's name: " .. lf.online.realm())
		end,
	},
	{
		name = "02-auction-house",
		act = function()
			local uid, name
			lf.test.give_gold(5000)
			lf.test.assert(lf.market.deposit(500) > 0, "the deposit is sent")
			uid, name = sellable_uid()
			lf.test.assert(uid ~= nil, "the pack holds something to sell")
			lf.log("m18-realm: selling", name)
			listed_uid = uid
			lf.test.assert(lf.market.sell(tonumber(uid), "realm", 40, 90, "long") > 0, "the listing is sent")
		end,
		ready = function()
			return lf.market.pending() == 0 and lf.market.purse() >= 0
		end,
		check = function()
			lf.test.assert(lf.market.open(), "the auction house opens")
		end,
		settle = function()
			return lf.market.row(0) ~= ""
		end,
	},
	{
		name = "03-my-auctions",
		act = function()
			lf.test.assert(lf.market.click("Mine"), "the Mine tab")
		end,
		settle = function()
			return lf.market.row(0) ~= ""
		end,
	},
	{
		name = "04-notice-board",
		act = function()
			lf.ui.close("market")
			-- the order's reagents go up first: the poster supplies them
			lf.professions.bag_add("iron-ore", 4, "common")
			lf.professions.bag_add("coal", 2, "common")
			lf.test.assert(lf.crafting.deposit("iron-ore", "common", 2) > 0, "the ore goes up")
			lf.test.assert(lf.crafting.deposit("coal", "common", 1) > 0, "the coal goes up")
		end,
		ready = function()
			if lf.crafting.pending() > 0 then
				return false
			end
			if posted == nil then
				posted = lf.crafting.post("smelt-iron", 0, 24)
				lf.test.assert(posted > 0, "the order is sent")
				return false
			end
			return lf.crafting.orders() ~= "" and lf.crafting.text() ~= ""
		end,
		check = function()
			lf.log("m18-realm: the realm said", lf.crafting.text())
			lf.test.assert(lf.crafting.open(), "the notice board opens")
			lf.crafting.click("Board")
		end,
		settle = function()
			return lf.crafting.row(0) ~= ""
		end,
	},
	{
		name = "05-realty",
		act = function()
			lf.ui.close("crafting-orders")
			lf.test.assert(lf.ui.open("realty"), "the realty window opens online")
		end,
	},
	{
		name = "06-realty-market",
		act = function()
			lf.test.assert(lf.ui.click("RealtyWindowTool1"), "the Market tab")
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
			if step.check then
				step.check()
			end
			phase = "settle"
			frames = 0
		else
			lf.test.assert(frames < READY_LIMIT, step.name .. ": the realm answers")
		end
	elseif phase == "settle" then
		-- windows fill when the realm's answers arrive: wait for them, then a little more
		if frames >= WAIT and (step.settle == nil or step.settle() or frames >= READY_LIMIT) then
			if step.settle ~= nil then
				lf.test.assert(step.settle(), step.name .. ": the window shows the realm's answer")
			end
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

-- a failing step ends the run at once instead of running again every frame
function frame()
	local ok, err = pcall(advance)
	if not ok then
		lf.log("m18-realm: FAILED: " .. tostring(err))
		lf.test.quit(1)
	end
end

lf.on("draw-hud", "frame")
