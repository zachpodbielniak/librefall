-- mainquest.lua - the main quest walk shared by cert-mainquest.lua and cert-save.lua
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- `local mq = require("lib.mainquest")`.  mq.steps(opts) returns the
-- cert.run() steps that play the story from a new game:
--
--   the opening      Privateer's Hold, the trip to Daggerfall, the letter
--                    from Lady Brisienna, meeting her (_BRISIEN)
--   the chapters     every story quest in an order the story allows
--                    (mq.WALK below): a root chapter starts when the
--                    player speaks to its royal at court once S0000999's
--                    level and reputation rules allow it, the others when
--                    an earlier chapter starts them; each is played by its
--                    playbook, written from the quest's classic QBN logic
--                    (lf-dump quest ARENA2/S00000nn.QBN), through the
--                    harness's actions and the game's own paths
--   the end          S0000008 (the Totem given to King Gothryd), then
--                    S0000016: the Mantellan Crux (crossed by lib/crux.lua),
--                    the return and the
--                    ending's cinematics; the game completes
--
-- The order follows the quests' own rules: S0000999 opens the royal
-- families' first quests at levels 3 to 8; Princess Elysana's robe
-- (S0000006, global 25) ends Prince Helseth's S0000002 early, so
-- S0000002 hands over Barenziah's book (S0000011, level 9) first; the
-- Orcish treaty (S0000020, global 29) closes S0000006, so S0000006 comes
-- before it; S0000015 starts the Totem only once Mynisera (29) and the
-- King of Worms (33) are satisfied.  The player gains levels by practice
-- (cert.SKILLS tallied, the skill check of a rest), as the story waits
-- for them.
--
-- A playbook entry that cannot be done fails the run with the
-- descriptions of the active runs (cert.run).  opts.save_at_boundaries:
-- the game is saved, loaded and compared after the opening and after
-- every chapter (cert-save.lua).

local cert = require("lib.cert")
local crux = require("lib.crux")

local mq = {}

-- where the individuals live: faction -> the map pixel of the location
-- whose dungeon (palace, castle or lair) they stand in
local SENTINEL = { 397, 343 }
local WAYREST = { 859, 244 }
local DAGGERFALL = { 207, 213 }
local ORSINIUM = { 892, 146 }
local SHEDUNGENT = { 966, 50 }
local SCOURG_BARROW = { 958, 450 }
local DIRENNI_TOWER = { 718, 204 }

mq.COURTS = {
	[382] = SENTINEL,      -- Prince Lhotun
	[380] = SENTINEL,      -- Queen Akorithi
	[381] = SENTINEL,      -- Prince Greklith
	[383] = SENTINEL,      -- Lord Vhosek
	[390] = WAYREST,       -- King Eadwyre
	[391] = WAYREST,       -- Queen Barenziah
	[392] = WAYREST,       -- Princess Elysana
	[393] = WAYREST,       -- Prince Helseth
	[394] = WAYREST,       -- Princess Morgiah
	[364] = DAGGERFALL,    -- King Gothryd
	[365] = DAGGERFALL,    -- Queen Aubk-i
	[366] = DAGGERFALL,    -- Mynisera
	[500] = DAGGERFALL,    -- Cyndassa
	[357] = ORSINIUM,      -- Gortwog
	[303] = SHEDUNGENT,    -- Nulfaga
	[363] = DIRENNI_TOWER, -- Medora
	[305] = SCOURG_BARROW, -- the King of Worms
}

-- --- travel and courts ---

-- travels to map pixel @at on foot by the travel map; when it refuses
-- (gold, enemies) or an ambush cuts the trip short the player is carried
-- the rest of the way and half a day passes (teleport-assisted travel)
function mq.travel_to(at)
	if lf.world.space() ~= "exterior" then
		lf.world.exit()
	end
	if lf.world.map_x() == at[1] and lf.world.map_y() == at[2] then
		return
	end
	local ok, ambushed = pcall(lf.travel.go, at[1], at[2])
	if not ok or ambushed or lf.world.map_x() ~= at[1] or lf.world.map_y() ~= at[2] then
		lf.log("travel to", at[1], at[2], "cut short:", tostring(ambushed), "- carried there")
		lf.world.teleport(at[1], at[2])
		lf.world.advance_to_hour((math.floor(lf.world.hour()) + 12) % 24)
	end
end

-- the first person of faction @faction in the active space
local function person_of(faction)
	return cert.find_npc(function(n) return lf.npc.faction(n) == faction end)
