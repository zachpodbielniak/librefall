-- no-fall-damage/main.lua - fall damage through formula-fall-damage
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- formula-fall-damage's "value" is the damage of a landing
-- ("fall-distance" how far the player fell); it becomes the damage
-- player-landed reports and the player takes.

function on_fall_damage(ev)
	ev:set("value", math.floor(ev:get("value") * lf.mod.setting("fraction")))
end

lf.on("formula-fall-damage", "on_fall_damage")
