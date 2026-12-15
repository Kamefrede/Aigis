/* pcsx2-orpheus.exe: the file a mod manager can point at to start Orpheus.
 *
 * Why it exists. Aemulus Package Manager (TekkaGB/AemulusModManager, 6.6.0) asks for the emulator's executable in its settings, but its file
 * picker only accepts a file whose NAME contains "pcsx2" (Windows/ConfigWindowP3F.xaml.cs, SetupPCSX2Shortcut: anything else is logged as
 * "[ERROR] Invalid EXE." and the setting is not changed), and the command line it builds depends on the name: a file named exactly
 * "pcsx2.exe" gets PCSX2 1.6's form, `--nogui --elf="ELF"` and the disc image only when the player was asked for one, so a P3F launch
 * leaves the disc image out; any other name gets the Qt form, `-nogui -elf "ELF" -fastboot -- "ISO"`, which always names the disc
 * (Windows/MainWindow.xaml.cs, LaunchCommand). Orpheus reads both forms (src/platform/files/mods_folder.c, docs/p3/MODS-FILES.md "What
 * Aemulus passes"), so a second file beside p3pc.exe whose name contains "pcsx2" is all that was missing. Copying p3pc.exe would work, but
 * it doubles a 12 MB executable in every Windows package, and the copy would not follow an update of p3pc.exe.
 *
 * So this program is that second name and nothing else: it starts the p3pc.exe beside it with exactly the arguments, working directory and
 * environment it was given, waits for it, and ends with the game's exit code. Aemulus (or a shortcut, or a terminal) starts it once per
 * launch; the game is the sibling p3pc.exe, so an update of p3pc.exe is followed whatever this file does.
 *
 * What makes it transparent:
 *   - the command line: GetCommandLineW() with its first token replaced by the quoted p3pc.exe path, so every argument after the program
 *     name reaches the game byte for byte (no re-quoting of a path with spaces, no lost backslash). Orpheus splits its own
 *     GetCommandLineW (mods_folder.c, split_command_line), so Aemulus's `-nogui -elf "..." -fastboot -- "..."` arrives as written.
 *   - the working directory and the environment: inherited (both CreateProcessW arguments are NULL). Aemulus starts its child in its own
 *     folder, and Orpheus reads Aemulus's Config/Config.xml from the current folder to say once which packages need PCSX2 code patches
 *     (mods_folder.c, p4mods_aemulus_notice): started through this program that is the same folder, so the notice still works.
 *   - the standard streams: passed on when this program has them (a terminal or a script that redirects them); with none (Aemulus starts
 *     its child with no inherited handles) the game gets none, exactly as if Aemulus had started p3pc.exe itself.
 *   - the exit code is the game's, so `pcsx2-orpheus.exe --orpheus-mods check` (or a launcher's report) answers as p3pc.exe would.
 *   - a GUI subsystem program (cmake/p3/900-link.cmake adds it with WIN32), like p3pc.exe itself: no console window appears.
 *
 * A failure here is a failure to start, not a game message: the reason goes to stderr (the game writes its own problems there and in its
 * log) and the exit code is 2. It never shows a dialog: a launcher starts it hidden, and a hidden dialog waits for a click nobody sees.
 * If the sibling p3pc.exe is missing, the exit code says so; if the sibling is this same file (a hardlink or a copy over p3pc.exe), it
 * refuses to start itself for ever.
 *
 * Proved by hidden runs: a Windows run with Aemulus 6.6.0's exact Qt-form arguments on the built pcsx2-orpheus.exe (the launch
 * plan says the Aemulus output is in use, the game reads a mod file, exit 0) and the same arguments under Wine on a Linux host. A release
 * package ships it beside p3pc.exe (tools/p3/win/package.sh, tools/p3/release/package.sh); docs/MODS.md step 4 is what a player reads. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define SELF_MAX 32768 /* the Windows command line limit, in wide characters */

/* stderr, if this program has one (a terminal or a script), as UTF-8; nothing to do otherwise. */
static void say(const wchar_t *first, const wchar_t *second)
{
    wchar_t line[2 * MAX_PATH + 128];
    char utf8[4 * (2 * MAX_PATH + 128)];
    int chars, bytes;
    DWORD written;

    if (second != NULL) {
        wsprintfW(line, L"pcsx2-orpheus: %s: %s\r\n", first, second);
    } else {
        wsprintfW(line, L"pcsx2-orpheus: %s\r\n", first);
    }
    chars = lstrlenW(line);
    bytes = WideCharToMultiByte(CP_UTF8, 0, line, chars, utf8, (int)sizeof utf8, NULL, NULL);
    if (bytes > 0) {
        WriteFile(GetStdHandle(STD_ERROR_HANDLE), utf8, (DWORD)bytes, &written, NULL);
    }
}

