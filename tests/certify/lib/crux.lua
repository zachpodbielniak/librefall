-- crux.lua - the certification's walk through the Mantellan Crux
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Loaded with `local crux = require("lib.crux")` by lib/mainquest.lua.
-- Not a certification itself.
--
-- S0000016 sends the player into the Mantellan Crux; the quest goes on
-- when the Crux's last object (its RDB action sets global 36) is
-- activated.  crux.walk() crosses the Crux as a player does, from where
-- the quest put them:
--
--   1. The map.  The dungeon's walk grid (lf.nav) is sampled over the
--      Crux's extent: every floor sample with its connected region.
--      Regions join by drops (a floor within 1.5 m sideways and 0.4 ..
--      12 m below a sample of another region: the player walks off the
--      edge and falls), by the Crux's teleporters (an RDB "teleport"
--      action set off by walking onto it or activating it, the arrival
--      its next object) and by its riddles (a "show text with input"
--      action whose right answer runs the chain on to a teleporter).
--   2. The route.  Dijkstra from the player's region to the last
--      object's: drops, teleporters and riddles cost their walk; a use a
--      flight with Levitate reaches from where the player stands
--      (lf.nav.fly_reach) costs more than a walk; and a region nothing
--      joins (a moving bridge at rest, a sealed chamber) is crossed by
--      carrying the player to the next object's standing point
--      (lf.player.teleport), at a cost far above any walk or flight, so
--      the route carries only where the map has no way.  Before a carry
--      the levers in reach are pulled and the lifts in reach ridden.
--   3. The walk.  Inside a region the player walks the walk grid's path
--      (lf.nav.path, lf.player.walk_to waypoint by waypoint); a drop is
--      a walk off the edge; a teleporter is walked onto (walk-on
--      triggers) or activated (lf.player.activate: the player's own
--      activation ray and trigger flags); a riddle is activated, its
--      question read (lf.mainquest.question) and answered
--      (lf.mainquest.answers: the answers TEXT.RSC accepts) through the
--      main quest's riddle path; a flight casts Levitate and flies with
--      lf.player.fly_to; a lift is walked onto and ridden until it rests;
--      the last object is activated by the player.
--
-- What the walk did is logged ("crux: ...") and counted: crux.stats
-- (metres walked, drops, teleporters, riddles, levers, rides, flights,
-- carries).  The walk
-- asserts that the global was set by the player's activation of the
-- last object.

local crux = {}

-- the map's sampling (metres): a column every SAMPLE_XZ, a projection
-- every SAMPLE_Y down the column (lf.nav.project looks 3 m down)
local SAMPLE_XZ = 1.5
local SAMPLE_Y = 3.0
-- a drop: sideways within DROP_REACH, down 0.42 .. DROP_MAX
local DROP_REACH = 1.6
local DROP_MAX = 12.0
-- a jump (G7): a running jump across a gap to another region's floor,
-- JUMP_MIN .. JUMP_REACH metres sideways, at most JUMP_RISE up (a drop
-- covers what is just below a ledge)
local JUMP_MIN = 0.5
local JUMP_REACH = 3.2
local JUMP_RISE = 0.9
-- the cost of carrying the player across a gap the map cannot join: a
-- base far above a walk, and more per metre than any route of the
-- Crux's own teleporters, so carries stay few and short
local CARRY_BASE = 50.0
local CARRY_PER_M = 5.0
-- a flight with Levitate: dearer than a walk or the Crux's own
-- teleporters (a player keeps to their feet where they can), far
-- cheaper than a carry
local FLY_BASE = 10.0
local FLY_PER_M = 0.5
-- the walk grid's search limit for long paths
local PATH_SEARCH = 2000000
-- ticks a waypoint may take, a teleporter may take to fire
local WAYPOINT_TICKS = 600
local FIRE_TICKS = 120

-- the classic trigger flags (LF_ACTION_TRIGGER_FLAG_*)
local WALK_TRIGGERS = { [1] = true, [3] = true, [8] = true, [9] = true }
local DIRECT_TRIGGERS = { [2] = true, [6] = true, [8] = true, [9] = true }

crux.stats = nil

