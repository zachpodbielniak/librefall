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
--   experience       practice until the player is level 3: S0000999 lets
--                    the royal families give the story's first quests
--                    from that level on
--   the stages       every story quest S0000001 .. S0000022 in story
--                    order (STAGES below): a root stage starts when the
--                    player speaks to its royal at court (S0000999's
--                    "when NPC is available"), the others when an
--                    earlier stage starts them; each is played through
--                    the harness (cert.solve(), people of the royal
--                    courts visited at court) and must end successfully
--                    and start the stages that follow it
--
-- A stage that does not start, stalls or fails is a blocker: the walk
-- logs it with the run's description, ends the run (lf.quest.stop) and
-- starts the stages that follow by name (explicit shortcuts, so every
-- later stage is still tried); the run then fails (cert.run quits 2).
-- opts.save_at_boundaries: at every stage boundary the game is saved,
-- loaded and compared (cert-save.lua).

local cert = require("lib.cert")

local mq = {}

-- the courts: an individual's faction -> the location whose dungeon (the
-- palace or castle) they stand in, and its region
mq.COURTS = {
	[382] = { "Sentinel", "Sentinel" },     -- Prince Lhotun
	[380] = { "Sentinel", "Sentinel" },     -- Queen Akorithi
	[381] = { "Sentinel", "Sentinel" },     -- Prince Greklith
	[383] = { "Sentinel", "Sentinel" },     -- Lord Vhosek
	[390] = { "Wayrest", "Wayrest" },       -- King Eadwyre
	[391] = { "Wayrest", "Wayrest" },       -- Queen Barenziah
	[392] = { "Wayrest", "Wayrest" },       -- Princess Elysana
	[393] = { "Wayrest", "Wayrest" },       -- Prince Helseth
	[394] = { "Wayrest", "Wayrest" },       -- Princess Morgiah
	[364] = { "Daggerfall", "Daggerfall" }, -- King Gothryd
	[365] = { "Daggerfall", "Daggerfall" }, -- Queen Aubk-i
	[366] = { "Daggerfall", "Daggerfall" }, -- Mynisera
	[500] = { "Daggerfall", "Daggerfall" }, -- Cyndassa
	[357] = { "Orsinium", "Orsinium Area" }, -- Gortwog
}

-- the story in order: quest, the royal (faction) whose word starts a
-- root stage, the stages it starts when it succeeds (its "start quest"
-- actions)
mq.STAGES = {
	{ quest = "S0000001", royal = 382, next = { "S0000017" } },
	{ quest = "S0000017", next = { "S0000010" } },
	{ quest = "S0000010" },
	{ quest = "S0000002", royal = 393, next = { "S0000011" } },
	{ quest = "S0000011" },
	{ quest = "S0000003", royal = 363, next = { "S0000018" } },
	{ quest = "S0000018", next = { "S0000022" } },
	{ quest = "S0000004", royal = 394, next = { "S0000021" } },
	{ quest = "S0000021" },
	{ quest = "S0000005", royal = 365, next = { "S0000013" } },
	{ quest = "S0000013" },
	{ quest = "S0000006", royal = 392 },
	{ quest = "S0000007", royal = 500, next = { "S0000012" } },
	{ quest = "S0000012", next = { "S0000020" } },
	{ quest = "S0000020", next = { "S0000009" } },
	{ quest = "S0000009" },
	{ quest = "S0000022", next = { "S0000015" } },
	{ quest = "S0000015", next = { "S0000008" } },
	{ quest = "S0000008", next = { "S0000016" } },
	{ quest = "S0000016" },
}

-- travels to a location by the travel map (on foot, camping); when the
-- travel map refuses (gold, enemies) the player is carried there and the
-- trip's hours pass (teleport-assisted travel)
function mq.travel_to(name, region)
	if lf.world.space() ~= "exterior" then
		lf.world.exit()
	end
	if lf.world.location() == name then
		return
	end
	local ok, err = pcall(lf.travel.go_to, name, region)
	if not ok then
		lf.log("travel to", name, "refused:", tostring(err), "- carried there")
		lf.world.teleport_to(name, region)
		lf.world.advance_to_hour((math.floor(lf.world.hour()) + 12) % 24)
	end
end

-- goes to court and speaks to the individual of faction @faction (a
-- click in talk mode on their person at court): true when clicked
function mq.visit(faction)
	local court = mq.COURTS[faction]
	if court == nil then
		return false, "no court known for faction " .. faction
	end
	mq.travel_to(court[1], court[2])
	lf.world.enter_dungeon(court[1], court[2])
	local id = cert.find_npc(function(n) return lf.npc.faction(n) == faction end)
	if id == nil then
		return false, "nobody of faction " .. faction .. " at court in " .. court[1]
	end
	lf.npc.face(id)
	return lf.npc.click(id), nil
end

