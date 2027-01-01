// DreamRaidersPC.exe - asks for the player's Dream Raiders folder, puts the port's d3d9.dll in place and
// starts the game.
//
// On its own:           d3d9.dll is copied next to the player's Game.exe and the game runs from there.
// Under RecompLauncher: nothing is written to the player's folder. Game.exe and d3d9.dll are copied to <data>\game and
//                       run from there, and d3d9.dll lets the game read everything else from the player's folder.
//
// Options: --game=<folder>  use this folder instead of asking
//          --data=<folder>  run from <folder>\game and leave the player's folder alone
//          --choose         ask for the folder again (deleting game-folder.txt does the same)
//
// Plain Win32 without the C++ library, to keep the program small and easy to check.
#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <strsafe.h>

#define PATH_LEN 1024
typedef WCHAR Path[PATH_LEN];

static const WCHAR kTitle[] = L"Dream Raiders PC port";
// Same build check as VerifyGameExe in src/patches.cpp.
static const DWORD kGameTimestamp = 0x50194FC2, kGameImageSize = 53555200;
// Shown to the player by RecompLauncher (see exit_codes in recomplauncher.json).
enum { EXIT_BAD_FOLDER = 20, EXIT_FILES = 21, EXIT_START = 22 };

static bool s_quiet = false; // started by RecompLauncher with a folder: it shows the exit code's message itself

static int Fail(int code, const WCHAR* msg) {
    if (!s_quiet) MessageBoxW(nullptr, msg, kTitle, MB_ICONERROR);
    return code;
}

static void Join(Path out, const WCHAR* dir, const WCHAR* name) { StringCchPrintfW(out, PATH_LEN, L"%s\\%s", dir, name); }
static void ToParent(Path p) {
    WCHAR* s = wcsrchr(p, L'\\');
    if (s) *s = 0;
}
static bool Exists(const WCHAR* dir, const WCHAR* name) {
    Path p;
    Join(p, dir, name);
    return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}

