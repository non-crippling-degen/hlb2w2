// The battle view's reach behind the message box: where a battle starts, when it eases back, and that one battle
// leaves nothing for the next.
#include "../battle_camera.h"
#include "check.h"

static PcBattleCamera camera;
static float Steps(unsigned count, bool trainerOut, bool choosing) {
    float wide = 0, previous = PcBattleCamera_Step(&camera, trainerOut, choosing);
    for (unsigned i = 1; i < count; i++) {
        wide = PcBattleCamera_Step(&camera, trainerOut, choosing);
        // Never a jump: at most a twentieth of the way in one tick
        CHECK(wide >= 0 && wide <= 1 && wide - previous < 0.2f && previous - wide < 0.05f);
        previous = wide;
    }
    return previous;
}
int main(void) {
    // A battle opens wide and stays so through its messages and while the player's sprite is out
    PcBattleCamera_Reset(&camera);
    CHECK(Steps(300, false, false) == 1);
    CHECK(Steps(120, true, false) == 1);
    // Once the sprite has gone the view eases back, in forty ticks and no fewer
    CHECK(Steps(39, false, false) > 0);
    CHECK(Steps(1, false, false) == 0);
    CHECK(Steps(500, false, true) == 0 && Steps(500, false, false) == 0);
    // The sprite coming back (a ball being thrown) brings the wide view back, and its leaving eases it away again
    float returning = Steps(6, true, false);
    CHECK(returning > 0 && returning < 1);
    CHECK(Steps(6, true, false) == 1);
    CHECK(Steps(20, false, false) > 0 && Steps(20, false, false) == 0);

    // The next battle starts as the first did, whatever state the last one ended in
    PcBattleCamera_Reset(&camera);
    CHECK(Steps(10, false, false) == 1);
    PcBattleCamera_Reset(&camera);
    Steps(5, true, false);
    Steps(10, false, false);
    PcBattleCamera_Reset(&camera);
    CHECK(camera.opening && !camera.seen && Steps(1, false, false) == 1);

    // A battle whose sprite never shows keeps the wide view until the first choice
    CHECK(Steps(600, false, false) == 1);
    CHECK(Steps(40, false, true) == 0);
    // Leaving the choice does not bring it back
    CHECK(Steps(100, false, false) == 0);
    return 0;
}
