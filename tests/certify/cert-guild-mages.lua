-- cert-guild-mages.lua - certification: the first quest of The Mages Guild
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-certify` (docs/testing/certification.org).  The
-- character, created as a Mage through the whole character creation
-- (the guild's rank 0 asks for its skills), leaves Privateer's Hold, travels to the city of
-- Daggerfall, opens the door of The Mages Guild at noon, joins
-- through the guild's service, asks a member for work, accepts the
-- quest offered and plays it to its end through the harness's actions
-- (go to its places, meet its people, kill its foes, take its items),
-- then checks the pay: the quest succeeded and the reputation rose.
-- Fights use debug.god-mode.

local cert = require("lib.cert")

cert.chargen({ class = "Mage", race = "breton", gender = "male" })
lf.config_set("debug.god-mode", true)
lf.test.quest_watch()

cert.run(cert.guild_steps({
	town = "Daggerfall", region = "Daggerfall",
	hall = "The Mages Guild",
	faction = "The Mages Guild",
	join = true,
}))
