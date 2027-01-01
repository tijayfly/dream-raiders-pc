#include "version.h"
// Dream Raiders PC port - loaded as d3d9.dll next to Game.exe.
#include "common.h"
#include <stdlib.h>

std::string g_gameDir, g_portDir;
bool g_separateGame = false;
HMODULE g_module = nullptr;

static void Init() {
    char exe[MAX_PATH];
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    g_gameDir = exe;
    g_gameDir = g_gameDir.substr(0, g_gameDir.find_last_of("\\/") + 1);
    g_portDir = g_gameDir + "port\\";
    // DreamRaidersPC.exe runs a copy of Game.exe from its own data folder under RecompLauncher, and names the
    // player's folder here. The game then reads everything from there, and nothing is written to it.
    char from[MAX_PATH];
    DWORD n = GetEnvironmentVariableA("DRPORT_GAME_DIR", from, MAX_PATH);
    if (n && n < MAX_PATH) {
        g_gameDir = from;
        if (g_gameDir.back() != '\\') g_gameDir += '\\';
        g_separateGame = true;
    }
    CreateDirectoryA(g_portDir.c_str(), nullptr);
    LogInit(g_portDir + "port.log");
    Log("Dream Raiders PC port v" PORT_VERSION_STR ", built " __DATE__ " " __TIME__);
    Log("game folder: %s%s", g_gameDir.c_str(), g_separateGame ? " (read only)" : "");
    Log("command line: %s", GetCommandLineA());

    // The game loads Data\... relative to the working directory: make it the game folder.
    SetCurrentDirectoryA(g_gameDir.c_str());

    ConfigLoad();
    ConfigSave(); // writes a complete, commented-free ini with every option on first run
    ComputeLayout();
    if (!VerifyGameExe()) {
        MessageBoxA(nullptr,
                    "This Game.exe is not the build the Dream Raiders PC port was made for.\n"
                    "Hardware emulation is disabled; the game will probably not start.",
                    "Dream Raiders PC port", MB_ICONWARNING);
    }
    PrepareSaveFiles();
    BuildRuntimeGameIni();
    ApplyCodePatches();
    InstallImportHooks();
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        g_module = inst;
        // Only act inside the game, not if some other program loads this d3d9.dll.
        char exe[MAX_PATH];
        GetModuleFileNameA(nullptr, exe, MAX_PATH);
        const char* base = strrchr(exe, '\\');
        base = base ? base + 1 : exe;
        if (_stricmp(base, "Game.exe") == 0) Init();
    }
    return TRUE;
}
