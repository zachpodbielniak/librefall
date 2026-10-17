-- auto-loot/main.lua - lf.player.loot() as the player walks around
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Every few tenths of a second of game time (post-update's "delta"),
-- lf.player.loot() takes everything from the nearest body or treasure
-- pile within reach; dropped items and shop or house containers are
-- never taken.  "Nothing to loot here" is the usual answer and is
-- ignored.

local waited = 0

function on_post_update(ev)
	waited = waited + (ev:get("delta") or 0)
	if waited < lf.mod.setting("interval") then
		return
	end
	waited = 0
	local ok, taken = pcall(lf.player.loot)
	if ok and taken > 0 then
		lf.log("auto-loot: took " .. taken .. " stack(s)")
	end
end

lf.on("post-update", "on_post_update")
