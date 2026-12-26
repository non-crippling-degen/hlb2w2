#ifndef POKEBW2_PC_SCREENS_H
#define POKEBW2_PC_SCREENS_H
#include "video.h"

// The full-screen menus of the game's that have a file of their own in this folder. The first whose owner is not NULL is
// the one on the screen; a new owner starts it afresh. Everything else is as for the menus of menu_ui.c.
typedef struct {
    const void *(*owner)(void);
    void (*reset)(void);
    bool (*draw)(void);
    Uint16 (*filter)(Uint16 keys);
    bool (*event)(PcVideo *video, const SDL_Event *event);
} PcScreen;

extern const PcScreen PcScreenTutor; // tutor.c: the Move Reminder and move tutors
extern const PcScreen PcScreenMailbox; // mailbox.c: the PC's mailbox
extern const PcScreen PcScreenHallOfFame; // hall_of_fame.c: the Hall of Fame on the PC
extern const PcScreen PcScreenManual; // manual.c: the game's manual
extern const PcScreen PcScreenMonolith; // monolith.c: the Entralink's monolith
extern const PcScreen PcScreenPassPower; // pass_power.c: the Pass Powers, from the C-Gear
extern const PcScreen PcScreenMission; // mission.c: a Funfest Mission and its result
extern const PcScreen PcScreenPalPad; // pal_pad.c: the Pal Pad
extern const PcScreen PcScreenBoards; // boards.c: the Battle Subway's and the Marine Tube's boards
extern const PcScreen PcScreenDiplomas; // diplomas.c: the diplomas
extern const PcScreen PcScreenPokestar; // pokestar.c: Pokéstar Studios
// The studio's theater, before and after a movie: true when it drew the window
bool PcPokestar_DrawCinema(void);
extern const PcScreen PcScreenFacilities; // facilities.c: the battle facilities' boards and team choices
extern const PcScreen PcScreenMedals; // medals.c: the Medal Box
extern const PcScreen PcScreenExtras; // extras.c: the main menu's smaller entries
#endif
