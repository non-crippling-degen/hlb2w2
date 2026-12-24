#ifndef POKEBW2_HOST_SETTINGS_H
#define POKEBW2_HOST_SETTINGS_H
#include "struct_decls.h"
#include "types.h"
void PcSettings_ApplyGame(Config *config);
// True when the host's text speed is Instant: every message prints a page at a time.
BOOL PcSettings_InstantText(void);
#endif
