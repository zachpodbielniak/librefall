-- gaps-ui.lua - the G10 gaps pass's UI pieces in the game window: the
-- colour-blind filter on the UI's textures, the hit numbers of misses and
-- heals, the loot filter's material kind and its Field button, photo
-- mode's pose and its weather overlay, and the collections window's
-- preview on the weapon in hand
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (tests/window/README.org).  The quick start
-- in Privateer's Hold (Daggerfall for photo mode), god mode, the clock
-- still.  One PNG per step:
--   01-cb-textures     a11y.colour-blind deuteranopia simulated with
--                      a11y.colour-blind-textures on: the inventory's art
--                      (the paper doll, the icons) recoloured as well as
--                      its text
--   02-hit-miss        ui.hit-number-misses: a swing at thin air, the
--                      grey "Miss" before the player
--   03-hit-heal        ui.hit-number-heals: the player hurt, then healed:
--                      the green "+N" at his feet
--   04-filter-material the loot filter editor with a material rule and a
--                      two-threshold rule, the Field button on "value
--                      maximum" (its status line names the change)
--   05-photo-stand     Daggerfall at noon, photo mode orbiting the player:
--                      the body standing
--   05-photo-pose      the Pose row on "Bow": the body's top leans toward
--                      the camera
--   06-photo-fog       a clear photo, then the weather set to fog and a
--                      second photo: the photo files (photos/, kept for
--                      review) carry the fog veil the window draws
--   07-collections     the collections window with a weapon look picked,
--                      the weapon drawn: the doll and the weapon in hand
--                      show the look
--   08-aspect-hud      video.aspect-correct with video.aspect-correct-ui:
--                      the view and the HUD in the 4:3 rectangle, the
--                      UI's pixels 1.2 tall
--   08-aspect-ui       the inventory the same way
--   09-photo-jpeg      photo.format jpeg: a .jpg photo with its entries
--   10-photo-webp      photo.format webp: a .webp photo with its entries
--   11-survival-page   survival on with the starting pack, hungry: the
--                      survival page after Use ate the chosen rations
--                      (the needs, the temperature, the pack, the status)
-- Windows hold the simulation, so the script advances from draw-hud,
-- once the quick start's message boxes are closed.

local SHOT_LIMIT = 600
local LOAD_LIMIT = 900

lf.config_set("debug.god-mode", true)
lf.config_set("world.time-scale", 0)
lf.config_set("ui.hit-numbers", true)
lf.config_set("ui.hit-number-misses", true)
lf.config_set("ui.hit-number-heals", true)
lf.config_set("photo.directory", "photos")
lf.config_set("photo.capture-scale", 1)
lf.config_set("transmog.anywhere", true)

local KATANA, SABER = 121, 119

local swings = 0
local clear_photo = nil
local fog_photo = nil

local PROFILE = [[
version: 1
name: Gaps check
default: show
rules:
  - name: Smith's metals
    action: take
    color: "#c0c0c0"
    when:
      kinds: [material]
  - name: Heavy and cheap
    action: hide
    when:
      weight-min: 5
      value-max: 50
]]

