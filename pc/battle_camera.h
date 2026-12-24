#ifndef POKEBW2_PC_BATTLE_CAMERA_H
#define POKEBW2_PC_BATTLE_CAMERA_H
#include <stdbool.h>

// The player's back sprite ends at the bottom of the console's frame, where the message window hid its cut edge. While
// that sprite may show, the battle's view therefore reaches down behind the message box, and otherwise it keeps clear
// of the panels. This is how far towards the first of those the view is: 1 when a battle opens, easing to 0 once the
// sprite has gone, or at the first choice if it never came, and back up whenever it returns.
typedef struct {
    bool opening, seen;
    int wide;
} PcBattleCamera;
// Before each battle, so that nothing of the last one carries over
void PcBattleCamera_Reset(PcBattleCamera *camera);
// One game tick of a battle. Returns how much of the wide view to blend in, from 0 to 1.
float PcBattleCamera_Step(PcBattleCamera *camera, bool trainerOut, bool choosing);
#endif