-- whether a crossing searches the levers' order (crux.solver(), below)
-- before its first carry.  The search is deterministic (--seed 1): on
-- the same data and options every crossing's search replays the same
-- orders to the same result, and it costs minutes of replays per
-- crossing (tens of minutes with ai.navigation=navmesh, which bakes a
-- mesh per replay).  cert-mainquest.lua certifies it; the scripts that
-- cross the Crux again (cert-save.lua, cert-endings-*.lua) turn it off,
-- and their crossings pull the levers in reach once each before a carry
-- (the walk's own rule, also what follows a fruitless search).
crux.lever_search = true

-- G7: the richer map crux.search() reads: running jumps between regions,
-- and objects used from the floor round them as well as from the grid
-- right under them.  It over-approximates the walk (on the real data the
-- walk's jumps and activations from 2 m away often fail), so the walks
-- (the certification's, tests/play/g7-crux-levers.lua's) keep it off.
crux.rich_map = false

local function log(...)
	lf.log("crux:", ...)
end

local function parse3(text)
	local x, y, z = string.match(text, "^([^,]+),([^,]+),([^,]+)")
	return tonumber(x), tonumber(y), tonumber(z)
end

local function dist(a, b)
	local dx, dy, dz = a.x - b.x, a.y - b.y, a.z - b.z
	return math.sqrt(dx * dx + dy * dy + dz * dz)
end

-- the player's feet
local function feet()
	return { x = lf.player.x(), y = lf.player.y(), z = lf.player.z() }
end

-- the floor a player stands on to use the object at @p: the walk grid's
-- sample under the object, or beside it, up to @depth metres down
-- (default 4; a teleporter's arrival may hang in the air: 16)
local function standing_point(p, depth)
	local offsets = { { 0, 0 }, { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 },
	                  { 1.5, 1.5 }, { -1.5, 1.5 }, { 1.5, -1.5 }, { -1.5, -1.5 } }
	for k = 0, math.floor((depth or 4) * 2) do
		for _, o in ipairs(offsets) do
			local x, y, z = p.x + o[1], p.y - k * 0.5, p.z + o[2]
			local region = lf.nav.region(x, y, z)
			if region ~= 0 then
				local sx, sy, sz = parse3(lf.nav.project(x, y, z))
				return { x = sx, y = sy, z = sz, region = region }
			end
		end
	end
	return nil
end

-- where a player stands to activate the object at @p (G7): the floor
-- within ACT_REACH of it sideways and up to 3 m below, in the largest
-- region there; an object on a pedestal or a ledge top has a few walk
-- grid samples of its own right under it, which no walk reaches, while
-- the player activates it from the floor round it (the nearest sample of
-- that region; standing_point() when there is no floor round it)
local ACT_REACH = 2.2
local function activation_point(p, regions)
	local best, best_size, best_d = nil, -1, nil
	for _, radius in ipairs({ 0.0, 0.75, 1.5, ACT_REACH }) do
		for k = 0, (radius == 0.0 and 0 or 7) do
			local a = k * math.pi / 4
			local x, z = p.x + radius * math.cos(a), p.z + radius * math.sin(a)
			for drop = 0, 6 do
				local y = p.y - drop * 0.5
				local region = lf.nav.region(x, y, z)
				if region ~= 0 then
					local sx, sy, sz = parse3(lf.nav.project(x, y, z))
					local size = regions[region] ~= nil and #regions[region] or 0
					local d = math.sqrt((sx - p.x) ^ 2 + (sz - p.z) ^ 2)
					if size > best_size or (size == best_size and d < best_d) then
						best, best_size, best_d = { x = sx, y = sy, z = sz, region = region }, size, d
					end
					break
				end
			end
		end
	end
	return best or standing_point(p)
end

-- the places a player may activate the object at @p from: the floor round
-- it (activation_point()) and, when it lies in another region, the walk
-- grid right under it (standing_point(): the top of a pedestal reached by
-- a jump or a flight); each is its own use or lever entry
local function stands_of(p, regions)
	local out = {}
	local a = activation_point(p, regions)
	local b = standing_point(p)
	if a ~= nil then
		out[#out + 1] = a
	end
	if b ~= nil and (a == nil or b.region ~= a.region) then
		out[#out + 1] = b
	end
	return out
end

local function object_pos(id)
	return { x = lf.world.object_x(id), y = lf.world.object_y(id), z = lf.world.object_z(id) }
end

-- the action of @id as kind, magnitude, next id (nil without one)
local function action_of(id)
	local text = lf.world.object_action(id)
	if text == nil then
		return nil
	end
	local kind, magnitude, nextid = string.match(text, "^([^,]+),(-?%d+),(%d+)$")
	return kind, tonumber(magnitude), nextid
end

-- --- 1. the map ---

-- the objects of the space with an action: id -> {kind, mag, next, trigger, pos}
-- the ids of @objects in a fixed order: pairs() over string keys follows
-- LuaJIT's string hashes, which are seeded per process, so the uses and
-- levers (and with them the route's ties) would come in a different
-- order on every run
local function sorted_ids(objects)
	local ids = {}
	for id, _ in pairs(objects) do
		ids[#ids + 1] = id
	end
	table.sort(ids, function(a, b)
		return tostring(a) < tostring(b)
	end)
	return ids
end

local function read_objects()
	local objects = {}
	for i = 0, lf.world.object_count() - 1 do
		local id = lf.world.object_id(i)
		local kind, magnitude, nextid = action_of(id)
		if kind ~= nil then
			objects[id] = { id = id, kind = kind, mag = magnitude, next = nextid,
			                trigger = lf.world.object_trigger(id), pos = object_pos(id) }
		end
	end
	return objects
end

-- where a chain started at @id ends: a teleporter's arrival, the last
-- object (global 36) or nothing; a riddle stops the chain unless it is
-- the first object (its answer runs it on)
local function chain_end(objects, id, global)
	local seen = {}
	local cur = id
	while cur ~= nil and cur ~= "0" and objects[cur] ~= nil and not seen[cur] do
		seen[cur] = true
		local o = objects[cur]
		if o.kind == "teleport" then
			if o.next == "0" then
				return nil
			end
			return "teleport", o.next
		end
		if o.kind == "set-global-var" and o.mag == global then
			return "global", cur
		end
		if o.kind == "show-text-with-input" and cur ~= id then
			return nil
		end
		cur = o.next
	end
	return nil
end

-- samples the walk grid over the objects' extent: region -> samples
local function sample_map(objects)
	local minx, maxx, miny, maxy, minz, maxz = 1e9, -1e9, 1e9, -1e9, 1e9, -1e9
	for _, o in pairs(objects) do
		minx, maxx = math.min(minx, o.pos.x), math.max(maxx, o.pos.x)
		miny, maxy = math.min(miny, o.pos.y), math.max(maxy, o.pos.y)
		minz, maxz = math.min(minz, o.pos.z), math.max(maxz, o.pos.z)
	end
	local regions = {}
	local cells = {}
	local count = 0
	for x = minx - 15, maxx + 15, SAMPLE_XZ do
		for z = minz - 15, maxz + 15, SAMPLE_XZ do
			local last = nil
			for y = maxy + 15, miny - 15, -SAMPLE_Y do
				local p = lf.nav.project(x, y, z)
				if p ~= nil and p ~= last then
					last = p
					local sx, sy, sz = parse3(p)
					local region = lf.nav.region(sx, sy, sz)
					if region ~= 0 then
						local s = { x = sx, y = sy, z = sz, region = region }
						regions[region] = regions[region] or {}
						table.insert(regions[region], s)
						local k = math.floor(sx / DROP_REACH) .. ":" .. math.floor(sz / DROP_REACH)
						cells[k] = cells[k] or {}
						table.insert(cells[k], s)
						count = count + 1
					end
				end
			end
		end
	end
	return regions, cells, count
end

-- whether the column of sample @t is open up to height @y: no floor of
-- the upper level lies right above it (else it is a room below, not the
-- foot of a ledge)
local function open_above(t, y)
	local p = lf.nav.project(t.x, y + 0.3, t.z)
	if p == nil then
		return true
	end
	local px, py, pz = parse3(p)
	return not (math.abs(px - t.x) < 0.3 and math.abs(pz - t.z) < 0.3 and math.abs(py - y) < 0.6)
end

-- drop edges: region -> list of {to, from sample, to sample}
local function find_drops(regions, cells)
	local drops = {}
	for region, list in pairs(regions) do
		local best = {}
		for _, s in ipairs(list) do
			local cx, cz = math.floor(s.x / DROP_REACH), math.floor(s.z / DROP_REACH)
			for dx = -1, 1 do
				for dz = -1, 1 do
					for _, t in ipairs(cells[(cx + dx) .. ":" .. (cz + dz)] or {}) do
						local fall = s.y - t.y
						if t.region ~= region and fall > 0.42 and fall <= DROP_MAX and
						   math.abs(s.x - t.x) <= DROP_REACH and math.abs(s.z - t.z) <= DROP_REACH and
						   (best[t.region] == nil or fall < best[t.region].fall) and
						   open_above(t, s.y) then
							-- the shortest fall into each lower region
							best[t.region] = { to = t.region, from = s, land = t, fall = fall }
						end
					end
				end
			end
		end
		drops[region] = {}
		for _, d in pairs(best) do
			table.insert(drops[region], d)
		end
	end
	return drops
end

-- jump edges (G7): region -> list of {to, from sample, land sample, gap};
-- the shortest gap into each other region within a running jump, with
-- headroom over the landing
local function find_jumps(regions, cells)
	local jumps = {}
	local span = math.ceil(JUMP_REACH / DROP_REACH)
	for region, list in pairs(regions) do
		local best = {}
		for _, s in ipairs(list) do
			local cx, cz = math.floor(s.x / DROP_REACH), math.floor(s.z / DROP_REACH)
			for dx = -span, span do
				for dz = -span, span do
					for _, t in ipairs(cells[(cx + dx) .. ":" .. (cz + dz)] or {}) do
						local rise = t.y - s.y
						local gap = math.sqrt((s.x - t.x) ^ 2 + (s.z - t.z) ^ 2)
						if t.region ~= region and gap >= JUMP_MIN and gap <= JUMP_REACH and
						   rise <= JUMP_RISE and rise >= -DROP_MAX and
						   (best[t.region] == nil or gap < best[t.region].gap) and
						   open_above(t, math.max(s.y, t.y) + 1.0) then
							best[t.region] = { to = t.region, from = s, land = t, gap = gap, rise = rise }
						end
					end
				end
			end
		end
		jumps[region] = {}
		for _, j in pairs(best) do
			table.insert(jumps[region], j)
		end
	end
	return jumps
end

-- the uses of objects: list of {region, stand, kind ("teleport", "riddle",
-- "final"), id, arrival}
local function find_uses(objects, global, regions)
	local uses = {}
	for _, id in ipairs(sorted_ids(objects)) do
		local o = objects[id]
		local how = nil
		local what, target
		if o.kind == "show-text-with-input" and DIRECT_TRIGGERS[o.trigger] then
			what, target = chain_end(objects, o.next, global)
			how = "riddle"
		elseif WALK_TRIGGERS[o.trigger] or DIRECT_TRIGGERS[o.trigger] then
			what, target = chain_end(objects, id, global)
			-- activated when it can be (2, 6, 8, 9), else walked onto (1)
			-- or into (3)
			how = DIRECT_TRIGGERS[o.trigger] and "activate" or "walk-on"
		end
		if how ~= nil and what ~= nil then
			local arrival = what == "teleport" and standing_point(object_pos(target), 16) or nil
			for _, stand in ipairs((how == "walk-on" or not crux.rich_map) and { standing_point(o.pos) } or
	                       stands_of(o.pos, regions)) do
				local use = { id = id, how = how, what = what, stand = stand, region = stand.region,
				              arrival = arrival }
				if what ~= "teleport" or use.arrival ~= nil then
					table.insert(uses, use)
				end
			end
		end
	end
	return uses
end

-- the levers: objects the player activates whose chain moves something
-- (platforms, bridges, lifts, doors) and teleports nobody, riddles whose
-- answer does: list of {id, stand, region}
local MOVERS = {
	["translation"] = true, ["rotation"] = true, ["positive-x"] = true, ["negative-x"] = true,
	["positive-y"] = true, ["negative-y"] = true, ["positive-z"] = true, ["negative-z"] = true,
	["open-door"] = true, ["close-door"] = true, ["unlock-door"] = true
}

local function find_levers(objects, regions)
	local levers = {}
	for _, id in ipairs(sorted_ids(objects)) do
		local o = objects[id]
		-- a lever is activated; a lift or a moving floor (walked onto)
		-- carries whoever stands on it
		local ride = not DIRECT_TRIGGERS[o.trigger] and WALK_TRIGGERS[o.trigger] and MOVERS[o.kind]
		if DIRECT_TRIGGERS[o.trigger] or ride then
			-- a riddle's chain goes on from its next object once answered
			local riddle = o.kind == "show-text-with-input"
			local seen = riddle and { [id] = true } or {}
			local cur = riddle and o.next or id
			local moves = false
			local teleports = false
			while cur ~= nil and cur ~= "0" and objects[cur] ~= nil and not seen[cur] do
				seen[cur] = true
				if MOVERS[objects[cur].kind] then
					moves = true
				end
				if objects[cur].kind == "teleport" or objects[cur].kind == "set-global-var" then
					teleports = true
				end
				cur = objects[cur].next
			end
			if moves and not teleports then
				for _, stand in ipairs((ride or not crux.rich_map) and { standing_point(o.pos) } or
				                       stands_of(o.pos, regions)) do
					table.insert(levers, { id = id, stand = stand, region = stand.region,
					                       how = ride and "ride" or "activate" })
				end
			end
		end
	end
	return levers
end

-- the whole picture of the Crux as it stands now
local function build_map(global)
	local objects = read_objects()
	local regions, cells, count = sample_map(objects)
	local map = { objects = objects, regions = regions, count = count }
	map.drops = find_drops(regions, cells)
	map.jumps = crux.rich_map and find_jumps(regions, cells) or {}
	map.uses = find_uses(objects, global, regions)
	map.levers = find_levers(objects, regions)
	map.centre = {}
	for region, list in pairs(regions) do
		local c = { x = 0, y = 0, z = 0 }
		for _, sample in ipairs(list) do
			c.x, c.y, c.z = c.x + sample.x, c.y + sample.y, c.z + sample.z
		end
		map.centre[region] = { x = c.x / #list, y = c.y / #list, z = c.z / #list }
	end
	return map
end

-- --- 2. the route ---

-- Dijkstra over regions from @start; @goal_region is a region, or "goal"
-- for the last object; @carry allows carries.  Returns the moves
-- {kind = "drop"|"use"|"carry", ...} or nil.
local function plan(map, start, goal_region, carry)
	local edges = {}
	local function add(from, edge)
		edges[from] = edges[from] or {}
		table.insert(edges[from], edge)
	end
	for region, list in pairs(map.drops) do
		for _, d in ipairs(list) do
			-- a drop that landed elsewhere before is not taken again
			if not map.bad[region .. ">" .. d.to] then
				add(region, { to = d.to, cost = d.fall + 2.0, move = { kind = "drop", drop = d } })
			end
		end
	end
	-- G7: running jumps over gaps, dearer than a walk off a ledge
	for region, list in pairs(map.jumps or {}) do
		for _, j in ipairs(list) do
			if not map.bad["jump:" .. region .. ">" .. j.to] then
				add(region, { to = j.to, cost = j.gap + 4.0, move = { kind = "jump", jump = j } })
			end
		end
	end
	-- uses: from their region to the arrival's (the last object: to
	-- "goal"); with @carry every region may carry to a use's standing point
	for _, u in ipairs(map.uses) do
		local to = u.what == "teleport" and u.arrival.region or "goal"
		-- a teleporter taken before costs more each time: no loops; one
		-- the walk could not reach from here is not offered again
		if not map.bad["use:" .. u.region .. ">" .. u.id] then
			add(u.region, { to = to, cost = 1.0 + 300.0 * (map.used[u.id] or 0),
			                move = { kind = "use", use = u } })
		end
		-- a use the player reaches levitating from where they stand
		if map.flyable ~= nil and map.flyable[u.id] and u.region ~= start then
			add(start, { to = u.region, move = { kind = "fly", use = u },
			             cost = FLY_BASE + FLY_PER_M * dist(map.from, u.stand) })
		end
		if carry then
			for region, _ in pairs(map.regions) do
				if region ~= u.region then
					add(region, { to = u.region, move = { kind = "carry", use = u },
					              cost = CARRY_BASE + CARRY_PER_M * dist(map.centre[region], u.stand) })
				end
			end
		end
	end
	local cost = { [start] = 0 }
	local prev = {}
	local done = {}
	while true do
		local best, best_cost = nil, nil
		for node, c in pairs(cost) do
			-- equal costs: the smaller node (ties do not follow pairs())
			if not done[node] and (best_cost == nil or c < best_cost or
			   (c == best_cost and tostring(node) < tostring(best))) then
				best, best_cost = node, c
			end
		end
		if best == nil or best == goal_region then
			break
		end
		done[best] = true
		for _, e in ipairs(edges[best] or {}) do
			local c = best_cost + e.cost
			if cost[e.to] == nil or c < cost[e.to] then
				cost[e.to] = c
				prev[e.to] = { from = best, move = e.move }
			end
		end
	end
	if cost[goal_region] == nil then
		return nil
	end
	local moves = {}
	local node = goal_region
	while prev[node] ~= nil do
		table.insert(moves, 1, prev[node].move)
		node = prev[node].from
	end
	return moves
end

-- --- 3. the walk ---

-- the nearest action door within @range of @p, nil without one
local function nearest_door(p, range)
	local best, best_d = nil, range
	for i = 0, lf.world.object_count() - 1 do
		local id = lf.world.object_id(i)
		if lf.world.object_kind(id) == "door" then
			local d = dist(p, object_pos(id))
			if d < best_d then
				best, best_d = id, d
			end
		end
	end
	return best
end

-- a step function walking the player along the walk grid to @goal
-- (through action doors, opened on the way); returns "done", "stalled"
-- or nil while walking
local function walker(goal, tolerance)
	local opened = {}
	local waypoints = nil
	local index = 1
	local ticks = 0
	local last = nil
	local still = 0
	return function()
		if waypoints == nil then
			local f = feet()
			local path = lf.nav.path(f.x, f.y, f.z, goal.x, goal.y, goal.z, PATH_SEARCH, true)
			waypoints = {}
			if path ~= nil then
				local values = {}
				for v in string.gmatch(path, "[^,]+") do
					values[#values + 1] = tonumber(v)
				end
				for i = 1, #values - 2, 3 do
					waypoints[#waypoints + 1] = { x = values[i], y = values[i + 1], z = values[i + 2] }
				end
			end
			if path == nil then
				log(string.format("no walk-grid path from %.1f,%.1f,%.1f to %.1f,%.1f,%.1f",
				                  f.x, f.y, f.z, goal.x, goal.y, goal.z))
			end
			waypoints[#waypoints + 1] = goal
			index = 1
			last = f
		end
		local w = waypoints[index]
		if w == nil then
			lf.player.stop()
			return "done"
		end
		local f = feet()
		local flat = math.sqrt((f.x - w.x) ^ 2 + (f.z - w.z) ^ 2)
		if flat <= (index == #waypoints and tolerance or 0.6) and math.abs(f.y - w.y) < 2.0 then
			crux.stats.walked = crux.stats.walked + dist(last, f)
			last = f
			index = index + 1
			ticks = 0
			still = 0
			return nil
		end
		if not lf.player.walking() then
			lf.player.walk_to(w.x, w.z, 0.3)
		end
		ticks = ticks + 1
		if dist(last, f) < 0.02 * ticks then
			still = still + 1
		else
			still = 0
		end
		-- held up: a closed door in the way is opened, as a player would
		if still == 90 and not opened[index] then
			opened[index] = true
			local door = nearest_door(f, 3.0)
			if door ~= nil then
				lf.player.stop()
				lf.player.face(door)
				log("opened the door", door, ":", tostring(lf.player.activate()))
				crux.stats.doors = crux.stats.doors + 1
				still = 0
				ticks = 0
				return nil
			end
		end
		if ticks > WAYPOINT_TICKS or still > 240 then
			lf.player.stop()
			crux.stats.walked = crux.stats.walked + dist(last, f)
			return "stalled"
		end
		return nil
	end
end

-- the Levitate spell of SPELLS.STD the player flies the gaps with
local LEVITATE_ID = 4
local LEVITATE_NAME = "Levitate"
-- a flight ends within FLY_REACH of its goal; one that makes no
-- headway for FLY_STALL ticks is planned again, FLY_REPLANS times
local FLY_REACH = 0.3
local FLY_STALL = 120
local FLY_REPLANS = 3
-- the flight searches' lattice points (LF_FLIGHT_PATH_DEFAULT_SEARCH,
-- which lf.player.fly_to() uses)
local FLY_SEARCH = 400000

-- the spellbook's Levitate, learned once (a player buys it at the Mages
-- Guild before the Crux, which cannot be crossed without it)
local function levitate_spell()
	for i = 0, lf.magic.spell_count() - 1 do
		if lf.magic.spell_name(i) == LEVITATE_NAME then
			return i
		end
	end
	local index = lf.magic.learn(LEVITATE_ID)
	log("learned " .. LEVITATE_NAME)
	return index
end

-- a step function flying the player to @goal with Levitate: cast,
-- lf.player.fly_to() (the route through the Crux's collision, steered
-- by the engine), planned again when it makes no headway, then the
-- spell wears off over the landing spot; returns "done", "failed" (no
-- route, or the spell refused) or nil while flying
local function flyer(goal)
	local phase = "cast"
	local still = 0
	local best = nil
	local replans = 0
	local ticks = 0
	local start = nil
	local function fly()
		still = 0
		best = nil
		return lf.player.fly_to(goal.x, goal.y + 0.05, goal.z, FLY_REACH)
	end
	return function()
		ticks = ticks + 1
		if phase == "cast" then
			lf.player.stop()
			start = feet()
			if not lf.magic.has_effect(LEVITATE_NAME) and not lf.magic.cast(levitate_spell()) then
				log("the player could not cast " .. LEVITATE_NAME)
				return "failed"
			end
			if not fly() then
				log(string.format("no flight from %.1f,%.1f,%.1f to %.1f,%.1f,%.1f", start.x, start.y,
				                  start.z, goal.x, goal.y, goal.z))
				return "failed"
			end
			log(string.format("levitating %.1f m to %.1f,%.1f,%.1f", dist(start, goal), goal.x, goal.y,
			                  goal.z))
			phase = "fly"
			return nil
		end
		if phase == "fly" then
			local f = feet()
			if not lf.player.flying() then
				crux.stats.flights = crux.stats.flights + 1
				crux.stats.flown = crux.stats.flown + dist(start, f)
				phase = "land"
				ticks = 0
				return nil
			end
			-- the spell wore off in the air: cast it again
			if not lf.magic.has_effect(LEVITATE_NAME) and not lf.magic.cast(levitate_spell()) then
				log("the player could not cast " .. LEVITATE_NAME .. " again")
				lf.player.stop()
				return "failed"
			end
			local d = dist(f, goal)
			if best == nil or d < best - 0.05 then
				best = d
				still = 0
			else
				still = still + 1
			end
			if still > FLY_STALL then
				-- pushed off the route (a moving platform): plan again
				replans = replans + 1
				lf.player.stop()
				if replans > FLY_REPLANS or not fly() then
					log("the flight stalled")
					return "failed"
				end
			end
			return nil
		end
		-- the landing: hover over the spot until the spell wears off,
		-- then settle on the floor
		if lf.magic.has_effect(LEVITATE_NAME) then
			lf.magic.run_rounds(1)
			return nil
		end
		if lf.player.grounded() or ticks > FIRE_TICKS then
			lf.player.look(lf.player.yaw(), 0)
			return "done"
		end
		return nil
	end
end

-- carries the player to @p (a gap the map cannot cross on foot)
local function carry(p, why)
	local f = feet()
	crux.stats.carries = crux.stats.carries + 1
	crux.stats.carried = crux.stats.carried + dist(f, p)
	log(string.format("carried %.1f m to %.1f,%.1f,%.1f (%s)", dist(f, p), p.x, p.y, p.z, why))
	lf.player.stop()
	lf.player.teleport(p.x, p.y + 0.05, p.z)
end

-- a step function performing one move; returns "done" when it is over
local function performer(move, global)
	local rest = nil
	local sub = nil
	local phase = "go"
	local ticks = 0
	local tries = 0
	return function()
		ticks = ticks + 1
		if move.kind == "fly" then
			-- no walk joins these parts: the player levitates across
			sub = sub or flyer(move.use.stand)
			return sub()
		end
		if move.kind == "carry" then
			carry(move.use.stand, move.why or "no walk, teleporter or flight joins these parts of the Crux")
			return "done"
		end
		if move.kind == "jump" then
			-- G7: to the edge, then a running jump towards the landing
			if phase == "go" then
				sub = sub or walker(move.jump.from, 0.3)
				local r = sub()
				if r == "stalled" then
					log("the walk to a jump stalled")
					return "failed"
				end
				if r == "done" then
					phase = "leap"
					ticks = 0
					local yaw = math.deg(math.atan2(move.jump.land.x - move.jump.from.x,
					                                move.jump.land.z - move.jump.from.z))
					lf.player.look(yaw, 0)
					lf.player.move(1, 0, true)
				end
				return nil
			end
			if phase == "leap" then
				if ticks == 4 then
					lf.player.jump()
				end
				if ticks > 12 then
					phase = "land"
				end
				return nil
			end
			if lf.player.grounded() or ticks > FIRE_TICKS * 2 then
				lf.player.stop()
				local f = feet()
				local now = lf.nav.region(f.x, f.y, f.z)
				if now == move.jump.to then
					crux.stats.jumps = (crux.stats.jumps or 0) + 1
					log(string.format("jumped %.1f m to %.1f,%.1f,%.1f", move.jump.gap, f.x, f.y, f.z))
					return "done"
				end
				log(string.format("the jump of %.1f m landed in region %s, not %s", move.jump.gap,
				                  tostring(now), tostring(move.jump.to)))
				return "failed"
			end
			return nil
		end
		if move.kind == "drop" then
			if phase == "go" then
				sub = sub or walker(move.drop.from, 0.4)
				local r = sub()
				if r == "stalled" then
					log("the walk to a ledge stalled")
					return "failed"
				end
				if r == "done" then
					phase = "fall"
					ticks = 0
					lf.player.walk_to(move.drop.land.x, move.drop.land.z, 0.4)
				end
				return nil
			end
			-- off the edge and down: wherever it lands, the next decision
			-- plans from there
			local f = feet()
			if lf.player.grounded() and f.y < move.drop.from.y - 0.4 then
				crux.stats.drops = crux.stats.drops + 1
				log(string.format("dropped %.1f m", move.drop.from.y - f.y))
				lf.player.stop()
				return "done"
			elseif ticks > FIRE_TICKS * 3 then
				log("the walk off the ledge did not fall")
				lf.player.stop()
				return "failed"
			end
			return nil
		end
		-- a use or a lever: walk to its standing point, then use it
		local thing = move.use or move.lever
		local how = move.use and move.use.how or move.lever.how
		if phase == "go" then
			sub = sub or walker(thing.stand, (how == "walk-on" or how == "ride") and 0.3 or 1.2)
			local r = sub()
			if r == "stalled" then
				log("the walk to", thing.id, "stalled")
				return "failed"
			end
			if r == "done" then
				phase = "use"
			end
			return nil
		end
		if phase == "use" and how == "ride" then
			-- a step onto the lift sets it off (walk-on triggers fire while
			-- the player moves), then the player stands still and rides
			if ticks == 1 or rest == nil then
				lf.player.face(thing.id)
				lf.player.move(1, 0)
				rest = { pos = object_pos(thing.id), feet = feet(), still = 0, moved = false }
				ticks = 0
				return nil
			end
			if ticks == 8 then
				lf.player.stop()
			end
			local p = object_pos(thing.id)
			if dist(p, rest.pos) > 0.01 then
				rest.moved = true
				rest.still = 0
			else
				rest.still = rest.still + 1
			end
			rest.pos = p
			if (rest.moved and rest.still > 60) or ticks > 900 then
				local f = feet()
				crux.stats.rides = crux.stats.rides + 1
				log(string.format("rode %s %.1f m to %.1f,%.1f,%.1f%s", thing.id, dist(rest.feet, f), f.x,
				                  f.y, f.z, rest.moved and "" or " (it did not move)"))
				return "done"
			end
			return nil
		end
		if phase == "use" then
			if how == "walk-on" then
				-- walking onto it fires it (only while the player moves)
				lf.player.face(thing.id)
				lf.player.move(1, 0)
			else
				lf.player.stop()
				lf.player.face(thing.id)
				local outcome = lf.player.activate()
				log("activated", thing.id, "(" .. (move.lever and "lever" or how .. ", " ..
				    move.use.what) .. "):", tostring(outcome))
			end
			phase = "wait"
			ticks = 0
			return nil
		end
		-- waiting for the effect
		if move.lever then
			-- whatever it moves comes to rest
			if ticks > 300 then
				crux.stats.levers = crux.stats.levers + 1
				return "done"
			end
			return nil
		end
		if move.use.what == "global" then
			if lf.quest.global(global) then
				log("the last object set global " .. global)
				return "done"
			end
		elseif dist(feet(), move.use.arrival) < 4.0 then
			local f = feet()
			crux.stats.teleports = crux.stats.teleports + 1
			log(string.format("teleported by %s (%s) to %.1f,%.1f,%.1f", move.use.id, how,
			                  f.x, f.y, f.z))
			lf.player.stop()
			return "done"
		end
		if ticks > FIRE_TICKS then
			-- not fired from here: stand in reach (a pad: on it), facing
			-- it, and use it again
			tries = tries + 1
			lf.test.assert(tries < 6, "the Crux's object " .. thing.id .. " fires")
			lf.player.stop()
			lf.player.approach(thing.id, how == "walk-on" and 0.3 or 1.2)
			log("stood at", thing.id, "to use it again")
			crux.stats.retries = crux.stats.retries + 1
			phase = "use"
		end
		return nil
	end
end

-- --- 4. the lever solver (M8, U8.8) ---
--
-- The Crux's rotating bridges join its parts only in some arrangements,
-- and which one a lever leaves depends on the levers pulled before it.
-- Where the route needs a carry, crux.solver() searches the lever order
-- breadth first: the walk is saved, every sequence of up to SOLVE_DEPTH
-- pulls (the levers each arrangement leaves in reach on foot; the same
-- lever twice in a row undoes itself and is skipped) is played from the
-- save with the player's own walk and activation, the moved Crux baked
-- again and the route planned; the sequence whose route carries the
-- least wins (one with no carry at once), the save is loaded and the
-- winner played for real.  Within SOLVE_BUDGET pulls; when no order
-- improves on standing still, nothing is pulled and the old greedy pull
-- then the carry follow.  The searching walks count in crux.stats
-- (explored, solves, solved levers), not in walked.  A search that finds
-- nothing better (by more than SOLVE_GAIN) ends the searching for the
-- rest of the crossing (U8.9: on real data every later search of a
-- crossing found nothing either, and each costs minutes of replays).
local SOLVE_DEPTH = 4
local SOLVE_BUDGET = 40
local SOLVE_SLOT = "crux-lever-solver"
-- ticks a load is given to settle
local SOLVE_SETTLE = 10
-- an order must cut the carrying by more than this to count
local SOLVE_GAIN = 1.0

-- what a route from where the player stands still carries (metres, the
-- route's carry cost), with the map it was planned on
local function carry_score(global)
	lf.nav.rebake()
	local m = build_map(global)
	m.bad = {}
	m.used = {}
	local f = feet()
	local s = lf.nav.region(f.x, f.y, f.z)
	if s == 0 then
		return math.huge, m, s
	end
	local moves = plan(m, s, "goal", true)
	if moves == nil then
		return math.huge, m, s
	end
	local cost = 0
	for _, mv in ipairs(moves) do
		if mv.kind == "carry" then
			cost = cost + CARRY_BASE + CARRY_PER_M * dist(m.centre[s] or f, mv.use.stand)
		end
	end
	return cost, m, s
end

function crux.solver(global)
	local co = coroutine.create(function()
		-- drives a performer to its end, a frame at a time
		local function run(step)
			while true do
				local r = step()
				if r == "done" or r == "failed" then
					return r
				end
				coroutine.yield(nil)
			end
		end
		local function settle()
			for _ = 1, SOLVE_SETTLE do
				coroutine.yield(nil)
			end
		end
		-- walks to the lever @id of the current arrangement and pulls it
		local function pull(id)
			local _, m, s = carry_score(global)
			local lever = nil
			for _, l in ipairs(m.levers) do
				if l.id == id then
					lever = l
				end
			end
			if lever == nil or s == 0 then
				return false
			end
			if s ~= lever.region then
				local path = plan(m, s, lever.region, false)
				if path == nil then
					return false
				end
				for _, mv in ipairs(path) do
					if mv.kind ~= "drop" and mv.kind ~= "use" then
						return false
					end
					if run(performer(mv, global)) ~= "done" then
						return false
					end
				end
			end
			return run(performer({ kind = "lever", lever = lever }, global)) == "done"
		end
		-- from the save: @seq pulled in order
		local function replay(seq)
			lf.test.assert(lf.save.load(SOLVE_SLOT), "the lever solver's save loads")
			settle()
			for _, id in ipairs(seq) do
				if not pull(id) then
					return false
				end
			end
			return true
		end

		local walked = crux.stats.walked
		-- a walk that cannot be saved here is not searched (the old pull follows)
		if not pcall(lf.save.save, SOLVE_SLOT) or not lf.save.exists(SOLVE_SLOT) then
			log("solver: the walk could not be saved here; no search")
			return "done"
		end
		local base = carry_score(global)
		local best = { score = base, seq = {} }
		local queue = { {} }
		local tried = 0
		crux.stats.solves = (crux.stats.solves or 0) + 1
		while #queue > 0 and tried < SOLVE_BUDGET and best.score > 0 do
			local seq = table.remove(queue, 1)
			if #seq < SOLVE_DEPTH and replay(seq) then
				local _, m = carry_score(global)
				local ids = {}
				for _, l in ipairs(m.levers) do
					if l.id ~= seq[#seq] then
						ids[#ids + 1] = l.id
					end
				end
				for i, id in ipairs(ids) do
					if tried >= SOLVE_BUDGET or best.score <= 0 then
						break
					end
					-- the arrangement of @seq again for every sibling but the first
					if i > 1 and not replay(seq) then
						break
					end
					tried = tried + 1
					local next = {}
					for k, v in ipairs(seq) do
						next[k] = v
					end
					next[#next + 1] = id
					if pull(id) then
						local score = carry_score(global)
						log(string.format("solver: %s leaves %.0f of carrying (%.0f standing still)",
						                  table.concat(next, " > "), score, base))
						if score < best.score - SOLVE_GAIN then
							best = { score = score, seq = next }
						end
						queue[#queue + 1] = next
					end
				end
			end
		end
		crux.stats.explored = (crux.stats.explored or 0) + (crux.stats.walked - walked)
		crux.stats.walked = walked
		-- the winner for real (or the walk as it was)
		lf.test.assert(lf.save.load(SOLVE_SLOT), "the lever solver's save loads")
		settle()
		walked = crux.stats.walked
		if #best.seq > 0 then
			log(string.format("solver: pulling %s (%d tried) cuts the carrying from %.0f to %.0f",
			                  table.concat(best.seq, " > "), tried, base, best.score))
			for _, id in ipairs(best.seq) do
				if not pull(id) then
					log("solver: the winning order did not replay at " .. id)
					break
				end
				crux.stats.solved = (crux.stats.solved or 0) + 1
			end
		else
			log(string.format("solver: no lever order (%d tried) improves on %.0f of carrying", tried, base))
			crux.stats.dry = true
		end
		lf.save.delete(SOLVE_SLOT)
		return "done"
	end)
	return function()
		local ok, r = coroutine.resume(co)
		if not ok then
			log("solver: " .. tostring(r))
			return "failed"
		end
		if coroutine.status(co) == "dead" then
			return r or "done"
		end
		return nil
	end
end


-- --- 5. the lever search (G7) ---
--
-- crux.solver() above replays the player's own walks for every order it
-- tries, which costs minutes a candidate.  crux.search() searches the
-- levers' orders without walking: from a save at the start, a candidate
-- is a sequence of lever ids pulled by the levers' own activation
-- (lf.world.activate(), wherever the player stands), the Crux left
-- SEARCH_SETTLE ticks to move after each, the walk grid baked again and
-- the map read (a second or three on the real data).  The order matters:
-- the Crux's bridges turn on by a step at every pull, so A > B > A > B
-- is not where it started (on the real data that sequence opens 516
-- regions where none does).  A node is a sequence and the place the
-- player stands (the start, or the standing point of the lever pulled
-- last); its reach is every region the player gets to from there on
-- foot (drops, running jumps, teleporters and riddles) and, unless
-- CRUX_SEARCH_FLY=0, with Levitate (lf.nav.fly_reach floods from the
-- place and from every teleporter arrival reached).  The search is
-- breadth first, except that the children of a node that reached
-- further than any before are followed first; it is pruned three
-- ways: a node whose map and region were seen before is not expanded
-- again; only the levers whose standing point lies in the reach are
-- children (the player could not get to the others; one lever up to
-- three times in a row); and a pull that
-- changed neither the reach nor the levers in it drops its siblings
-- queued after it.  It stops at the first node whose reach holds the
-- last object, or after SEARCH_BUDGET maps (CRUX_SEARCH_BUDGET);
-- crux.search_result says what it found: found, the pulls in order (with
-- the region each is pulled from), the maps read, the nodes expanded,
-- and whether every node was expanded (exhausted: the proof that no
-- order of the levers the player reaches joins the start to the last
-- object without a carry, within SEARCH_DEPTH pulls).
local SEARCH_SLOT = "crux-lever-search"
local SEARCH_SETTLE = 300
local SEARCH_BUDGET = tonumber(os.getenv("CRUX_SEARCH_BUDGET") or "") or 120
local SEARCH_DEPTH = tonumber(os.getenv("CRUX_SEARCH_DEPTH") or "") or 8
-- whether the closure counts flights with Levitate, and how many floods a node may make
local SEARCH_FLY = os.getenv("CRUX_SEARCH_FLY") ~= "0"
local SEARCH_FLOODS = 8

crux.search_result = nil

-- the regions reachable on foot from @region in @m (drops and uses)
local function closure(m, region)
	local edges = {}
	for from, list in pairs(m.drops) do
		for _, d in ipairs(list) do
			edges[from] = edges[from] or {}
			table.insert(edges[from], d.to)
		end
	end
	for from, list in pairs(m.jumps or {}) do
		for _, j in ipairs(list) do
			edges[from] = edges[from] or {}
			table.insert(edges[from], j.to)
		end
	end
	for _, u in ipairs(m.uses) do
		edges[u.region] = edges[u.region] or {}
		table.insert(edges[u.region], u.what == "teleport" and u.arrival.region or "goal")
	end
	local seen = { [region] = true }
	local queue = { region }
	while #queue > 0 do
		local r = table.remove(queue, 1)
		for _, to in ipairs(edges[r] or {}) do
			if not seen[to] then
				seen[to] = true
				queue[#queue + 1] = to
			end
		end
	end
	return seen
end

-- a map's fingerprint: what the arrangement means to a walker (where
-- every use and lever stands and where a use leads, the regions' sizes)
local function fingerprint(m)
	local parts = { tostring(m.count) }
	for _, u in ipairs(m.uses) do
		parts[#parts + 1] = u.id .. ":" .. u.region .. ">" .. (u.arrival and u.arrival.region or "g")
	end
	for _, l in ipairs(m.levers) do
		parts[#parts + 1] = l.id .. "@" .. l.region
	end
	local sizes = {}
	for _, list in pairs(m.regions) do
		sizes[#sizes + 1] = #list
	end
	table.sort(sizes)
	parts[#parts + 1] = table.concat(sizes, ",")
	return table.concat(parts, ";")
end

-- the closure's signature: its regions and the levers in it
local function reach_key(m, reach)
	local regions = {}
	for r, _ in pairs(reach) do
		regions[#regions + 1] = tostring(r)
	end
	table.sort(regions)
	local levers = {}
	for _, l in ipairs(m.levers) do
		if reach[l.region] then
			levers[#levers + 1] = l.id
		end
	end
	return table.concat(regions, ",") .. "|" .. table.concat(levers, ",")
end

function crux.search(global)
	local co = coroutine.create(function()
		-- the search reads the rich map (jumps, objects used from the floor
		-- round them): an over-approximation of what a walk does, so what it
		-- cannot reach a walk cannot either
		local rich = crux.rich_map
		crux.rich_map = true
		local function frames(n)
			for _ = 1, n do
				coroutine.yield(nil)
			end
		end
		local reads = 0
		local expanded = 0
		local started = os.time()
		-- the arrangement after @seq: its map (the walk grid baked again)
		local function arrange(seq)
			lf.test.assert(lf.save.load(SEARCH_SLOT), "the lever search's save loads")
			frames(10)
			for _, id in ipairs(seq) do
				lf.world.activate(id)
				frames(SEARCH_SETTLE)
			end
			lf.nav.rebake()
			reads = reads + 1
			local m = build_map(global)
			m.bad = {}
			m.used = {}
			return m
		end

		lf.test.assert(lf.save.save(SEARCH_SLOT), "the lever search saves its start")
		local start = feet()
		local base = arrange({})
		local start_region = lf.nav.region(start.x, start.y, start.z)
		lf.test.assert(start_region ~= 0, "the search starts on the walk grid")
		local lever_stand = {}
		for _, l in ipairs(base.levers) do
			lever_stand[l.id] = l.stand
		end
		log(string.format("search: %d levers, %d uses, %d regions at the start", #base.levers, #base.uses,
		                  (function() local n = 0 for _ in pairs(base.regions) do n = n + 1 end return n end)()))

		local seen = {}
		-- children already queued, by arrangement and the lever pulled last
		local queued = {}
		local queue = { { seq = {}, at = start, from = {}, prio = 0 } }
		local widest = 0
		local widest_seq = {}
		local result = nil
		local current = base
		while #queue > 0 and reads < SEARCH_BUDGET do
			-- breadth first, except that the children of a node which reached
			-- further than any before go first (a bridge turned the right way
			-- opens a part of the Crux: follow it before the plateau)
			local pick = 1
			for i = 2, #queue do
				if queue[i].prio < queue[pick].prio then
					pick = i
				end
			end
			local node = table.remove(queue, pick)
			local m
			if #node.seq == 0 then
				m = current
			else
				m = arrange(node.seq)
			end
			local region = lf.nav.region(node.at.x, node.at.y, node.at.z)
			local key = fingerprint(m) .. "@" .. tostring(region)
			if region ~= 0 and not seen[key] then
				seen[key] = true
				expanded = expanded + 1
				local reach = closure(m, region)
				-- flights with Levitate (lf.nav.fly_reach floods): from the place and
				-- from every teleporter arrival reached, to every standing point the
				-- feet do not reach yet; until nothing new is reached
				if SEARCH_FLY then
					local flown = {}
					local sources = { node.at }
					local floods = 0
					while #sources > 0 and floods < SEARCH_FLOODS do
						local src = table.remove(sources, 1)
						floods = floods + 1
						local targets, goals = {}, {}
						local function want(p, what)
							if p ~= nil and p.region ~= nil and not reach[p.region] then
								targets[#targets + 1] = { p = p, what = what }
								goals[#goals + 1] = string.format("%.3f,%.3f,%.3f", p.x, p.y + 0.05, p.z)
							end
						end
						for _, u in ipairs(m.uses) do
							want(u.stand, u)
						end
						for _, l in ipairs(m.levers) do
							want(l.stand, nil)
						end
						if #targets > 0 then
							local mask = lf.nav.fly_reach(src.x, src.y, src.z, table.concat(goals, ","), FLY_SEARCH)
							for i, t in ipairs(targets) do
								if string.sub(mask or "", i, i) == "1" and not reach[t.p.region] then
									local more = closure(m, t.p.region)
									for r, _ in pairs(more) do
										reach[r] = true
									end
									flown[#flown + 1] = t.p
								end
							end
						end
						-- the arrivals now reached are new places to fly from
						for _, u in ipairs(m.uses) do
							if reach[u.region] and u.arrival ~= nil and not u.flown_from then
								u.flown_from = true
								sources[#sources + 1] = u.arrival
							end
						end
					end
				end
				local n_reach, n_levers = 0, 0
				for _ in pairs(reach) do
					n_reach = n_reach + 1
				end
				for _, l in ipairs(m.levers) do
					if reach[l.region] then
						n_levers = n_levers + 1
					end
				end
				log(string.format("search: [%s] from region %d reaches %d regions, %d levers%s",
				                  table.concat(node.seq, " > "), region, n_reach, n_levers,
				                  reach["goal"] and ", the last object" or ""))
				if reach["goal"] then
					result = node
					break
				end
				local wider = n_reach > widest * 1.1 and #node.seq > 0
				if n_reach > widest then
					widest = n_reach
					widest_seq = node.seq
				end
				if #node.seq < SEARCH_DEPTH then
					local here = reach_key(m, reach)
					for _, l in ipairs(m.levers) do
						local pulled = {}
						for i, v in ipairs(node.seq) do
							pulled[i] = v
						end
						pulled[#pulled + 1] = l.id
						local child_key = table.concat(pulled, ",") .. "@" .. tostring(l.region)
						-- the same lever again turns its bridge on by another step: up
						-- to three pulls in a row (a fourth is where it started)
						local run = 0
						for i = #node.seq, 1, -1 do
							if node.seq[i] ~= l.id then
								break
							end
							run = run + 1
						end
						if reach[l.region] and run < 3 and l.how == "activate" and
						   not queued[child_key] then
							queued[child_key] = true
							local seq = {}
							local from = {}
							for i, v in ipairs(node.seq) do
								seq[i] = v
								from[i] = node.from[i]
							end
							seq[#seq + 1] = l.id
							from[#from + 1] = l.region
							queue[#queue + 1] = { seq = seq, at = l.stand, from = from,
							                      parent_key = here,
							                      prio = #seq - (wider and 1000 * #seq or 0) }
						end
					end
				end
			elseif region == 0 then
				expanded = expanded + 1
			end
			-- a pull that changed nothing the player reaches is dropped: its
			-- children are the parent's again
			if node.parent_key ~= nil and region ~= 0 and result == nil then
				local reach = closure(m, region)
				if reach_key(m, reach) == node.parent_key then
					for i = #queue, 1, -1 do
						local q = queue[i]
						if #q.seq == #node.seq + 1 and table.concat(q.seq, ",", 1, #node.seq) ==
						   table.concat(node.seq, ",") then
							table.remove(queue, i)
						end
					end
				end
			end
		end
		crux.search_result = { found = result ~= nil, seq = result and result.seq or nil,
		                       widest = widest, widest_seq = widest_seq,
		                       from = result and result.from or nil, reads = reads, expanded = expanded,
		                       exhausted = result == nil and #queue == 0, seconds = os.time() - started }
		if result ~= nil then
			log(string.format("search: found %d pulls (%s) in %d arrangements, %d nodes", #result.seq,
			                  table.concat(result.seq, " > "), reads, expanded))
		else
			log(string.format("search: no carry-free arrangement in %d arrangements, %d nodes (%s)", reads,
			                  expanded, #queue == 0 and "every node reachable was expanded" or "the budget ran out"))
		end
		lf.test.assert(lf.save.load(SEARCH_SLOT), "the lever search's save loads")
		frames(10)
		lf.nav.rebake()
		crux.rich_map = rich
		return "done"
	end)
	return function()
		local ok, r = coroutine.resume(co)
		if not ok then
			log("search: " .. tostring(r))
			return "failed"
		end
		if coroutine.status(co) == "dead" then
			return r or "done"
		end
		return nil
	end
end

-- the levers a crossing pulls in order, before anything else (crux.search()'s answer);
-- crux.walk() goes to each on foot (no carry) and pulls it with the player's own hand
crux.lever_plan = nil

-- a step function crossing the Crux to the object setting @global: at
-- each decision the map is read again (after a lever, baked again), the
-- route planned from where the player stands, and its first move made;
-- when the route needs a carry, the levers the player can reach on foot
-- are pulled first, once each
function crux.walk(global)
	local map = nil
	local dirty = true
	local pulled = {}
	local bad = {}
	local used = {}
	local current = nil
	local decisions = 0
	local waiting = 0
	local listed = false
	local finished = false
	local solved = {}
	local plan_flights = {}
	local flights_to = {}
	return function()
		if finished then
			return true
		end
		if crux.stats == nil or decisions == 0 then
			crux.stats = { walked = 0, drops = 0, teleports = 0, riddles = 0, carries = 0,
			               carried = 0, retries = 0, levers = 0, doors = 0, flights = 0, flown = 0,
			               rides = 0, solves = 0, solved = 0, explored = 0 }
		end
		-- a riddle asked on the way is answered as the player knows it
		if lf.mainquest.question() ~= nil then
			local answers = lf.mainquest.answers()
			local answer = answers and string.match(answers, "^[^\n]+")
			log("the riddle: " .. string.gsub(lf.mainquest.question(), "\n", " "))
			lf.test.assert(answer ~= nil, "the riddle has an answer")
			lf.test.assert(lf.mainquest.answer(answer), "the riddle accepts " .. tostring(answer))
			log("answered \"" .. answer .. "\"")
			crux.stats.riddles = crux.stats.riddles + 1
			return false
		end
		if current ~= nil then
			local r = current.step()
			if r ~= "done" and r ~= "failed" then
				return false
			end
			if current.move.kind == "solve" then
				-- the Crux moved (or was loaded back): read it again
				dirty = true
				current = nil
				return false
			end
			if r == "failed" then
				-- the map promised a way the walk did not find: not again
				if current.move.kind == "jump" then
					bad["jump:" .. current.from .. ">" .. current.move.jump.to] = true
				elseif current.move.kind == "drop" then
					bad[current.from .. ">" .. current.move.drop.to] = true
				elseif current.move.kind == "fly" then
					bad["fly:" .. current.from .. ">" .. current.move.use.id] = true
				elseif current.move.use ~= nil then
					bad["use:" .. current.from .. ">" .. current.move.use.id] = true
				elseif current.move.lever ~= nil then
					pulled[current.move.lever.id] = true
				end
				current = nil
				return false
			end
			if current.move.lever then
				dirty = true
			end
			local f = feet()
			local now = lf.nav.region(f.x, f.y, f.z)
			if current.move.kind == "drop" and now ~= current.move.drop.to then
				-- landed elsewhere: the map's drop is not one
				bad[current.from .. ">" .. current.move.drop.to] = true
			end
			if current.move.kind == "use" then
				used[current.move.use.id] = (used[current.move.use.id] or 0) + 1
			end
			-- a flight that did not land in its use's region is not flown again
			-- (the walk would fly the same way at every decision)
			if current.move.kind == "fly" then
				flights_to[current.move.use.id] = (flights_to[current.move.use.id] or 0) + 1
			end
			if current.move.kind == "fly" and now ~= current.move.use.region then
				bad["fly:" .. current.from .. ">" .. current.move.use.id] = true
				bad["flyto:" .. current.move.use.id] = (bad["flyto:" .. current.move.use.id] or 0) + 1
				if map ~= nil and map.flyable ~= nil then
					map.flyable[current.move.use.id] = nil
				end
			end
			if current.move.kind == "use" and current.move.use.what == "global" then
				local s = crux.stats
				log(string.format("crossed: walked %.0f m, %d drops, %d doors, %d teleporters, " ..
				                  "%d riddles, %d levers, %d rides, %d flights (%.0f m), " ..
				                  "%d carries (%.0f m); the lever solver: %d searches, %d levers " ..
				                  "in order, %.0f m explored", s.walked, s.drops, s.doors, s.teleports,
				                  s.riddles, s.levers, s.rides, s.flights, s.flown, s.carries,
				                  s.carried, s.solves, s.solved, s.explored))
				lf.test.assert(lf.quest.global(global), "the Crux's last object set global " .. global)
				finished = true
				return true
			end
			current = nil
			return false
		end

		-- --- decide ---
		-- the quest's teleport into the Crux may still be under way
		if decisions == 0 and lf.world.location() ~= "Mantellan Crux" then
			waiting = waiting + 1
			lf.test.assert(waiting < 1200, "S0000016 took the player into the Mantellan Crux")
			return false
		end
		decisions = decisions + 1
		lf.test.assert(decisions < 200, "the Crux is crossed within 200 decisions")
		lf.test.assert(lf.world.space() == "dungeon", "the player is in the Crux")
		if dirty then
			lf.nav.rebake()
			map = build_map(global)
			map.bad = bad
			map.used = used
			dirty = false
			log(string.format("map: %d floor samples, %d uses, %d levers", map.count, #map.uses,
			                  #map.levers))
			if not listed then
				-- the first map's uses, once: what the route can take
				listed = true
				for _, u in ipairs(map.uses) do
					log(string.format("  use %s: %s, %s, region %d -> %s", u.id, u.how, u.what, u.region,
					                  u.arrival and tostring(u.arrival.region) or "the global"))
				end
			end
		end
		local f = feet()
		local start = lf.nav.region(f.x, f.y, f.z)
		if start == 0 then
			-- off the grid (a lift's roof, a ledge): the nearest standing point
			local near, best = nil, nil
			for _, u in ipairs(map.uses) do
				if best == nil or dist(f, u.stand) < best then
					near, best = u, dist(f, u.stand)
				end
			end
			-- flown down to it when a flight finds it, else carried
			-- (a flight that keeps leaving the player off the grid is carried)
			local flown = bad["offgrid:" .. near.id] or 0
			bad["offgrid:" .. near.id] = flown + 1
			local how = flown < 3 and lf.nav.fly_path(f.x, f.y, f.z, near.stand.x, near.stand.y + 0.05, near.stand.z,
			                                          FLY_SEARCH) ~= nil and "fly" or "carry"
			local move = { kind = how, use = near, why = "the player stands off the walk grid" }
			current = { move = move, from = 0, step = performer(move, global) }
			return false
		end
		-- G7: the searched lever order first, each lever reached on foot
		if crux.lever_plan ~= nil and #crux.lever_plan > 0 then
			local id = crux.lever_plan[1]
			local lever = nil
			for _, l in ipairs(map.levers) do
				if l.id == id and (lever == nil or l.region == start or
				   (lever.region ~= start and plan(map, start, lever.region, false) == nil)) then
					lever = l
				end
			end
			lf.test.assert(lever ~= nil, "the planned lever " .. tostring(id) .. " is on the map")
			-- at its standing point (a flight lands beside the grid's region):
			-- pulled from here
			if lever ~= nil and (lever.region == start or dist(f, lever.stand) < 1.5) then
				table.remove(crux.lever_plan, 1)
				local move = { kind = "lever", lever = lever }
				current = { move = move, from = start, step = performer(move, global) }
				return false
			end
			local moves = plan(map, start, lever.region, false)
			if (moves == nil or #moves == 0) and map.flyable_region ~= start then
				-- not on foot: the uses and the lever a flight reaches from here
				map.flyable = {}
				map.flyable_region = start
				map.from = f
				local goals, candidates = {}, {}
				for _, u in ipairs(map.uses) do
					if u.region ~= start then
						candidates[#candidates + 1] = u
						goals[#goals + 1] = string.format("%.3f,%.3f,%.3f", u.stand.x, u.stand.y + 0.05, u.stand.z)
					end
				end
				candidates[#candidates + 1] = { id = lever.id, stand = lever.stand, region = lever.region,
				                                how = "fly-to-lever" }
				goals[#goals + 1] = string.format("%.3f,%.3f,%.3f", lever.stand.x, lever.stand.y + 0.05, lever.stand.z)
				local mask = lf.nav.fly_reach(f.x, f.y, f.z, table.concat(goals, ","), FLY_SEARCH)
				for i, u in ipairs(candidates) do
					if string.sub(mask or "", i, i) == "1" then
						map.flyable[u.id] = true
					end
				end
				plan_flights[id] = (plan_flights[id] or 0) + 1
				if map.flyable[lever.id] and plan_flights[id] <= 2 then
					local move = { kind = "fly", use = candidates[#candidates] }
					current = { move = move, from = start, step = performer(move, global) }
					return false
				end
				moves = plan(map, start, lever.region, false)
			end
			if moves ~= nil and #moves > 0 then
				current = { move = moves[1], from = start, step = performer(moves[1], global) }
				return false
			end
			-- the walk cannot get to it as the search's activation did: the rest
			-- of the order is dropped and the crossing goes on by its own rules
			log(string.format("the planned lever %s is not reached without a carry: %d planned pulls dropped",
			                  id, #crux.lever_plan))
			crux.stats.plan_dropped = #crux.lever_plan
			crux.lever_plan = nil
		end
		local moves = plan(map, start, "goal", true)
		lf.test.assert(moves ~= nil and #moves > 0, "a route through the Crux")
		local move = moves[1]
		if move.kind == "carry" and crux.lever_search and not solved[start] and not crux.stats.dry and
		   #map.levers > 0 then
			-- M8 (U8.8): first work out the levers' order, once per region
			solved[start] = true
			current = { move = { kind = "solve" }, from = start, step = crux.solver(global) }
			return false
		end
		if move.kind == "carry" then
			-- then pull the levers in reach on foot
			local lever, lever_moves = nil, nil
			for _, l in ipairs(map.levers) do
				if not pulled[l.id] then
					local m = l.region == start and {} or plan(map, start, l.region, false)
					if m ~= nil and (lever_moves == nil or #m < #lever_moves or
					   (#m == #lever_moves and dist(f, l.stand) < dist(f, lever.stand))) then
						lever, lever_moves = l, m
					end
				end
			end
			if lever ~= nil then
				if #lever_moves == 0 then
					pulled[lever.id] = true
					move = { kind = "lever", lever = lever }
				else
					move = lever_moves[1]
				end
			elseif map.flyable_region ~= start then
				-- no lever or lift left in reach: the uses a flight reaches
				-- from here, searched once per region and map
				map.flyable = {}
				map.flyable_region = start
				map.from = f
				local count = 0
				local candidates = {}
				local goals = {}
				for _, u in ipairs(map.uses) do
					if u.region ~= start and not bad["fly:" .. start .. ">" .. u.id] and
					   (bad["flyto:" .. u.id] or 0) < 2 and (flights_to[u.id] or 0) < 3 then
						candidates[#candidates + 1] = u
						goals[#goals + 1] = string.format("%.3f,%.3f,%.3f", u.stand.x, u.stand.y + 0.05,
						                                  u.stand.z)
					end
				end
				if #candidates > 0 then
					-- one flood of the space for all of them
					local mask = lf.nav.fly_reach(f.x, f.y, f.z, table.concat(goals, ","), FLY_SEARCH)
					for i, u in ipairs(candidates) do
						if string.sub(mask, i, i) == "1" then
							map.flyable[u.id] = true
							count = count + 1
						end
					end
				end
				log(string.format("%d uses in flight from region %d", count, start))
				moves = plan(map, start, "goal", true)
				move = moves[1]
			end
		end
		current = { move = move, from = start, step = performer(move, global) }
		return false
	end
end

return crux
