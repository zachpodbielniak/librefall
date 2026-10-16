-- cert-mainquest.lua - certification: the main quest, S0000001 .. S0000022
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-certify` (docs/testing/certification.org).  The
-- quick-start character plays the opening (Lady Brisienna's letter and
-- the meeting), practises to level 3, then walks every story quest in
-- story order (tests/certify/lib/mainquest.lua): each root stage starts
-- when the player speaks to its royal at court, the others when the
-- stage before starts them; each is played through the harness's
-- actions (places, people, foes, items; people of the royal courts are
-- visited at court), must succeed and must start the stages that follow.
-- Travel may be teleport-assisted and time skipped; no quest task is set
-- by hand.  A stage that cannot pass is a blocker: logged with the run's
-- description, the stage is ended and the following ones started by
-- name so the rest is still tried, and the run fails with status 2.
-- Fights use debug.god-mode.

local cert = require("lib.cert")
local mq = require("lib.mainquest")

lf.config_set("debug.god-mode", true)
lf.test.quest_watch()

cert.run(mq.steps({}))
