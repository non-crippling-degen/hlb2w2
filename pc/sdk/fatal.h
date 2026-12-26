#ifndef POKEBW2_PC_SDK_FATAL_H
#define POKEBW2_PC_SDK_FATAL_H

// Told why the game is about to stop, if anything is to be told (pc/log.c)
extern void (*PcFatal)(const char *text);
// Tells the player something they must see, if anything does
extern void (*PcTell)(const char *title, const char *text);

#endif
