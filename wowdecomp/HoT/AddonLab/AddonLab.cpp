#include "HoT/AddonLab/AddonLab.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <direct.h>
#ifndef strcasecmp
#define strcasecmp _stricmp
#endif
#define LAB_MKDIR(path) _mkdir(path)
#else
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#define LAB_MKDIR(path) mkdir(path, 0755)
#endif

#include "HoT/HoT.h"
#include "HoT/Lua/Script.h"
#include "Engine/Source/Base/CDataStore.h"
#include "Engine/Source/Base/Status.h"
#include "Engine/Source/ConsoleBase/ConsoleVar.h"
#include "Engine/Source/ConsoleBase/Types.h"
#include "Engine/Source/Event/Event.h"
#include "Engine/Source/FrameScript/FrameScript.h"
#include "Engine/Source/Os/Input.h"
#include "Engine/Source/Os/TimeManager.h"
#include "Engine/Source/Scrn/Scrn.h"
#include "Engine/Source/Storm/H/storm.h"
#include "Engine/Source/lua-5.1/src/lauxlib.h"
#include "Engine/Source/lua-5.1/src/lua.h"
#include "WoW/Source/Object/WGUID.h"
#include "WoW/Source/DB/DBClient/DBClient.h"
#include "WoW/Source/ObjectMgrClient/ObjectMgrClient.h"
#include "WoW/Source/UIUtil/AddOns.h"
#include "WoW/Source/WorldClient/DayNight.h"
#include "WoW/Source/WorldClient/Map.h"
#include "WoW/Source/WorldClient/MapLight.h"
#include "Engine/Source/Model2/M2Light.h"
#include "WoW/Source/Ui/AddOns.h"
#include "WoW/Source/Ui/GameUI.h"
#include "WoW/Source/Ui/ScriptEvents.h"
#include "WoW/Source/WowServices/RealmConnection.h"
#include "WoW/Source/WowServices/Types.h"
#include "WoW/Source/WowSvcs/WowSvcsClient/AccountData.h"
#include "WoW/Source/WowSvcs/WowSvcsClient/ClientServices.h"

// Offline add-on test lab.
//
// -addonlab boots the client straight into the game UI (no glue, no server), loads
// Interface/AddOns, runs a Lua test script against the game Lua state and then writes a JSON
// report and exits. While the script runs it can queue clicks (injected through the normal OS
// input queue so the real frame/mouse event path is exercised), fire game events, run delayed
// Lua callbacks and ask for screenshots of the rendered screen.

extern int32_t s_mapId;