-- the text of every hit number shown, joined
local function hit_texts()
	local texts = {}
	for i = 1, lf.hud.hits() do
		texts[#texts + 1] = tostring(lf.hud.hit_text(i))
	end
	return table.concat(texts, " ")
end

local steps = {
	{ name = "01-cb-textures", wait = 20, act = function()
		lf.config_set("a11y.colour-blind", "deuteranopia")
		lf.config_set("a11y.colour-blind-mode", "simulate")
		lf.config_set("a11y.colour-blind-textures", true)
		lf.test.assert(lf.ui.open("inventory"), "the inventory")
	end, check = function()
		lf.ui.close("inventory")
		lf.config_set("a11y.colour-blind", "off")
		lf.config_set("a11y.colour-blind-mode", "correct")
		lf.config_set("a11y.colour-blind-textures", false)
	end },

	{ name = "02-hit-miss", wait = 2, act = function()
		-- face the wall away from any foe, the weapon drawn
		lf.player.look(lf.player.yaw() + 180, 0)
		lf.player.ready_weapon(true)
	end, ready = function()
		if string.find(hit_texts(), "Miss", 1, true) then
			return true
		end
		swings = swings + 1
		if swings % 30 == 1 then
			lf.player.attack()
		end
		return false
	end, check = function()
		lf.log("hit numbers", hit_texts())
	end },

	{ name = "03-hit-heal", wait = 4, act = function()
		lf.config_set("debug.god-mode", false)
		local player = lf.entity.player()
		lf.entity.damage(player, 20)
		lf.test.assert(lf.player.health() < lf.player.max_health(), "the player is hurt")
		swings = 0
	end, ready = function()
		swings = swings + 1
		if swings == 10 then
			lf.test.assert(lf.rules.heal(15) > 0, "health given back")
		end
		return string.find(hit_texts(), "+", 1, true) ~= nil
	end, check = function()
		lf.log("hit numbers", hit_texts())
		lf.config_set("debug.god-mode", true)
	end },

	{ name = "04-filter-material", wait = 10, act = function()
		lf.test.assert(lf.lootfilter.load_yaml(PROFILE), "the profile loads")
		lf.test.assert_eq(lf.lootfilter.rule_count(), 2, "two rules")
		-- the editor opens from the loot window's Filter button (built with it)
		local pile = nil
		for i = 0, lf.items.containers() - 1 do
			local id = lf.items.container_id(i)
			if pile == nil and lf.items.container_items(id) > 0 then
				pile = id
			end
		end
		lf.test.assert(pile ~= nil, "a container")
		lf.test.assert(lf.items.open(pile), "its loot window")
		lf.test.assert(lf.ui.click("LootWindowFilterButton"), "the Filter button")
		swings = 0
	end, ready = function()
		if not lf.ui.is_open("loot-filter") then
			return false
		end
		swings = swings + 1
		if swings == 5 then
			-- the Field button through tier min, value min, per weight, weight min, tier max, to value max
			for _ = 1, 6 do
				lf.test.assert(lf.ui.click("LootFilterWindowField"), "the Field button")
			end
			lf.test.assert(lf.ui.click("LootFilterWindowRow1More"), "+ on the second rule")
		end
		return swings > 10
	end, check = function()
		local yaml = lf.lootfilter.to_yaml()
		lf.test.assert(string.find(yaml, "material", 1, true) ~= nil, "the material kind")
		lf.test.assert(string.find(yaml, "value-max: 60", 1, true) ~= nil, "value maximum moved by the Field button")
		lf.test.assert(string.find(yaml, "weight-min: 5", 1, true) ~= nil, "the weight minimum stayed")
		lf.ui.close("loot-filter")
		lf.ui.close("loot")
	end },

	{ name = "05-photo-stand", wait = 60, act = function()
		lf.world.advance_to_hour(12)
		lf.world.teleport_to("Daggerfall", "Daggerfall")
		swings = 0
	end, ready = function()
		if lf.world.space() ~= "exterior" then
			return false
		end
		swings = swings + 1
		if swings == 120 then
			lf.player.ready_weapon(false)
			lf.weather.set("sunny")
			lf.test.assert(lf.photo.enter(), "photo mode entered")
			lf.test.assert(lf.photo.step("camera", 1), "orbit the player")
		end
		return swings > 150
	end },

	{ name = "05-photo-pose", wait = 30, act = function()
		lf.test.assert(lf.photo.step("pose", 1), "the pose row")
		lf.test.assert_eq(lf.photo.value("pose"), "Bow", "a bow")
	end },

	{ name = "06-photo-fog", wait = 30, act = function()
		lf.test.assert(lf.photo.step("pose", -1), "standing again")
		lf.test.assert(lf.photo.shoot(), "a clear photo")
		swings = 0
	end, ready = function()
		if clear_photo == nil then
			if lf.photo.pending() then
				return false
			end
			clear_photo = lf.photo.last_path()
			lf.test.assert(clear_photo ~= nil, "the clear photo is written")
			lf.test.assert(lf.photo.set_weather("fog"), "fog set")
			return false
		end
		swings = swings + 1
		if swings == 240 then
			lf.test.assert(lf.photo.shoot(), "a foggy photo")
		end
		if swings > 240 and not lf.photo.pending() and lf.photo.last_path() ~= clear_photo then
			fog_photo = lf.photo.last_path()
			return true
		end
		return false
	end, check = function()
		lf.log("photos", clear_photo, fog_photo)
		lf.test.assert(fog_photo ~= nil, "the foggy photo is written")
		lf.test.assert(lf.photo.exit(), "photo mode left")
	end },

	{ name = "07-collections", wait = 10, act = function()
		local katana = lf.rules.give(KATANA, 3)
		lf.rules.give(SABER, 7)
		lf.test.assert(lf.items.equip(katana) ~= nil, "the katana is wielded")
		lf.player.ready_weapon(true)
		lf.test.assert(lf.transmog.open_collections(), "the collection opens")
		lf.test.assert(lf.transmog.collections_set("right-hand", "collected"), "the weapons page")
		lf.test.assert(lf.transmog.collections_select(0), "a look is picked")
	end, check = function()
		lf.log("preview row", lf.transmog.line("collections", "row", 0))
		lf.ui.close("collections")
	end },

	{ name = "08-aspect-hud", wait = 30, act = function()
		lf.config_set("video.aspect-correct", true)
		lf.config_set("video.aspect-correct-ui", true)
	end },

	{ name = "08-aspect-ui", wait = 20, act = function()
		lf.test.assert(lf.ui.open("inventory"), "the inventory")
	end, check = function()
		lf.ui.close("inventory")
		lf.config_set("video.aspect-correct-ui", false)
		lf.config_set("video.aspect-correct", false)
	end },

	{ name = "09-photo-jpeg", wait = 30, act = function()
		lf.config_set("photo.format", "jpeg")
		lf.test.assert(lf.photo.enter(), "photo mode again")
		lf.test.assert(lf.photo.shoot(), "a JPEG photo")
		swings = 0
	end, ready = function()
		swings = swings + 1
		return swings > 10 and not lf.photo.pending()
	end, check = function()
		local path = lf.photo.last_path()
		lf.log("jpeg", path, lf.photo.message())
		lf.test.assert(string.match(path, "%.jpg$") ~= nil, "the photo is a JPEG: " .. tostring(path))
		local meta = lf.photo.metadata(path)
		lf.test.assert(string.find(meta, "Camera.Mode", 1, true) ~= nil, "its text entries")
		lf.config_set("photo.format", "webp")
		lf.test.assert(lf.photo.shoot(), "a WebP photo")
	end },

	{ name = "10-photo-webp", wait = 30, ready = function()
		return not lf.photo.pending() and string.match(tostring(lf.photo.last_path()), "%.webp$") ~= nil
	end, check = function()
		local path = lf.photo.last_path()
		lf.log("webp", path)
		lf.test.assert(string.find(lf.photo.metadata(path), "Game\tlibrefall", 1, true) ~= nil, "its text entries")
		lf.test.assert(lf.photo.exit(), "photo mode left")
		lf.config_set("photo.format", "png")
	end },

	{ name = "11-survival-page", wait = 20, act = function()
		lf.config_set("survival.enabled", true)
		lf.survival.starting_pack()
		lf.survival.set("hunger", 400)
		lf.test.assert(lf.survival.window(), "the survival page")
		lf.test.assert(lf.survival.window_click("Use"), "Use")
	end, check = function()
		local lines = lf.survival.window_lines()
		lf.log("survival page", lines, lf.survival.window_status())
		lf.test.assert(string.find(lines, "The pack, ", 1, true) ~= nil, "the pack's heading")
		lf.test.assert(string.find(lines, "> Travel Rations x", 1, true) ~= nil, "the rations chosen")
		lf.test.assert(lf.survival.window_status() == "You eat the Travel Rations.", "eaten")
		lf.test.assert(lf.survival.window_click("Close"), "closed")
		lf.config_set("survival.enabled", false)
	end },
}

local index = 1
local phase = "act"
local frames = 0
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
			if step.before_shot then
				step.before_shot()
			end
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
