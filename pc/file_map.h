#ifndef POKEBW2_PC_FILE_MAP_H
#define POKEBW2_PC_FILE_MAP_H

#include <stddef.h>

// A whole file in memory of which only the parts that are read take any. What is written to it stays in memory.
void *PcFileMap_Open(const char *path, size_t *size);
void PcFileMap_Close(void *data, size_t size);

#endif