/* The folder of this program (not the working directory, not argv[0]: a launcher may start it from anywhere) and the sibling p3pc.exe. */
static int sibling_path(wchar_t *path, DWORD cap)
{
    DWORD n = GetModuleFileNameW(NULL, path, cap);
    wchar_t *slash;

    if (n == 0 || n >= cap) {
        return -1;
    }
    slash = wcsrchr(path, L'\\');
    if (slash == NULL) {
        return -1;
    }
    /* "<folder>\p3pc.exe" replaces this program's own name */
    if ((DWORD)(slash - path) + 1 + 8 + 1 > cap) {
        return -1;
    }
    lstrcpyW(slash + 1, L"p3pc.exe");
    return 0;
}

/* The command line with its program name replaced by `program`: the rest of the line is kept as it came. */
static int child_command_line(const wchar_t *line, const wchar_t *program, wchar_t *out, DWORD cap)
{
    const wchar_t *p = line;
    size_t need;

    while (*p == L' ' || *p == L'\t') p++;
    if (*p == L'"') { /* a quoted program name (Aemulus's FileName is a full path; a shortcut may quote it) */
        p++;
        while (*p != L'\0' && *p != L'"') p++;
        if (*p == L'"') p++;
    } else {
        while (*p != L'\0' && *p != L' ' && *p != L'\t') p++;
    }
    need = wcslen(program) + 2 + wcslen(p) + 1;
    if (need > cap) {
        return -1;
    }
    lstrcpyW(out, L"\"");
    lstrcatW(out, program);
    lstrcatW(out, L"\"");
    lstrcatW(out, p); /* the arguments, unchanged (p is at the first space, or at the end) */
    return 0;
}

/* CreateProcessW's lpApplicationName cannot go past MAX_PATH without the \\?\ prefix; the command line's own limit is separate. */
static const wchar_t *long_path(const wchar_t *path, wchar_t *out, DWORD cap)
{
    if (wcslen(path) < MAX_PATH) {
        return path;
    }
    if (wcslen(path) + 4 + 1 > cap) {
        return path;
    }
    lstrcpyW(out, L"\\\\?\\");
    lstrcatW(out, path);
    return out;
}

int WINAPI WinMain(HINSTANCE instance, HINSTANCE previous, LPSTR command, int show)
{
    wchar_t program[SELF_MAX], line[SELF_MAX], app_long[SELF_MAX];
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    const wchar_t *app;
    HANDLE in, out, err;
    DWORD code = 2;

    (void)instance;
    (void)previous;
    (void)command;
    (void)show;
    if (sibling_path(program, SELF_MAX) != 0) {
        say(L"cannot tell where this program is", NULL);
        return 2;
    }
    if (GetFileAttributesW(program) == INVALID_FILE_ATTRIBUTES) {
        say(L"there is no p3pc.exe beside this program", program);
        return 2;
    }
    {   /* this program started as its own sibling (a hardlink, or a copy over p3pc.exe): refuse instead of starting for ever */
        wchar_t self[MAX_PATH];
        DWORD n = GetModuleFileNameW(NULL, self, MAX_PATH);

        if (n > 0 && n < MAX_PATH && lstrcmpiW(self, program) == 0) {
            say(L"this program is itself the p3pc.exe beside it (a hardlink or a copy over it): start p3pc.exe directly", NULL);
            return 2;
        }
    }
    if (child_command_line(GetCommandLineW(), program, line, SELF_MAX) != 0) {
        say(L"the command line is too long", NULL);
        return 2;
    }
    ZeroMemory(&si, sizeof si);
    si.cb = sizeof si;
    /* a terminal or a script gave this program streams: the game writes to the same ones; with none (a launcher) it gets none */
    in = GetStdHandle(STD_INPUT_HANDLE);
    out = GetStdHandle(STD_OUTPUT_HANDLE);
    err = GetStdHandle(STD_ERROR_HANDLE);
    if (in != NULL && in != INVALID_HANDLE_VALUE && out != NULL && out != INVALID_HANDLE_VALUE && err != NULL && err != INVALID_HANDLE_VALUE) {
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = in;
        si.hStdOutput = out;
        si.hStdError = err;
    }
    app = long_path(program, app_long, SELF_MAX);
    ZeroMemory(&pi, sizeof pi);
    if (!CreateProcessW(app, line, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) {
        wchar_t number[32];

        wsprintfW(number, L"Windows error %lu", (unsigned long)GetLastError());
        say(L"cannot start the game (p3pc.exe)", number);
        return 2;
    }
    CloseHandle(pi.hThread);
    WaitForSingleObject(pi.hProcess, INFINITE);
    if (!GetExitCodeProcess(pi.hProcess, &code)) {
        code = 2;
    }
    CloseHandle(pi.hProcess);
    return (int)code;
}
