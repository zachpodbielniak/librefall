-- m13-estate.lua - a house bought, furnished, carried about and put to business (M13, U13.5 + gaps)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org),
-- headless with --fixed-dt 0.0166.  With estate, business and investments
-- on, in Daggerfall's streets:
--
-- 1. a building on the market is bought and entered (the estate knows the
--    property the player stands in);
-- 2. a wardrobe is furnished and is solid: the player walks at it and is
--    stopped on the near side; the move mode picks it up, it follows the
--    player and is set down where it hangs, solid again;
-- 3. a shop is opened in the property: staff hired, stocked, the coming
--    week simulated, the weeks run on the game clock and the till
--    collected; the bank takes a deposit and pays it out.  Quits 0.

local here = string.match(debug.getinfo(1, "S").source, "^@(.*)/[^/]*$") or "tests/play"
package.path = here .. "/../certify/?.lua;" .. package.path
local cert = require("lib.cert")

lf.config_set("estate.enabled", true)
lf.config_set("business.enabled", true)
lf.config_set("invest.enabled", true)
lf.config_set("debug.god-mode", true)

local property, listing_key, piece, shop = nil, nil, nil, nil
local before = {}

local function split(line)
	local fields = {}
	for field in string.gmatch(line, "([^\t]*)\t?") do
		fields[#fields + 1] = field
	end
	return fields
end

cert.run({
	{ "outside", function()
		if lf.world.space() ~= "exterior" then
			lf.world.exit()
			return false
		end
		return true
	end, 600 },

	{ "to-the-town", function()
		lf.world.teleport_to("Daggerfall", "Daggerfall")
		-- a purse for property: an explicit shortcut (tests/certify/cert-daedra.lua pays priced services the same way)
		lf.test.give_gold(400000)
		return true
	end, 10 },

	-- 1. the property
	{ "listings", function()
		local text = lf.estate.listings()
		if text == "" then
			return false           -- the town's buildings are still streaming in
		end
		-- the first building for sale whose interior this build can show (houses and shops: any)
		for line in string.gmatch(text, "[^\n]+") do
			local f = split(line)
			if f[5] == "sale" then
				listing_key = tonumber(f[1])
				break
			end
		end
		lf.test.assert(listing_key ~= nil, "a building is for sale")
		lf.log("buying key " .. listing_key .. " (" .. lf.estate.listings() .. ")")
		return true
	end, 1800 },

	{ "buy", function()
		property = lf.estate.buy(listing_key)
		lf.test.assert(property > 0, "the property is bought")
		lf.test.assert(string.find(lf.estate.properties(), tostring(property)), "it is in the holdings")
		return true
	end, 10 },

	{ "enter", function()
		local bx = math.floor(listing_key / 65536)
		local by = math.floor(listing_key / 256) % 256
		local record = listing_key % 256
		lf.test.assert(lf.world.enter_building(bx, by, record), "the building is entered")
		return true
	end, 10 },

	{ "inside", function()
		lf.test.assert_eq(lf.world.space(), "interior", "inside")
		lf.test.assert_eq(lf.estate.here(), property, "the estate knows where the player stands")
		return true
	end, 600 },

	-- 2. furniture
	{ "furnish", function()
		piece = lf.estate.furnish("wardrobe")
		lf.test.assert(piece > 0, "a wardrobe is placed before the player")
		lf.test.assert_eq(lf.estate.drawn(), 1, "and drawn")
		local line = lf.estate.furniture(property)
		lf.log("furniture: " .. line)
		local f = split(line)
		local x, y, z = string.match(f[3], "([-%d.]+),([-%d.]+),([-%d.]+)")
		before = { x = tonumber(x), y = tonumber(y), z = tonumber(z) }
		return true
	end, 10 },

	{ "settle", function() return true end, 5 },

	{ "solid", function()
		-- the player faces the chest; walking at it for five seconds never gets past it
		local px, pz = lf.player.x(), lf.player.z()
		local dx, dz = before.x - px, before.z - pz
		local length = math.sqrt(dx * dx + dz * dz)
		lf.test.assert(length > 0.5, "the wardrobe stands clear of the player")
		before.dx, before.dz, before.len = dx / length, dz / length, length
		lf.player.move(1.0, 0.0)
		return true
	end, 10 },

	{ "walk-at-it", function()
		if lf.test.time() < 6.0 then
			-- the clock of the step: five more seconds
		end
		before.ticks = (before.ticks or 0) + 1
		if before.ticks < 60 * 5 then
			return false
		end
		lf.player.stop()
		local rx, rz = before.x - lf.player.x(), before.z - lf.player.z()
		local along = rx * before.dx + rz * before.dz       -- distance still to go to the chest's origin
		lf.log("after five seconds of walking at it: " .. string.format("%.2f", along) .. " m short of its origin, feet at y " ..
		       string.format("%.2f", lf.player.y()) .. " (the floor is " .. string.format("%.2f", before.y) .. ")")
		-- five seconds at walking pace is 15 m: unhindered the player would be far past it
		lf.test.assert(along > -0.1, "the solid wardrobe stops the player on its near side")
		lf.test.assert(math.abs(lf.player.y() - before.y) < 0.2, "the player did not climb it")
		return true
	end, 60 * 10 },

	{ "carry", function()
		-- the chest is ahead of the player along the view: the move mode picks it up
		lf.player.look(lf.player.yaw(), 0)
		local ok, why = pcall(lf.estate.carry)
		if not ok then
			lf.log("carry: " .. tostring(why))
			-- not facing it: face the chest, then try again next tick
			lf.player.look(math.deg(math.atan2(-(before.x - lf.player.x()), -(before.z - lf.player.z()))) + 180.0, 0)
			return false
		end
		lf.test.assert_eq(why, piece, "the aimed wardrobe is picked up")
		lf.test.assert_eq(lf.estate.held(), piece, "and held")
		return true
	end, 600 },

	{ "carrying", function()
		-- it follows: the piece stays within a few metres of the player while they walk
		lf.player.move(0.0, 1.0)
		before.carry_ticks = (before.carry_ticks or 0) + 1
		if before.carry_ticks < 60 * 2 then
			return false
		end
		lf.player.stop()
		local f = split(lf.estate.furniture(property))
		local x, _, z = string.match(f[3], "([-%d.]+),([-%d.]+),([-%d.]+)")
		local dx, dz = tonumber(x) - lf.player.x(), tonumber(z) - lf.player.z()
		lf.test.assert(math.sqrt(dx * dx + dz * dz) < 3.0, "the carried wardrobe keeps beside the player")
		lf.test.assert_eq(lf.estate.carry(), 0, "set down")
		lf.test.assert_eq(lf.estate.held(), 0, "nothing held")
		lf.test.assert(lf.estate.storage(piece), "the wardrobe opens")
		return true
	end, 600 },

	-- 3. a shop
	{ "shop", function()
		lf.world.exit()
		return true
	end, 10 },

	{ "open-shop", function()
		-- the chest must be empty to rent or let; a shop only needs the property
		shop = lf.business.open(property, "shop", "The Wanderer's Rest")
		lf.test.assert(shop > 0, "a shop opens")
		local candidates = lf.business.candidates(shop)
		lf.test.assert(candidates ~= "", "there are people to hire")
		lf.test.assert(lf.business.hire(shop, 0) > 0, "a clerk is hired")
		lf.test.assert(lf.business.restock(shop, 20) > 0, "stock bought")
		lf.test.assert(lf.business.price(shop, 110), "prices set")
		local week = lf.business.simulate(shop)
		lf.log("the coming week: " .. week)
		return true
	end, 10 },

	{ "weeks", cert.skip_hours(24 * 15), 2000 },

	{ "till", function()
		lf.test.assert(lf.estate.week() >= 2, "the estate's weeks ran on the game clock")
		local info = split(lf.business.info(shop))
		lf.log("shop after the weeks: " .. lf.business.info(shop))
		lf.test.assert(tonumber(info[8]) >= 1, "the shop kept its books for weeks")
		lf.test.assert(lf.business.collect(shop) >= 0, "the till is collected")
		lf.test.assert(lf.invest.ledger("business") ~= "", "the ledger shows the business")
		return true
	end, 10 },

	{ "invest", function()
		local offers = lf.invest.offers()
		lf.test.assert(offers ~= "", "the bank has offers")
		local f = split(string.match(offers, "[^\n]+"))
		local minimum = tonumber(f[6])
		local id = lf.invest.invest(0, math.max(minimum, 1000))
		lf.test.assert(id > 0, "a deposit is made")
		lf.test.assert(string.find(lf.invest.holdings(), tostring(id)), "it is held")
		lf.test.assert(lf.invest.withdraw(id) > 0, "and paid out")
		lf.test.assert(lf.invest.total("estate") ~= nil, "the estate's account totals")
		return true
	end, 10 },
})
