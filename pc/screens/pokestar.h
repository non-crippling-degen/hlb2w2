#ifndef POKEBW2_PC_SCREENS_POKESTAR_H
#define POKEBW2_PC_SCREENS_POKESTAR_H
#include "screens.h"
#include "../ui_components.h"
#include "../ui_frame.h"
#include "gfl/msg.h"
#include "system/wordset.h"

// Pokéstar Studios: its three menus, each in a file of its own, and what they share (pokestar_film.c)
extern const PcScreen PcPokestarBook; // pokestar_book.c: the scripts to film
extern const PcScreen PcPokestarTheater; // pokestar_theater.c: the movies on the theater's screens
extern const PcScreen PcPokestarRecords; // pokestar_records.c: the record monitor

// The studio's own text, and a message of any bank with its words filled in. The string is good until the next call
MsgData *PcFilm_Bank(void);
const u16 *PcFilm_Text(MsgData *bank, u32 id, WordSet *words);
// Words to fill in; the same set each time
WordSet *PcFilm_Words(void);
const u16 *PcFilm_Title(u32 movie);
// A gross in tenths of a billion
const u16 *PcFilm_Gross(s32 gross);

// The list is a strip of film that runs down the panel, with a frame for each row: rows of them, first the first shown
// of count, the bar at the right standing for the whole of it
enum { PC_FILM_ROW_HEAD = 80 };
void PcFilm_Strip(PcUiRect panel, u32 first, u32 rows, u32 count);
PcUiRect PcFilm_Row(PcUiRect panel, u32 row, u32 rows);
// A frame of the strip in the colour of a movie's series, with a dark head of PC_FILM_ROW_HEAD
void PcFilm_Frame(PcUiRect rect, u32 color, bool selected, PcUiAction action);
u32 PcFilm_Color(u32 movie);

// The movie's poster, 1.6 times as wide as high, with its title and the line under it. These pictures share the
// screen's own picture with PcUi_PokemonFront's, so a page has one or the other
void PcFilm_Poster(Font *font, PcUiRect rect, u32 movie, const u16 *line);
enum { PC_FILM_NEW, PC_FILM_FAMOUS, PC_FILM_BEST, PC_FILM_RECORD, PC_FILM_STAR, PC_FILM_MARKS = PC_FILM_STAR + 3 };
void PcFilm_Mark(u32 mark, float x, float y, float scale);
void PcFilm_Icon(u32 slot, u32 species, u32 form, u32 sex, float x, float y, float size);
// A trainer class's picture, its feet in the middle of floor
void PcFilm_Trainer(u32 trainerClass, float center, float floor, float scale);

// A heading of the studio's text and the words under it (NULL for none), and where the next may start
float PcFilm_Section(Font *font, u32 heading, const u16 *text, PcUiRect rect, u32 lines);
// The question of a menu of the game's and its answers, standing in rect, and the click on one of them
void PcFilm_Question(Font *font, const u16 *question, AppTaskMenu *menu, PcUiRect rect);
Uint16 PcFilm_Answer(AppTaskMenu *menu, PcUiAction action);
// The keys for one of the game's framed lists, which stop at their ends: a press past an end becomes L or R, which take
// the list to its other end
Uint16 PcFilm_KeysRound(Uint16 keys, Uint16 pressed, int selected, int count);
#endif
