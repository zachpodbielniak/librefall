-- cert-endings-underking.lua - certification: the underking ending
--
-- Copyright (C) 2026 Zach Podbielniak
-- SPDX-License-Identifier: AGPL-3.0-or-later
--
-- Run by `make test-certify` (docs/testing/certification.org). The walk
-- to the final choice, saved and loaded, then the Mantella given to the
-- Underking (his agent, who comes to a temple days after the choice),
-- Nulfaga, the Mantellan Crux and the ending's cinematics, global
-- variable and completion (tests/certify/lib/endings.lua). The seven
-- cert-endings-*.lua scripts run side by side.

local endings = require("lib.endings")

endings.run({ "underking" })
