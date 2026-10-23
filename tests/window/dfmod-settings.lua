-- dfmod-settings.lua - a Daggerfall Unity pack's settings in the mod settings window
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start;
-- the first installed pack with settings (DET Harvestable Crops, the RMB
-- Resource Pack, Daggerfall Enemy Expansion) has its settings window
-- opened.  One PNG per step:
--   01-pack-settings   the window titled with the pack's title, listing
--                      its settings (a slider's range on its label) and
--                      their values
--   02-changed         the first setting stepped up once ("+"), the value
--                      shown and read back through lf.mod.setting()
-- The player's change is reset before the script quits.  The packs load
-- from assets.dir, which the harness's fresh XDG directories hide: run it
-- by hand with --assets-dir and without --no-mods to see a pack
-- (docs/mods/dfmod.org, "Mod settings"); under `make test-window` no
-- pack is mounted and the script logs that it was skipped and quits 0.
-- Windows hold the simulation, so the script advances from draw-hud.

local SHOT_LIMIT = 600
local PACKS = {
	"dfmod:det harvestable crops",
	"dfmod:rmb resource pack",
	"dfmod:daggerfall enemy expansion",
}

-- the first pack with settings, and its first setting's name
local pack = nil
local first = nil

local function find_pack()
	local i
	for i = 1, #PACKS do
		local ok, names = pcall(lf.mod.settings, PACKS[i])
		if not ok then
			lf.log("dfmod-settings:", PACKS[i], tostring(names))
		end
		if ok and names ~= nil and names ~= "" then
			pack = PACKS[i]
			first = string.match(names, "^([^,]+)")
			return true
		end
	end
	return false
end

-- the quick start's letters keep coming: close them
local function close_boxes()
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end

local before = nil

local steps = {
	{ name = "01-pack-settings", wait = 30, act = function()
		lf.test.assert(lf.mod.open_settings(pack), "the settings window opens for " .. pack)
		before = lf.mod.setting(first, pack)
		lf.log("dfmod-settings:", pack, "settings", lf.mod.settings(pack), first, "=", tostring(before))
	end },

	{ name = "02-changed", wait = 30, act = function()
		local kind = lf.mod.setting_type(first, pack)
		if kind == "bool" then
			lf.mod.set_setting(first, not before, pack)
		elseif kind == "int" or kind == "float" then
			lf.mod.reset_setting(first, pack)
			lf.mod.set_setting(first, before + 1, pack)
		end
		-- the window shows the store's value at its next refresh
		lf.mod.open_settings(pack)
	end, check = function()
		local now = lf.mod.setting(first, pack)
		lf.log("dfmod-settings:", first, "now", tostring(now))
		lf.test.assert(now ~= before, "the change is read back")
		lf.mod.reset_setting(nil, pack)
		lf.test.assert(lf.mod.setting(first, pack) == before, "reset to the pack's default")
	end }
}

local index = 1
local phase = "act"
local frames = 0
local quiet = 0
local settled = false

-- the quick start's message boxes: closed until none came for a second
local function settle()
	if lf.ui.is_open("message-box") then
		close_boxes()
		quiet = 0
		return false
	end
	quiet = quiet + 1
	return quiet > 60
end

local done = false

local function advance()
	if done then
		return
	end
	if not settled then
		settled = settle()
		if settled and not find_pack() then
			lf.log("dfmod-settings: skipped, no pack with settings mounted (asset packs not installed)")
			done = true
			lf.test.quit(0)
		end
		return
	end
	local step = steps[index]
	if step == nil then
		return
	end
	frames = frames + 1
	if phase == "act" then
		lf.log("step", step.name)
		step.act()
		phase = "wait"
		frames = 0
	elseif phase == "wait" then
		if frames >= step.wait then
			lf.test.screenshot(step.name .. ".png")
			phase = "shot"
			frames = 0
		end
	elseif phase == "shot" then
		if lf.test.screenshot_done() then
			if step.check then
				step.check()
			end
			index = index + 1
			phase = "act"
			if index > #steps then
				done = true
				lf.test.quit(0)
			end
		else
			lf.test.assert(frames < SHOT_LIMIT, step.name .. ": the screenshot is written")
		end
	end
end

-- a script error fails the run at once instead of timing out
function frame(event)
	local ok, err = pcall(advance)
	if not ok then
		lf.test.assert(false, tostring(err))
	end
end

lf.on("draw-hud", "frame")
