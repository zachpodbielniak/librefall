-- m8-macros.lua - action bars and macro loops in the real opening (M8, U8.3)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org),
-- headless with --fixed-dt 0.0166.  In Privateer's Hold, with the action
-- bars on:
--
-- 1. a macro loop is written and put on the first bar's first button;
--    its key starts it: the loop runs round after round (each round a
--    /count command this script registered, then lf.wait(2) in game
--    time) while the button shows it as on;
-- 2. the same key stops it: its grace frame ends the loop cleanly
--    (macro-finished: cancelled);
-- 3. a busy macro (`while true do end`) runs for 120 frames: every frame
--    the session ticks on (this script's post-update runs), the
--    scheduler's instructions stay within macros.instruction-budget, each
--    frame runs until that or the time budget is reached (a loaded machine
--    may hit the time budget first; its wall time has room for that),
--    and the loop makes progress every frame; /stop ends it;
-- 4. a task of this script itself (lf.spawn, lf.wait) ran alongside and
--    is cancelled with lf.cancel.  Quits 0.

local here = string.match(debug.getinfo(1, "S").source, "^@(.*)/[^/]*$") or "tests/play"
package.path = here .. "/../certify/?.lua;" .. package.path
local cert = require("lib.cert")

local BUDGET = 100000
lf.config_set("ui.action-bars", true)
lf.config_set("macros.instruction-budget", BUDGET)
lf.config_set("macros.frame-budget-ms", 4.0)

-- the loop's rounds arrive through a slash command of this script
counted = 0
function on_count(arg)
	counted = counted + 1
end
lf.test.assert(lf.slash.register("count", "on_count", "counts the loop's rounds"), "/count registered")

-- macro-finished, per macro name
finished = {}
function on_finished(event)
	finished[event:get("name")] = event:get("state")
end
lf.on("macro-finished", "on_finished")

-- a task of this script: lf.wait in any script, not only macros
own_rounds = 0
own_task = lf.spawn(function()
	while not lf.cancelled() do
		own_rounds = own_rounds + 1
		lf.wait(1)
	end
	own_done = true
end, "own")

local loop_id, spin_id = nil, nil
local loop_started, spin_frames, last_spin_frame = nil, 0, nil
local worst_us, worst_instructions = 0, 0

-- "key=value,key=value" into a table of numbers
local function stats()
	local t = {}
	for k, v in string.gmatch(lf.macro.stats(), "([%w_]+)=(%d+)") do
		t[k] = tonumber(v)
	end
	return t
end

cert.run({
	-- 1. the loop on the first button
	{ "macros", function()
		loop_id = lf.macro.create("Loop",
			"#showtooltip\n" ..
			"/say The loop begins.\n" ..
			"/run while not lf.cancelled() do\n" ..
			"  lf.slash.run('/count round')\n" ..
			"  lf.wait(2)\n" ..
			"end\n" ..
			"/say never reached when stopped\n", "spell:4")
		spin_id = lf.macro.create("Spin", "/run local n = 0\nwhile true do n = n + 1 end")
		lf.test.assert(lf.actionbar.place(1, 1, "macro", loop_id), "the loop is on bar 1, button 1")
		lf.test.assert_eq(lf.actionbar.get(1, 1), "macro:" .. loop_id, "the button holds the macro")
		lf.test.assert_eq(lf.actionbar.describe(1, 1), "Loop", "the button's label")
		lf.test.assert_eq(lf.actionbar.keys("action-bar-1-1"), "1", "the first button's key")
		lf.log("macros: " .. lf.macro.list() .. " runtimes " .. lf.macro.runtimes())
		return true
	end, 10 },

	{ "loop-starts", function()
		lf.test.assert(lf.actionbar.press("action-bar-1-1"), "the bars take their key")
		loop_started = lf.test.ticks()
		return true
	end, 10 },

	{ "loop-runs", function()
		lf.test.assert(lf.macro.running(loop_id), "the loop runs")
		if counted >= 5 then
			lf.test.assert(string.find(lf.actionbar.state(1, 1), "active=1", 1, true) ~= nil,
			               "the button shows the running macro as on")
			-- five rounds of lf.wait(2): about 8 seconds of game time at 60 Hz
			local ticks = lf.test.ticks() - loop_started
			lf.log("loop: 5 rounds in " .. ticks .. " ticks")
			lf.test.assert(ticks >= 4 * 2 * 59 and ticks <= 5 * 2 * 61 + 10, "lf.wait(2) follows game time")
			return true
		end
		return false
	end, 1200 },

	-- 2. its own key stops it (any key would)
	{ "loop-stops", function()
		lf.test.assert(lf.actionbar.press("action-bar-1-1"), "the key again")
		return true
	end, 10 },

	{ "loop-stopped", function()
		if finished["Loop"] == nil then
			return false
		end
		lf.test.assert_eq(finished["Loop"], "cancelled", "the loop ended as stopped")
		lf.test.assert(not lf.macro.running(loop_id), "the loop is over")
		lf.test.assert(string.find(lf.actionbar.state(1, 1), "active=0", 1, true) ~= nil,
		               "the button is off again")
		lf.log("loop: " .. counted .. " rounds")
		return true
	end, 120 },

	-- 3. a busy loop holds the budget, never the frame
	{ "spin-starts", function()
		lf.macro.reset_stats()
		lf.test.assert(lf.macro.run(spin_id) > 0, "the busy macro starts")
		return true
	end, 10 },

	{ "spin-runs", function()
		local s = stats()
		if not lf.macro.running(spin_id) then
			return false
		end
		spin_frames = spin_frames + 1
		-- a new scheduler frame every tick: the busy loop gave each one back
		if last_spin_frame ~= nil then
			lf.test.assert_eq(s.frame, last_spin_frame + 1, "the scheduler stepped once a tick")
		end
		last_spin_frame = s.frame
		if spin_frames > 2 then
			lf.test.assert(s.instructions <= BUDGET, "a frame's instructions stay within the budget")
			-- progress every frame; how far it gets before the time budget
			-- (4 ms) cuts it short depends on the machine's load, so only a
			-- run of the whole budget is required when there is time for it
			lf.test.assert(s.instructions > 0, "the loop ran this frame")
			lf.test.assert(s.instructions >= BUDGET / 2 or s.time_us >= s.budget_us,
			               "the loop ran until the instruction or the time budget")
			-- wall time: the budget plus what a loaded machine's scheduler
			-- may add to one frame (the instruction budget is the hard limit)
			lf.test.assert(s.time_us <= s.budget_us * 3 + 250000, "a frame's time stays near its budget")
			worst_us = math.max(worst_us, s.time_us)
			worst_instructions = math.max(worst_instructions, s.instructions)
		end
		if spin_frames >= 120 then
			lf.log("spin: 120 frames, worst " .. worst_instructions .. " instructions, " ..
			       worst_us .. " us (budget " .. s.budget_instructions .. ", " .. s.budget_us .. " us)")
			lf.test.assert(stats().max_instructions <= BUDGET, "no frame ran past the budget")
			lf.test.assert(lf.macro.execute("/stop"), "/stop")
			return true
		end
		return false
	end, 400 },

	{ "spin-stopped", function()
		if finished["Spin"] == nil then
			return false
		end
		lf.test.assert_eq(finished["Spin"], "cancelled", "/stop ended the busy macro")
		lf.test.assert_eq(lf.macro.running(), 0, "no macro runs")
		return true
	end, 120 },

	-- 4. this script's own task ran all along
	{ "own-task", function()
		lf.log("own task: " .. own_rounds .. " rounds")
		lf.test.assert(own_rounds >= 10, "the script's own task waited a second a round")
		lf.test.assert(lf.cancel(own_task), "lf.cancel")
		return true
	end, 10 },

	{ "own-task-ends", function()
		return own_done == true
	end, 120 }
})
