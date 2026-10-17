-- m9-models.lua - U9.3 in the game window: an added glTF model, a
-- billboard turned into a 3D model and a replaced ARCH3D model in
-- Privateer's Hold
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-window` (see tests/window/README.org).  The script
-- writes three small glTF files into the working directory (the
-- screenshot directory): a cube whose binary buffer is the base64 data
-- URI below (24 vertices with normals and UVs, 36 u16 indices, a 1 m
-- cube standing on its origin, the layout of
-- tests/fixtures/lf-test-gltf.c), scaled and coloured by its node and
-- material.  Then, one PNG per step:
--   01-hold-start      the quick start's view, nothing replaced
--   02-added-model     lf.models.register + lf.models.place: a red crate
--                      2.5 m ahead (an added model)
--   03-flat-model      lf.models.replace_flat(210, 1) + lf.spawn_flat: the
--                      light billboard as a tall green pillar beside it
--   04-replaced-door   the nearest door's ARCH3D model replaced
--                      (lf.models.replace), the Hold left and entered
--                      again so it is rebuilt, the player before that
--                      door: drawn as a blue slab
-- Windows hold the simulation, so the script advances from draw-hud.

local SHOT_LIMIT = 600

local CUBE = "AAAAPwAAAAAAAAC/AAAAPwAAgD8AAAC/AAAAPwAAgD8AAAA/AAAAPwAAAAAAAAA/AAAAvwAAAAAAAAA/AAAAvwAAgD8AAAA/AAAAvwAAgD8AAAC/AAAAvwAAAAAAAAC/AAAAvwAAgD8AAAC/AAAAvwAAgD8AAAA/AAAAPwAAgD8AAAA/AAAAPwAAgD8AAAC/AAAAPwAAAAAAAAC/AAAAPwAAAAAAAAA/AAAAvwAAAAAAAAA/AAAAvwAAAAAAAAC/AAAAvwAAAAAAAAA/AAAAPwAAAAAAAAA/AAAAPwAAgD8AAAA/AAAAvwAAgD8AAAA/AAAAvwAAgD8AAAC/AAAAPwAAgD8AAAC/AAAAPwAAAAAAAAC/AAAAvwAAAAAAAAC/AACAPwAAAAAAAAAAAACAPwAAAAAAAAAAAACAPwAAAAAAAAAAAACAPwAAAAAAAAAAAACAvwAAAAAAAAAAAACAvwAAAAAAAAAAAACAvwAAAAAAAAAAAACAvwAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAgD8AAAAAAAAAAAAAgD8AAAAAAAAAAAAAgD8AAAAAAAAAAAAAgL8AAAAAAAAAAAAAgL8AAAAAAAAAAAAAgL8AAAAAAAAAAAAAgL8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAAAAAAAAAAAAIC/AAAAAAAAAAAAAIC/AAAAAAAAAAAAAIC/AAAAAAAAAAAAAIC/AAAAAAAAgD8AAIA/AACAPwAAgD8AAAAAAAAAAAAAAAAAAAAAAACAPwAAgD8AAIA/AACAPwAAAAAAAAAAAAAAAAAAAAAAAIA/AACAPwAAgD8AAIA/AAAAAAAAAAAAAAAAAAAAAAAAgD8AAIA/AACAPwAAgD8AAAAAAAAAAAAAAAAAAAAAAACAPwAAgD8AAIA/AACAPwAAAAAAAAAAAAAAAAAAAAAAAIA/AACAPwAAgD8AAIA/AAAAAAAAAAAAAAAAAAABAAIAAAACAAMABAAFAAYABAAGAAcACAAJAAoACAAKAAsADAANAA4ADAAOAA8AEAARABIAEAASABMAFAAVABYAFAAWABcA"

-- writes a glTF file: the cube scaled by @scale (x, y, z) with a
-- material named @material (nil: unnamed) of colour @rgba
local function write_cube(path, scale, material, rgba)
	local name = ""
	if material ~= nil then
		name = string.format('"name":"%s",', material)
	end
	local json = string.format(
		'{"asset":{"version":"2.0","generator":"m9-models.lua"},' ..
		'"scene":0,"scenes":[{"nodes":[0]}],' ..
		'"nodes":[{"mesh":0,"scale":[%g,%g,%g]}],' ..
		'"buffers":[{"byteLength":840,"uri":"data:application/octet-stream;base64,%s"}],' ..
		'"bufferViews":[{"buffer":0,"byteLength":768},{"buffer":0,"byteOffset":768,"byteLength":72}],' ..
		'"accessors":[' ..
		'{"bufferView":0,"componentType":5126,"count":24,"type":"VEC3"},' ..
		'{"bufferView":0,"byteOffset":288,"componentType":5126,"count":24,"type":"VEC3"},' ..
		'{"bufferView":0,"byteOffset":576,"componentType":5126,"count":24,"type":"VEC2"},' ..
		'{"bufferView":1,"componentType":5123,"count":36,"type":"SCALAR"}],' ..
		'"meshes":[{"primitives":[{"attributes":{"POSITION":0,"NORMAL":1,"TEXCOORD_0":2},' ..
		'"indices":3,"material":0}]}],' ..
		'"materials":[{%s"pbrMetallicRoughness":{"baseColorFactor":[%g,%g,%g,1]}}]}',
		scale[1], scale[2], scale[3], CUBE, name, rgba[1], rgba[2], rgba[3])
	local file = assert(io.open(path, "w"))
	file:write(json)
	file:close()
end

write_cube("m9-crate.gltf", { 1, 1, 1 }, nil, { 0.8, 0.1, 0.1 })
write_cube("m9-pillar.gltf", { 0.3, 2.5, 0.3 }, nil, { 0.1, 0.8, 0.2 })
write_cube("m9-door.gltf", { 1.6, 2.4, 0.4 }, nil, { 0.15, 0.25, 0.9 })

lf.test.assert_eq(lf.world.space(), "dungeon", "a new game starts inside the dungeon")
lf.config_set("debug.god-mode", true)

local function dismiss_messages()
	local guard = 0
	while lf.ui.is_open("message-box") and guard < 16 do
		lf.ui.close("message-box")
		guard = guard + 1
	end
end

-- a point @distance ahead of the player's feet along the look, @side to the right
local function ahead(distance, side)
	local yaw = math.rad(lf.player.yaw())
	local fx, fz = math.sin(yaw), math.cos(yaw)
	local rx, rz = -fz, fx
	return lf.player.x() + fx * distance + rx * side, lf.player.y(),
	       lf.player.z() + fz * distance + rz * side
end

local models_before = 0
local door_model = 0

local steps = {
	{ name = "01-hold-start", wait = 90,
	  act = function()
		dismiss_messages()
	  end },
	{ name = "02-added-model", wait = 30,
	  act = function()
		dismiss_messages()
		models_before = lf.models.count()
		lf.test.assert(lf.models.register("m9-crate", "m9-crate.gltf"), "the crate is registered")
		local x, y, z = ahead(2.5, 0)
		local index = lf.models.place("m9-crate", x, y, z, 30)
		lf.log("crate", index, x, y, z)
	  end,
	  check = function()
		lf.test.assert_eq(lf.models.count(), models_before + 1, "the crate is one of the scene's models")
	  end },
	{ name = "03-flat-model", wait = 30,
	  act = function()
		dismiss_messages()
		models_before = lf.models.count()
		lf.test.assert(lf.models.replace_flat(210, 1, "m9-pillar.gltf"), "the light flat is replaced")
		local x, y, z = ahead(3.0, 1.2)
		lf.spawn_flat(210, 1, x, y, z)
	  end,
	  check = function()
		lf.test.assert_eq(lf.models.count(), models_before + 1,
		                  "the spawned flat draws as a model")
	  end },
	{ name = "04-replaced-door", wait = 240,
	  act = function()
		dismiss_messages()
		local door = lf.world.nearest("door")
		lf.test.assert(door ~= nil, "Privateer's Hold has a door")
		door_model = lf.models.object_model(door)
		lf.log("door model", door_model)
		lf.test.assert(door_model > 0, "the door has an ARCH3D model")
		lf.test.assert(lf.models.replace(door_model, "m9-door.gltf"), "the door model is replaced")
		-- rebuilt from scratch: out and in again
		lf.world.exit()
		lf.world.enter_dungeon("Privateer's Hold")
		local again = lf.world.nearest("door")
		lf.test.assert(again ~= nil, "the rebuilt Hold has its door")
		lf.player.approach(again, 2.5)
	  end,
	  check = function()
		dismiss_messages()
		lf.test.assert(lf.models.is_replaced(door_model), "the builders took the replacement")
		lf.test.assert(lf.models.loaded() >= 1, "a model file was loaded")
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
