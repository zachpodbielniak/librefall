-- m8-actionbars.lua - the action bars, the macro window, the key bindings (M8, U8.3)
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start
-- with ui.action-bars on and two bars shown.  The first bar gets a spell
-- (the first standard spell the data has), potions, an equipment set of
-- what the character wears, a macro and an input action; the second a
-- macro.  One PNG per step:
--   01-bars              the two bars: icons, keys 1 .. =, counts, page
--   02-glyphs            the gamepad in use: the buttons' gamepad glyphs
--   03-cooldown          a cast from the first button: the recovery shade
--   04-macro-window      O: the macro window, a macro typed and saved
--   05-macro-placed      Place: the macro dropped on a button above the
--                        window
--   06-keybind-window    K: the key binding window on the action bars
--   07-conflict          a key another action holds: the question
--   08-quick-bind        quick bind: the bars raised with the hint
--   09-quick-conflict    a taken key in quick-bind mode: the question
--                        above the bars
--   10-macro-running     a running macro's button glows
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900

lf.config_set("ui.action-bars", true)
lf.config_set("ui.action-bar-count", 2)
lf.config_set("ui.action-bar-shown", "1,2")
lf.config_set("ui.action-bar-pages", 2)
lf.config_set("debug.unlimited-magicka", true)
lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)

local spell = nil
local loop_id = nil
local typed_id = nil

local function first_spell()
	for id = 0, 100 do
		local ok = pcall(lf.magic.learn, id)
		if ok then
			local n = lf.magic.spell_count()
			return lf.magic.spell_name(n - 1)
		end
	end
	return nil
end

local function close_all()
	for _, w in ipairs({ "macros", "keybindings" }) do
		if lf.ui.is_open(w) then
			lf.ui.close(w)
		end
	end
end

