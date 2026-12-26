#ifndef _WIN32
#define _DARWIN_C_SOURCE
#define _DEFAULT_SOURCE
#endif
#include "file_map.h"
#include <SDL3/SDL.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#ifdef _WIN32
void *PcFileMap_Open(const char *path, size_t *size) {
    WCHAR *wide = (WCHAR *)SDL_iconv_string("UTF-16LE", "UTF-8", path, SDL_strlen(path) + 1);
    if (!wide)
        return NULL;
    const HANDLE file = CreateFileW(wide, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    SDL_free(wide);
    if (file == INVALID_HANDLE_VALUE)
        return NULL;
    LARGE_INTEGER length;
    const HANDLE mapping = GetFileSizeEx(file, &length) ? CreateFileMappingW(file, NULL, PAGE_WRITECOPY, 0, 0, NULL) : NULL;
    void *data = mapping ? MapViewOfFile(mapping, FILE_MAP_COPY, 0, 0, 0) : NULL;
    // The view keeps both open
    if (mapping)
        CloseHandle(mapping);
    CloseHandle(file);
    *size = data ? (size_t)length.QuadPart : 0;
    return data;
}
void PcFileMap_Close(void *data, size_t size) {
    (void)size;
    if (data)
        UnmapViewOfFile(data);
}
#else
void *PcFileMap_Open(const char *path, size_t *size) {
    *size = 0;
    const int file = open(path, O_RDONLY | O_CLOEXEC);
    if (file < 0)
        return NULL;
    struct stat status;
    void *data = MAP_FAILED;
    if (fstat(file, &status) == 0 && status.st_size > 0)
        data = mmap(NULL, (size_t)status.st_size, PROT_READ | PROT_WRITE, MAP_PRIVATE, file, 0);
#ifdef POSIX_FADV_WILLNEED
    // The system reads ahead into its own cache, so that a part's first use does not wait for a slow disk
    posix_fadvise(file, 0, 0, POSIX_FADV_WILLNEED);
#endif
    close(file);
    if (data == MAP_FAILED)
        return NULL;
    *size = (size_t)status.st_size;
    return data;
}
void PcFileMap_Close(void *data, size_t size) {
    if (data)
        munmap(data, size);
}
#endif