namespace HoT::AddonLab {
namespace {

enum : uint32_t {
    ARG_ENABLED = 0x4C4C0001,
    ARG_SCRIPT = 0x4C4C0002,
    ARG_OUT = 0x4C4C0003,
    ARG_ACCOUNT = 0x4C4C0004,
    ARG_CHARACTER = 0x4C4C0005,
    ARG_REALM = 0x4C4C0006,
    ARG_PRELUDE = 0x4C4C0007,
    ARG_TIMEOUT = 0x4C4C0008,
    ARG_LEVEL = 0x4C4C0009,
};

const _ARGLIST s_args[] = {
    { SCMD_TYPE_BOOL, ARG_ENABLED, "addonlab", nullptr },
    { SCMD_TYPE_STRING, ARG_SCRIPT, "labscript", nullptr },
    { SCMD_TYPE_STRING, ARG_OUT, "labout", nullptr },
    { SCMD_TYPE_STRING, ARG_ACCOUNT, "labaccount", nullptr },
    { SCMD_TYPE_STRING, ARG_CHARACTER, "labchar", nullptr },
    { SCMD_TYPE_STRING, ARG_REALM, "labrealm", nullptr },
    { SCMD_TYPE_STRING, ARG_PRELUDE, "labprelude", nullptr },
    { SCMD_TYPE_STRING, ARG_TIMEOUT, "labtimeout", nullptr },
    { SCMD_TYPE_STRING, ARG_LEVEL, "lablevel", nullptr },
};

struct Config {
    std::string scriptPath;
    std::string outPath = "AddonLab/report.json";
    std::string preludePath;
    std::string account = "ADDONLAB";
    std::string character = "Tester";
    std::string realm = "TestRealm";
    int32_t timeoutSec = 60;
    int32_t level = 1;
};

struct ErrorEntry {
    std::string kind;
    std::string phase;
    std::string message;
    int32_t count = 1;
};

struct ShotEntry {
    std::string name;
    std::string file;
    bool success = false;
};

struct AddonEntry {
    std::string name;
    std::string title;
    std::string version;
    bool enabled = false;
    bool loaded = false;
    bool loadOnDemand = false;
};

struct LuaTimer {
    uint64_t dueTick = 0;
    int32_t ref = 0;
};

enum class ActionType {
    Screenshot,
    ClickDown,
    ClickUp,
};

struct Action {
    ActionType type = ActionType::Screenshot;
    std::string name;
    std::string file;
    int32_t x = 0;
    int32_t y = 0;
    uint32_t button = 0;
};

struct PendingShot {
    std::string name;
    std::string file;
};

Config s_config;
bool s_started = false;
bool s_booted = false;
bool s_done = false;
bool s_loginPending = false;
bool s_scriptPending = false;
bool s_exitRequested = false;
bool s_finishing = false;
bool s_pendingShotActive = false;
uint64_t s_tick = 0;
uint64_t s_scriptTick = 0;
uint32_t s_startMs = 0;
uint32_t s_timeoutMs = 60000;
time_t s_startEpoch = 0;
int32_t s_shotSeq = 0;
uint32_t s_missingTextureCount = 0;

std::string s_errorHandlerSource;
PendingShot s_pendingShot;
std::vector<std::string> s_logs;
std::vector<ErrorEntry> s_errors;
std::vector<std::string> s_warnings;
std::vector<ShotEntry> s_shots;
std::vector<AddonEntry> s_addons;
std::deque<Action> s_actions;
std::vector<LuaTimer> s_timers;

// ---------------------------------------------------------------------------------------------
// Logging and errors

static const char* PhaseName() {
    if (!s_started) {
        return "startup";
    }

    if (s_done) {
        return "done";
    }

    if (s_scriptPending) {
        return "script";
    }

    if (s_booted) {
        return (s_loginPending || s_tick == 0) ? "boot" : "run";
    }

    return "boot";
}

static void PrintLine(const char* prefix, const std::string& line) {
    printf("%s%s\n", prefix, line.c_str());
    fflush(stdout);
}

static void AddLog(const std::string& line) {
    s_logs.push_back(line);
    PrintLine("[lab] ", line);
}

static void AddError(const char* kind, const std::string& message) {
    const std::string phase = PhaseName();

    if (s_errors.size() < 400) {
        for (ErrorEntry& entry : s_errors) {
            if (entry.kind == kind && entry.phase == phase && entry.message == message) {
                entry.count++;
                return;
            }
        }
    } else {
        return;
    }

    ErrorEntry entry;
    entry.kind = kind;
    entry.phase = phase;
    entry.message = message;
    s_errors.push_back(entry);

    char prefix[64];
    snprintf(prefix, sizeof(prefix), "[lab] ERROR (%s/%s): ", kind, phase.c_str());
    PrintLine(prefix, message);
}

static std::string FormatVa(const char* format, va_list args) {
    char buffer[4096];
    vsnprintf(buffer, sizeof(buffer), format, args);
    return buffer;
}

static std::string ReadArgString(uint32_t id) {
    char buffer[1024];

    if (SCmdGetString(id, buffer, sizeof(buffer)) && buffer[0]) {
        return buffer;
    }

    return std::string();
}

static bool ReadWholeFile(const std::string& path, std::string& out) {
    FILE* file = fopen(path.c_str(), "rb");

    if (!file) {
        return false;
    }

    fseek(file, 0, SEEK_END);
    const long size = ftell(file);
    fseek(file, 0, SEEK_SET);

    if (size < 0) {
        fclose(file);
        return false;
    }

    out.resize(static_cast<size_t>(size));

    if (size > 0) {
        const size_t read = fread(&out[0], 1, static_cast<size_t>(size), file);
        out.resize(read);
    }

    fclose(file);
    return true;
}

static void EnsureParentDirectory(const std::string& path) {
    for (size_t i = 1; i < path.size(); i++) {
        if (path[i] == '/' || path[i] == '\\') {
            const std::string dir = path.substr(0, i);
            LAB_MKDIR(dir.c_str());
        }
    }
}

static void WriteJsonString(FILE* file, const std::string& value) {
    fputc('"', file);

    for (unsigned char c : value) {
        switch (c) {
            case '"':
                fputs("\\\"", file);
                break;
            case '\\':
                fputs("\\\\", file);
                break;
            case '\n':
                fputs("\\n", file);
                break;
            case '\r':
                fputs("\\r", file);
                break;
            case '\t':
                fputs("\\t", file);
                break;
            default:
                if (c < 0x20) {
                    fprintf(file, "\\u%04x", c);
                } else {
                    fputc(c, file);
                }
                break;
        }
    }

    fputc('"', file);
}

// ---------------------------------------------------------------------------------------------
// Window and screenshots

struct LabRect {
    int32_t left;
    int32_t top;
    int32_t right;
    int32_t bottom;
};

static void GetWindowSize(int32_t* width, int32_t* height) {
    LabRect rect = { 0, 0, 0, 0 };

    if (OsGetDefaultWindowRect(reinterpret_cast<tagRECT*>(&rect))) {
        *width = rect.right - rect.left;
        *height = rect.bottom - rect.top;
    } else {
        *width = 0;
        *height = 0;
    }
}

static std::string SanitizeShotName(const char* raw) {
    std::string out;

    if (raw) {
        for (const char* p = raw; *p && out.size() < 64; p++) {
            const unsigned char c = static_cast<unsigned char>(*p);

            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-') {
                out += static_cast<char>(c);
            } else {
                out += '_';
            }
        }
    }

    if (out.empty()) {
        out = "shot_" + std::to_string(++s_shotSeq);
    }