end

-- clicks the person of faction @faction standing in the active space
-- (talk mode, as the player would); fails when nobody is there
function mq.click(faction)
	local id = person_of(faction)
	lf.test.assert(id ~= nil, "someone of faction " .. faction .. " stands in " ..
	               tostring(lf.world.location()) .. " (" .. lf.world.space() .. ")")
	lf.npc.face(id)
	lf.test.assert(lf.npc.click(id), "clicked faction " .. faction)
end

-- goes to the individual of @faction where they live (their court, their
-- lair) and speaks to them
function mq.visit(faction)
	local court = mq.COURTS[faction]
	lf.test.assert(court ~= nil, "a court is known for faction " .. faction)
	if lf.world.space() == "dungeon" and lf.world.map_x() == court[1] and
	   lf.world.map_y() == court[2] and person_of(faction) ~= nil then
		mq.click(faction)
		return
	end
	mq.travel_to(court)
	lf.world.enter_dungeon(lf.world.location(), lf.world.region())
	mq.click(faction)
end

-- --- saves ---

-- snapshot of what a save must keep: quests, globals, journal, gold, place
local function snapshot()
	local globals = {}
	for i = 0, 63 do
		globals[#globals + 1] = lf.quest.global(i) and "1" or "0"
	end
	return {
		quests = lf.quest.list(),
		globals = table.concat(globals),
		journal = lf.quest.log(),
		gold = lf.items.gold(),
		items = lf.items.count(),
		space = lf.world.space(),
		location = tostring(lf.world.location()),
	}
end

-- saves, loads and compares (a chapter boundary of cert-save.lua)
function mq.save_and_load(slot)
	local before = snapshot()
	cert.save(slot)
	cert.load(slot)
	local after = snapshot()
	for k, v in pairs(before) do
		lf.test.assert_eq(after[k], v, "the save " .. slot .. " keeps " .. k)
	end
	lf.log("save", slot, "kept", before.quests)
end

-- --- experience ---

-- one day of practice towards level @level: every skill used (DFU
-- TallySkill per use), the skill check of a rest, the bonus points
-- spent; true once the player is at @level
function mq.practice(level)
	if lf.progression.level() >= level then
		return true
	end
	for _, skill in ipairs(cert.SKILLS) do
		lf.progression.tally(skill, 200)
	end
	lf.progression.check_skills()
	while lf.progression.bonus_points() > 0 do
		local attribute = "endurance"
		if lf.entity.attribute("endurance") >= 100 then
			attribute = "strength"
		end
		if lf.entity.attribute(attribute) >= 100 then
			attribute = "agility"
		end
		lf.progression.spend(attribute, math.min(lf.progression.bonus_points(),
		                     100 - lf.entity.attribute(attribute)))
	end
	lf.world.advance_to_hour((math.floor(lf.world.hour()) + 12) % 24)
	return lf.progression.level() >= level
end

-- --- playbooks ---

-- the objects of the active space whose action sets global @index
local function global_setters(index)
	local out = {}
	for i = 0, lf.world.object_count() - 1 do
		local id = lf.world.object_id(i)
		local action = id ~= nil and lf.world.object_action(id) or nil
		if action ~= nil then
			local kind, magnitude = string.match(action, "^([^,]+),(-?%d+),")
			if kind == "set-global-var" and tonumber(magnitude) == index then
				out[#out + 1] = id
			end
		end
	end
	return out
end

-- the objects whose action chain leads to object @target (its triggers)
local function chain_heads(target)
	local heads = {}
	local wanted = { [target] = true }
	local changed = true
	while changed do
		changed = false
		for i = 0, lf.world.object_count() - 1 do
			local id = lf.world.object_id(i)
			local action = id ~= nil and lf.world.object_action(id) or nil
			local nextid = action ~= nil and string.match(action, ",(%d+)$") or nil
			if nextid ~= nil and wanted[nextid] and not wanted[id] then
				wanted[id] = true
				heads[#heads + 1] = id
				changed = true
			end
		end
	end
	return heads
end

-- a step function playing @book against the newest run of @quest; see
-- the entries in mq.WALK.  Waits pass game time in six-hour steps.
function mq.book(quest, book)
	local index = 1
	local waited = 0
	local pause = 0
	local crossing = nil
	return function()
		if pause > 0 then
			pause = pause - 1
			return false
		end
		local entry = book[index]
		if entry == nil then
			return true
		end
		local what = entry[1]
		local uid = cert.uid(quest)
		local function done(text)
			lf.log("book", quest, what, tostring(entry[2] or ""), text or "ok", "at", lf.world.hour())
			index = index + 1
			waited = 0
			pause = 6
			return false
		end
		local function wait(limit_days, text)
			waited = waited + 1
			if waited > limit_days * 4 then
				for line in string.gmatch(tostring(lf.test.quest_log()), "[^\n]+") do
					if string.find(line, quest, 1, true) then
						lf.log("event", line)
					end
				end
			end
			lf.test.assert(waited <= limit_days * 4, quest .. ": " .. text .. " within " ..
			               limit_days .. " days")
			lf.world.advance_to_hour((math.floor(lf.world.hour()) + 6) % 24)
			pause = 4
			return false
		end

		if what == "level" then
			if mq.practice(entry[2]) then
				return done("level " .. lf.progression.level())
			end
			return false
		elseif what == "started" then
			if uid ~= nil and lf.quest.status(uid) == "active" then
				return done("uid " .. uid)
			end
			waited = waited + 1
			lf.test.assert(waited <= 120, quest .. " started")
			return false
		elseif what == "visit" then
			mq.visit(entry[2])
			return done()
		elseif what == "click" then
			mq.click(entry[2])
			return done()
		elseif what == "cross-crux" then
			-- the Mantellan Crux, walked by the player (lib/crux.lua)
			crossing = crossing or crux.walk(entry[2])
			if crossing() then
				crossing = nil
				return done(string.format("walked %.0f m, %d teleporters, %d riddles, %d carries",
				                          crux.stats.walked, crux.stats.teleports, crux.stats.riddles,
				                          crux.stats.carries))
			end
			return false
		elseif what == "leave" then
			if lf.world.space() ~= "exterior" then
				lf.world.exit()
			end
			return done()
		end

		if what == "next" then
			local _, status = cert.uid(entry[2])
			lf.test.assert(status ~= nil or lf.test.quest_ended(entry[2]) ~= nil,
			               quest .. " started " .. entry[2])
			return done()
		elseif what == "global" then
			lf.test.assert(lf.quest.global(entry[2]), quest .. " set global " .. entry[2])
			return done()
		end

		-- a run that ended already (tombstoned runs leave the list): what
		-- its chapter waited for happened
		if uid == nil and lf.test.quest_ended(quest) ~= nil and
		   (what == "task" or what == "ended") then
			lf.test.assert(not entry[3] or lf.test.quest_ended(quest), quest .. " succeeded")
			return done("(the run ended already)")
		end
		lf.test.assert(uid ~= nil, quest .. " has a run")
		if what == "task" then
			if lf.quest.task(uid, entry[2]) or lf.test.quest_task_seen(quest, entry[2]) then
				return done()
			end
			lf.test.assert(lf.quest.status(uid) == "active", quest .. " still runs while waiting for " ..
			               entry[2])
			return wait(entry[3] or 1, "task " .. entry[2])
		elseif what == "slay" then
			-- foes the quest sends over time: kill each spawned one until
			-- the task counting them is set
			if lf.quest.task(uid, entry[3]) or lf.test.quest_task_seen(quest, entry[3]) then
				return done()
			end
			-- "send" foes only come to a player out in a town's streets
			if lf.world.space() ~= "exterior" then
				lf.world.exit()
			end
			local function kills()
				for _, r in ipairs(cert.resources(uid)) do
					if r.kind == "foe" and r.symbol == entry[2] then
						return tonumber(string.match(r.state, "^(%d+) killed")) or 0
					end
				end
				return 0
			end
			local before = kills()
			local ok, err = pcall(lf.test.quest_defeat, uid, entry[2])
			if ok and kills() > before then
				lf.log("book", quest, "slew a", entry[2], "(" .. kills() .. " killed)")
				pause = 6
				return false
			end
			if not ok then
				lf.log("book", quest, "no", entry[2], "yet:", tostring(err))
			end
			return wait(entry[4] or 10, "task " .. entry[3] .. " (the " .. entry[2] .. " slain)")
		elseif what == "activate-global" then
			-- the object of the space whose action sets the global, or the
			-- head of the chain leading to it, activated as the player would
			local setters = global_setters(entry[2])
			if #setters == 0 and lf.world.space() == "exterior" and lf.world.location() ~= nil then
				-- the place's dungeon holds it (Lysandus' tomb)
				lf.world.enter_dungeon(lf.world.location(), lf.world.region())
				setters = global_setters(entry[2])
			end
			lf.test.assert(#setters > 0, "an object sets global " .. entry[2] .. " in " ..
			               tostring(lf.world.location()))
			for _, id in ipairs(setters) do
				for _, head in ipairs(chain_heads(id)) do
					lf.log("activating the chain head", head, "of", id, ":", lf.world.activate(head))
				end
				lf.log("activating", id, ":", lf.world.activate(id))
			end
			lf.test.assert(lf.quest.global(entry[2]), "global " .. entry[2] .. " set")
			return done()
		elseif what == "ended" then
			if lf.quest.status(uid) == "active" then
				return wait(entry[2] or 1, "the end of the run")
			end
			-- a run "succeeds" only when it gives a reward (Daggerfall
			-- Unity's QuestSuccess); a chapter that rewards says so, the
			-- others are judged by what they start and set ("next",
			-- "global")
			if entry[3] and not lf.quest.success(uid) then
				cert.describe(quest)
				lf.log("the quest's events:", tostring(lf.test.quest_log()))
			end
			lf.test.assert(not entry[3] or lf.quest.success(uid), quest .. " succeeded")
			return done(lf.quest.success(uid) and "rewarded" or "ended")
		elseif what == "running" then
			lf.test.assert(lf.quest.status(uid) == "active", quest .. " still runs")
			return done()
		elseif what == "drop" then
			local name = nil
			for _, r in ipairs(cert.resources(uid)) do
				if r.kind == "item" and r.symbol == entry[2] then
					name = r.name
				end
			end
			local item = name ~= nil and cert.find_item(name) or nil
			lf.test.assert(item ~= nil, quest .. ": " .. entry[2] .. " is carried")
			lf.items.drop(item)
			return done()
		end
		local ok, err = cert.act(what, uid, entry[2])
		lf.test.assert(ok, quest .. ": " .. what .. " " .. tostring(entry[2]) .. ": " .. tostring(err))
		return done()
	end
end

-- the story, chapter by chapter: { quest, playbook }.  Entries:
--   {"level", n}        practice until level n
--   {"visit", faction}  speak to an individual where they live
--   {"click", faction}  speak to an individual standing here
--   {"started"}         the quest's run exists (a root chapter starts
--                       from S0000999 a tick after the royal's click)
--   {"task", T, days}   wait (six hours at a time) until task T is set
--   {"slay", F, T, d}   kill the foe F's enemies as they come until T
--   {"goto"|"meet"|"take"|"defeat", symbol}   the harness's actions
--   {"drop", item}      drop a carried quest item here
--   {"leave"}           out to the exterior
--   {"activate-global", n}  the object whose action sets global n
--   {"cross-crux", n}   the Mantellan Crux crossed on foot to its last
--                       object, which sets global n (lib/crux.lua)
--   {"ended", days [, rewarded]}  the run ends (with its reward)
--   {"next", quest}     the chapter started that quest
--   {"global", n}       the chapter set global n
--   {"running"}         the chapter pauses with the run still active
mq.WALK = {
	-- level 3: Queen Aubk-i's concern for Nulfaga, then Mynisera's letters
	{ "S0000005", {
		{ "level", 3 }, { "visit", 365 }, { "started" },
		{ "goto", "L.00" }, { "click", 303 }, { "task", "S.01" },
		{ "visit", 365 }, { "task", "S.02" }, { "ended", 1, true }, { "next", "S0000013" },
	} },
	{ "S0000013", {
		{ "started" }, { "task", "S.04", 21 }, { "visit", 365 }, { "task", "S.05" },
		{ "take", "I.00" }, { "visit", 365 }, { "ended", 1, true },
	} },
	-- level 3: Princess Morgiah's letter to the King of Worms (global 23)
	{ "S0000004", {
		{ "visit", 394 }, { "started" },
		{ "goto", "L.00" }, { "click", 305 }, { "task", "S.03" },
		{ "visit", 394 }, { "task", "S.02" }, { "global", 23 }, { "task", "S.01", 15 },
		{ "ended" }, { "next", "S0000021" },
	} },
	-- level 4: Prince Helseth's blackmail, as far as it goes before level 9
	{ "S0000002", {
		{ "level", 4 }, { "visit", 393 }, { "started" }, { "task", "S.00", 2 },
		{ "visit", 393 }, { "task", "S.03" }, { "meet", "P.01" }, { "task", "S.02" },
		{ "visit", 393 }, { "task", "S.04" }, { "running" },
	} },
	-- level 5: the missing prince (the death certificate), until level 7
	{ "S0000001", {
		{ "level", 5 }, { "visit", 382 }, { "started" }, { "take", "I.00" },
		{ "visit", 382 }, { "task", "S.00" }, { "running" },
	} },
	-- level 5: Cyndassa's werebeast, then the Emperor's courier
	{ "S0000007", {
		{ "visit", 500 }, { "started" }, { "defeat", "F.00" }, { "task", "S.03" },
		{ "visit", 500 }, { "ended", 1, true }, { "next", "S0000012" },
	} },
	{ "S0000012", {
		{ "started" }, { "visit", 366 }, { "task", "S.01" }, { "meet", "dispatcher" },
		-- the messenger waits at the palace two days only: go there first
		{ "goto", "palace" }, { "task", "2palace", 30 }, { "meet", "messenger" }, { "task", "S.05" },
		{ "visit", 366 }, { "ended", 1, true }, { "next", "S0000020" },
	} },
	-- level 7: the lich's soul for the King of Worms (global 33)
	{ "S0000021", {
		{ "level", 7 }, { "task", "S.06", 2 }, { "slay", "F.00", "S.15", 3 },
		{ "visit", 305 }, { "task", "S.04" }, { "goto", "L.00" }, { "defeat", "F.01" },
		{ "task", "S.08" }, { "visit", 305 }, { "ended", 1, true }, { "global", 33 },
	} },
	-- the missing prince's end, and Queen Akorithi's painting
	{ "S0000001", { { "task", "S.17", 3 }, { "ended" }, { "next", "S0000017" } } },
	{ "S0000017", {
		{ "started" }, { "task", "S.00", 15 }, { "visit", 380 }, { "task", "S.01" },
		{ "take", "I.01" }, { "visit", 380 }, { "ended", 1, true }, { "next", "S0000010" },
	} },
	-- level 8: the stronghold of the Blades, and freeing Medora (global 9)
	{ "S0000010", {
		{ "level", 8 }, { "task", "S.04", 10 }, { "meet", "agentuk" }, { "task", "S.02" },
		{ "take", "reward" }, { "meet", "agentuk" }, { "ended", 1, true },
	} },
	{ "S0000003", {
		{ "visit", 363 }, { "started" }, { "take", "I.00" }, { "visit", 363 }, { "ended", 1, true },
		{ "global", 9 }, { "next", "S0000018" },
	} },
	-- Elysana's robe (global 25): Elysana's +10 reaches Queen Barenziah
	-- (+5, half to the court's family), who must think 15 of the player
	-- before Helseth sends the player on to her
	{ "S0000006", {
		{ "level", 9 }, { "visit", 392 }, { "started" }, { "meet", "P.01" }, { "task", "S.03" },
		{ "visit", 392 }, { "ended", 1, true }, { "global", 25 },
	} },
	-- level 9: Helseth's end (before the robe's news closes it), then
	-- Barenziah's book (global 28)
	{ "S0000002", { { "task", "S.23", 3 }, { "ended" }, { "next", "S0000011" } } },
	{ "S0000011", {
		{ "started" }, { "task", "S.11", 11 }, { "visit", 391 }, { "task", "S.06" },
		{ "take", "I.01" }, { "visit", 391 }, { "ended", 1, true }, { "global", 28 },
	} },
	-- the Orcish treaty (global 29), then Elysana's betrayal
	{ "S0000020", {
		{ "started" }, { "visit", 366 }, { "task", "S.03" }, { "visit", 357 },
		{ "task", "S.05" }, { "take", "I.00" }, { "visit", 366 }, { "ended" },
		{ "global", 29 }, { "next", "S0000988" },
	} },
	{ "S0000988", { { "task", "S.03", 3 }, { "ended", 3 }, { "next", "S0000009" } } },
	{ "S0000009", {
		{ "started" }, { "task", "S.11", 15 }, { "visit", 392 }, { "task", "S.03" },
		{ "slay", "F.00", "S.07", 20 }, { "slay", "F.01", "S.08", 20 },
		{ "task", "S.09", 2 }, { "meet", "contact" }, { "task", "S.02" }, { "ended", 3, true },
	} },
	-- level 10: the dust of restful death, Lysandus' revelation and revenge
	{ "S0000018", {
		{ "level", 10 }, { "task", "S.07", 35 }, { "task", "S.00" }, { "visit", 357 },
		{ "task", "S.02" }, { "goto", "crypt" }, { "defeat", "F.00" }, { "take", "I.00" },
		{ "visit", 363 }, { "ended" }, { "next", "S0000022" },
	} },
	{ "S0000022", {
		{ "started" }, { "task", "S.00", 25 }, { "visit", 363 }, { "task", "S.02" },
		{ "goto", "L.00" }, { "activate-global", 43 }, { "ended" }, { "next", "S0000015" },
	} },
	{ "S0000015", {
		{ "started" }, { "goto", "L.01" }, { "defeat", "F.00" }, { "task", "S.08" },
		{ "global", 0 }, { "ended" }, { "next", "S0000008" },
	} },
	-- who gets the Totem: King Gothryd; then Nulfaga opens the way
	{ "S0000008", {
		{ "started" }, { "task", "S.00", 15 }, { "meet", "P.00" }, { "task", "S.02" },
		{ "take", "I.01" }, { "leave" }, { "task", "S.07" }, { "visit", 364 },
		{ "task", "S.41" }, { "visit", 303 }, { "ended" }, { "next", "S0000016" },
	} },
}

-- --- the walk ---

-- the steps of the opening, as cert-opening.lua without the creation
local function opening_steps()
	return {
		{ "in-the-hold", function()
			return lf.test.quest_task_seen("_BRISIEN", "S.05")
		end, 600 },
		{ "out-and-to-daggerfall", function()
			lf.player.approach(lf.world.nearest("static-door"))
			lf.test.assert_eq(lf.player.activate(), "exited", "out of Privateer's Hold")
			mq.travel_to(DAGGERFALL)
			return true
		end },
		{ "the-letter", (function()
			local skip = cert.skip_hours(24 * 15)
			return function()
				local uid = cert.uid("_BRISIEN")
				if lf.quest.has_item(uid, "I.00") then
					return true
				end
				if lf.test.quest_task_seen("_BRISIEN", "S.00") then
					local hour = lf.world.hour()
					if hour < 8 or hour >= 17 then
						lf.world.advance_to_hour(9)
					end
				else
					lf.test.assert(not skip(), "the letter's timer fires within fifteen days")
				end
				return false
			end
		end)(), 8000 },
		{ "meet-brisienna", function()
			local uid = cert.uid("_BRISIEN")
			lf.test.assert(lf.test.quest_meet(uid, "P.00"), "Brisienna met")
			return true
		end },
		{ "brisienna-spoke", function()
			return lf.test.quest_task_seen("_BRISIEN", "S.03") and lf.quest.global(31)
		end, 300 },
	}
end

-- the ending: S0000016 takes the player to the Mantellan Crux; finishing
-- it (global 36) brings them back and plays the ending
local function ending_steps()
	return {
		{ "S0000016-started", function()
			local uid = cert.uid("S0000016")
			return uid ~= nil
		end, 600 },
		{ "the-mantellan-crux", mq.book("S0000016", {
			{ "cross-crux", 36 }, { "task", "S.17" },
		}), 60000 },
		{ "the-ending", function()
			if lf.mainquest.ending() == "none" then
				return false
			end
			lf.log("ending", lf.mainquest.ending(), "completed", tostring(lf.mainquest.completed()))
			lf.test.assert_eq(lf.mainquest.ending(), "daggerfall", "King Gothryd's ending (Daggerfall)")
			return lf.mainquest.completed()
		end, 3000 },
	}
end

-- every step of the walk; @opts.save_at_boundaries, @opts.until (a
-- chapter index to stop after, default all) and @opts.ending (default
-- true: S0000016 after S0000008)
function mq.steps(opts)
	opts = opts or {}
	local steps = {}
	local function add(list)
		for _, s in ipairs(list) do
			steps[#steps + 1] = s
		end
	end
	add(opening_steps())
	if opts.save_at_boundaries then
		add({ { "save-after-the-opening", function()
			mq.save_and_load("cert-opening")
			return true
		end } })
	end
	for i, chapter in ipairs(mq.WALK) do
		if opts["until"] ~= nil and i > opts["until"] then
			break
		end
		add({ { chapter[1] .. "-" .. i, mq.book(chapter[1], chapter[2]), 200000 } })
		if opts.save_at_boundaries then
			add({ { "save-after-" .. i, function()
				mq.save_and_load("cert-" .. i .. "-" .. string.lower(chapter[1]))
				return true
			end } })
		end
	end
	if opts.ending ~= false and opts["until"] == nil then
		add(ending_steps())
	end
	return steps
end

return mq
