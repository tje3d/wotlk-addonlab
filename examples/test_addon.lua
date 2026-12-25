-- Example AddonLab test script: verifies the add-on loaded, clicks its button through the
-- real input queue and checks that the OnClick handler ran.

lab_assert(IsAddOnLoaded("TestAddon"), "TestAddon should be loaded")
lab_assert(TestAddon and TestAddon.hits == 0, "initial hit counter should be 0")

local left, bottom, width, height = TestAddon.button:GetRect()
lab_log("button rect", left, bottom, width, height)

lab_after(10, function()
    lab_click(TestAddon.button)
end)

lab_after(30, function()
    lab_assert(TestAddon.hits == 1, "hits after first click = " .. tostring(TestAddon.hits))
    lab_screenshot("after_click")
    lab_click(TestAddon.button, "RightButton")
end)

lab_after(55, function()
    lab_assert(TestAddon.hits == 2, "hits after right click = " .. tostring(TestAddon.hits))
    lab_log("final hits:", TestAddon.hits)
    lab_exit()
end)
