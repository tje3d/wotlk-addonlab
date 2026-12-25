-- Small add-on used by examples/test_addon.lua to verify the offline lab.

TestAddon = {
    hits = 0,
}

local frame = CreateFrame("Frame", "TestAddonFrame", UIParent)
frame:SetPoint("CENTER", UIParent, "CENTER", 0, 100)
frame:SetSize(260, 96)

local bg = frame:CreateTexture(nil, "BACKGROUND")
bg:SetAllPoints(frame)
bg:SetTexture(0.05, 0.05, 0.08, 0.9)

local title = frame:CreateFontString(nil, "OVERLAY", "GameFontNormalLarge")
title:SetPoint("TOP", frame, "TOP", 0, -8)
title:SetText("AddonLab Test Addon")
title:SetTextColor(1, 0.82, 0, 1)

local counter = frame:CreateFontString(nil, "OVERLAY", "GameFontHighlight")
counter:SetPoint("BOTTOM", frame, "BOTTOM", 0, 10)
counter:SetText("Clicks: 0")

local button = CreateFrame("Button", "TestAddonButton", frame)
button:SetSize(140, 28)
button:SetPoint("CENTER", frame, "CENTER", 0, 4)
-- New buttons only accept left clicks until they register more (same as the real client).
button:RegisterForClicks("LeftButtonUp", "RightButtonUp")

local buttonBg = button:CreateTexture(nil, "BACKGROUND")
buttonBg:SetAllPoints(button)
buttonBg:SetTexture(0.3, 0.3, 0.36, 1)

local buttonText = button:CreateFontString(nil, "OVERLAY", "GameFontNormal")
buttonText:SetAllPoints(button)
buttonText:SetText("Click Me")
buttonText:SetTextColor(1, 1, 1, 1)

button:SetScript("OnClick", function(_, mouseButton)
    TestAddon.hits = TestAddon.hits + 1
    counter:SetText("Clicks: " .. TestAddon.hits)
    if lab_log then
        lab_log("TestAddon: clicked button=" .. tostring(mouseButton))
    end
end)

TestAddon.frame = frame
TestAddon.button = button
TestAddon.counter = counter

if lab_log then
    lab_log("TestAddon loaded")
end