    return out;
}

static bool ShotFileExists(const std::string& file) {
    for (const ShotEntry& shot : s_shots) {
        if (shot.file == file) {
            return true;
        }
    }

    return s_pendingShotActive && s_pendingShot.file == file;
}

static void EnqueueScreenshot(const char* rawName) {
    Action action;
    action.type = ActionType::Screenshot;
    action.name = SanitizeShotName(rawName);

    std::string file = "Screenshots/lab_" + action.name + ".png";

    for (int suffix = 2; ShotFileExists(file); suffix++) {
        file = "Screenshots/lab_" + action.name + "_" + std::to_string(suffix) + ".png";
    }

    action.file = file;
    s_actions.push_back(action);
}

static void OnScrnScreenshotDone(int32_t success) {
    if (!s_pendingShotActive) {
        return;
    }

    ShotEntry shot;
    shot.name = s_pendingShot.name;
    shot.file = s_pendingShot.file;
    shot.success = success != 0;
    s_shots.push_back(shot);
    s_pendingShotActive = false;

    AddLog(std::string("screenshot ") + shot.name + " -> " + shot.file + (shot.success ? "" : " (FAILED)"));
}

// ---------------------------------------------------------------------------------------------
// Lua bridge

static void AppendLuaValue(lua_State* L, int32_t index, std::string& out) {
    const int32_t type = lua_type(L, index);

    if (type == LUA_TSTRING || type == LUA_TNUMBER) {
        const char* text = lua_tostring(L, index);
        out += text ? text : "";
    } else if (type == LUA_TBOOLEAN) {
        out += lua_toboolean(L, index) ? "true" : "false";
    } else if (type == LUA_TNIL) {
        out += "nil";
    } else {
        lua_getglobal(L, "tostring");
        lua_pushvalue(L, index);

        if (lua_pcall(L, 1, 1, 0) == 0) {
            const char* text = lua_tostring(L, -1);
            out += text ? text : "?";
            lua_pop(L, 1);
        } else {
            lua_pop(L, 1);
            out += "?";
        }
    }
}

static uint32_t ParseMouseButton(lua_State* L, int32_t index) {
    if (lua_isnumber(L, index)) {
        const int32_t value = static_cast<int32_t>(lua_tonumber(L, index));

        if (value == MOUSE_BUTTON_LEFT || value == MOUSE_BUTTON_RIGHT || value == MOUSE_BUTTON_MIDDLE) {
            return static_cast<uint32_t>(value);
        }

        return MOUSE_BUTTON_LEFT;
    }

    const char* text = lua_tostring(L, index);

    if (text) {
        if (!strcasecmp(text, "RightButton") || !strcasecmp(text, "right")) {
            return MOUSE_BUTTON_RIGHT;
        }

        if (!strcasecmp(text, "MiddleButton") || !strcasecmp(text, "middle")) {
            return MOUSE_BUTTON_MIDDLE;
        }
    }

    return MOUSE_BUTTON_LEFT;
}

static int32_t Script_LabLog(lua_State* L) {
    const int32_t count = lua_gettop(L);
    std::string line;

    for (int32_t i = 1; i <= count; i++) {
        if (i > 1) {
            line += "\t";
        }

        AppendLuaValue(L, i, line);
    }

    AddLog(line);
    return 0;
}

static int32_t Script_LabError(lua_State* L) {
    AddError("script", luaL_optstring(L, 1, "lab_error()"));
    return 0;
}

static int32_t Script_LabAssert(lua_State* L) {
    const bool ok = lua_toboolean(L, 1) != 0;

    if (!ok) {
        char buffer[256];
        snprintf(buffer, sizeof(buffer), "assertion failed: %s", luaL_optstring(L, 2, "(no message)"));
        AddError("assert", buffer);
    }

    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

static int32_t Script_LabScreenshot(lua_State* L) {
    EnqueueScreenshot(luaL_optstring(L, 1, nullptr));
    return 0;
}

static int32_t Script_LabClickPixel(lua_State* L) {
    const int32_t x = static_cast<int32_t>(lua_tonumber(L, 1));
    const int32_t y = static_cast<int32_t>(lua_tonumber(L, 2));
    const uint32_t button = ParseMouseButton(L, 3);

    Action down;
    down.type = ActionType::ClickDown;
    down.x = x;
    down.y = y;
    down.button = button;
    s_actions.push_back(down);

    Action up = down;
    up.type = ActionType::ClickUp;
    s_actions.push_back(up);

    return 0;
}

static int32_t Script_LabWindowSize(lua_State* L) {
    int32_t width = 0;
    int32_t height = 0;
    GetWindowSize(&width, &height);
    lua_pushnumber(L, width);
    lua_pushnumber(L, height);
    return 2;
}

static int32_t Script_LabAfter(lua_State* L) {
    const int32_t frames = static_cast<int32_t>(lua_tonumber(L, 1));

    if (lua_type(L, 2) != LUA_TFUNCTION) {
        return luaL_error(L, "Usage: lab_after(frames, function)");
    }

    lua_pushvalue(L, 2);
    LuaTimer timer;
    timer.ref = luaL_ref(L, LUA_REGISTRYINDEX);
    timer.dueTick = s_tick + (frames > 0 ? static_cast<uint64_t>(frames) : 0);
    s_timers.push_back(timer);
    return 0;
}

static int32_t Script_LabEvent(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);

    if (!name) {
        return 0;
    }

    const char* argument = lua_isstring(L, 2) ? lua_tostring(L, 2) : nullptr;

    for (uint32_t i = 0; i < static_cast<uint32_t>(NUM_SCRIPT_EVENTS); i++) {
        if (g_scriptEvents[i] && !strcmp(g_scriptEvents[i], name)) {
            if (argument) {
                FrameScript_SignalEvent(i, "%s", argument);
            } else {
                FrameScript_SignalEvent(i, nullptr);
            }

            return 0;
        }
    }

    if (HoT::Lua::HasEvent(name)) {
        if (argument) {
            HoT::Lua::SignalEvent(name, "%s", argument);
        } else {
            HoT::Lua::SignalEvent(name, nullptr);
        }

        return 0;
    }

    AddLog(std::string("lab_event: unknown event ") + name);
    return 0;
}

static int32_t Script_LabExit(lua_State* L) {
    s_exitRequested = true;
    return 0;
}

static void RegisterLuaFunctions() {
    HoT::Lua::RegisterFunction("lab_log", Script_LabLog);
    HoT::Lua::RegisterFunction("lab_error", Script_LabError);
    HoT::Lua::RegisterFunction("lab_assert", Script_LabAssert);
    HoT::Lua::RegisterFunction("lab_screenshot", Script_LabScreenshot);
    HoT::Lua::RegisterFunction("lab_click_pixel", Script_LabClickPixel);
    HoT::Lua::RegisterFunction("lab_window_size", Script_LabWindowSize);
    HoT::Lua::RegisterFunction("lab_after", Script_LabAfter);
    HoT::Lua::RegisterFunction("lab_event", Script_LabEvent);
    HoT::Lua::RegisterFunction("lab_exit", Script_LabExit);
}

static const char* s_preludeLua = R"LUA(
-- AddonLab Lua helpers (loaded before the login events fire and before the test script runs).
--
-- The lab has no world and no player object, so a few stock API calls that read the active player
-- produce nothing. Give them minimal safe values so stock FrameXML event handlers (and add-ons
-- that use them during PLAYER_LOGIN) do not error out.
do
    local origGetNumLanguages = GetNumLanguages
    if origGetNumLanguages then
        GetNumLanguages = function()
            local count = origGetNumLanguages()
            if not count or count < 1 then
                return 1
            end

