#include "save.h"
#include <string.h>

// A run driven by a test aid (any POKEBW2_TEST_ switch, or a replayed input file) plays, saves and writes settings
// like any other. It must name saves of its own: the player's are never a test's to open.
bool PcSave_ScriptedRun(const char *const *environment) {
    bool scripted = false;
    for (const char *const *variable = environment; variable && *variable; variable++) {
        if (!strncmp(*variable, "POKEBW2_SAVE_FILE=", 18) || !strncmp(*variable, "POKEBW2_SAVE_DIR=", 17))
            return false;
        if (!strncmp(*variable, "POKEBW2_TEST_", 13) || !strncmp(*variable, "POKEBW2_INPUT_REPLAY=", 21))
            scripted = true;
    }
    return scripted;
}
