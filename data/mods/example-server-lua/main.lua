-- example-server-lua/main.lua - a server-side mod for librefall-server
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Runs inside librefall-server (lf.server.is_server() is true there).
-- Shows every kind of server mod hook:
--
--   a rule     formula-gold: every loot roll of a player online gets
--              twice the gold (the game asks the realm for the value)
--   an event   server-player-joined: a greeting, and a visit counted
--   a filter   server-chat: a word replaced, shouting blocked
--   a command  /roll [sides] for players
--   a console  `visits` on the server console
--   a tick     every 20 seconds a line to everyone (if anyone is there)
--   state      the visit count, kept in the server store (version 2;
--              version 1 kept a bare number)

-- --- the rule ---------------------------------------------------------
function double_gold(ev)
	ev:set("value", ev:get("value") * 2)
end
lf.on("formula-gold", "double_gold")

-- --- the state --------------------------------------------------------
lf.server.state_version(2)

-- version 1 was "12", version 2 is "visits=12"
function state_1_to_2(text)
	return "visits=" .. text
end
lf.server.state_step(1, "state_1_to_2")

local visits = tonumber(string.match(lf.server.state_get() or "", "visits=(%d+)")) or 0

-- --- the event --------------------------------------------------------
function greet(ev)
	visits = visits + 1
	lf.server.state_set("visits=" .. visits)
	lf.server.notify(ev:get("account"), "Welcome to " .. lf.server.realm() .. ", visitor number " .. visits .. ".")
end
lf.on("server-player-joined", "greet")

-- --- the filter -------------------------------------------------------
function filter_chat(ev)
	local text = ev:get("text")
	if string.len(text) > 8 and text == string.upper(text) then
		ev:set("blocked", true)
		ev:set("reason", "no shouting on this realm")
		return
	end
	ev:set("text", (string.gsub(text, "[Ff]rack", "****")))
end
lf.on("server-chat", "filter_chat")

-- --- the command ------------------------------------------------------
function roll(account, argument)
	local sides = tonumber(argument) or 6
	if sides < 2 or sides > 1000 then
		error("roll: 2 to 1000 sides")
	end
	return account .. " rolls " .. math.random(1, math.floor(sides)) .. " (d" .. math.floor(sides) .. ")"
end
lf.server.command("roll", "roll", "roll a die: /roll [sides]")

-- --- the console ------------------------------------------------------
function console_visits(account, argument)
	return "visits since the realm began: " .. visits
end
lf.server.console("visits", "console_visits", "how many players joined since the realm began")

-- --- the tick ---------------------------------------------------------
function tick()
	-- 20 ticks a second: every 400th is 20 seconds
	if lf.server.ticks() % 400 == 0 and lf.server.players() ~= "" then
		lf.server.broadcast("The realm's bells ring.")
	end
end
lf.server.tick("tick")
