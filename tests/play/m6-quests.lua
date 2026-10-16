-- m6-quests.lua - live quests in towns (M6, U6.7): Brisienna's letter
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- The quick start in Privateer's Hold queues _TUTOR__ and _BRISIEN.
-- The script finds both running with _BRISIEN bound to real sites
-- (L.00 is the Hold, "dirtypit" a tavern of another town of the region,
-- P.00 the individual from FACTION.TXT), sees the letter's clock start
-- because the player is at L.00, leaves the Hold, lets the days pass
-- until the courier sets out, waits outside by day until the letter is
-- in the inventory (its arrival is a message box), reads it (its "used"
-- message), travels to the tavern, finds Brisienna standing inside,
-- clicks her (the quest takes the click, logs the next journal step),
-- quick saves and loads and finds the quest where it was, then quits 0.

local WAIT_LIMIT = 6000

lf.test.watch("quest-message")

local state = "start"
local since = lf.test.ticks()
local uid = nil
local days = 0
local tavern = nil

local function enter(next_state)
	state = next_state
	since = lf.test.ticks()
end

-- the uid of the run of quest @name in lf.quest.list(), nil when absent
local function run_of(name)
	for entry in string.gmatch(lf.quest.list(), "[^,]+") do
		local id, quest, status = string.match(entry, "^(%d+):([^:]*):(.*)$")
		if quest == name and status == "active" then
			return tonumber(id)
		end
	end
	return nil
end

-- "kind:map_x,map_y:building:name" of lf.quest.site
local function parse_site(text)
	local kind, x, y, key, name = string.match(text, "^([^:]*):(-?%d+),(-?%d+):(-?%d+):(.*)$")
	return { kind = kind, x = tonumber(x), y = tonumber(y), key = tonumber(key), name = name }
end

-- the uid of the newest item of the player's inventory (the letter)
local function newest_item()
	local count = lf.items.count()
	if count == 0 then
		return nil
	end
	return lf.items.uid(count - 1)
end

function tick(ev)
	lf.test.assert(lf.test.ticks() - since < WAIT_LIMIT, "step " .. state .. " in time")
	if state == "start" then
		lf.test.assert(run_of("_TUTOR__") ~= nil, "_TUTOR__ runs")
		uid = run_of("_BRISIEN")
		lf.test.assert(uid ~= nil, "_BRISIEN runs")
		local hold = parse_site(lf.quest.site(uid, "L.00"))
		lf.test.assert_eq(hold.kind, "dungeon", "L.00 is a dungeon")
		lf.test.assert_eq(hold.x, lf.world.map_x(), "L.00 is where the game starts (x)")
		lf.test.assert_eq(hold.y, lf.world.map_y(), "L.00 is where the game starts (y)")
		tavern = parse_site(lf.quest.site(uid, "dirtypit"))
		lf.test.assert_eq(tavern.kind, "building", "dirtypit is a building")
		lf.test.assert(tavern.x ~= hold.x or tavern.y ~= hold.y, "dirtypit is in another town")
		local person = parse_site(lf.quest.site(uid, "P.00"))
		lf.test.assert(person.name ~= "" and person.name ~= "P.00", "P.00 has a name")
		lf.log("_BRISIEN: " .. person.name .. " will wait in " .. tavern.name)
		enter("clock")
	elseif state == "clock" then
		-- pc at L.00 starts the letter's clock
		if not lf.quest.task(uid, "S.05") then
			return
		end
		lf.test.assert(not lf.quest.has_item(uid, "I.00"), "no letter yet")
		lf.world.exit()
		enter("days")
	elseif state == "days" then
		-- the courier sets out one to two weeks later
		if lf.quest.task(uid, "S.00") then
			lf.log("_BRISIEN: the courier set out after " .. days .. " days")
			lf.world.advance_to_hour(10)
			enter("letter")
			return
		end
		lf.test.assert(days < 16, "the courier sets out within two weeks")
		lf.world.advance_to_hour(23)
		lf.world.advance_to_hour(11)
		days = days + 1
	elseif state == "letter" then
		if not lf.quest.has_item(uid, "I.00") then
			return
		end
		lf.test.assert(lf.test.count("quest-message") > 0, "the letter came with a message")
		lf.test.assert(lf.quest.use_item(newest_item()), "the letter can be read")
		enter("read")
	elseif state == "read" then
		lf.test.assert(string.len(lf.quest.notebook("messages")) > 0, "messages in the notebook")
		lf.world.teleport(tavern.x, tavern.y)
		enter("town")
	elseif state == "town" then
		local bx = math.floor(tavern.key / 65536)
		local by = math.floor(tavern.key / 256) % 256
		local record = tavern.key % 256
		lf.world.enter_building(bx, by, record)
		enter("tavern")
	elseif state == "tavern" then
		local id = lf.quest.person(uid, "P.00")
		if id == nil or lf.npc.name(id) == nil then
			return
		end
		lf.test.assert_eq(lf.world.space(), "interior", "in the tavern")
		lf.test.assert(lf.npc.click(id), "Brisienna takes the click")
		enter("clicked")
	elseif state == "clicked" then
		if not lf.quest.task(uid, "S.03") then
			return
		end
		lf.save.quicksave()
		enter("saved")
	elseif state == "saved" then
		lf.save.quickload()
		enter("loaded")
	elseif state == "loaded" then
		lf.test.assert_eq(run_of("_BRISIEN"), uid, "the save kept _BRISIEN")
		lf.test.assert(lf.quest.task(uid, "S.03"), "and its progress")
		lf.test.assert(lf.quest.has_item(uid, "I.00"), "and the letter")
		lf.test.quit(0)
	end
end

lf.on("post-update", "tick")