            return count
        end
    end

    local origGetLanguageByIndex = GetLanguageByIndex
    if origGetLanguageByIndex then
        GetLanguageByIndex = function(index)
            local name = origGetLanguageByIndex(index)
            if name then
                return name
            end

            return "Common"
        end
    end

    local origGetRestState = GetRestState
    if origGetRestState then
        GetRestState = function()
            local id, name, factor = origGetRestState()
            if id == nil then
                return 0, "normal", 1.0
            end

            return id, name, factor
        end
    end

    -- Without a world object the client has no GUID for the (synthetic) player. Add-ons routinely
    -- key tables by UnitGUID("player") during PLAYER_LOGIN and error on a nil key.
    local origUnitGUID = UnitGUID
    if origUnitGUID then
        UnitGUID = function(unit)
            local guid = origUnitGUID(unit)
            if (guid == nil or guid == 0) and (unit == "player" or unit == nil) then
                return "0x0000000000000001"
            end

            return guid
        end
    end

    -- The lab boots straight into the game UI and fires PLAYER_LOGIN, so from Lua's point of view
    -- the player is logged in. Add-ons gate major systems (e.g. DragonUI's talent window) on this.
    local origIsLoggedIn = IsLoggedIn
    if origIsLoggedIn and not origIsLoggedIn() then
        IsLoggedIn = function()
            return 1
        end
    end
end

local _lab_orig_print = print
function print(...)
    lab_log(...)
    if _lab_orig_print then
        return _lab_orig_print(...)
    end
end

local function lab_to_pixel(x, y)
    local sw, sh = GetScreenWidth(), GetScreenHeight()
    local ww, wh = lab_window_size()
    if not sw or sw <= 0 or not sh or sh <= 0 or not ww or ww <= 0 or not wh or wh <= 0 then
        error("AddonLab: cannot read screen/window size")
    end
    return x / sw * ww, (1 - y / sh) * wh
end

function lab_click(target, button)
    if type(target) == "string" then
        local name = target
        target = _G[name]
        if type(target) ~= "table" then
            error("lab_click: no global frame named " .. tostring(name))
        end
    end
    if type(target) ~= "table" or type(target.GetRect) ~= "function" then
        error("lab_click: expected a frame, a frame name or use lab_click_at(x, y)")
    end
    local left, bottom, width, height = target:GetRect()
    if not left then
        error("lab_click: frame has no rect (not shown yet?)")
    end
    local px, py = lab_to_pixel(left + width / 2, bottom + height / 2)
    return lab_click_pixel(px, py, button)
end

function lab_click_at(x, y, button)
    local px, py = lab_to_pixel(x, y)
    return lab_click_pixel(px, py, button)
end
)LUA";

static const char* s_defaultScriptLua = R"LUA(
lab_log("AddonLab: no -labscript given; default script")
)LUA";