// The remembered folder: one line of UTF-16 text in game-folder.txt (v1.1.0 wrote UTF-8, which is asked for again).
static bool ReadFolder(const WCHAR* file, Path out) {
    DWORD got = 0;
    HANDLE h = CreateFileW(file, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    WCHAR bom = 0;
    bool ok = ReadFile(h, &bom, 2, &got, nullptr) && got == 2 && bom == 0xFEFF &&
              ReadFile(h, out, (PATH_LEN - 1) * sizeof(WCHAR), &got, nullptr) && got;
    CloseHandle(h);
    out[ok ? got / sizeof(WCHAR) : 0] = 0;
    return ok;
}
static void WriteFolder(const WCHAR* file, const WCHAR* folder) {
    HANDLE h = CreateFileW(file, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return; // read-only place: the player is asked again next time
    DWORD w;
    WCHAR bom = 0xFEFF;
    WriteFile(h, &bom, 2, &w, nullptr);
    WriteFile(h, folder, lstrlenW(folder) * sizeof(WCHAR), &w, nullptr);
    CloseHandle(h);
}

// ---------------------------------------------------------------- the player's copy
static bool IsSupportedGame(const WCHAR* dir) {
    Path exe;
    Join(exe, dir, L"Game.exe");
    HANDLE h = CreateFileW(exe, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    IMAGE_DOS_HEADER dos;
    IMAGE_NT_HEADERS32 nt;
    DWORD got;
    bool ok = ReadFile(h, &dos, sizeof(dos), &got, nullptr) && got == sizeof(dos) && dos.e_magic == IMAGE_DOS_SIGNATURE &&
              SetFilePointer(h, dos.e_lfanew, nullptr, FILE_BEGIN) != INVALID_SET_FILE_POINTER &&
              ReadFile(h, &nt, sizeof(nt), &got, nullptr) && got == sizeof(nt) && nt.Signature == IMAGE_NT_SIGNATURE &&
              nt.FileHeader.TimeDateStamp == kGameTimestamp && nt.OptionalHeader.SizeOfImage == kGameImageSize;
    CloseHandle(h);
    return ok;
}

// Accepts the game folder, its Prg folder, or a folder with the game folder directly inside, and makes `dir` the
// game folder. When there's no usable copy, returns false with the reason in *why.
static bool FindGame(Path dir, const WCHAR** why) {
    bool other = false;
    auto usable = [&](const WCHAR* d) {
        if (!Exists(d, L"Game.exe") || !Exists(d, L"Data")) return false;
        if (IsSupportedGame(d)) return true;
        other = true;
        return false;
    };
    int n = lstrlenW(dir);
    if (n > 3 && dir[n - 1] == L'\\') dir[n - 1] = 0;
    if (usable(dir)) return true;
    Path p;
    StringCchCopyW(p, PATH_LEN, dir);
    ToParent(p);
    bool found = usable(p);
    WIN32_FIND_DATAW fd;
    Path all;
    Join(all, dir, L"*");
    HANDLE h = found ? INVALID_HANDLE_VALUE : FindFirstFileW(all, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == L'.') continue;
            Join(p, dir, fd.cFileName);
            found = usable(p);
        } while (!found && FindNextFileW(h, &fd));
        FindClose(h);
    }
    if (found) StringCchCopyW(dir, PATH_LEN, p);
    else *why = other ? L"That folder has a different version of the game. The port needs the RingWide version, with "
                        L"Game.exe dated 1 August 2012."
                      : L"Dream Raiders isn't in that folder. Choose the folder that has Game.exe and the Data folder in it.";
    return found;
}

static bool PickFolder(Path out) {
    IFileOpenDialog* dlg;
    IShellItem* item;
    PWSTR p;
    bool ok = false;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_IFileOpenDialog, (void**)&dlg))) return false;
    dlg->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dlg->SetTitle(L"Choose your Dream Raiders folder (the one with Game.exe in it)");
    dlg->SetOkButtonLabel(L"Use this folder");
    if (SUCCEEDED(dlg->Show(nullptr)) && SUCCEEDED(dlg->GetResult(&item))) {
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p))) {
            ok = SUCCEEDED(StringCchCopyW(out, PATH_LEN, p));
            CoTaskMemFree(p);
        }
        item->Release();
    }
    dlg->Release();
    return ok;
}

// ---------------------------------------------------------------- start
// The port names its settings file in its DLL; no other d3d9.dll does.
static bool IsPortDll(const WCHAR* file) {
    static const char kMark[] = "DreamRaidersPort.ini";
    HANDLE h = CreateFileW(file, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD size = GetFileSize(h, nullptr), got = 0;
    char* d = size < 64 * 1024 * 1024 ? (char*)LocalAlloc(LMEM_FIXED, size) : nullptr;
    bool found = false;
    if (d && ReadFile(h, d, size, &got, nullptr))
        for (DWORD i = 0; !found && i + sizeof(kMark) <= got; i++) found = !memcmp(d + i, kMark, sizeof(kMark));
    LocalFree(d);
    CloseHandle(h);
    return found;
}

// Replaces `to` even when an earlier copy came out read-only.
static bool Copy(const WCHAR* from, const WCHAR* to) {
    SetFileAttributesW(to, FILE_ATTRIBUTE_NORMAL);
    return CopyFileW(from, to, FALSE);
}

static int RunGame(const WCHAR* dir) {
    Path exe;
    Join(exe, dir, L"Game.exe");
    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(exe, nullptr, nullptr, nullptr, FALSE, 0, nullptr, dir, &si, &pi))
        return Fail(EXIT_START, L"Windows couldn't start Game.exe. An antivirus may have blocked it.");
    WaitForSingleObject(pi.hProcess, INFINITE); // RecompLauncher counts the game as running while this program is
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return (int)code;
}

