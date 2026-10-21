-- m16-multibox.lua - three multiboxed windows on a live realm (the gaps
-- unit; M16 U16.4)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- window-start: --multibox 3 --new-game --quick-start --set ui.target-frame=true
-- window-size: 1920x1080
-- window-realm:
-- window-accounts: aldric brienne carl
--
-- Run by `make test-window` (tests/window/README.org).  --multibox 3
-- starts three game windows (profiles box-1 .. box-3) in one broadcast
-- group; run-window.sh starts an isolated realm with one account each.
-- Every window runs this script: box-1 leads (multibox.leader) and plays
-- aldric, box-2 brienne, box-3 carl (told apart by their window tiles).
-- Leader's PNGs:
--   01-group      the broadcast link up (two authenticated members), the
--                 members' names reported, /multibox invite: both in the
--                 leader's party, two party frames
--   02-following  both members /follow aldric while the leader walks
--                 ahead and turns round: the two followers behind him
--   03-assist     the leader /target-s the nearest living foe; its
--                 target frame
-- and each member's m<N>-03-assist: /assist aldric made the same foe
-- its macro target, turned to it (its target frame).  Advances from draw-hud, as sandbox.lua.

local WAIT = 60
local READY_LIMIT = 3000
local SHOT_LIMIT = 600

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)

local leader = lf.config_get("multibox.leader") == "true"
local tile_x = tonumber(lf.config_get("multibox.window-x")) or 0
local tile_y = tonumber(lf.config_get("multibox.window-y")) or 0
local box = leader and 1 or ((tile_y > 0) and 3 or 2)
local accounts = { "aldric", "brienne", "carl" }
local me = accounts[box]

local function dismiss_messages()
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end

local function heard(text)
	return string.find(lf.online.chat_log(60), text, 1, true) ~= nil
end

local function online()
	local state = lf.online.state()
	lf.test.assert(state ~= "refused" and state ~= "failed", me .. " logs in: " .. lf.online.status())
	return state == "online"
end

local function members()
	local n = 0
	for _ in string.gmatch(lf.party.members(), "[^,]+") do
		n = n + 1
	end
	return n
end

local foe_name = nil
-- LuaJIT (Lua 5.1): math.atan takes one argument; see m3-fight-loot-save.lua
local atan2 = math.atan2 or math.atan

-- a screenshot runner shared by both sides
local shot = nil
local shot_frames = 0

local function take(name)
	shot = name
	shot_frames = 0
end

-- TRUE while a screenshot is under way
local function shooting()
	if shot == nil then
		return false
	end
	shot_frames = shot_frames + 1
	if shot_frames == WAIT then
		lf.test.screenshot(shot)
	elseif shot_frames > WAIT and lf.test.screenshot_done() then
		shot = nil
		return false
	end
	lf.test.assert(shot_frames < WAIT + SHOT_LIMIT, me .. ": the screenshot is written")
	return true
end

local phase = "log-in"
local frames = 0
local start_yaw = nil

local function next_phase(name)
	phase = name
	frames = 0
end

local function leader_frame()
	if phase == "log-in" then
		dismiss_messages()
		-- the opening letter holds the session, so the link opens on a
		-- later frame, once that box is gone
		if lf.multibox.role() ~= "leader" then
			lf.test.assert(frames < READY_LIMIT,
				"box-1 leads the broadcast group (role '" .. lf.multibox.role() .. "')")
			return
		end
		lf.test.assert(lf.online.log_in("login", me), "the leader's log-in starts")
		next_phase("wait-members")
	elseif phase == "wait-members" then
		-- both members authenticated on the link and online with their names reported
		if online() and lf.multibox.peers() == 2 and heard("brienne ready") and heard("carl ready") then
			lf.test.assert(lf.multibox.invite() == 2, "/multibox invite invites both members")
			next_phase("wait-party")
		end
	elseif phase == "wait-party" then
		if lf.party.in_group() and members() == 3 and lf.party.frames() >= 2 then
			take("01-group.png")
			next_phase("walk")
		end
	elseif phase == "walk" then
		if frames == 1 then
			lf.test.assert(lf.online.chat("Follow me."), "the leader asks them to follow")
		elseif frames > 1 and heard("brienne follows") and heard("carl follows") and start_yaw == nil then
			start_yaw = lf.player.yaw()
			lf.player.move(1, 0)
			frames = 2
		elseif start_yaw ~= nil and frames >= 150 then
			lf.player.stop()
			lf.player.look(start_yaw + 180)
			next_phase("following")
		end
	elseif phase == "following" then
		-- the followers walk up behind: give them three seconds
		if frames >= 180 then
			lf.test.assert(lf.online.near() >= 2, "both followers are near the leader")
			take("02-following.png")
			next_phase("target")
		end
	elseif phase == "target" then
		local foe = lf.entity.nearest(true)
		lf.test.assert(foe ~= nil, "a living foe is in the Hold")
		foe_name = lf.entity.name(foe)
		lf.player.look(math.deg(atan2(lf.entity.x(foe) - lf.player.x(), lf.entity.z(foe) - lf.player.z())), 0)
		lf.test.assert(lf.multibox.target(foe_name), "/target " .. foe_name)
		lf.test.assert(lf.online.chat("Assist me on the " .. foe_name .. "."), "the leader calls the assist")
		next_phase("wait-assist")
	elseif phase == "wait-assist" then
		if heard("brienne assists") and heard("carl assists") then
			take("03-assist.png")
			next_phase("end")
		end
		lf.test.assert(frames < READY_LIMIT, "the members assist")
	elseif phase == "end" then
		if frames == 1 then
			lf.online.chat("All done.")
		elseif frames >= 90 then
			lf.log("aldric: all done")
			lf.test.quit(0)
		end
	end
	if phase == "wait-members" or phase == "wait-party" then
		lf.test.assert(frames < READY_LIMIT, "the group forms (" .. phase .. ")")
	end