// ---------------------------------------------------------------------------------------------
// Actions and timers

static void ProcessTimers() {
    if (s_timers.empty()) {
        return;
    }

    lua_State* L = FrameScript_GetContext();

    if (!L) {
        return;
    }

    bool ran = false;

    for (size_t i = 0; i < s_timers.size();) {
        if (s_timers[i].dueTick > s_tick) {
            i++;
            continue;
        }

        const int32_t ref = s_timers[i].ref;
        s_timers.erase(s_timers.begin() + static_cast<ptrdiff_t>(i));
        ran = true;

        lua_rawgeti(L, LUA_REGISTRYINDEX, ref);

        if (lua_pcall(L, 0, 0, 0) != 0) {
            const char* message = lua_tostring(L, -1);
            AddError("lua", message ? message : "(lua error object is not a string)");
            lua_pop(L, 1);
        }

        luaL_unref(L, LUA_REGISTRYINDEX, ref);
    }

    (void)ran;
}

static void ClearTimers() {
    lua_State* L = FrameScript_GetContext();

    if (L) {
        for (const LuaTimer& timer : s_timers) {
            luaL_unref(L, LUA_REGISTRYINDEX, timer.ref);
        }
    }

    s_timers.clear();
}

static void ProcessActions() {
    if (s_actions.empty()) {
        return;
    }

    Action action = s_actions.front();
    s_actions.pop_front();

    switch (action.type) {
        case ActionType::Screenshot:
            s_pendingShot.name = action.name;
            s_pendingShot.file = action.file;
            s_pendingShotActive = true;
            ScrnScreenshotTo(action.file.c_str(), OnScrnScreenshotDone);
            break;

        case ActionType::ClickDown: {
            const int32_t time = static_cast<int32_t>(OsGetAsyncTimeMs());
            OsQueuePut(OS_INPUT_MOUSE_MOVE, 0, action.x, action.y, time);
            OsQueuePut(OS_INPUT_MOUSE_DOWN, static_cast<int32_t>(action.button), action.x, action.y, time);
            break;
        }

        case ActionType::ClickUp: {
            const int32_t time = static_cast<int32_t>(OsGetAsyncTimeMs());
            OsQueuePut(OS_INPUT_MOUSE_UP, static_cast<int32_t>(action.button), action.x, action.y, time);
            break;
        }
    }
}

// ---------------------------------------------------------------------------------------------
// Boot, login, script

static void SetCVarValue(const char* name, const char* value) {
    CVar* var = CVar::Lookup(name);

    if (var) {
        var->Set(value, true, false, false, false);
    }
}

static void CollectAddons() {
    s_addons.clear();

    const uint32_t count = GetNumAddOns();

    for (uint32_t i = 0; i < count; i++) {
        const char* name = GetAddOnByIndex(i);

        if (!name || !name[0]) {
            continue;
        }

        AddonEntry entry;
        entry.name = name;
        const char* title = GetAddOnTitle(name);
        entry.title = (title && title[0]) ? title : name;
        const char* version = GetAddOnMetadata(name, "Version");
        entry.version = version ? version : "";
        entry.enabled = GetAddOnEnableState(name, nullptr, true) != ADDON_ENABLE_STATE_DISABLED;
        entry.loaded = IsAddOnLoaded(name);
        entry.loadOnDemand = IsAddOnLoadOnDemand(name);
        s_addons.push_back(entry);
    }
}

static void PrepareFakeState() {
    // The world is never entered offline, so the map id keeps its "unloaded" value (-1) and
    // world rendering (CGWorldFrame::UpdateDayNight) dereferences a null Map.dbc record.
    {
        static const int32_t candidates[] = { 1, 0, 530, 571 };

        for (int32_t mapId : candidates) {
            if (g_mapDB.GetRecord(mapId)) {
                s_mapId = mapId;
                break;
            }
        }

        // Normally created by CMap::Load (WorldClient/Map.cpp:3190); DayNight::Update and
        // world rendering dereference it every frame.
        if (!CMap::s_mapLight) {
            CMap::s_mapLight = CMap::CreateLight(1, 0);
            CMap::s_mapLight->m_light.SetLightType(M2LIGHT_DIRECT);
            CMap::EnableLight(CMap::s_mapLight);
            CMap::UpdateLight(CMap::s_mapLight);
        }

        // Normally called by CMap::LoadMap; initializes sky/cloud/planet state used by world paint.
        DayNight::LoadMap(s_mapId);
    }

    // Registered by the glue's EnterWorld in the real client; the UI expects it during PLAYER_LOGIN.
    if (!CVar::Lookup("showGameTips")) {
        CVar::Register("showGameTips", nullptr, CVAR_NONE, "0", nullptr, CATEGORY_DEFAULT, false, nullptr, false);
    }

    SetCVarValue("showGameTips", "0");
    SetCVarValue("scriptErrors", "1");

    ClientServices::SetAccountName(s_config.account.c_str());

    REALM_INFO realm = {};
    realm.m_id = 1;
    realm.m_type = 0;
    SStrPrintf(realm.m_realmName, sizeof(realm.m_realmName), "%s", s_config.realm.c_str());
    ClientServices::m_selectRealmInfo = realm;
    ClientServices::m_selectRealmInfoValid = true;

    CHARACTER_INFO character = {};
    character.m_guid.m_guid = 1;
    SStrPrintf(character.m_name, sizeof(character.m_name), "%s", s_config.character.c_str());
    character.m_mapID = 1;
    character.m_zoneID = 0;
    character.m_position = C3Vector(0.0f, 0.0f, 0.0f);
    character.m_raceID = 1;
    character.m_classID = 1;
    character.m_sexID = 0;
    character.m_experienceLevel = static_cast<uint8_t>(s_config.level);
    character.m_firstLogin = 0;
    ClientServices::SetCharacterInfo(&character);
}

