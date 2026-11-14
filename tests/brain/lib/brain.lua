-- brain.lua - shared driver of the brain's scenarios (tests/brain)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Loaded with `local brain = require("lib.brain")`.  Not a scenario
-- itself: `make test-brain-certify` only runs tests/brain/*.lua.
--
-- A scenario is a certification (tests/certify) played by the brain
-- instead of a script: the scenario names a goal, the brain plays it
-- from a new game, and when the brain says it is done the scenario
-- checks the same end states the certification checks.  Nothing is
-- played by the scenario: the harness's actions (lf.test.quest_goto,
-- quest_meet, quest_defeat, quest_take) refuse while the brain plays,
-- and the scenario never sets a task.  The recorder (lf.test.quest_*
-- watchers) only watches.
--
--   brain.run(goal, opts)   plays @goal; opts:
--     god_mode   true (default) as the certification: fights never end the run
--     before()   called once the brain started (and created its character):
--                gold for a priced service, a standing to compare with
--     check()    called when the brain is done: lf.test assertions
--     limit      ticks the play may take (default 20000000)
--     start      a save slot to start from ("story-start": the story
--                scenarios, from the middle of the main quest, a game
--                the brain itself played that far); a new game without it
--     faction    the goal's guild: its standing is noted when the brain
--                takes the work (brain.work_reputation, guild_check())
--
-- Exit status: 0 the goal reached and the checks passed, 1 a failed
-- check or the brain failed or stalled, 77 no model to ask (a build
-- without AI and no brain.replay journal: skipped).

local brain = {}

function brain.run(goal, opts)
	opts = opts or {}
	local limit = opts.limit or 20000000
	local replay = lf.config_get("brain.replay")
	if not lf.brain.built_in() and (replay == nil or replay == "") then
		lf.log("brain: built without decision models and no brain.replay: skipped")
		lf.test.quit(77)
		return
	end
	lf.config_set("debug.god-mode", opts.god_mode ~= false)
	lf.test.quest_watch()
	if opts.start ~= nil and lf.save.exists(opts.start) then
		-- the world first, then the save over it, then the play
		lf.spawn(function()
			lf.wait(1)
			local ok, err = pcall(lf.save.load, opts.start)
			if not ok then
				lf.log("brain: the start save " .. opts.start .. " did not load: " .. tostring(err))
				lf.test.quit(1)
				return
			end
			lf.wait(1)
			lf.log("brain: started from the save " .. opts.start .. " (level " .. tostring(lf.progression.level()) .. ")")
			brain.play(goal, opts, limit)
		end)
		return
	end
	brain.play(goal, opts, limit)
end

-- the play itself, once the game is there (brain.run)
function brain.play(goal, opts, limit)
	local started = lf.test.ticks()
	lf.log("brain: goal " .. goal)
	lf.brain.start(goal)
	-- after the start: the brain may have created the character
	if opts.before ~= nil then
		opts.before()
	end

	function brain_scenario_tick()
		local state = lf.brain.state()
		-- the standing when the brain takes the goal's work, as
		-- cert.guild_steps() takes it at the offer accepted
		if opts.faction ~= nil and brain.work_reputation == nil and lf.brain.quest() ~= nil then
			brain.work_reputation = lf.society.reputation(lf.society.faction(opts.faction))
			lf.log("brain: " .. opts.faction .. "'s standing at the work: " .. brain.work_reputation)
		end
		if state == "playing" then
			if lf.test.ticks() - started > limit then
				lf.log("brain: still playing after " .. limit .. " ticks, at " .. lf.brain.stage())
				lf.log(lf.brain.status())
				lf.brain.stop()
				lf.test.quit(1)
			end
			return
		end
		lf.log("brain: " .. state .. ": " .. tostring(lf.brain.message()))
		lf.log(lf.brain.status())
		lf.log("journal: " .. lf.quest.log())
		lf.log("recorder:\n" .. lf.test.quest_log())
		if state ~= "done" then
			lf.test.quit(1)
			return
		end
		if opts.check ~= nil then
			local ok, err = pcall(opts.check)
			if not ok then
				lf.log("brain: the check failed: " .. tostring(err))
				lf.test.quit(1)
				return
			end
		end
		lf.log("brain: '" .. goal .. "' reached in " .. (lf.test.ticks() - started) .. " ticks, " ..
		       lf.brain.decisions() .. " decisions, " .. lf.brain.questions() .. " questions")
		lf.test.quit(0)
	end
	lf.on("post-update", "brain_scenario_tick")
end

-- the guild's checks, as cert.guild_steps()'s "paid" step: the run the
-- brain took succeeded and the guild's standing rose since the brain
-- took the work (brain.run's opts.faction; @reputation_before, the
-- standing at the start, without it); still a member
function brain.guild_check(faction_name, reputation_before)
	return function()
		local faction = lf.society.faction(faction_name)
		local uid = lf.brain.quest()
		lf.test.assert(uid ~= nil, "the brain took work from " .. faction_name)
		lf.test.assert(lf.quest.success(uid), "the guild's quest succeeded")
		lf.test.assert(lf.society.is_member(faction), "a member of " .. faction_name)
		local base = brain.work_reputation or reputation_before()
		lf.log("brain: " .. faction_name .. "'s standing " .. base .. " -> " .. lf.society.reputation(faction))
		lf.test.assert(lf.society.reputation(faction) > base, "the guild's reputation rose")
	end
end

return brain
