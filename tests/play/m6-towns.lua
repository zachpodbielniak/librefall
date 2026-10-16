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
--   3. inside the Mole and Mug its people stand ready; they talk: a
--      greeting and the "where is" topics, until one gives directions
--      (a compass direction); a room is rented;
--   4. the bank takes a deposit and pays it back, and lends 1000 gold;
--   5. inside an open shop of the city, a good the player can afford is
--      bought (the gold goes, the good is in the inventory) and sold
--      back (the gold comes back, the good is gone);
--   6. the Fighters Guild takes the player in (rank 0, a title); inside
--      its hall a member offers a guild quest, which is accepted and runs;
--   7. outside, a witnessed theft costs legal reputation and is pursued;
--      the city watch comes and arrests the player on its own (no
--      lf.crime.arrest()), the court fines the guilty plea (the gold is
--      paid; prison days may come with the fine, as Daggerfall Unity
--      splits the penalty), the sentence is served and the pursuit ends;
-- then quits 0.  A step that never finishes fails on its wait limit.

local WAIT_LIMIT = 1800
-- the guards walk from inside the walls to the gate: up to a minute
local GUARD_LIMIT = 4000

lf.test.watch("crime-committed")
lf.test.watch("arrested")
lf.test.watch("sentenced")
lf.test.watch("faction-joined")
lf.test.watch("item-bought")
lf.test.watch("item-sold")
lf.test.watch("talk-started")
lf.test.watch("quest-started")

local state = "start"
local since = lf.test.ticks()
local keys = {}
local sentence = nil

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
-- the shop's key and name, nil when none.  Guild halls and temples are
-- left out: they sell their wares but buy only enchanted items (DFU
-- SellMagic), so the good could not go back.
local function affordable_shop(gold)
	for bx = 0, 7 do
		for by = 0, 7 do
			for record = 0, 40 do
				local key = bx * 65536 + by * 256 + record
				local ok, name = pcall(lf.society.building_name, key)
				local ok_open, open = pcall(lf.economy.open, key)
				local hall = ok and name ~= nil and (string.find(name, "Guild") or string.find(name, "Temple") or
				                                     string.find(name, "Order") or string.find(name, "Bank"))
				if ok and name ~= nil and not hall and ok_open and open then
					local ok_count, count = pcall(lf.economy.stock_count, key)
					for i = 0, (ok_count and count or 0) - 1 do
						local uid = lf.economy.stock_uid(key, i)
						if uid ~= nil and lf.economy.price(key, uid, "buy") <= gold then
							return key, name
						end
					end
				end
			end
		end
	end
	return nil
end

-- the index of the player's item @uid, nil when not carried
local function carried(uid)
	for i = 0, lf.items.count() - 1 do
		if lf.items.uid(i) == uid then
			return i
		end
	end
	return nil
end

-- a "where is" answer that gives directions names a compass direction
local function gives_directions(text)
	local lower = string.lower(text)
	return string.find(lower, "north") ~= nil or string.find(lower, "south") ~= nil or
	       string.find(lower, "east") ~= nil or string.find(lower, "west") ~= nil
end

-- asks the static people of the space about every "where is" place in
-- every tone until one answers with directions: the person's name, the
-- greeting and the answer, nil when nobody does
local function ask_directions()
	for i = 0, lf.npc.count() - 1 do
		local id = lf.npc.id(i)
		if lf.npc.kind(id) == "static" and lf.talk.start(id) then
			local greeting = lf.talk.greeting()
			lf.test.assert(greeting ~= nil and string.len(greeting) > 0, "a greeting")
			local topics = lf.talk.topics("local-building")
			lf.test.assert(string.len(topics) > 0, "places to ask about")
			local index = 0
			for _ in string.gmatch(topics, "[^|]+") do
				for _, tone in ipairs({ "polite", "normal", "blunt" }) do
					-- the list opens with group headers ("Alchemists"):
					-- they are no question
					local ok, text = pcall(lf.talk.ask, "local-building", index, tone)
					if ok and text ~= nil and gives_directions(text) then
						local name = lf.npc.name(id)
						lf.talk.stop()
						return name, greeting, text
					end
				end
				index = index + 1
			end
			lf.talk.stop()
		end
	end
	return nil
