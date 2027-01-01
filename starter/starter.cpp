// DreamRaidersPC.exe - asks for the player's Dream Raiders folder, puts the port's d3d9.dll in place and
// starts the game.
//
// On its own:           d3d9.dll is copied next to the player's Game.exe and the game runs from there.
// Under RecompLauncher: nothing is written to the player's folder. The game runs from <data>\game, which holds
//                       copies of the few small top-level files and, while the game is open, links to the big folders.
//
// Options: --game=<folder>  use this folder instead of asking
//          --data=<folder>  run from <folder>\game and leave the player's folder alone
//          --choose         ask for the folder again (also: hold Shift while starting)
#include <windows.h>
#include <winioctl.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <string>
#include <vector>

static const wchar_t kTitle[] = L"Dream Raiders PC port";
// Same build check as VerifyGameExe in src/patches.cpp.
static const DWORD kGameTimestamp = 0x50194FC2, kGameImageSize = 53555200;
// Shown to the player by RecompLauncher (see exit_codes in recomplauncher.json).
enum { EXIT_BAD_FOLDER = 20, EXIT_FILES = 21, EXIT_START = 22 };

static bool s_quiet = false; // started by RecompLauncher with a folder: it shows the exit code's message itself

static int Fail(int code, const std::wstring& msg) {
    if (!s_quiet) MessageBoxW(nullptr, msg.c_str(), kTitle, MB_ICONERROR | MB_SETFOREGROUND);
    return code;
}

// ---------------------------------------------------------------- paths and small files
static bool IsFile(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
static bool IsDir(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}
static bool IsLink(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT);
}
static std::wstring Parent(const std::wstring& p) {
    size_t i = p.find_last_of(L'\\');
    return i == std::wstring::npos ? L"" : p.substr(0, i);
}
static std::wstring FullPath(std::wstring p) {
    wchar_t buf[32768];
    DWORD n = GetFullPathNameW(p.c_str(), 32768, buf, nullptr);
    if (n && n < 32768) p = buf;
    while (p.size() > 3 && p.back() == L'\\') p.pop_back();
    return p;
}
static std::wstring Env(const wchar_t* name) {
    wchar_t buf[32768];
    DWORD n = GetEnvironmentVariableW(name, buf, 32768);
    return n && n < 32768 ? buf : L"";
}
static bool ReadAll(const std::wstring& p, std::string& out) {
    HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD size = GetFileSize(h, nullptr), got = 0;
    out.resize(size);
    bool ok = !size || (ReadFile(h, &out[0], size, &got, nullptr) && got == size);
    CloseHandle(h);
    return ok;
}
// One path per file, kept as UTF-8.
static std::wstring ReadPath(const std::wstring& file) {
    std::string s;
    if (!ReadAll(file, s) || s.empty()) return L"";
    std::wstring w(s.size(), 0);
    w.resize(MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], (int)w.size()));
    return w;
}
static void WritePath(const std::wstring& file, const std::wstring& path) {
    std::string s(path.size() * 3, 0);
    s.resize(WideCharToMultiByte(CP_UTF8, 0, path.data(), (int)path.size(), &s[0], (int)s.size(), nullptr, nullptr));
    HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return; // read-only place: the player is asked again next time
    DWORD w;
    WriteFile(h, s.data(), (DWORD)s.size(), &w, nullptr);
    CloseHandle(h);
}
static bool CopyIfDifferent(const std::wstring& from, const std::wstring& to) {
    std::string a, b;
    if (ReadAll(from, a) && ReadAll(to, b) && a == b) return true;
    return CopyFileW(from.c_str(), to.c_str(), FALSE);
}