static bool RunBoot() {
    PrepareFakeState();

    AddLog("boot: account=" + s_config.account + " character=" + s_config.character + " realm=" + s_config.realm);

    InitializeAddOns(s_config.account.c_str());

    // The real client fills the public add-on list from the server's add-on info response.
    // Feed SetAddOnInfoRequest an empty message (no banned add-ons, no secure add-ons) so
    // GetNumAddOns() and the stock UI's add-on list work offline.
    {
        CDataStore addonInfo;
        addonInfo.Put(static_cast<uint32_t>(0));
        SetAddOnInfoRequest(&addonInfo);
    }

    AddLog("boot: addon scan found " + std::to_string(GetNumAddOns()) + " addon folders");

    AccountDataInitialize(false);
    ClntObjMgrInitializeShared();
    ClntObjMgrInitializeStd(1);

    CGGameUI::InitializeGame();

    CollectAddons();

    for (const AddonEntry& addon : s_addons) {
        if (addon.loaded) {
            AddLog("addon loaded: " + addon.name + (addon.version.empty() ? "" : " v" + addon.version));
        }
    }

    return true;
}

static void DoLogin() {
    AddLog("login: firing PLAYER_LOGIN and PLAYER_ENTERING_WORLD");
    FrameScript_SignalEvent(SCRIPT_EVENT_PLAYER_LOGIN, nullptr);
    FrameScript_SignalEvent(SCRIPT_EVENT_PLAYER_ENTERING_WORLD, nullptr);
}

static void SetupLuaEnvironment() {
    // Replace the stock FrameXML error handler (which pops up the script error frame and its
    // edit boxes) with a quiet one: errors are already captured by the FrameScript.cpp hook.
    FrameScript_Execute("seterrorhandler(function(message) return message end)", "@AddonLab/errorhandler.lua", nullptr);
    // Built-in shims (s_preludeLua) already ran in SetupEarlyShims(), before FrameXML/add-on files loaded.

    if (!s_config.preludePath.empty()) {
        std::string source;

        if (ReadWholeFile(s_config.preludePath, source)) {
            AddLog("running prelude " + s_config.preludePath);
            FrameScript_Execute(source.c_str(), ("@" + s_config.preludePath).c_str(), "AddonLab");
        } else {
            AddError("harness", "cannot read -labprelude file " + s_config.preludePath);
        }
    }
}

static void RunScript() {
    if (!s_config.scriptPath.empty()) {
        std::string source;

        if (ReadWholeFile(s_config.scriptPath, source)) {
            AddLog("running script " + s_config.scriptPath);
            FrameScript_Execute(source.c_str(), ("@" + s_config.scriptPath).c_str(), "AddonLab");
        } else {
            AddError("harness", "cannot read -labscript file " + s_config.scriptPath);
        }
    } else {
        FrameScript_Execute(s_defaultScriptLua, "@AddonLab/default.lua", "AddonLab");
    }
}

// ---------------------------------------------------------------------------------------------
// Report

static const char* ReasonString(const std::string& reason) {
    return reason.c_str();
}

