-- m24-quest-load-site.lua - a placed quest item keeps its site's name across a load (M24, v0.25.3)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org).
-- Queen Aubk-i's chapter (S0000013) places her parchment in a dungeon.
-- A placement restored from a save carries the site's numbers only, and
-- the objective lost its "at ..." (the brain's walk to "?" failed until
-- the chapter's clock ran out).  The names now come from the quest's own
-- binding of the same pixel.
--
-- 1. A new game (seed 1); S0000013 started and its parchment placed (S.05).
-- 2. Saved and loaded.
-- 3. The objective still names the dungeon.
-- Quits 0 when it does.

lf.config_set("debug.god-mode", true)
lf.config_set("quests.guidance", "exact")

lf.spawn(function()
	lf.wait(1)
	local uid = lf.quest.start("S0000013")
	lf.test.assert(uid ~= nil and uid > 0, "S0000013 started")
	lf.wait(0.5)
	lf.quest.set_task(uid, "S.05", true)
	lf.wait(2)
	local before = tostring((lf.guidance.objectives(uid)))
	lf.log("quest-load-site: before " .. before)
	lf.test.assert(string.find(before, "Find Parchment at ", 1, true) ~= nil, "the parchment's site named")
	lf.test.assert(lf.save.save("m24-load-site"), "saved")
	lf.wait(1)
	lf.test.assert(lf.save.load("m24-load-site"), "loaded")
	lf.wait(3)
	local again = tonumber(string.match(tostring((lf.quest.list())), "(%d+):S0000013"))
	lf.test.assert(again ~= nil, "S0000013 still running")
	local after = tostring((lf.guidance.objectives(again)))
	lf.log("quest-load-site: after " .. after)
	lf.test.assert_eq(after, before, "the objective as it was")
	lf.test.quit(0)
end)
