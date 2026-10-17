-- faster-walking/main.lua - the player's speed through formula-move-speed
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- formula-move-speed carries the motor's speed of this step in "value"
-- (engine units a second) and how the player moves (running, sneaking,
-- crouched, swimming); the handler scales it by the mod's setting.

function on_move_speed(ev)
	if ev:get("swimming") and not lf.mod.setting("swimming") then
		return
	end
	ev:set("value", ev:get("value") * lf.mod.setting("multiplier"))
end

lf.on("formula-move-speed", "on_move_speed")
