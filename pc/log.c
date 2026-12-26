#ifndef _WIN32
#define _DARWIN_C_SOURCE
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "log.h"
#include "save.h"
#include "sdk/fatal.h"
#include <signal.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <io.h>
#include <windows.h>
#include <dbghelp.h>
#else
#include <unistd.h>
#endif
#if defined(__APPLE__) || defined(__GLIBC__)
#include <execinfo.h>
#define HAVE_BACKTRACE
#endif

static const char crashMark[] = "*** The game crashed: ";
static FILE *file;
static int fileNumber = -1;
static SDL_LogOutputFunction usual;
static void *usualData;
static char currentPath[1024];
// The player has been told of this stop already, and need not be again at the next start
static volatile sig_atomic_t told;
// A game left running for days must not fill the disk
enum { LONGEST = 8 * 1024 * 1024 };
static long written;

static bool Windowless(void) {
    return SDL_getenv("POKEBW2_TEST_OFFSCREEN") != NULL;
}

static void SDLCALL Output(void *data, int category, SDL_LogPriority priority, const char *message) {
    (void)data;
    if (usual)
        usual(usualData, category, priority, message);
    if (!file || written > LONGEST)
        return;
    const Uint64 now = SDL_GetTicks();
    written += fprintf(file, "%7llu.%03llu %s%s\n", (unsigned long long)(now / 1000), (unsigned long long)(now % 1000),
            priority >= SDL_LOG_PRIORITY_ERROR ? "ERROR: " : priority == SDL_LOG_PRIORITY_WARN ? "WARNING: " : "", message);
    fflush(file);
}

// From here on nothing may be allocated or locked: the game has just stopped in the middle of something
static void Write(const char *text) {
    if (fileNumber >= 0)
        (void)!write(fileNumber, text, (unsigned)strlen(text));
}
#ifdef _WIN32
static void WriteHex(uintptr_t value) {
    char digits[2 * sizeof(value) + 1];
    for (unsigned i = 0; i < 2 * sizeof(value); i++)
        digits[i] = "0123456789abcdef"[(value >> (4 * (2 * sizeof(value) - 1 - i))) & 15];
    digits[2 * sizeof(value)] = 0;
    Write(digits);
}
#endif
static void Crashed(int number) {
    static volatile sig_atomic_t again;
    signal(number, SIG_DFL);
    if (!again) {
        again = 1;
        Write(told ? "*** The game stopped itself: " : crashMark);
        Write(number == SIGSEGV ? "bad memory access" : number == SIGABRT ? "stopped by itself" : number == SIGFPE ? "bad arithmetic"
              : number == SIGILL ? "bad instruction" : "bad address");
        Write("\n");
#ifdef HAVE_BACKTRACE
        void *frames[48];
        backtrace_symbols_fd(frames, backtrace(frames, 48), fileNumber);
#elif defined(_WIN32)
        // Places in the program, counted from its start, which is not where it was built for, and the functions they are
        // in where the program's symbols lie beside it
        void *frames[48];
        const HANDLE process = GetCurrentProcess();
        const BOOL named = SymInitialize(process, NULL, TRUE);
        const uintptr_t start = (uintptr_t)GetModuleHandleW(NULL);
        const unsigned count = CaptureStackBackTrace(0, 48, frames, NULL);
        for (unsigned i = 0; i < count; i++) {
            Write("  +0x");
            WriteHex((uintptr_t)frames[i] - start);
            union {
                SYMBOL_INFO info;
                char room[sizeof(SYMBOL_INFO) + 128];
            } symbol = { .info = { .SizeOfStruct = sizeof(SYMBOL_INFO), .MaxNameLen = 128 } };
            if (named && SymFromAddr(process, (DWORD64)(uintptr_t)frames[i], NULL, &symbol.info)) {
                Write(" ");
                Write(symbol.info.Name);
            }
            Write("\n");
        }
#endif
    }
    raise(number);
}
#ifdef _WIN32
static LONG WINAPI Unhandled(EXCEPTION_POINTERS *what) {
    Write("fault 0x");
    WriteHex((uintptr_t)what->ExceptionRecord->ExceptionCode);
    Write(" at +0x");
    WriteHex((uintptr_t)what->ExceptionRecord->ExceptionAddress - (uintptr_t)GetModuleHandleW(NULL));
    Write("\n");
    Crashed(SIGSEGV);
    return EXCEPTION_EXECUTE_HANDLER;
}
#endif

