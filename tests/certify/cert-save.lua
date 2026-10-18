-- cert-save.lua - certification: saving and loading at every stage boundary
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-certify` (docs/testing/certification.org).  The
-- main quest walk of cert-mainquest.lua (tests/certify/lib/mainquest.lua)
-- with a save and a load at every stage boundary: after the opening and
-- after each story quest the game is saved into its own slot and loaded
-- at once, and the quests (every run and its status), the 64 global
-- quest variables, the journal, the gold, the inventory's size and
-- where the player is must be what they were.  The walk's own blockers
-- are cert-mainquest.lua's to report: here only a save that loses state
-- fails the run.  Fights use debug.god-mode.  The Crux's lever search
-- (lib/crux.lua) is cert-mainquest.lua's: here it would replay the same
-- orders to the same result.

local cert = require("lib.cert")
local mq = require("lib.mainquest")
local crux = require("lib.crux")

lf.config_set("debug.god-mode", true)
lf.test.quest_watch()
cert.blockers_fatal = false
crux.lever_search = false

cert.run(mq.steps({ save_at_boundaries = true }))
