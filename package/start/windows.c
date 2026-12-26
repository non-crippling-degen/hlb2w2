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
    MessageBoxW(NULL, L"The app folder is not beside this file. Extract the whole archive, then start it from there.",
                L"hlb2w2", MB_ICONERROR);
    return 1;
}
