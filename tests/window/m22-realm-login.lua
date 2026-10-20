-- m22-realm-login.lua - a realm log-in that nothing but the game itself completes (M22, U22.1)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- window-realm:
-- window-accounts: wren
-- window-env: LIBDECOR_PLUGIN_DIR=@EMPTYDIR@
--
-- Run by `make test-window` (tests/window/README.org).  The realm
-- connection's TLS handshake runs in a worker thread and completes on
-- the default GLib main context.  Under GNOME, libdecor's GTK plugin
-- happened to iterate that context, so a log-in finished; on a
-- compositor with server-side decorations (gowl, other wlroots ones),
-- under X11, or with the cairo plugin (--sandbox), nothing did and the
-- log-in hung at "connecting".  The game's frame now dispatches the
-- context itself; this run takes the libdecor plugins away
-- (LIBDECOR_PLUGIN_DIR is an empty directory) and logs in.  One PNG:
--   01-online   logged in: the HUD's online indicator

local LIMIT = 1200
local frames = 0
local phase = "login"

lf.config_set("debug.god-mode", true)

local function dismiss_messages()
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end

function on_draw()
	frames = frames + 1
	if phase == "login" then
		dismiss_messages()
		lf.test.assert(lf.online.log_in(), "the log-in starts")
		phase = "wait"
		frames = 0
	elseif phase == "wait" then
		local state = lf.online.state()
		lf.test.assert(state ~= "refused" and state ~= "failed", "the realm takes wren: " .. lf.online.status())
		lf.test.assert(frames < LIMIT, "the log-in completes without a toolkit iterating the main context ("
			.. state .. ")")
		if state == "online" then
			lf.test.screenshot("01-online.png")
			phase = "shot"
		end
	elseif phase == "shot" then
		if lf.test.screenshot_done() then
			lf.log("m22-realm-login: online as wren")
			lf.test.quit(0)
		end
	end
end

lf.on("draw-hud", "on_draw")