end

local function member_frame()
	if phase == "log-in" then
		dismiss_messages()
		-- same as the leader: the link is not up while the letter holds the session
		if lf.multibox.role() == "member" then
			lf.test.assert(lf.online.log_in("login", me), me .. "'s log-in starts")
			next_phase("wait-online")
		end
	elseif phase == "wait-online" then
		if online() and lf.multibox.connected() then
			next_phase("wait-invite")
		end
	elseif phase == "wait-invite" then
		-- said again every five seconds: the leader may log in later
		if frames % 300 == 1 then
			lf.test.assert(lf.online.chat(me .. " ready."), me .. " reports")
		end
		if lf.party.invites() ~= "" then
			lf.test.assert(lf.party.answer(true), me .. " accepts the invitation")
			next_phase("wait-follow")
		end
	elseif phase == "wait-follow" then
		if heard("Follow me") then
			lf.test.assert(lf.multibox.follow("aldric"), me .. " follows aldric")
			lf.test.assert(lf.multibox.following() == "aldric", me .. " is following aldric")
			lf.test.assert(lf.online.chat(me .. " follows."), me .. " says so")
			next_phase("wait-assist")
		end
	elseif phase == "wait-assist" then
		if heard("Assist me") and string.find(lf.multibox.member_target("aldric"), "foe:", 1, true) == 1 then
			lf.multibox.stop_follow()
			local wanted = string.sub(lf.multibox.member_target("aldric"), 5)
			local best, best_d = nil, nil
			lf.test.assert(lf.multibox.assist("aldric"), me .. " assists aldric")
			lf.test.assert(lf.macro.target() == wanted, me .. " targets aldric's " .. wanted .. ": " .. lf.macro.target())
			-- looks at it, so the screenshot shows the foe and its target frame
			for i = 0, lf.entity.count() - 1 do
				local id = lf.entity.id(i)
				if lf.entity.name(id) == wanted and not lf.entity.is_dead(id) then
					local dx, dz = lf.entity.x(id) - lf.player.x(), lf.entity.z(id) - lf.player.z()
					if best == nil or dx * dx + dz * dz < best_d then
						best, best_d = id, dx * dx + dz * dz
					end
				end
			end
			if best ~= nil then
				lf.player.look(math.deg(atan2(lf.entity.x(best) - lf.player.x(), lf.entity.z(best) - lf.player.z())), 0)
			end
			lf.test.assert(lf.online.chat(me .. " assists."), me .. " says so")
			take("m" .. box .. "-03-assist.png")
			next_phase("done")
		end
	elseif phase == "done" then
		if heard("All done") then
			lf.log(me .. ": all done")
			lf.test.quit(0)
		end
	end
	if phase ~= "done" then
		lf.test.assert(frames < READY_LIMIT, me .. ": " .. phase)
	end
end

function frame()
	local ok, err
	ok, err = pcall(function()
		if not shooting() then
			frames = frames + 1
			if leader then
				leader_frame()
			else
				member_frame()
			end
		end
	end)
	if not ok then
		lf.log(me .. ": FAILED: " .. tostring(err))
		lf.test.quit(1)
	end
end

lf.on("draw-hud", "frame")
