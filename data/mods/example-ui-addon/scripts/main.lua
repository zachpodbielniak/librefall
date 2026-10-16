-- example-ui-addon/scripts/main.lua - the scripted part of the example HUD
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- The panel comes from ui/hud.yaml; its OnLoad (below) adds two font
-- strings with lf.ui.create_frame() and its OnEvent keeps them current.
-- Frames are addressed by global name; frame scripts receive the frame
-- name and the event name, and read event fields with lf.ui.arg().

-- "Health 23/25", or a dash before there is a player to ask
local function refresh_health()
	local ok, health = pcall(lf.ui.player, "health")
	if not ok then
		lf.ui.set_text("ExampleHudHealth", "Health -")
		return
	end
	lf.ui.set_text("ExampleHudHealth",
		string.format("Health %d/%d", health, lf.ui.player("max-health")))
end

-- the location the player is in, from the event or from the game
local function refresh_location()
	local name = lf.ui.arg("location-name")
	if name == nil then
		local ok, location = pcall(lf.ui.player, "location")
		if ok then
			name = location
		end
	end
	name = name or "The wilderness"
	lf.ui.set_text("ExampleHudLocation", name)
	lf.ui.saved_set("last-location", name, "character")
end

function ExampleHud_OnLoad(frame)
	lf.ui.create_frame("FontString", "ExampleHudHealth", frame)
	lf.ui.set_point("ExampleHudHealth", "top-left", frame, "top-left", 3, 12)
	lf.ui.set_text("ExampleHudHealth", "Health -")

	lf.ui.create_frame("FontString", "ExampleHudLocation", frame)
	lf.ui.set_point("ExampleHudLocation", "top-left", frame, "top-left", 3, 22)
	lf.ui.set_text("ExampleHudLocation",
		lf.ui.saved_get("last-location", "character") or "")

	-- an account-wide counter, kept across characters and restarts
	lf.ui.saved_set("visits", (lf.ui.saved_get("visits") or 0) + 1)
end

function ExampleHud_OnEvent(frame, event)
	if event == "PLAYER_VITALS_CHANGED" then
		refresh_health()
	elseif event == "SPACE_CHANGED" or event == "LOCATION_ENTERED" then
		refresh_location()
	elseif event == "PLAYER_ENTERING_WORLD" then
		refresh_health()
		refresh_location()
	end
end

lf.log("example-ui-addon loaded")
