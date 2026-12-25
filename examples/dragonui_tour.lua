-- DragonUI screenshot tour: every options tab + the main in-game features.
--
-- Run with:
--   python3 addontest.py run \
--     --addon /path/to/Interface/AddOns/DragonUI \
--     --addon /path/to/Interface/AddOns/DragonUI_Options \
--     --level 80 --script examples/dragonui_tour.lua --timeout 90 --results lab/dragonui/results
--
-- Level 80 matters: DragonUI's retail-style talent window only opens above level 10.

local t = 0
local function at(delay, fn)
    t = t + delay
    lab_after(t, fn)
end

local function shot(delay, name)
    at(delay, function()
        lab_screenshot(name)
    end)
end

-- 1) Open the options panel (loads DragonUI_Options on demand).
at(6, function()
    DragonUI:ToggleOptionsUI()
end)

local tabs = {
    "general", "modules", "enhancements", "profiles",
    "unitframes", "nameplates", "auras",
    "actionbars", "additionalbars", "xprepbars", "castbars",
    "minimap", "questtracker", "chat", "micromenu", "bags", "panels",
}

for _, key in ipairs(tabs) do
    at(10, function()
        DragonUI.OptionsPanel:SelectTab(key)
    end)
    shot(4, "options_" .. key)
end

-- 2) Close options; main UI.
at(6, function()
    DragonUI.OptionsPanel:Close()
end)
shot(5, "ui_main")

-- 3) Editor mode.
at(4, function() DragonUI.EditorMode:Toggle() end)
shot(6, "ui_editor_mode")
at(3, function() DragonUI.EditorMode:Toggle() end)

-- 4) Character panel.
at(4, function() ToggleCharacter("PaperDollFrame") end)
shot(7, "ui_character")
at(3, function() ToggleCharacter("PaperDollFrame") end)

-- 5) Spellbook.
at(4, function() ToggleSpellBook("spell") end)
shot(7, "ui_spellbook")
at(3, function()
    -- DragonUI swaps Blizzard's SpellBookFrame for its own DragonUI_SpellbookFrame.
    local book = DragonUI.SpellbookModule
    if book and book.CloseBook then
        book.CloseBook()
    end
    if SpellBookFrame:IsShown() then
        HideUIPanel(SpellBookFrame)
    end
end)

-- 6) Talents: DragonUI's retail-style window (needs level >= 10).
at(4, function() SlashCmdList["DRAGONUI_TALENTS"]() end)
shot(8, "ui_talents")
at(3, function() SlashCmdList["DRAGONUI_TALENTS"]() end)

-- 7) World map (stock 3.3.5a toggles it through ShowUIPanel, not ToggleWorldMap).
at(4, function() ShowUIPanel(WorldMapFrame) end)
shot(10, "ui_worldmap")
at(3, function() HideUIPanel(WorldMapFrame) end)

-- 8) Collections.
at(4, function() DragonUI.ToggleCollections() end)
shot(8, "ui_collections")
at(3, function() DragonUI.ToggleCollections() end)

-- 9) Bags. There is no inventory object offline, so GetContainerNumSlots(0) returns 0 and the
-- stock OpenAllBags() refuses to open anything; report the default 16-slot backpack for the
-- duration of this step so the real bag code path (and DragonUI's bag skin) runs.
at(4, function()
    local origSlots = GetContainerNumSlots
    _G.__lab_origSlots = origSlots
    GetContainerNumSlots = function(id)
        local count = origSlots(id)
        if id == 0 and (not count or count == 0) then
            return 16
        end
        return count
    end
    OpenAllBags()
end)
shot(8, "ui_bags")
at(3, function()
    CloseAllBags()
    if _G.__lab_origSlots then
        GetContainerNumSlots = _G.__lab_origSlots
        _G.__lab_origSlots = nil
    end
end)

-- 10) Quest log.
at(4, function() ShowUIPanel(QuestLogFrame) end)
shot(10, "ui_questlog")
at(3, function() HideUIPanel(QuestLogFrame) end)

-- 11) Game menu + DragonUI add-on manager (from the Esc menu's AddOns button).
at(4, function() ToggleGameMenu() end)
shot(6, "ui_gamemenu")
at(3, function()
    if GameMenuButtonDragonUIAddons then
        GameMenuButtonDragonUIAddons:Click()
    else
        lab_log("tour: GameMenuButtonDragonUIAddons missing")
    end
end)
shot(10, "ui_addon_manager")
at(3, function()
    local manager = _G["DragonUI_AddonList"]
    if manager then manager:Hide() end
    HideUIPanel(GameMenuFrame)
end)

-- 12) Tooltip skin.
at(4, function()
    GameTooltip:SetOwner(UIParent, "ANCHOR_CENTER")
    GameTooltip:SetText("DragonUI Tooltip", 1, 0.82, 0)
    GameTooltip:AddLine("Retail-inspired tooltip skin rendered offline.", 1, 1, 1, true)
    GameTooltip:AddLine("Right click: set focus | Shift: compare", 0.7, 0.7, 0.7)
    GameTooltip:Show()
end)
shot(5, "ui_tooltip")
at(3, function() GameTooltip:Hide() end)

-- Done.
at(4, function()
    lab_log("tour complete")
    lab_exit()
end)