static void WriteReport(const std::string& reason) {
    EnsureParentDirectory(s_config.outPath);
    FILE* file = fopen(s_config.outPath.c_str(), "wb");

    if (!file) {
        fprintf(stderr, "[lab] cannot write report %s\n", s_config.outPath.c_str());
        return;
    }

    int32_t windowWidth = 0;
    int32_t windowHeight = 0;
    GetWindowSize(&windowWidth, &windowHeight);

    char startedAt[64] = "";
    struct tm localTime;
    localtime_r(&s_startEpoch, &localTime);
    strftime(startedAt, sizeof(startedAt), "%Y-%m-%dT%H:%M:%S", &localTime);

    const uint32_t elapsedMs = OsGetAsyncTimeMs() - s_startMs;

    fprintf(file, "{\n");
    fprintf(file, "  \"ok\": %s,\n", s_errors.empty() ? "true" : "false");
    fprintf(file, "  \"mode\": \"addonlab\",\n");
    fprintf(file, "  \"reason\": ");
    WriteJsonString(file, reason);
    fprintf(file, ",\n");
    fprintf(file, "  \"startedAt\": ");
    WriteJsonString(file, startedAt);
    fprintf(file, ",\n");
    fprintf(file, "  \"durationMs\": %u,\n", elapsedMs);
    fprintf(file, "  \"ticks\": %llu,\n", static_cast<unsigned long long>(s_tick));
    fprintf(file, "  \"account\": ");
    WriteJsonString(file, s_config.account);
    fprintf(file, ",\n");
    fprintf(file, "  \"character\": ");
    WriteJsonString(file, s_config.character);
    fprintf(file, ",\n");
    fprintf(file, "  \"realm\": ");
    WriteJsonString(file, s_config.realm);
    fprintf(file, ",\n");
    fprintf(file, "  \"script\": ");
    WriteJsonString(file, s_config.scriptPath);
    fprintf(file, ",\n");
    fprintf(file, "  \"window\": { \"width\": %d, \"height\": %d },\n", windowWidth, windowHeight);

    fprintf(file, "  \"addons\": [");

    for (size_t i = 0; i < s_addons.size(); i++) {
        const AddonEntry& addon = s_addons[i];
        fprintf(file, "%s\n    { \"name\": ", i ? "," : "");
        WriteJsonString(file, addon.name);
        fprintf(file, ", \"title\": ");
        WriteJsonString(file, addon.title);
        fprintf(file, ", \"version\": ");
        WriteJsonString(file, addon.version);
        fprintf(file, ", \"enabled\": %s, \"loaded\": %s, \"loadOnDemand\": %s }",
            addon.enabled ? "true" : "false", addon.loaded ? "true" : "false", addon.loadOnDemand ? "true" : "false");
    }

    fprintf(file, "%s],\n", s_addons.empty() ? "" : "\n  ");

    int32_t luaErrors = 0;
    int32_t statusErrors = 0;
    int32_t assertErrors = 0;

    fprintf(file, "  \"errors\": [");

    for (size_t i = 0; i < s_errors.size(); i++) {
        const ErrorEntry& entry = s_errors[i];

        if (entry.kind == "lua") {
            luaErrors += entry.count;
        } else if (entry.kind == "status") {
            statusErrors += entry.count;
        } else if (entry.kind == "assert") {
            assertErrors += entry.count;
        }

        fprintf(file, "%s\n    { \"kind\": ", i ? "," : "");
        WriteJsonString(file, entry.kind);
        fprintf(file, ", \"phase\": ");
        WriteJsonString(file, entry.phase);
        fprintf(file, ", \"count\": %d, \"message\": ", entry.count);
        WriteJsonString(file, entry.message);
        fprintf(file, " }");
    }

    fprintf(file, "%s],\n", s_errors.empty() ? "" : "\n  ");

    fprintf(file, "  \"warnings\": [");

    for (size_t i = 0; i < s_warnings.size(); i++) {
        if (i) {
            fprintf(file, ",");
        }

        fprintf(file, "\n    ");
        WriteJsonString(file, s_warnings[i]);
    }

    if (s_missingTextureCount) {
        if (!s_warnings.empty()) {
            fprintf(file, ",");
        }

        fprintf(file, "\n    ");
        WriteJsonString(file, std::to_string(s_missingTextureCount) +
            " missing-texture probes ignored (Add-ons probe optional texture paths with SetTexture)");
    }

    fprintf(file, "%s],\n", (s_warnings.empty() && !s_missingTextureCount) ? "" : "\n  ");

    fprintf(file, "  \"logs\": [");

    for (size_t i = 0; i < s_logs.size(); i++) {
        if (i) {
            fprintf(file, ",");
        }

        fprintf(file, "\n    ");
        WriteJsonString(file, s_logs[i]);
    }

    fprintf(file, "%s],\n", s_logs.empty() ? "" : "\n  ");

    fprintf(file, "  \"screenshots\": [");

    for (size_t i = 0; i < s_shots.size(); i++) {
        const ShotEntry& shot = s_shots[i];
        fprintf(file, "%s\n    { \"name\": ", i ? "," : "");
        WriteJsonString(file, shot.name);
        fprintf(file, ", \"file\": ");
        WriteJsonString(file, shot.file);
        fprintf(file, ", \"success\": %s }", shot.success ? "true" : "false");
    }

    fprintf(file, "%s],\n", s_shots.empty() ? "" : "\n  ");

    fprintf(file, "  \"stats\": { \"luaErrors\": %d, \"statusErrors\": %d, \"assertErrors\": %d, \"screenshots\": %zu }\n",
        luaErrors, statusErrors, assertErrors, s_shots.size());
    fprintf(file, "}\n");
    fclose(file);

    fprintf(stdout, "[lab] report written to %s (ok=%s, errors=%zu)\n", s_config.outPath.c_str(),
        s_errors.empty() ? "true" : "false", s_errors.size());
    fflush(stdout);
}

static void FinishNow(const std::string& reason) {
    if (s_done) {
        return;
    }

    s_done = true;
    WriteReport(reason);
    EventInitiateShutdown();
}

// ---------------------------------------------------------------------------------------------
// Tick

