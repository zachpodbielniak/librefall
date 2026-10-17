-- loose-encumbrance/main.lua - the carry weight through formula-encumbrance
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- formula-encumbrance's "value" is the weight the player carries without
-- being slowed ("strength" the Strength it was computed from).

function on_encumbrance(ev)
	ev:set("value", math.floor(ev:get("value") * lf.mod.setting("multiplier")))
end

lf.on("formula-encumbrance", "on_encumbrance")