static int StartInGameFolder(const WCHAR* dll, const WCHAR* game) {
    Path to;
    Join(to, game, L"d3d9.dll");
    if (GetFileAttributesW(to) != INVALID_FILE_ATTRIBUTES && !IsPortDll(to)) {
        // Another tool's d3d9.dll: never overwrite it without asking, and keep it.
        Path keep;
        Join(keep, game, L"d3d9.dll.before-port");
        if (MessageBoxW(nullptr, L"Your game folder already has a d3d9.dll from something else.\n\n"
                                 L"Replace it with the port's? The old one is kept as d3d9.dll.before-port.",
                        kTitle, MB_YESNO | MB_ICONQUESTION) != IDYES) return 0;
        CopyFileW(to, keep, FALSE);
    }
    if (lstrcmpiW(dll, to) && !Copy(dll, to)) // the same file when the zip was extracted into the game folder
        return Fail(EXIT_FILES, L"Couldn't copy d3d9.dll into your game folder.\n\nClose the game if it's running. If the "
                                L"folder is protected (like Program Files), move the game somewhere else.");
    return RunGame(game);
}

static int StartInDataFolder(const WCHAR* dll, const WCHAR* game, const WCHAR* data) {
    Path run, from, to;
    Join(run, data, L"game");
    if (!lstrcmpiW(run, game)) return Fail(EXIT_BAD_FOLDER, L"Choose your own copy of the game, not the port's data folder.");
    CreateDirectoryW(data, nullptr);
    CreateDirectoryW(run, nullptr);
    Join(to, run, L"d3d9.dll");
    bool ok = Copy(dll, to);
    Join(from, game, L"Game.exe");
    Join(to, run, L"Game.exe");
    if (!ok || !Copy(from, to))
        return Fail(EXIT_FILES, L"Couldn't get the game ready. Check that the drive has free space and that the game isn't "
                                L"already running.");
    SetEnvironmentVariableW(L"DRPORT_GAME_DIR", game); // read by d3d9.dll (src/main.cpp)
    return RunGame(run);
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    static Path home, dll, game, data, memo;
    const WCHAR* why = L"";
    bool choose = false, given = false, have = false;
    WCHAR flag[4] = L"";
    GetEnvironmentVariableW(L"RECOMPLAUNCHER", flag, 4);
    if (GetEnvironmentVariableW(L"RECOMPLAUNCHER_DATA", data, PATH_LEN) >= PATH_LEN) data[0] = 0;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; i < argc; i++) {
        if (!wcsncmp(argv[i], L"--game=", 7)) given = GetFullPathNameW(argv[i] + 7, PATH_LEN, game, nullptr) != 0;
        else if (!wcsncmp(argv[i], L"--data=", 7)) GetFullPathNameW(argv[i] + 7, PATH_LEN, data, nullptr);
        else if (!wcscmp(argv[i], L"--choose")) choose = true;
    }
    LocalFree(argv);
    s_quiet = given && flag[0] == L'1';

    GetModuleFileNameW(nullptr, home, PATH_LEN);
    ToParent(home);
    Join(dll, home, L"d3d9.dll");
    if (GetFileAttributesW(dll) == INVALID_FILE_ATTRIBUTES)
        return Fail(EXIT_FILES, L"d3d9.dll is missing. Extract the whole zip and keep d3d9.dll next to DreamRaidersPC.exe.\n\n"
                                L"If it was there before, an antivirus may have removed it.");

    if (given) {
        if (!FindGame(game, &why)) return Fail(EXIT_BAD_FOLDER, why);
    } else {
        Join(memo, data[0] ? data : home, L"game-folder.txt");
        if (!choose && Exists(home, L"Game.exe")) {
            StringCchCopyW(game, PATH_LEN, home);
            have = FindGame(game, &why);
        }
        if (!choose && !have) have = ReadFolder(memo, game) && FindGame(game, &why);
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        while (!have) {
            if (!PickFolder(game)) return 0; // cancelled
            have = FindGame(game, &why);
            if (!have && MessageBoxW(nullptr, why, kTitle, MB_RETRYCANCEL | MB_ICONWARNING) != IDRETRY) return 0;
        }
        if (data[0]) CreateDirectoryW(data, nullptr);
        if (lstrcmpiW(game, home)) WriteFolder(memo, game);
    }
    return data[0] ? StartInDataFolder(dll, game, data) : StartInGameFolder(dll, game);
}
