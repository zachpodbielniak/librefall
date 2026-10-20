-- m16-realm-presence.lua - two players on a live realm: presence, the
-- online HUD, slash commands, party frames and the trade window (the
-- gaps unit; M16 U16.2, U16.3 and M18 U18.1)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- window-start: --multibox 2 --new-game --quick-start
-- window-size: 1920x1080
-- window-realm: --set datagrams=true
-- window-accounts: aldric brienne
--
-- Run by `make test-window` (tests/window/README.org).  run-window.sh
-- starts an isolated realm with two accounts and the datagram channel
-- on (the room state over DTLS; server.log says when each channel came
-- up); --multibox 2 starts two
-- game windows (profiles box-1 and box-2) that both run this script: the
-- leader (multibox.leader) plays aldric and takes the main screenshots,
-- the other plays brienne and answers.  They meet in Privateer's Hold
-- and only talk through the realm.  Leader's PNGs:
--   01-peer-plate      brienne a few steps ahead, turned to face aldric:
--                      her body with its name plate over it
--   02-bubble-chat     she says a line: the speech bubble over her and
--                      the HUD's chat lines
--   03-slash-commands  /wave, /roll and a whisper typed as slash
--                      commands: their lines in the HUD
--   04-chat-window     the chat window with the log
--   05-roster          the roster window: both players
--   06-party-frames    brienne accepted the party invitation: the party
--                      frames with her health, magicka and fatigue
--   07-trade           the trade window, an item offered to brienne
-- and brienne's: m-06-party-frames (aldric on her frames), m-07-trade
-- (the item in "Theirs").  Advances from draw-hud, as sandbox.lua.

local WAIT = 60
local READY_LIMIT = 2400
local SHOT_LIMIT = 600

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)

local leader = lf.config_get("multibox.leader") == "true"
local me = leader and "aldric" or "brienne"
local other = leader and "brienne" or "aldric"

local function dismiss_messages()
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end

local function heard(text)
	return string.find(lf.online.chat_log(40), text, 1, true) ~= nil
end

local function roster_has(name)
	for line in string.gmatch(lf.online.roster(), "[^\n]+") do
		if string.lower(line) == name then
			return true
		end
	end
	return false
end

local function online_ready()
	local state = lf.online.state()
	lf.test.assert(state ~= "refused" and state ~= "failed", me .. " logs in: " .. lf.online.status())
	return state == "online" and roster_has(other)
end

-- the last carried item that is not gold, taken off when worn
local function tradeable_uid()
	for i = lf.items.count() - 1, 0, -1 do
		local uid = lf.items.uid(i)
		local name = lf.items.name(i) or ""
		if uid ~= nil and not string.find(name, "Gold") then
			pcall(lf.items.unequip, uid)
			return uid
		end
	end
	return nil
end

local offered = false
local start_yaw = nil
local walk_frames = 0
local walk_start = 0

-- the leader's steps: an act, a ready condition, a screenshot
local leader_steps = {
	{
		name = "01-peer-plate",
		act = function()
			lf.test.assert(lf.online.log_in("login", me), "the log-in starts")
		end,
		ready = function()
			return online_ready() and heard("I am in place") and lf.online.near() >= 1
		end,
	},
	{
		name = "02-bubble-chat",
		act = function()
			lf.test.assert(lf.online.chat("Well met, Brienne."), "the leader says a line")
		end,
		ready = function()
			return heard("Well met, Aldric")
		end,
	},
	{
		name = "03-slash-commands",
		act = function()
			lf.test.assert(lf.online.chat("/wave"), "/wave is sent")
			lf.test.assert(lf.online.chat("/roll"), "/roll is sent")
			lf.test.assert(lf.online.chat("/w brienne The trade comes next."), "the whisper is sent")
			lf.test.assert(not lf.online.chat("/nosuchcommand"), "an unknown command is refused")
		end,
		ready = function()
			return heard("The trade comes next") and heard("rolls")
		end,
	},
	{
		name = "04-chat-window",
		act = function()
			lf.test.assert(lf.online.open_chat(), "the chat window opens")
		end,
	},
	{
		name = "05-roster",
		act = function()
			lf.ui.close("chat")
			lf.test.assert(lf.online.open_roster(), "the roster window opens")
		end,
	},
	{
		name = "06-party-frames",
		act = function()
			lf.ui.close("roster")
			lf.test.assert(lf.party.invite(other), "the invitation is sent")
		end,
		ready = function()
			return lf.party.in_group() and string.find(lf.party.members(), other, 1, true) ~= nil and
				lf.party.frames() >= 1
		end,
		check = function()
			lf.test.assert(lf.party.is_leader(), "the inviter leads")
			lf.test.assert(lf.party.member(other, "online") == true, "brienne is online in the party")
		end,
	},
	{
		name = "07-trade",
		act = function()
			lf.test.assert(lf.market.trade("invite", other), "the trade invitation is sent")
		end,
		ready = function()
			if lf.market.trade_state() == "open" and not offered then
				offered = true
				lf.test.assert(lf.market.offer(tonumber(tradeable_uid())), "an item is offered")
			end
			return offered and lf.ui.is_open("player-trade") and lf.market.trade_items() >= 1 and
				heard("Theirs shown")
		end,
	},
}

