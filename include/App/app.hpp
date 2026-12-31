#pragma once
/// Starts Frostpane and returns when the user quits. `hidden` starts it in the notification area only.
extern "C" __declspec(dllexport) int FrostpaneRun(bool hidden);
/// Waits until the process ends and then returns the taskbar that a dock has hidden.
extern "C" __declspec(dllexport) void FrostpaneGuard(unsigned long pid);
/// Closes the running Frostpane and waits for it.
extern "C" __declspec(dllexport) void FrostpaneQuit();
