#ifndef POKEBW2_PC_SCREENS_TUTOR_H
#define POKEBW2_PC_SCREENS_TUTOR_H

#include "gfl/msg.h"
#include "ui_layout.h"

// A move's type, category, power, accuracy and PP in a block 124 high, for the move tutors' counter (type badge 7)
void PcTutor_DrawMove(Font *font, u32 move, PcUiRect rect);

#endif // POKEBW2_PC_SCREENS_TUTOR_H
