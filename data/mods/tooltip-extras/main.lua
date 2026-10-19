-- tooltip-extras/main.lua - extra lines for the WoW style item tooltips
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Shows the three ways a mod reaches a tooltip (docs/mods/tooltips.org):
-- lines added next to a built-in section (the price), a line that only
-- worn gear gets (the appearance placeholder, with the seam the
-- appearance collection fills), and a built-in section moved
-- (lf.tooltip.set_section_priority).  The "item-tooltip" hook runs after
-- the built-in sections; lf.tooltip.* edits the tooltip being built.

function on_tooltip(ev)
	-- the section order of the next tooltips follows the setting (the hook
	-- runs while a tooltip is built, which is when the service is at hand)
	apply_order()

	-- the worn item shown beside the hovered one is not decorated twice
	if lf.tooltip.is_comparison() then
		return
	end

	if lf.mod.setting("value-per-weight") then
		local weight = ev:get("weight")
		if weight ~= nil and weight > 0 then
			local per_kilogram = ev:get("value") * ev:get("stack") / weight
			local text = string.format("%.1f gold per kg", per_kilogram)
			-- under the price line when the price section is shown
			if lf.tooltip.find("price") > 0 then
				lf.tooltip.insert_after("price", text, "grey", "tooltip-extras.per-kg")
			else
				lf.tooltip.add_line(text, "grey", "tooltip-extras.per-kg")
			end
		end
	end

	-- the built-in "appearance" section (the appearance collection's own
	-- line) already says it: nothing to add then
	if lf.mod.setting("appearance") and ev:get("equip-slot") ~= "none" and
	   lf.tooltip.find("appearance") == 0 then
		-- the seam: the appearance collection (lf.transmog) answers with its own
		-- line ("Appearance collected" ...), or nothing while it is switched
		-- off; where it cannot answer (no game running) the placeholder shows
		local line = nil
		local ok = false
		if lf.transmog ~= nil and lf.transmog.describe ~= nil then
			ok, line = pcall(lf.transmog.describe, lf.tooltip.item())
		end
		if not ok then
			line = "Appearance not collected"
		end
		if line ~= nil then
			lf.tooltip.add_line(line, "#a335ee", "tooltip-extras.appearance")
		end
	end
end

-- the section order is a setting too: the price above the name.  Only a
-- change is applied, so another mod's move of the section is left alone
local applied = false

function apply_order()
	local wanted = lf.mod.setting("price-first") == true
	if wanted == applied then
		return
	end
	applied = wanted
	if wanted then
		lf.tooltip.set_section_priority("price", 60)
	else
		lf.tooltip.set_section_priority("price", 900)
	end
end

lf.on("item-tooltip", "on_tooltip", 100)
