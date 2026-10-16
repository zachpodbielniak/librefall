-- cert-guild-fighters.lua - certification: the Fighters Guild's first quest
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-certify` (docs/testing/certification.org).  The
-- quick-start character leaves Privateer's Hold, travels to the city of
-- Daggerfall, opens the door of the Fighters Guild's hall at noon, joins
-- through the guild's service, asks a member for work, accepts the
-- quest offered and plays it to its end through the harness's actions
-- (go to its places, meet its people, kill its foes, take its items),
-- then checks the pay: the quest succeeded and the guild's reputation
-- rose.  Fights use debug.god-mode.

local cert = require("lib.cert")

lf.config_set("debug.god-mode", true)
lf.test.quest_watch()

cert.run(cert.guild_steps({
	town = "Daggerfall", region = "Daggerfall",
	hall = "The Fighters Guild",
	faction = "The Fighters Guild",
	join = true,
}))
