-- ElvUI screenshot tour: install screen, main UI, options, UnitFrames options, anchors and character panel.
--
-- Tested with ElvUI 6.09 + ElvUI_OptionsUI 1.06 for 3.3.5a.
--
-- Run with:
--   python3 addontest.py run \
--     --addon /path/to/Interface/AddOns/ElvUI \
--     --addon /path/to/Interface/AddOns/ElvUI_OptionsUI \
--     --level 80 --script examples/elvui_tour.lua --timeout 90 --results lab/elvui
--
-- Notes:
--   * On a fresh profile ElvUI opens its installation window on login; the tour captures it and
--     then dismisses it (E.private.install_complete = E.version + Hide) without calling ReloadUI.
--   * --level 80 makes the character panel show a max-level character.
--   * ElvUI caches local aliases (e.g. UnitGUID) when its files load; AddonLab installs its shims
--     before add-ons load so libraries like LibHealComm-4.0 work offline.
--   * ElvUI_OptionsUI is load-on-demand and is pulled in by E:ToggleOptionsUI().

local E = unpack(ElvUI)

local t = 0
local function at(delay, fn)
    t = t + delay
    lab_after(t, fn)
end

lab_assert(IsAddOnLoaded("ElvUI"), "ElvUI should be loaded")
lab_assert(E and E.version, "ElvUI global should be unpackable")
lab_log("ElvUI version", E.version, "InstallFrame shown", tostring(ElvUIInstallFrame and ElvUIInstallFrame:IsShown()))

-- 1) First-run installation window (shown automatically on a fresh profile).
at(3, function() lab_screenshot("elvui_install") end)

-- Dismiss the installer without clicking "Skip Process" (that calls ReloadUI, which the lab cannot follow).
at(3, function()
    E.private.install_complete = E.version
    if ElvUIInstallFrame then ElvUIInstallFrame:Hide() end
    E:UpdateAll(true)
end)

-- 2) Main ElvUI layout: action bars, chat, minimap, data panels.
at(10, function() lab_screenshot("elvui_main") end)

-- 3) Options panel, General page (loads ElvUI_OptionsUI on demand).
at(3, function() E:ToggleOptionsUI() end)
at(20, function()
    lab_assert(IsAddOnLoaded("ElvUI_OptionsUI"), "ElvUI_OptionsUI should be loaded by ToggleOptionsUI")
    local ACD = E.Libs.AceConfigDialog
    lab_assert(ACD and ACD.OpenFrames and ACD.OpenFrames.ElvUI, "ElvUI options window should be open")
    lab_screenshot("elvui_options_general")
end)

-- 4) UnitFrames options page via AceConfig.
at(5, function() E.Libs.AceConfigDialog:SelectGroup("ElvUI", "unitframe") end)
at(10, function() lab_screenshot("elvui_options_unitframe") end)

-- 5) Anchor / move mode ("/move").
at(5, function() E:ToggleOptionsUI() end)
at(10, function() E:ToggleMoveMode() end)
at(10, function() lab_screenshot("elvui_movers") end)
at(4, function() E:ToggleMoveMode() end)

-- 6) Character panel skinned by ElvUI.
at(4, function() ToggleCharacter("PaperDollFrame") end)
at(12, function() lab_screenshot("elvui_character") end)
at(4, function() HideUIPanel(CharacterFrame) end)
at(4, function() lab_exit() end)