// ---------------------------------------------------------------- the player's copy
static bool IsSupportedGame(const std::wstring& exe) {
    std::string d;
    if (!ReadAll(exe, d) || d.size() < sizeof(IMAGE_DOS_HEADER)) return false;
    auto dos = (const IMAGE_DOS_HEADER*)d.data();
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0 ||
        (size_t)dos->e_lfanew + sizeof(IMAGE_NT_HEADERS32) > d.size()) return false;
    auto nt = (const IMAGE_NT_HEADERS32*)(d.data() + dos->e_lfanew);
    return nt->Signature == IMAGE_NT_SIGNATURE && nt->FileHeader.TimeDateStamp == kGameTimestamp &&
           nt->OptionalHeader.SizeOfImage == kGameImageSize;
}
static bool LooksLikeGame(const std::wstring& dir) { return IsFile(dir + L"\\Game.exe") && IsDir(dir + L"\\Data"); }

// Accepts the game folder, its Prg folder, or a folder with the game folder directly inside.
// Returns "" with the reason in `why` when there's no usable copy.
static std::wstring FindGame(const std::wstring& picked, std::wstring& why) {
    std::vector<std::wstring> tries{picked, Parent(picked)};
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((picked + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fd.cFileName[0] != L'.')
                tries.push_back(picked + L"\\" + fd.cFileName);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    bool other = false;
    for (auto& t : tries) {
        if (t.empty() || !LooksLikeGame(t)) continue;
        if (IsSupportedGame(t + L"\\Game.exe")) return t;
        other = true;
    }
    why = other ? L"That folder has a different version of the game. The port needs the RingWide version, with "
                  L"Game.exe dated 1 August 2012."
                : L"Dream Raiders isn't in that folder. Choose the folder that has Game.exe and the Data folder in it.";
    return L"";
}

static std::wstring PickFolder() {
    std::wstring out;
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_IFileOpenDialog, (void**)&dlg))) return out;
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dlg->SetTitle(L"Choose your Dream Raiders folder (the one with Game.exe in it)");
    dlg->SetOkButtonLabel(L"Use this folder");
    IShellItem* item = nullptr;
    if (SUCCEEDED(dlg->Show(nullptr)) && SUCCEEDED(dlg->GetResult(&item))) {
        PWSTR p = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p))) {
            out = p;
            CoTaskMemFree(p);
        }
        item->Release();
    }
    dlg->Release();
    return out;
}

// ---------------------------------------------------------------- on its own: d3d9.dll goes next to Game.exe
static bool IsPortDll(const std::wstring& dll) {
    DWORD dummy, n = GetFileVersionInfoSizeW(dll.c_str(), &dummy);
    if (!n) return false;
    std::vector<BYTE> v(n);
    wchar_t* name = nullptr;
    UINT len = 0;
    return GetFileVersionInfoW(dll.c_str(), 0, n, v.data()) &&
           VerQueryValueW(v.data(), L"\\StringFileInfo\\040904b0\\ProductName", (void**)&name, &len) && len &&
           !wcscmp(name, kTitle);
}
static int InstallDll(const std::wstring& dll, const std::wstring& game) {
    std::wstring to = game + L"\\d3d9.dll";
    if (!lstrcmpiW(dll.c_str(), to.c_str())) return 0; // extracted straight into the game folder
    if (IsFile(to) && !IsPortDll(to)) {
        // Another tool's d3d9.dll: never overwrite it without asking, and keep it.
        std::wstring keep = game + L"\\d3d9.dll.before-port";
        if (MessageBoxW(nullptr, L"Your game folder already has a d3d9.dll from something else.\n\n"
                                 L"Replace it with the port's? The old one is kept as d3d9.dll.before-port.",
                        kTitle, MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND) != IDYES) return -1;
        if (!MoveFileExW(to.c_str(), keep.c_str(), MOVEFILE_REPLACE_EXISTING))
            return Fail(EXIT_FILES, L"Couldn't rename the old d3d9.dll. Close the game if it's running, then try again.");
    }
    if (!CopyIfDifferent(dll, to))
        return Fail(EXIT_FILES, L"Couldn't copy d3d9.dll into:\n" + game + L"\n\nClose the game if it's running. If the "
                                L"folder is protected (like Program Files), move the game somewhere else.");
    return 0;
}

