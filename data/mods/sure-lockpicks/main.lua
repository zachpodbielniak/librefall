-- sure-lockpicks/main.lua - the lock picking chance through formula-lockpick
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- formula-lockpick's "value" is the chance in percent (interior doors and
-- exterior doors alike); the handler raises it to the setting.

function on_lockpick(ev)
	local lowest = lf.mod.setting("chance")
	if ev:get("value") < lowest then
		ev:set("value", lowest)
	end
end

lf.on("formula-lockpick", "on_lockpick")