void PcLog_Tell(const char *title, const char *text) {
    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "%s: %s", title, text);
    if (!Windowless())
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, title, text, NULL);
}

// The game found something it cannot go on from. It says so, says where the log is, and stops.
static void Fatal(const char *text) {
    char full[1600];
    told = 1;
    SDL_LogCritical(SDL_LOG_CATEGORY_APPLICATION, "%s", text);
    SDL_snprintf(full, sizeof(full),
                 "The game cannot go on from here. Your last save is safe.\n\n%s\n\nPlease send this file with what you were doing:\n%s", text,
                 currentPath);
    if (!Windowless())
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "The game has to stop", full, NULL);
}

static bool PreviousCrashed(const char *path) {
    size_t size;
    char *text = SDL_LoadFile(path, &size);
    bool crashed = text && SDL_strstr(text, crashMark) != NULL;
    SDL_free(text);
    return crashed;
}

void PcLog_Open(void) {
    char previous[1024];
    PcTell = PcLog_Tell;
    const char *named = SDL_getenv("POKEBW2_LOG_FILE");
    if (named)
        SDL_strlcpy(currentPath, named, sizeof(currentPath));
    else if (!PcSave_LogPath(currentPath, sizeof(currentPath)))
        return;
    if (SDL_snprintf(previous, sizeof(previous), "%s-previous.txt", currentPath) >= (int)sizeof(previous))
        return;
    char *end = SDL_strstr(previous, ".txt-previous.txt");
    if (end)
        SDL_strlcpy(end, "-previous.txt", sizeof(previous) - (size_t)(end - previous));
    // If it cannot be moved out of the way it is another running game's, and is left to it
    SDL_PathInfo info;
    const bool ran = SDL_GetPathInfo(currentPath, &info);
    if (ran && !SDL_RenamePath(currentPath, previous))
        return;
    file = fopen(currentPath, "w");
    if (!file)
        return;
    fileNumber = fileno(file);
    SDL_GetLogOutputFunction(&usual, &usualData);
    SDL_SetLogOutputFunction(Output, NULL);
    PcFatal = Fatal;
    static const int numbers[] = { SIGSEGV, SIGABRT, SIGFPE, SIGILL,
#ifdef SIGBUS
                                   SIGBUS,
#endif
    };
    for (unsigned i = 0; i < SDL_arraysize(numbers); i++)
        signal(numbers[i], Crashed);
#ifdef _WIN32
    SetUnhandledExceptionFilter(Unhandled);
#endif
    SDL_Log("hlb2w2 %s on %s", PC_VERSION, SDL_GetPlatform());
    if (ran && PreviousCrashed(previous)) {
        char text[1400];
        SDL_snprintf(text, sizeof(text),
                     "The game crashed the last time it ran. Your saves are kept.\n\nPlease send this file with what you were doing:\n%s", previous);
        PcLog_Tell("The last run crashed", text);
    }
}

void PcLog_Machine(SDL_GPUDevice *device) {
    const SDL_PropertiesID properties = SDL_GetGPUDeviceProperties(device);
    SDL_Log("Graphics: %s, %s, %s", SDL_GetGPUDeviceDriver(device),
            SDL_GetStringProperty(properties, SDL_PROP_GPU_DEVICE_NAME_STRING, "unnamed"),
            SDL_GetStringProperty(properties, SDL_PROP_GPU_DEVICE_DRIVER_INFO_STRING, "no driver given"));
    SDL_Log("Processors: %d; memory: %d MB", SDL_GetNumLogicalCPUCores(), SDL_GetSystemRAM());
}

void PcLog_Close(void) {
    if (!file)
        return;
    SDL_Log("The game was closed");
    SDL_SetLogOutputFunction(usual, usualData);
    PcFatal = NULL;
    fileNumber = -1;
    fclose(file);
    file = NULL;
}