static int32_t OnIdle(const void* data, void* param) {
    (void)data;
    (void)param;

    if (!s_started || s_done) {
        return 1;
    }

    ++s_tick;

    const uint32_t now = OsGetAsyncTimeMs();

    if (now - s_startMs > s_timeoutMs) {
        AddError("timeout", "test exceeded " + std::to_string(s_timeoutMs / 1000) + "s timeout");
        FinishNow("timeout");
        return 1;
    }

    if (s_loginPending) {
        s_loginPending = false;
        DoLogin();
        s_scriptPending = true;
        return 1;
    }

    if (s_scriptPending) {
        s_scriptPending = false;
        RunScript();
        s_scriptTick = s_tick;
        return 1;
    }

    ProcessTimers();

    if (s_exitRequested && !s_timers.empty()) {
        ClearTimers();
    }

    ProcessActions();

    const bool drained = s_actions.empty() && (s_exitRequested || s_timers.empty());

    if (drained && (s_exitRequested || s_tick >= s_scriptTick + 2)) {
        if (!s_finishing) {
            // A screenshot request is asynchronous: the file is written during the next paint and
            // the callback records the entry in the report. Wait for pending shots before deciding.
            if (s_pendingShotActive) {
                return 1;
            }

            if (s_shots.empty()) {
                EnqueueScreenshot("final");
                s_finishing = true;
                return 1;
            }

            FinishNow(s_exitRequested ? "exit" : "done");
            return 1;
        }

        if (s_actions.empty() && !s_pendingShotActive) {
            FinishNow(s_exitRequested ? "exit" : "done");
        }
    }

    return 1;
}

} // namespace

// ---------------------------------------------------------------------------------------------
// Public entry points

bool Enabled() {
    return SCmdGetBool(ARG_ENABLED) != 0;
}

void RegisterArgs() {
    SCmdRegisterArgList(s_args, sizeof(s_args) / sizeof(s_args[0]));
}

void SetupEarlyShims() {
    if (!s_started) {
        return;
    }

    FrameScript_Execute(s_preludeLua, "@AddonLab/prelude.lua", "AddonLab");
}

void Start() {
    if (s_started) {
        return;
    }

    s_started = true;
    s_startEpoch = time(nullptr);
    s_startMs = OsGetAsyncTimeMs();

    if (const std::string value = ReadArgString(ARG_SCRIPT); !value.empty()) {
        s_config.scriptPath = value;
    }

    if (const std::string value = ReadArgString(ARG_OUT); !value.empty()) {
        s_config.outPath = value;
    }

    if (const std::string value = ReadArgString(ARG_PRELUDE); !value.empty()) {
        s_config.preludePath = value;
    }

    if (const std::string value = ReadArgString(ARG_ACCOUNT); !value.empty()) {
        s_config.account = value;
    }

    if (const std::string value = ReadArgString(ARG_CHARACTER); !value.empty()) {
        s_config.character = value.substr(0, CHARACTER_INFO::NAME_BYTE_CAPACITY - 1);
    }

    if (const std::string value = ReadArgString(ARG_REALM); !value.empty()) {
        s_config.realm = value;
    }

    if (const std::string value = ReadArgString(ARG_TIMEOUT); !value.empty()) {
        int32_t seconds = atoi(value.c_str());

        if (seconds < 2) {
            seconds = 2;
        }

        if (seconds > 3600) {
            seconds = 3600;
        }

        s_config.timeoutSec = seconds;
    }

    if (const std::string value = ReadArgString(ARG_LEVEL); !value.empty()) {
        int32_t level = atoi(value.c_str());

        if (level < 1) {
            level = 1;
        }

        if (level > 80) {
            level = 80;
        }

        s_config.level = level;
    }

    s_timeoutMs = static_cast<uint32_t>(s_config.timeoutSec) * 1000u;
    EnsureParentDirectory(s_config.outPath);

    // Registered before RunBoot: Lua::LoadGame inside InitializeFrameXML copies the registered
    // function list into the Lua state, so anything registered later would never reach Lua.
    RegisterLuaFunctions();

    AddLog("start: script=" + (s_config.scriptPath.empty() ? std::string("(default)") : s_config.scriptPath) +
        " out=" + s_config.outPath + " timeout=" + std::to_string(s_config.timeoutSec) + "s");

    RunBoot();
    SetupLuaEnvironment();
    s_booted = true;
    s_loginPending = true;

    AddLog("boot complete in " + std::to_string(OsGetAsyncTimeMs() - s_startMs) + "ms");

    EventRegister(EVENT_ID_IDLE, OnIdle);
}

void NotifyLuaError(const char* message) {
    if (!s_started || s_done) {
        return;
    }

    AddError("lua", message ? message : "(null)");
}

void NotifyStatus(int32_t severity, const char* message) {
    if (!s_started || s_done || !message) {
        return;
    }

    if (severity >= STATUS_ERROR) {
        // A missing SavedVariables file is normal for a fresh account in the lab.
        if (strstr(message, "Error loading WTF") && strstr(message, "SavedVariables.lua")) {
            if (s_warnings.size() < 200) {
                s_warnings.push_back(message);
            }

            return;
        }

        // Add-ons (DragonUI's add-on manager, for example) probe for optional texture files by
        // calling SetTexture; the real client ignores a missing texture, so don't fail the test.
        if (strstr(message, "Error loading texture file")) {
            ++s_missingTextureCount;
            return;
        }

        AddError("status", message);
    } else if (severity == STATUS_WARNING) {
        if (s_warnings.size() < 200) {
            s_warnings.push_back(message);
        }
    }
}

} // namespace HoT::AddonLab