// ---------------------------------------------------------------- under RecompLauncher: run from <data>\game
static const wchar_t* const kFolders[] = {L"Data", L"Images", L"Prg"};

static bool MakeJunction(const std::wstring& link, const std::wstring& target) {
    if (!CreateDirectoryW(link.c_str(), nullptr)) return false;
    std::wstring sub = L"\\??\\" + target;
    struct Header { DWORD tag; WORD size, reserved, subOff, subLen, printOff, printLen; };
    size_t subB = sub.size() * 2, prnB = target.size() * 2, paths = subB + 2 + prnB + 2;
    std::vector<BYTE> buf(sizeof(Header) + paths);
    auto h = (Header*)buf.data();
    bool ok = false;
    if (buf.size() <= MAXIMUM_REPARSE_DATA_BUFFER_SIZE) {
        *h = {IO_REPARSE_TAG_MOUNT_POINT, (WORD)(8 + paths), 0, 0, (WORD)subB, (WORD)(subB + 2), (WORD)prnB};
        memcpy(buf.data() + sizeof(Header), sub.c_str(), subB + 2);
        memcpy(buf.data() + sizeof(Header) + subB + 2, target.c_str(), prnB + 2);
        HANDLE d = CreateFileW(link.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                               FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (d != INVALID_HANDLE_VALUE) {
            DWORD got;
            ok = DeviceIoControl(d, FSCTL_SET_REPARSE_POINT, h, (DWORD)buf.size(), nullptr, 0, &got, nullptr);
            CloseHandle(d);
        }
    }
    // A link that doesn't lead anywhere (a network drive, say) is no use.
    if (ok) {
        WIN32_FIND_DATAW fd;
        HANDLE f = FindFirstFileW((link + L"\\*").c_str(), &fd);
        if (f != INVALID_HANDLE_VALUE) FindClose(f);
        else ok = false;
    }
    if (!ok) RemoveDirectoryW(link.c_str());
    return ok;
}
// RemoveDirectory on a link takes away the link only, never what it points at.
static void RemoveLinks(const std::wstring& run) {
    for (auto f : kFolders)
        if (IsLink(run + L"\\" + f)) RemoveDirectoryW((run + L"\\" + f).c_str());
}
static bool CopyFolder(const std::wstring& from, const std::wstring& to) {
    std::wstring a = from + L"\\*", b = to;
    a.push_back(0); // both lists end with two zeros
    b.push_back(0);
    CreateDirectoryW(to.c_str(), nullptr);
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_COPY;
    op.pFrom = a.c_str();
    op.pTo = b.c_str();
    op.fFlags = FOF_NOCONFIRMATION | FOF_NOCONFIRMMKDIR | FOF_NOERRORUI;
    return SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
}
static int PrepareRunFolder(const std::wstring& dll, const std::wstring& game, const std::wstring& run) {
    CreateDirectoryW(Parent(run).c_str(), nullptr);
    CreateDirectoryW(run.c_str(), nullptr);
    RemoveLinks(run); // left over when the last session was cut off
    bool ok = CopyIfDifferent(dll, run + L"\\d3d9.dll") && CopyIfDifferent(game + L"\\Game.exe", run + L"\\Game.exe");
    if (IsFile(game + L"\\Game.ini")) ok = ok && CopyIfDifferent(game + L"\\Game.ini", run + L"\\Game.ini");
    if (IsFile(game + L"\\settings.tg") && !IsFile(run + L"\\settings.tg"))
        ok = ok && CopyFileW((game + L"\\settings.tg").c_str(), (run + L"\\settings.tg").c_str(), TRUE);
    // The port's own shortcut to Game.exe wouldn't work from here: the folder links only exist while the game is open.
    CreateDirectoryW((run + L"\\port").c_str(), nullptr);
    WritePrivateProfileStringW(L"Game", L"ShortcutCreated", L"1", (run + L"\\port\\DreamRaidersPort.ini").c_str());
    for (auto f : kFolders) {
        std::wstring from = game + L"\\" + f, to = run + L"\\" + f, mark = to + L".copied-from.txt";
        if (!ok || !IsDir(from) || MakeJunction(to, from)) continue;
        // No links here (a drive that isn't NTFS, a network folder): copy it, once.
        if (IsDir(to) && ReadPath(mark) == from) continue;
        DeleteFileW(mark.c_str());
        ok = CopyFolder(from, to);
        if (ok) WritePath(mark, from);
    }
    if (ok) return 0;
    RemoveLinks(run);
    return Fail(EXIT_FILES, L"Couldn't get the game ready in:\n" + run + L"\n\nCheck that the drive has free space and that "
                            L"the game isn't already running.");
}

// ---------------------------------------------------------------- start
static int RunGame(const std::wstring& dir) {
    std::wstring exe = dir + L"\\Game.exe", cmd = L"\"" + exe + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi))
        return Fail(EXIT_START, L"Windows couldn't start:\n" + exe + L"\n\nAn antivirus may have blocked it.");
    AllowSetForegroundWindow(pi.dwProcessId);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return (int)code;
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    std::wstring argGame, data = Env(L"RECOMPLAUNCHER_DATA");
    bool choose = GetAsyncKeyState(VK_SHIFT) < 0;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; i < argc; i++) {
        std::wstring a = argv[i];
        if (a.rfind(L"--game=", 0) == 0) argGame = a.substr(7);
        else if (a.rfind(L"--data=", 0) == 0) data = a.substr(7);
        else if (a == L"--choose") choose = true;
    }
    LocalFree(argv);

    wchar_t self[32768];
    GetModuleFileNameW(nullptr, self, 32768);
    std::wstring home = Parent(self), dll = home + L"\\d3d9.dll";
    bool managed = !data.empty();
    if (managed) data = FullPath(data);
    s_quiet = !argGame.empty() && Env(L"RECOMPLAUNCHER") == L"1";

    if (!IsFile(dll))
        return Fail(EXIT_FILES, L"d3d9.dll is missing. Extract the whole zip and keep d3d9.dll next to DreamRaidersPC.exe.\n\n"
                                L"If it was there before, an antivirus may have removed it.");

    std::wstring game, why, memo = (managed ? data : home) + L"\\game-folder.txt";
    if (!argGame.empty()) {
        game = FindGame(FullPath(argGame), why);
        if (game.empty()) return Fail(EXIT_BAD_FOLDER, why);
    } else {
        if (!choose && LooksLikeGame(home)) game = FindGame(home, why);
        if (!choose && game.empty()) {
            std::wstring last = ReadPath(memo);
            if (!last.empty()) game = FindGame(last, why);
        }
        while (game.empty()) {
            std::wstring picked = PickFolder();
            if (picked.empty()) return 0; // cancelled
            game = FindGame(FullPath(picked), why);
            if (game.empty() && MessageBoxW(nullptr, why.c_str(), kTitle, MB_RETRYCANCEL | MB_ICONWARNING | MB_SETFOREGROUND) != IDRETRY)
                return 0;
        }
        if (managed) CreateDirectoryW(data.c_str(), nullptr);
        if (lstrcmpiW(game.c_str(), home.c_str())) WritePath(memo, game);
    }

    if (!managed) {
        int r = InstallDll(dll, game);
        return r < 0 ? 0 : r ? r : RunGame(game);
    }
    std::wstring run = data + L"\\game";
    if (!lstrcmpiW(run.c_str(), game.c_str()))
        return Fail(EXIT_BAD_FOLDER, L"Choose your own copy of the game, not the port's data folder.");
    int r = PrepareRunFolder(dll, game, run);
    if (r) return r;
    r = RunGame(run);
    RemoveLinks(run);
    return r;
}
