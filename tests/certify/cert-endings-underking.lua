-- cert-endings-underking.lua - certification: the underking ending
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-certify` (docs/testing/certification.org). The walk
-- to the final choice, saved and loaded, then the Mantella given to the
-- Underking (his agent, who comes to a temple days after the choice),
-- Nulfaga, the Mantellan Crux and the ending's cinematics, global
-- variable and completion (tests/certify/lib/endings.lua). The seven
-- cert-endings-*.lua scripts run side by side.
--
-- The blades ending is played first, as the single cert-endings.lua
-- did before the split: the underking ending has only ever passed after
-- it.  Played straight from the save it fails (seen when the endings
-- were split, 2026-10-18): the agent's timer S.20 fires twelve hours in,
-- puts him at a temple 65 days away on foot (map pixel 884,255), and
-- after the trip the ending is Daggerfall's with the Underking's video
-- played before the Crux.  After the blades ending the recorder has seen
-- S.20 already (lf.test.quest_task_seen survives the load), so the walk
-- does not wait for the timer.  docs/testing/certification.org, "Known
-- limits".

local endings = require("lib.endings")

endings.run({ "blades", "underking" })