-- the factions of the individuals a run waits for (persons that live at
-- home: the quest never placed them)
local function individuals_of(uid)
	local out = {}
	for _, r in ipairs(cert.resources(uid)) do
		local faction = tonumber(string.match(r.state, "faction (%d+)"))
		if r.kind == "person" and faction ~= nil and mq.COURTS[faction] ~= nil and
		   not string.find(r.state, "^placed at") then
			out[#out + 1] = { symbol = r.symbol, faction = faction }
		end
	end
	return out
end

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

-- saves, loads and compares (a stage boundary of cert-save.lua)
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

-- the steps of the opening, as cert-opening.lua without the creation
local function opening_steps(state)
	return {
		{ "in-the-hold", function()
			return lf.test.quest_task_seen("_BRISIEN", "S.05")
		end, 600 },
		{ "out-and-to-daggerfall", function()
			lf.player.approach(lf.world.nearest("static-door"))
			lf.test.assert_eq(lf.player.activate(), "exited", "out of Privateer's Hold")
			mq.travel_to("Daggerfall", "Daggerfall")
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

-- practice: the player's class skills are used until level @level
local function level_steps(level)
	return {
		{ "practice-to-level-" .. level, function()
			if lf.progression.level() >= level then
				lf.log("level", lf.progression.level())
				return true
			end
			-- a day of practice of every skill (DFU TallySkill per use),
			-- then the skill check of a rest
			for _, skill in ipairs(cert.SKILLS) do
				lf.progression.tally(skill, 200)
			end
			lf.progression.check_skills()
			while lf.progression.bonus_points() > 0 do
				lf.progression.spend("endurance", math.min(lf.progression.bonus_points(),
				                     100 - lf.entity.attribute("endurance")))
				if lf.entity.attribute("endurance") >= 100 then
					lf.progression.spend("strength", lf.progression.bonus_points())
				end
			end
			lf.world.advance_to_hour((math.floor(lf.world.hour()) + 12) % 24)
			return false
		end, 600 },
	}
end

-- one stage: start (the royal, else an earlier stage), play, check
local function stage_steps(stage, opts)
	local uid = nil
	local solver = nil
	local visits = {}
	local function shortcut_next()
		for _, name in ipairs(stage.next or {}) do
			if cert.status(name) == nil then
				-- explicit shortcut: the stage that should have started it
				-- did not finish
				lf.log("starting", name, "by name (shortcut)")
				lf.quest.start(name)
			end
		end
	end
	return {
		{ stage.quest .. "-starts", (function()
			local asked = false
			local waited = 0
			return function()
				local u, status = cert.uid(stage.quest)
				if u ~= nil and status == "active" then
					uid = u
					lf.log("stage", stage.quest, "runs, uid", uid)
					lf.log("journal:", lf.quest.log())
					return true
				end
				if stage.royal ~= nil and not asked then
					asked = true
					local ok, err = pcall(mq.visit, stage.royal)
					lf.log("spoke to the royal", stage.royal, tostring(ok), tostring(err))
					return false
				end
				waited = waited + 1
				if waited < 60 then
					return false
				end
				cert.blocker(stage.quest .. " did not start (" ..
				             (stage.royal ~= nil and ("speaking to faction " .. stage.royal ..
				              " at court with S0000999 running")
				              or "the earlier stage did not start it") .. ")")
				-- explicit shortcut: start the stage to try the rest
				lf.quest.start(stage.quest)
				return false
			end
		end)(), 3000 },
		{ stage.quest .. "-plays", function()
			if lf.quest.status(uid) ~= "active" then
				return true
			end
			-- the royal courts' people are visited at court
			for _, ind in ipairs(individuals_of(uid)) do
				if not visits[ind.symbol] then
					visits[ind.symbol] = true
					local ok, err = pcall(mq.visit, ind.faction)
					lf.log("visited", ind.symbol, "of faction", ind.faction, tostring(ok), tostring(err))
					return false
				end
			end
			if solver == nil then
				solver = cert.solve(uid, 30, 16, true)
			end
			local done = solver()
			if done == "stalled" then
				cert.blocker(stage.quest .. " stalled: nothing the player can do moves it on " ..
				             "(see the description and the solver's log above)")
				-- explicit shortcut: end the stage and start what follows
				lf.quest.stop(uid)
				shortcut_next()
				return true
			end
			return done == true
		end, 120000 },
		{ stage.quest .. "-ended", function()
			if lf.quest.status(uid) == "active" then
				return false
			end
			if lf.quest.success(uid) then
				lf.log("stage", stage.quest, "succeeded")
				for _, name in ipairs(stage.next or {}) do
					if cert.status(name) == nil then
						cert.blocker(stage.quest .. " succeeded but did not start " .. name)
						shortcut_next()
						break
					end
				end
			elseif cert.blockers[#cert.blockers] == nil or
			       not string.find(cert.blockers[#cert.blockers], stage.quest, 1, true) then
				cert.blocker(stage.quest .. " ended without success")
				shortcut_next()
			end
			if opts.save_at_boundaries then
				mq.save_and_load("cert-" .. string.lower(stage.quest))
			end
			return true
		end, 600 },
	}
end

-- every step of the walk; @opts.save_at_boundaries, @opts.stages (a
-- subset of mq.STAGES, default all)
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
	add(level_steps(3))
	for _, stage in ipairs(opts.stages or mq.STAGES) do
		add(stage_steps(stage, opts))
	end
	return steps
end

return mq
