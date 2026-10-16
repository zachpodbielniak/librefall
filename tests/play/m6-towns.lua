-- m6-towns.lua - towns are alive (M6 integration): Daggerfall city by day
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` (see tests/play/README.org).  From the quick
-- start the script goes to the city of Daggerfall at 11:00 and checks
-- the milestone's systems on the user's data, one step per tick:
--   1. the building directory names the great buildings as Daggerfall
--      Unity does (the Mages Guild, the Fighters Guild, the Mole and Mug,
--      the bank) and the tavern is open;
--   2. townsfolk walk the streets (the city watch among them);
--   3. inside the Mole and Mug its people stand ready; one talks: a
--      greeting, the "where is" topics and an answer; a room is rented;
--   4. the bank takes a deposit and pays it back, and lends 1000 gold;
--   5. an open shop of the city sells a good the player can afford and
--      buys it back;
--   6. the Fighters Guild takes the player in (rank 0, a title);
--   7. a witnessed theft costs legal reputation and is pursued; the
--      guards' arrest goes to court, the sentence is served and the
--      pursuit ends;
-- then quits 0.  A step that never finishes fails on its wait limit.

local WAIT_LIMIT = 1800

lf.test.watch("crime-committed")
lf.test.watch("arrested")
lf.test.watch("sentenced")
lf.test.watch("faction-joined")
lf.test.watch("item-bought")
lf.test.watch("item-sold")
lf.test.watch("talk-started")

local state = "start"
local since = lf.test.ticks()
local keys = {}

local function enter(next_state)
	lf.log("step " .. state .. " -> " .. next_state .. " at tick " .. lf.test.ticks())
	state = next_state
	since = lf.test.ticks()
end

local function waited()
	return lf.test.ticks() - since
end

-- block x, block y and record of a packed building key
local function split(key)
	return math.floor(key / 65536), math.floor(key / 256) % 256, key % 256
end

-- the key of a building by name, asserted known
local function building(name)
	local key = lf.society.building(name)
	lf.test.assert(key ~= nil and key >= 0, "the directory knows " .. name)
	lf.test.assert_eq(lf.society.building_name(key), name, "the name of " .. name)
	return key
end

-- the first good of an open shop of the town that @gold pays for:
-- the shop's key and name and the good's uid, nil when none.  Guild
-- halls and temples are left out: they sell their wares but buy only
-- enchanted items (DFU SellMagic), so the good could not go back.
local function affordable_good(gold)
	for bx = 0, 7 do
		for by = 0, 7 do
			for record = 0, 40 do
				local key = bx * 65536 + by * 256 + record
				local ok, name = pcall(lf.society.building_name, key)
				local ok_open, open = pcall(lf.economy.open, key)
				local hall = ok and name ~= nil and (string.find(name, "Guild") or string.find(name, "Temple") or
				                                     string.find(name, "Order"))
				if ok and name ~= nil and not hall and ok_open and open then
					local ok_count, count = pcall(lf.economy.stock_count, key)
					for i = 0, (ok_count and count or 0) - 1 do
						local uid = lf.economy.stock_uid(key, i)
						if uid ~= nil and lf.economy.price(key, uid, "buy") <= gold then
							return key, name, uid
						end
					end
				end
			end
		end
	end
	return nil
end

function tick(ev)
	lf.test.assert(waited() < WAIT_LIMIT, "step " .. state .. " in time")
	if state == "start" then
		lf.world.advance_to_hour(11)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
		enter("stream")

	elseif state == "stream" then
		if lf.world.building_door(0) == nil then
			return
		end
		keys.mages = building("The Mages Guild")
		keys.fighters = building("The Fighters Guild")
		keys.tavern = building("The Mole and Mug")
		keys.bank = building("The Bank of Daggerfall")
		lf.test.assert(lf.society.building_open(keys.tavern), "the tavern is open at 11:00")
		enter("townsfolk")

	elseif state == "townsfolk" then
		if lf.npc.mobile_count() == 0 then
			return
		end
		lf.test.assert(lf.npc.max_population() >= lf.npc.mobile_count(), "the population cap holds")
		local walkers = 0
		for i = 0, lf.npc.count() - 1 do
			local id = lf.npc.id(i)
			local kind = lf.npc.kind(id)
			if kind == "mobile" or kind == "guard" then
				walkers = walkers + 1
				lf.test.assert(lf.npc.name(id) ~= nil, "townsfolk have names")
			end
		end
		lf.test.assert(walkers > 0, "townsfolk are listed")
		lf.log("Daggerfall: " .. lf.npc.mobile_count() .. " townsfolk of at most " .. lf.npc.max_population())
		local bx, by, record = split(keys.tavern)
		lf.world.enter_building(bx, by, record)
		enter("tavern")

	elseif state == "tavern" then
		lf.test.assert_eq(lf.world.space(), "interior", "inside the Mole and Mug")
		if lf.npc.count() == 0 then
			return
		end
		-- the first person who will talk
		local talked = false
		for i = 0, lf.npc.count() - 1 do
			local id = lf.npc.id(i)
			if not talked and lf.npc.kind(id) == "static" and lf.talk.start(id) then
				talked = true
				local greeting = lf.talk.greeting()
				lf.test.assert(greeting ~= nil and string.len(greeting) > 0, "a greeting")
				local topics = lf.talk.topics("local-building")
				lf.test.assert(string.len(topics) > 0, "places to ask about")
				-- the list opens with group headers ("Alchemists"); the first
				-- entry that is a question gets an answer
				local answer = nil
				local index = 0
				for _ in string.gmatch(topics, "[^|]+") do
					if answer == nil then
						local ok, text = pcall(lf.talk.ask, "local-building", index, "polite")
						if ok then
							answer = text
						end
					end
					index = index + 1
				end
				lf.test.assert(answer ~= nil and string.len(answer) > 0, "an answer")
				lf.log(lf.npc.name(id) .. ": " .. greeting .. " / " .. answer)
				lf.talk.stop()
			end
		end
		lf.test.assert(talked, "someone in the tavern talks")
		lf.test.assert_eq(lf.test.count("talk-started"), 1, "one talk-started")
		lf.test.assert(lf.economy.rent_room(keys.tavern, 1), "a room for the night")
		lf.test.assert(lf.economy.has_room(keys.tavern), "the room is rented")
		lf.world.exit()
		enter("bank")

	elseif state == "bank" then
		lf.test.assert_eq(lf.world.space(), "exterior", "back outside")
		local before = lf.economy.balance()
		local gold = lf.items.gold()
		lf.test.assert(gold >= 10, "gold for the bank")
		lf.test.assert(lf.economy.deposit(10), "a deposit")
		lf.test.assert_eq(lf.economy.balance(), before + 10, "the account grew")
		lf.test.assert_eq(lf.items.gold(), gold - 10, "the purse shrank")
		lf.test.assert(lf.economy.withdraw(10), "a withdrawal")
		lf.test.assert_eq(lf.items.gold(), gold, "the purse is whole again")
		-- a loan pays for the shopping
		lf.test.assert(lf.economy.loan(1000), "a loan")
		lf.test.assert(lf.economy.loan_amount() > 1000, "the loan carries interest")
		lf.test.assert(lf.economy.withdraw(1000), "the loan withdrawn")
		lf.test.assert_eq(lf.items.gold(), gold + 1000, "the purse holds the loan")
		enter("shop")

	elseif state == "shop" then
		local gold = lf.items.gold()
		local key, name, bought = affordable_good(gold)
		lf.test.assert(key ~= nil, "an open shop of Daggerfall sells a good the player can afford")
		lf.test.assert(lf.economy.buy(key, bought), "bought a good")
		lf.test.assert(lf.items.gold() < gold, "the good cost gold")
		lf.test.assert_eq(lf.test.count("item-bought"), 1, "one item-bought")
		lf.test.assert(lf.economy.sell(key, bought), "sold it back")
		lf.test.assert_eq(lf.test.count("item-sold"), 1, "one item-sold")
		lf.log(name .. ": bought and sold " .. bought)
		enter("guild")

	elseif state == "guild" then
		lf.test.assert_eq(lf.society.can_join(41), true, "the Fighters Guild would take the player")
		lf.test.assert(lf.society.join(41), "joined the Fighters Guild")
		lf.test.assert(lf.society.is_member(41), "a member")
		lf.test.assert_eq(lf.society.rank(41), 0, "the first rank")
		lf.test.assert(lf.society.title(41) ~= nil, "a rank title")
		lf.test.assert_eq(lf.test.count("faction-joined"), 1, "one faction-joined")
		enter("crime")

	elseif state == "crime" then
		local before = lf.crime.legal_reputation()
		lf.crime.commit("theft")
		lf.test.assert_eq(lf.crime.current(), "theft", "the theft is pursued")
		lf.test.assert(lf.crime.legal_reputation() < before, "the theft cost legal reputation")
		lf.test.assert(lf.crime.arrest(), "the guards take the player")
		lf.test.assert(lf.crime.arrested(), "waiting for the court")
		local punishment = lf.crime.court("guilty")
		lf.test.assert(punishment == "fine" or punishment == "prison", "a fine or prison")
		lf.test.assert(not lf.crime.arrested(), "the sentence is served")
		lf.test.assert_eq(lf.crime.current(), "none", "the pursuit is over")
		lf.test.assert_eq(lf.test.count("arrested"), 1, "one arrested")
		lf.test.assert_eq(lf.test.count("sentenced"), 1, "one sentenced")
		lf.log("theft: " .. punishment .. ", legal reputation " .. lf.crime.legal_reputation())
		lf.test.quit(0)
	end
end

lf.on("post-update", "tick")
