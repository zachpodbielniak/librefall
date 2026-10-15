-- example-lua/main.lua - logs location changes through the lf.* API
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Handlers are named by string: lf.on(hook, "function_name", priority).
-- Lua handlers receive an event object; ev:get(field) reads a field.

lf.log("example-lua loaded on librefall " .. lf.version())

-- event fields are documented per hook in docs/hooks/reference.org
function on_location_enter(ev)
	lf.log("entered " .. tostring(ev:get("location-name")) ..
	       " in " .. tostring(ev:get("region-name")))
end

function on_dungeon_enter(ev)
	lf.log("descending into " .. tostring(ev:get("location-name")))
end

lf.on("location-enter", "on_location_enter")
lf.on("dungeon-enter", "on_dungeon_enter")
