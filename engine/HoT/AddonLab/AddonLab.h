#ifndef HOT_ADDONLAB_ADDONLAB_H
#define HOT_ADDONLAB_ADDONLAB_H

#include <cstdint>

// Offline add-on test harness: boots straight into the game UI without a server, runs a Lua
// test script against Interface/AddOns, injects clicks, captures screenshots and writes a
// JSON report. Enabled with the -addonlab command line flag.
namespace HoT::AddonLab {

bool Enabled();

// Registers the -addonlab* command line arguments; must run before the command line is parsed.
void RegisterArgs();

// Runs the built-in Lua shims as soon as the game Lua state exists (from InitializeFrameXML,
// before FrameXML and add-on files load) so add-ons that cache globals such as UnitGUID at
// load time pick up the shimmed versions. No-op when the lab is not running.
void SetupEarlyShims();

// Called at the end of InitializeClient() instead of the glue screens when Enabled().
void Start();

// Hooks from the engine. Both are no-ops when the lab is not running.
void NotifyLuaError(const char* message);
void NotifyStatus(int32_t severity, const char* message);

}

#endif
