// hlb2w2.exe: starts the app with the Python that comes with it
#include <windows.h>
#include <wchar.h>

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous, PWSTR arguments, int show) {
    static WCHAR folder[32768], command[131072];
    (void)instance;
    (void)previous;
    (void)show;
    GetModuleFileNameW(NULL, folder, ARRAYSIZE(folder));
    *wcsrchr(folder, L'\\') = 0;
    _snwprintf(command, ARRAYSIZE(command) - 1, L"\"%ls\\app\\python\\pythonw.exe\" -B \"%ls\\app\\launcher.py\" %ls",
               folder, folder, arguments);
    STARTUPINFOW startup = { .cb = sizeof(startup) };
    PROCESS_INFORMATION process;
    if (CreateProcessW(NULL, command, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &process))
        return 0;
    DWORD error = GetLastError();
    _snwprintf(command, ARRAYSIZE(command) - 1, L"%ls\\app\\python\\pythonw.exe", folder);
    if (GetFileAttributesW(command) == INVALID_FILE_ATTRIBUTES) {
        _snwprintf(command, ARRAYSIZE(command) - 1,
                   L"The app folder is not beside this file, which is in:\n%ls\n\nIf you opened it from inside the zip, "
                   L"close the zip, right-click it, choose Extract All, and start hlb2w2.exe from the extracted folder.",
                   folder);
    } else {
        WCHAR reason[512] = L"";
        FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, error, 0, reason,
                       ARRAYSIZE(reason), NULL);
        _snwprintf(command, ARRAYSIZE(command) - 1, L"Windows did not start:\n%ls\\app\\python\\pythonw.exe\n\n"
                   L"Error %lu: %ls", folder, error, reason);
    }
    MessageBoxW(NULL, command, L"hlb2w2", MB_ICONERROR);
    return 1;
}
