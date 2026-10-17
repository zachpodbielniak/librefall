-- more-gold/main.lua - the gold of loot rolls through formula-gold
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- formula-gold's "value" is the gold one loot roll puts into a treasure
-- pile or a foe's body ("level" is the loot level it was rolled for).

function on_gold(ev)
	ev:set("value", math.floor(ev:get("value") * lf.mod.setting("multiplier") + 0.5))
end

lf.on("formula-gold", "on_gold")