end

-- the sentence the court served (the sentenced hook's fields)
function on_sentenced(ev)
	sentence = {
		punishment = lf.event_get("punishment"),
		fine = lf.event_get("fine"),
		days = lf.event_get("days"),
	}
end

lf.on("sentenced", "on_sentenced")

function tick(ev)
	local limit = state == "guards" and GUARD_LIMIT or WAIT_LIMIT
	lf.test.assert(waited() < limit, "step " .. state .. " in time")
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
		local name, greeting, answer = ask_directions()
		lf.test.assert(name ~= nil, "someone in the tavern gives directions")
		lf.log(name .. ": " .. greeting .. " / " .. answer)
		lf.test.assert(lf.test.count("talk-started") >= 1, "talk-started")
		lf.test.assert(lf.economy.rent_room(keys.tavern, 1), "a room for the night")
		lf.test.assert(lf.economy.has_room(keys.tavern), "the room is rented")
		lf.world.exit()
		enter("bank")

	elseif state == "bank" then
		if lf.world.space() ~= "exterior" then
			return
		end
		local before = lf.economy.balance()
		local gold = lf.items.gold()
		lf.test.assert(gold >= 10, "gold for the bank")
		lf.test.assert(lf.economy.deposit(10), "a deposit")
		lf.test.assert_eq(lf.economy.balance(), before + 10, "the account grew")
		lf.test.assert_eq(lf.items.gold(), gold - 10, "the purse shrank")
		lf.test.assert(lf.economy.withdraw(10), "a withdrawal")
		lf.test.assert_eq(lf.items.gold(), gold, "the purse is whole again")
		-- a loan pays for the shopping and the fine
		lf.test.assert(lf.economy.loan(1000), "a loan")
		lf.test.assert(lf.economy.loan_amount() > 1000, "the loan carries interest")
		lf.test.assert(lf.economy.withdraw(1000), "the loan withdrawn")
		lf.test.assert_eq(lf.items.gold(), gold + 1000, "the purse holds the loan")
		local key, name = affordable_shop(lf.items.gold())
		lf.test.assert(key ~= nil, "an open shop of Daggerfall sells a good the player can afford")
		keys.shop = key
		keys.shop_name = name
		local bx, by, record = split(key)
		lf.world.enter_building(bx, by, record)
		enter("shop")

	elseif state == "shop" then
		if lf.world.space() ~= "interior" then
			return
		end
		lf.test.assert_eq(lf.economy.building(), keys.shop, "inside " .. keys.shop_name)
		local gold = lf.items.gold()
		local bought = nil
		for i = 0, lf.economy.stock_count(keys.shop) - 1 do
			local uid = lf.economy.stock_uid(keys.shop, i)
			if bought == nil and lf.economy.price(keys.shop, uid, "buy") <= gold then
				bought = uid
			end
		end
		lf.test.assert(bought ~= nil, "a good the player can afford")
		local price = lf.economy.price(keys.shop, bought, "buy")
		lf.test.assert(carried(bought) == nil, "not carried before")
		lf.test.assert(lf.economy.buy(keys.shop, bought), "bought a good")
		lf.test.assert_eq(lf.items.gold(), gold - price, "the good cost its price")
		lf.test.assert(carried(bought) ~= nil, "the good is in the inventory")
		local good = lf.items.name(carried(bought))
		lf.test.assert_eq(lf.test.count("item-bought"), 1, "one item-bought")
		local paid = lf.items.gold()
		lf.test.assert(lf.economy.sell(keys.shop, bought), "sold it back")
		lf.test.assert(lf.items.gold() > paid, "the shop paid for it")
		lf.test.assert(carried(bought) == nil, "the good left the inventory")
		lf.test.assert_eq(lf.test.count("item-sold"), 1, "one item-sold")
		lf.log(keys.shop_name .. ": bought and sold " .. tostring(good) .. " for " .. price .. " gold")
		lf.world.exit()
		enter("join")

	elseif state == "join" then
		if lf.world.space() ~= "exterior" then
			return
		end
		lf.test.assert_eq(lf.society.can_join(41), true, "the Fighters Guild would take the player")
		lf.test.assert(lf.society.join(41), "joined the Fighters Guild")
		lf.test.assert(lf.society.is_member(41), "a member")
		lf.test.assert_eq(lf.society.rank(41), 0, "the first rank")
		lf.test.assert(lf.society.title(41) ~= nil, "a rank title")
		lf.test.assert_eq(lf.test.count("faction-joined"), 1, "one faction-joined")
		local bx, by, record = split(keys.fighters)
		lf.world.enter_building(bx, by, record)
		enter("guild")

	elseif state == "guild" then
		if lf.world.space() ~= "interior" or lf.npc.count() == 0 then
			return
		end
		local offered = nil
		for i = 0, lf.npc.count() - 1 do
			local id = lf.npc.id(i)
			local quest = lf.quest.offer(id)
			if offered == nil and quest ~= nil then
				offered = quest
				local started = lf.test.count("quest-started")
				local uid = lf.quest.accept(quest, id)
				lf.test.assert(uid ~= nil and uid > 0, "the guild quest starts")
				lf.test.assert_eq(lf.test.count("quest-started"), started + 1, "one quest-started")
				lf.test.assert(string.find(lf.quest.list(), uid .. ":" .. quest, 1, true) ~= nil,
				               "the guild quest is listed")
				lf.log("The Fighters Guild offers " .. quest .. " (run " .. uid .. ")")
			end
		end
		lf.test.assert(offered ~= nil, "a member of the Fighters Guild offers a quest")
		lf.world.exit()
		enter("crime")

	elseif state == "crime" then
		if lf.world.space() ~= "exterior" then
			return
		end
		-- a citizen of good standing: the watch takes them in rather than
		-- fighting (a reputation above 0 always surrenders, DFU
		-- SurrenderToCityGuards)
		lf.crime.change_legal_reputation(20)
		local before = lf.crime.legal_reputation()
		lf.crime.commit("theft", true)
		lf.test.assert_eq(lf.crime.current(), "theft", "the theft is pursued")
		lf.test.assert(lf.crime.legal_reputation() < before, "the theft cost legal reputation")
		lf.test.assert(lf.crime.legal_reputation() > 0, "still in good standing")
		lf.test.assert_eq(lf.test.count("arrested"), 0, "nobody arrested yet")
		lf.log("theft: legal reputation " .. before .. " -> " .. lf.crime.legal_reputation())
		enter("guards")

	elseif state == "guards" then
		-- the city watch walks up to the player and takes them in
		if lf.test.count("arrested") == 0 then
			return
		end
		lf.test.assert(lf.crime.arrested(), "waiting for the court")
		lf.log("arrested by the city watch after " .. waited() .. " ticks")
		local gold = lf.items.gold()
		local punishment = lf.crime.court("guilty")
		lf.test.assert(sentence ~= nil, "the sentence was served")
		lf.test.assert_eq(sentence.punishment, punishment, "the sentence's punishment")
		lf.test.assert(punishment == "fine" or punishment == "prison", "a fine (with any prison days)")
		lf.test.assert(sentence.fine > 0, "the court fined the theft")
		lf.test.assert_eq(lf.items.gold(), gold - sentence.fine, "the fine was paid")
		if punishment == "prison" then
			lf.test.assert(sentence.days > 0, "prison days with the fine")
		end
		lf.test.assert(not lf.crime.arrested(), "the sentence is served")
		lf.test.assert_eq(lf.crime.current(), "none", "the pursuit is over")
		lf.test.assert_eq(lf.test.count("arrested"), 1, "one arrested")
		lf.test.assert_eq(lf.test.count("sentenced"), 1, "one sentenced")
		lf.log("theft: " .. punishment .. ", fine " .. sentence.fine .. ", " .. sentence.days ..
		       " days, legal reputation " .. lf.crime.legal_reputation())
		lf.test.quit(0)
	end
end

lf.on("post-update", "tick")