-- brienne's side: a list of conditions and answers, in order
local member_phase = "log-in"
local member_shot = nil
local member_shot_frames = 0

local function member_frame()
	if member_shot ~= nil then
		member_shot_frames = member_shot_frames + 1
		if member_shot_frames == WAIT then
			lf.test.screenshot(member_shot)
		elseif member_shot_frames > WAIT and lf.test.screenshot_done() then
			member_shot = nil
		end
		lf.test.assert(member_shot_frames < WAIT + SHOT_LIMIT, "brienne's screenshot is written")
		return
	end
	if member_phase == "log-in" then
		dismiss_messages()
		lf.test.assert(lf.online.log_in("login", me), "brienne's log-in starts")
		member_phase = "wait-online"
	elseif member_phase == "wait-online" then
		if online_ready() then
			start_yaw = lf.player.yaw()
			lf.player.move(1, 0)
			member_phase = "walk"
			walk_frames = 0
			walk_start = lf.time()
		end
	elseif member_phase == "walk" then
		-- three quarters of a second of walking, timed by the clock: a
		-- box window runs at its slot's frame rate cap (M22: 30 FPS for
		-- the small slots), so counting frames walked twice as far and
		-- left her out of trading range
		walk_frames = walk_frames + 1
		if lf.time() - walk_start >= 0.75 then
			lf.player.stop()
			lf.player.look(start_yaw + 180)
			lf.test.assert(lf.online.chat("I am in place."), "brienne says she is in place")
			member_phase = "greet"
		end
	elseif member_phase == "greet" then
		if heard("Well met, Brienne") then
			lf.test.assert(lf.online.chat("Well met, Aldric!"), "brienne answers")
			member_phase = "invited"
		end
	elseif member_phase == "invited" then
		if lf.party.invites() ~= "" then
			lf.test.assert(lf.party.answer(true), "brienne accepts the invitation")
			member_phase = "in-party"
		end
	elseif member_phase == "in-party" then
		if lf.party.in_group() and lf.party.frames() >= 1 then
			member_shot = "m-06-party-frames.png"
			member_shot_frames = 0
			member_phase = "trade-invited"
		end
	elseif member_phase == "trade-invited" then
		if lf.market.trade_state() == "invited" then
			lf.test.assert(lf.market.trade("accept"), "brienne accepts the trade")
			member_phase = "trade-offer"
		end
	elseif member_phase == "trade-offer" then
		if lf.market.trade_state() == "open" and lf.market.trade_items() >= 1 and
			lf.ui.is_open("player-trade") then
			lf.test.assert(lf.online.chat("/w aldric Theirs shown"), "brienne reports the offer")
			member_shot = "m-07-trade.png"
			member_shot_frames = 0
			member_phase = "done"
		end
	elseif member_phase == "done" then
		if heard("All done") then
			lf.log("brienne: all done")
			lf.test.quit(0)
		end
	end
end

-- the leader's runner: act, wait for the realm, settle, screenshot
local index = 1
local phase = "act"
local frames = 0

local function leader_frame()
	local step = leader_steps[index]
	frames = frames + 1
	if step == nil then
		-- the end: tell brienne, give the line a moment to travel
		if frames == 1 then
			lf.online.chat("All done.")
		elseif frames >= 90 then
			lf.log("all", #leader_steps, "screenshots taken")
			lf.test.quit(0)
		end
		return
	end
	if phase == "act" then
		dismiss_messages()
		lf.log("step", step.name)
		if step.act then
			step.act()
		end
		phase = "ready"
		frames = 0
	elseif phase == "ready" then
		if step.ready == nil or step.ready() then
			if step.check then
				step.check()
			end
			phase = "settle"
			frames = 0
		else
			lf.test.assert(frames < READY_LIMIT, step.name .. ": the realm and brienne answer")
		end
	elseif phase == "settle" then
		if frames >= WAIT then
			lf.test.screenshot(step.name .. ".png")
			phase = "shot"
			frames = 0
		end
	elseif phase == "shot" then
		if lf.test.screenshot_done() then
			index = index + 1
			phase = "act"
			frames = 0
		else
			lf.test.assert(frames < SHOT_LIMIT, step.name .. ": the screenshot is written")
		end
	end
end

-- a failing step ends this client at once
function frame()
	local ok, err = pcall(leader and leader_frame or member_frame)
	if not ok then
		lf.log(me .. ": FAILED: " .. tostring(err))
		lf.test.quit(1)
	end
end

lf.on("draw-hud", "frame")
