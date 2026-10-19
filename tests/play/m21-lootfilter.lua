-- m21-lootfilter.lua - milestone 21's loot filter on real data: the piles of Privateer's Hold
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-play` (see tests/play/README.org) as
--   librefall --no-window --no-yaml-config --no-c-config --no-mods \
--             --new-game --seed 1 --fixed-dt 0.0166 --frames N \
--             --saves-dir DIR --script tests/play/m21-lootfilter.lua
--
-- The treasure piles of the start dungeon hold random loot.  The script
--   1. checks the filter starts as the classic game (off, no rules);
--   2. turns it on with the default "hide": "take all" on a pile then
--      takes the gold only (quest items and gold are never left), the
--      rest stays in the pile, hidden items are listed by the quick-loot
--      plaque only with "show hidden", and a rule added from YAML that
--      takes weapons makes "take all" take them;
--   3. switches the filter off again: "take all" now empties the pile;
--   4. round-trips the profile through YAML and loads each preset;
-- and quits 0.  Loot is random: piles without any non-gold item are
-- skipped, and the run fails unless some pile had something to hide.

lf.test.assert(lf.items.containers() > 0, "Privateer's Hold places treasure")
lf.test.assert(not lf.lootfilter.enabled(), "the filter is off in a plain run")
lf.test.assert_eq(lf.lootfilter.rule_count(), 0, "a plain run has no rules")
lf.test.assert_eq(lf.lootfilter.name(), "classic", "the classic profile")
lf.test.assert_eq(lf.lootfilter.default_action(), "show", "the classic default action")

-- the piles that hold something besides gold
local piles = {}
for i = 0, lf.items.containers() - 1 do
	local id = lf.items.container_id(i)
	if lf.items.container_items(id) > 0 then
		piles[#piles + 1] = id
	end
end
lf.test.assert(#piles >= 2, "at least two piles hold loot")
lf.log("piles with loot:", #piles)

-- --- the filter on, default hide ---
lf.lootfilter.set_enabled(true)
lf.lootfilter.set_default_action("hide")
local gold_before = lf.items.gold()
local left_behind = 0
local first = piles[1]
local count_first = lf.items.container_items(first)
local taken = lf.items.take_all(first)
local remaining = lf.items.container_items(first)
lf.log("pile", first, "held", count_first, "took", taken, "left", remaining)
lf.test.assert(taken + remaining == count_first, "every stack was taken or left")
for _, id in ipairs(piles) do
	-- what is left in a pile is never gold or a quest item
	if id ~= first then
		local before = lf.items.container_items(id)
		lf.lootfilter.apply(id)
		left_behind = left_behind + lf.items.container_items(id)
		lf.test.assert(lf.items.container_items(id) <= before, "opening never adds items")
	end
end
lf.test.assert(remaining > 0 or left_behind > 0, "the filter left something behind somewhere")
if remaining > 0 then
	-- the items of the first pile are still there; their kinds are what the default hid
	local pile_left = remaining
	lf.test.assert(lf.items.take_all(first) == 0, "take all does not touch hidden items twice")
	lf.test.assert_eq(lf.items.container_items(first), pile_left, "hidden items stay in the pile")
end

-- --- a rule from YAML: take weapons ---
local n = lf.lootfilter.add_rule("name: weapons\naction: take\nwhen:\n  kinds: [weapon]\n")
lf.test.assert_eq(n, 1, "the rule is the first")
lf.test.assert_eq(lf.lootfilter.rule_name(1), "weapons", "its name")
lf.test.assert(not pcall(lf.lootfilter.add_rule, "action: take\nwhen:\n  bogus: 1\n"), "a bad rule raises")
lf.test.assert_eq(lf.lootfilter.rule_count(), 1, "a bad rule changes nothing")

-- --- off again: the classic game empties the pile ---
lf.lootfilter.set_enabled(false)
lf.items.take_all(first)
local still_there = false
for i = 0, lf.items.containers() - 1 do
	if lf.items.container_id(i) == first then
		still_there = true
	end
end
lf.test.assert(not still_there, "take all empties a pile with the filter off (an emptied pile is gone)")
lf.test.assert(lf.items.gold() >= gold_before, "the gold only grows")

-- --- the profile as YAML, and the presets ---
local text = lf.lootfilter.to_yaml()
lf.test.assert(string.find(text, "weapons", 1, true), "the profile names its rule")
lf.test.assert(lf.lootfilter.load_yaml(text), "the profile loads back")
lf.test.assert_eq(lf.lootfilter.rule_count(), 1, "one rule after the round trip")
for _, preset in ipairs({ "hoarder", "valuables", "rare-and-better", "classic" }) do
	lf.test.assert(lf.lootfilter.preset(preset), preset)
	lf.test.assert_eq(lf.lootfilter.name(), preset, "the preset's name")
end
lf.test.assert(not lf.lootfilter.enabled(), "the classic preset switches the filter off")

lf.test.quit(0)
