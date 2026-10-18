-- foes.steps.lua - the perf scene of a crowded fight: 40 foes on the
-- player in Privateer's Hold (the M12 exit check, "60 FPS with 40 foes")
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- God mode keeps the player standing while 40 foes (orcs, every fifth an
-- archer, every seventh a rat) close in from a ring of 3 .. 9 m; the
-- view is held on them.  The AI options come from the command line, so
-- one scene measures both the classic AI and the enhanced one:
--
--   tests/perf/run-perf.sh foes
--   tests/perf/run-perf.sh foes --set enhancements.enhanced-combat-ai=true \
--       --set ai.tactics=true --set ai.prop-cover=true --set combat.telegraphs=true \
--       --set combat.poise=true --set ai.navigation=navmesh
lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
local HOLD = tonumber(os.getenv("PERF_HOLD") or "600")
local FOES = 40
local function indungeon() return lf.world.space() == "dungeon" end

-- the quick start's message boxes (the tutorial question, the quests'
-- letters) hold the simulation: closed every drawn frame, so the foes
-- fight the whole time measured
function perf_dismiss(event)
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end
lf.on("draw-hud", "perf_dismiss")

-- the ring of foes around the player; a spot inside a wall is pushed
-- out by the capsule, a failed spawn is logged and skipped
local function spawn_ring()
	-- no orc is talked down (the quick-start character speaks Orcish):
	-- all 40 fight
	pcall(lf.test.set_skill, "orcish", 0)
	local x = lf.player.x()
	local y = lf.player.y()
	local z = lf.player.z()
	local spawned = 0
	for i = 0, FOES - 1 do
		local angle = i * 2 * math.pi / FOES
		local radius = 3 + (i % 4) * 2
		local id = 7
		if i % 5 == 0 then id = 141 elseif i % 7 == 0 then id = 0 end
		local ok = pcall(lf.entity.spawn, id, x + math.sin(angle) * radius, y, z + math.cos(angle) * radius)
		if ok then spawned = spawned + 1 end
	end
	lf.log("PERF foes spawned", spawned, "entities", lf.entity.count(), "windows", tostring(lf.ui.any_open()),
	       "tactics", tostring(lf.config_get("ai.tactics")), "navigator", lf.nav.kind())
end

steps = {
	{ name = "f0-setup", shot = false, wait = 60, after = indungeon },
	{ name = "f0-spawn", shot = false, wait = 120, act = spawn_ring },
	{ name = "f1-foes", wait = HOLD, act = function() lf.log("PERF scene", "foes-40", "windows", tostring(lf.ui.any_open())) end },
	{ name = "f2-foes-back", wait = HOLD, act = function()
		lf.player.look(lf.player.yaw() + 180, 0)
		lf.log("PERF scene", "foes-40-back", "entities", lf.entity.count())
	  end },
}
