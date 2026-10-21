-- m9-l10n.lua - M9 localization as the player sees it: the title menu
-- and the options window in English, then switched at run time to a
-- French translation pack this script writes (our own strings), with
-- accented letters drawn next to the classic FNT glyphs from the
-- fallback face, then back to English
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- window-start:
--
-- (The empty window-start line above makes `make test-window` launch
-- this script without --new-game, so the run opens on the front end.)
-- Run by `make test-window` (see tests/window/README.org) from inside
-- the screenshot directory as
--   librefall --no-sound --no-yaml-config --no-c-config --no-mods --seed 1 \
--             --saves-dir DIR --script tests/window/m9-l10n.lua
--
-- The pack is installed where librefall looks for one
-- ($XDG_DATA_HOME/librefall/translations/fr, a temporary directory under
-- make test-window) and chosen with lf.config_set("ui.language", "fr"),
-- which switches the language at once (docs/l10n/localization.org).
-- What to look for in the PNGs: 01 the classic title with "Options"
-- under it; 02 the same title reading "Réglages", the é drawn in the
-- classic yellow with its shadow, as tall as the FNT letters; 03 the
-- options window with French tabs and labels ("Vidéo", "« Contrôles »",
-- "Œuvres" (from the fallback face), "Échelle de
-- l'interface", "Activé" / "Désactivé"), every accent drawn (no '?');
-- 04 the options window in English again.

local SHOT_LIMIT = 600

-- the pack: French text of our own for a few engine strings
local PACK = {
	{ "Options", "Réglages" },
	{ "Video", "Vidéo" },
	{ "Audio", "Son" },
	{ "Controls", "« Contrôles »" },
	{ "Keys", "Touches" },
	{ "Gameplay", "Partie" },
	{ "Enhance", "Œuvres" },
	{ "Resolution", "Résolution" },
	{ "Full screen", "Plein écran" },
	{ "Vertical sync", "Synchro verticale" },
	{ "Frame limit", "Images par seconde" },
	{ "Field of view", "Champ de vision" },
	{ "Intro cinematics", "Cinématiques d'intro" },
	{ "Interface scale", "Échelle de l'interface" },
	{ "Crosshair", "Réticule" },
	{ "Interface skin", "Thème de l'interface" },
	{ "Large HUD", "Grande barre d'état" },
	{ "Tooltips", "Bulles d'aide" },
	{ "Retro mode", "Mode rétro" },
	{ "16-item lists", "Listes de 16 objets" },
	{ "On", "Activé" },
	{ "Off", "Désactivé" },
	{ "Auto", "Défaut" },
	{ "Back", "Retour" },
	{ "Reset", "Réinitialiser" },
	{ "Reset all", "Tout réinitialiser" },
	{ "Close", "Fermer" },
	{ "* takes effect on the next start", "* prend effet au prochain démarrage" },
}

-- a CSV field, quoted when it holds a comma or a quote
local function field(text)
	if text:find('[,"]') then
		return '"' .. text:gsub('"', '""') .. '"'
	end
	return text
end

local function install_pack()
	local root = os.getenv("XDG_DATA_HOME")
	lf.test.assert(root ~= nil and root ~= "", "XDG_DATA_HOME points into the test's directory")
	local dir = root .. "/librefall/translations/fr/Text"
	lf.test.assert(os.execute("mkdir -p '" .. dir .. "'"), "the pack directory is created")
	local file = assert(io.open(dir .. "/Librefall_Strings.csv", "w"))
	file:write("Key,Value\n")
	for _, row in ipairs(PACK) do
		file:write(field(row[1]) .. "," .. field(row[2]) .. "\n")
	end
	file:close()
end

local steps = {
	{ name = "01-title-en", wait = 60,
	  act = function()
		lf.frontend.skip_video()
	  end,
	  check = function()
		lf.test.assert_eq(lf.frontend.stage(), "title", "the title menu is shown")
		lf.test.assert_eq(lf.l10n.tr("Options"), "Options", "English before the switch")
	  end },
	{ name = "02-title-fr", wait = 20,
	  act = function()
		install_pack()
		lf.config_set("ui.language", "fr")
	  end,
	  check = function()
		lf.test.assert_eq(lf.l10n.language(), "fr", "the language switched at run time")
		lf.test.assert(lf.l10n.pack() ~= nil, "the installed pack was found")
		lf.test.assert_eq(lf.l10n.tr("Options"), "Réglages", "the title's button is French")
		lf.test.assert_eq(lf.l10n.tr("Not in the pack"), "Not in the pack",
		                  "strings the pack lacks stay English")
	  end },
	{ name = "03-options-fr", wait = 20,
	  act = function()
		lf.ui.open("options")
	  end,
	  check = function()
		lf.test.assert(lf.ui.is_open("options"), "the options window opens over the title")
		lf.test.assert_eq(lf.l10n.tr("Interface scale"), "Échelle de l'interface",
		                  "the options labels are French")
	  end },
	{ name = "04-options-en", wait = 20,
	  act = function()
		lf.config_set("ui.language", "en")
	  end,
	  check = function()
		lf.test.assert_eq(lf.l10n.tr("Options"), "Options", "back to English at once")
		lf.test.assert(lf.l10n.pack() == nil, "no pack for English")
		lf.ui.close("options")
	  end },
}

local index = 1
local phase = "act"
local frames = 0

function frame(event)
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
			frames = 0
			if index > #steps then
				lf.log("all", #steps, "screenshots taken")
				lf.test.quit(0)
			end
		else
			lf.test.assert(frames < SHOT_LIMIT, step.name .. ": the screenshot is written")
		end
	end
end

lf.on("draw-hud", "frame")
