#ifndef POKEBW2_PC_FILESYSTEM_H
#define POKEBW2_PC_FILESYSTEM_H

// The caller keeps the extracted resource root alive until the filesystem is shut down.
void PcFs_SetRoot(const char *root);
// Close remaining game streams after all game callbacks have stopped.
void PcFs_Shutdown(void);
// What the game's files cost since the start: how many were opened, reads and bytes, and the time spent in both
typedef struct {
    unsigned long long opens, reads, bytes, nanoseconds;
} PcFsStats;
extern PcFsStats PcFsCounters;

#endif
