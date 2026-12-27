#ifndef POKEBW2_PC_REGISTRATION_UI_H
#define POKEBW2_PC_REGISTRATION_UI_H

#include <stdbool.h>

// The registration of a Pokémon just caught (overlay 297): the port's own picture in place of the game's, whose steps,
// cry, question and answers go on underneath. A black half and a white one meet on a seam of ice with the Pokémon across
// it, what it is on the one and what is known of it on the other. The question is the dialogue's (pc/scene_speech.c).
void PcRegistration_Draw(void);
// The question is answered and the halves part: its window is gone
bool PcRegistration_Leaving(void);

#endif