local steps = {
	{ name = "01-bars", wait = 30, act = function()
		spell = first_spell()
		lf.log("spell", tostring(spell))
		if spell ~= nil then
			lf.test.assert(lf.actionbar.place(1, 1, "spell", spell), "a spell on button 1")
		end
		local recipes = lf.magic.recipes()
		local key = tonumber(string.match(recipes or "", "^(-?%d+)"))
		if key ~= nil then
			local uid = lf.magic.give_potion(key, 3)
			lf.test.assert(lf.actionbar.place(1, 2, "item", uid), "potions on button 2")
		end
		lf.test.assert(lf.actionbar.save_set("Kit", "spell:12"), "an equipment set")
		lf.test.assert(lf.actionbar.place(1, 3, "equipment-set", "Kit"), "the set on button 3")
		loop_id = lf.macro.create("Loop", "/run while not lf.cancelled() do lf.wait(1) end", "spell:20")
		lf.test.assert(lf.actionbar.place(1, 4, "macro", loop_id), "a macro on button 4")
		lf.test.assert(lf.actionbar.place(1, 5, "action", "rest"), "an action on button 5")
		lf.test.assert(lf.actionbar.place(2, 1, "macro", lf.macro.create("Hello", "/say Hello")), "bar 2")
	end, check = function()
		local slot = lf.actionbar.ui_slot(1, 3)
		lf.log("slot 1.3", tostring(slot))
		lf.test.assert(slot ~= nil and string.find(slot, "Kit|3|", 1, true) == 1, "the set's button: label and key")
		lf.test.assert(string.find(lf.actionbar.ui_slot(1, 3), "|on", 1, true) ~= nil, "the worn set is on")
		lf.test.assert(string.find(lf.actionbar.ui_slot(1, 12), "|=|", 1, true) ~= nil, "button 12 shows =")
	end },

	{ name = "02-glyphs", wait = 10, act = function()
		lf.test.assert(lf.actionbar.bind("action-bar-1-1", "PadX", "keep", 2), "PadX on button 1")
		lf.test.assert(lf.actionbar.bind("action-bar-1-2", "PadY", "keep", 2), "PadY on button 2")
		lf.test.assert(lf.actionbar.bind("action-bar-1-3", "PadLB", "keep", 2), "PadLB on button 3")
		lf.actionbar.ui_device("gamepad")
	end, check = function()
		lf.test.assert(string.find(lf.actionbar.ui_slot(1, 1), "|X|", 1, true) ~= nil, "the glyph X")
		lf.actionbar.ui_device("keyboard")
	end },

	{ name = "03-cooldown", wait = 3, act = function()
		if spell ~= nil then
			lf.test.assert(lf.actionbar.use(1, 1), "the spell is cast from its button")
		end
	end, ready = function()
		-- the recovery runs while the shot is taken (checked before it ends)
		if spell ~= nil then
			local state = lf.actionbar.state(1, 1)
			lf.log("cooldown", state)
			lf.test.assert(string.find(state, "cooldown=0.00/", 1, true) == nil, "the recovery runs")
		end
		return true
	end },

	{ name = "04-macro-window", wait = 10, act = function()
		lf.test.assert(lf.actionbar.window("macros"), "O opens the macro window")
		lf.actionbar.ui_click("macros", "New")
		lf.actionbar.ui_type("name", "Mend")
		lf.actionbar.ui_type("body", "#showtooltip\n/cast [combat] " .. (spell or "Heal") ..
		                    "; Mend\n/say [mod:shift] Shifted\n/run lf.log('mended')")
		lf.actionbar.ui_click("macros", "Icon")
		lf.actionbar.ui_click("macros", "Icon")
		lf.actionbar.ui_click("macros", "Save")
	end, check = function()
		lf.test.assert_eq(lf.actionbar.ui_status("macros"), "Saved.", "the macro is saved")
		typed_id = lf.macro.find("Mend")
		lf.test.assert(typed_id ~= nil, "the typed macro is in the book")
	end },

	{ name = "05-macro-placed", wait = 10, act = function()
		lf.test.assert(lf.actionbar.ui_drag("macro", typed_id, 1, 6), "dropped on button 6 above the window")
	end, check = function()
		lf.test.assert_eq(lf.actionbar.get(1, 6), "macro:" .. typed_id, "button 6 holds it")
	end },

	{ name = "06-keybind-window", wait = 10, act = function()
		close_all()
		lf.test.assert(lf.actionbar.window("keybindings"), "K opens the key bindings")
		lf.test.assert(lf.actionbar.ui_group("action-bars"), "the action bar group")
	end },

	{ name = "07-conflict", wait = 10, act = function()
		lf.test.assert(lf.actionbar.ui_click("keybindings", "Row2Key1"), "a key cell waits")
		lf.test.assert(lf.actionbar.ui_key("W"), "W is taken")
	end, check = function()
		lf.test.assert(string.find(lf.actionbar.ui_status("keybindings") or "", "is bound to", 1, true) ~= nil,
		               "the conflict question")
		lf.actionbar.ui_click("keybindings", "Cancel")
	end },

	{ name = "08-quick-bind", wait = 10, act = function()
		lf.test.assert(lf.actionbar.quick_bind(true), "quick bind")
	end, ready = function()
		-- the bars are raised by the next update
		if lf.actionbar.ui_slot(2, 2) == nil then
			return false
		end
		lf.test.assert(lf.actionbar.ui_hover(2, 2), "the pointer over bar 2, button 2")
		-- keypad 0: a key no action holds (G was one until M13's professions)
		lf.test.assert(lf.actionbar.ui_key("KP0"), "KP0 binds it")
		return true
	end, check = function()
		lf.test.assert_eq(lf.actionbar.keys("action-bar-2-2"), "KP0", "bar 2, button 2 on KP0")
	end },

	{ name = "09-quick-conflict", wait = 10, act = function()
		lf.test.assert(lf.actionbar.ui_hover(2, 3), "the pointer over bar 2, button 3")
		lf.test.assert(lf.actionbar.ui_key("Q"), "Q is the recast key")
	end, check = function()
		lf.test.assert(string.find(lf.actionbar.ui_status("keybindings") or "", "is bound to", 1, true) ~= nil,
		               "the question above the bars")
		lf.actionbar.ui_click("keybindings", "QuickCancel")
		lf.actionbar.ui_key("Escape")
		close_all()
	end },

	{ name = "10-macro-running", wait = 20, act = function()
		lf.test.assert(lf.actionbar.press("action-bar-1-4"), "the macro's key")
	end, ready = function()
		return lf.macro.running(loop_id)
	end, check = function()
		lf.test.assert(string.find(lf.actionbar.ui_slot(1, 4), "|on", 1, true) ~= nil, "the running macro glows")
		lf.macro.stop()
	end }
}

local index = 1
local phase = "act"
local frames = 0

-- the quick start's message boxes (the tutorial question, the quests'
-- letters) hide the bars: close them until none came for a second
local quiet = 0

local function settle()
	if lf.ui.is_open("message-box") then
		local guard = 0
		while lf.ui.is_open("message-box") and guard < 16 do
			lf.ui.close("message-box")
			guard = guard + 1
		end
		quiet = 0
		return false
	end
	quiet = quiet + 1
	return quiet > 60
end

local settled = false

local function advance()
	if not settled then
		settled = settle()
		return
	end
	local step = steps[index]
	if step == nil then
		return
	end
	frames = frames + 1
	if phase == "act" then
		lf.log("step", step.name)
		if step.act then
			step.act()
		end
		phase = "ready"
		frames = 0
	elseif phase == "ready" then
		if step.ready and not step.ready() then
			lf.test.assert(frames < LOAD_LIMIT, step.name .. ": ready in time")
			return
		end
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
