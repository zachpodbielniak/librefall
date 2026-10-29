-- m24-agent-dead.lua - the agent's goals fail "dead" at once when the player is dead (M24, v0.25.2)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` against the user's data (tests/play/README.org).
-- Two brain runs (r71) stood in Daggerfall's streets taking no input:
-- loaded without god mode, a wraith beside the player killed it within
-- three seconds, and a dead player's motor takes no input
-- (lf_session_is_player_dead()), so every walk ended "stuck" or "timed
-- out" with the player unmoved.  The agent now fails its goals "dead" at
-- once (docs/mods/agent.org, "The goals").
--
-- 1. The player is killed (lf.entity.kill on the player).
-- 2. lf.agent.go_to() and lf.agent.exit() return false with "dead", in
--    well under a second of game time.
-- Quits 0 when both did.

lf.config_set("debug.god-mode", false)

lf.spawn(function()
	lf.wait(1)
	lf.entity.kill(lf.entity.player())
	lf.wait(0.5)
	lf.test.assert(lf.player.dead(), "the player is dead")
	local started = lf.test.ticks()
	lf.agent.set_timeout(60)
	local ok = lf.agent.go_to(lf.player.x() + 5.0, lf.player.y(), lf.player.z(), 0.5)
	lf.log(string.format("agent-dead: go_to %s %s after %d ticks", tostring(ok), tostring((lf.agent.message())),
	                     lf.test.ticks() - started))
	lf.test.assert(not ok, "a dead player's walk fails")
	lf.test.assert_eq(lf.agent.message(), "dead", "the walk fails \"dead\"")
	lf.test.assert(lf.test.ticks() - started < 30, "at once, not after a timeout")
	ok = lf.agent.exit()
	lf.test.assert(not ok and lf.agent.message() == "dead", "the exit fails \"dead\" too")
	lf.test.quit(0)
end)
