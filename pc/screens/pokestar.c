#include "pokestar.h"

static const PcScreen *const menus[] = { &PcPokestarBook, &PcPokestarTheater, &PcPokestarRecords };
static const PcScreen *open;

static const void *Owner(void) {
    for (u32 i = 0; i < SDL_arraysize(menus); i++) {
        const void *owner = menus[i]->owner();
        if (owner) {
            open = menus[i];
            return owner;
        }
    }
    return NULL;
}
static void Reset(void) {
    for (u32 i = 0; i < SDL_arraysize(menus); i++)
        menus[i]->reset();
}
static bool Draw(void) {
    return open->draw();
}
static Uint16 Filter(Uint16 keys) {
    return open->filter(keys);
}
static bool Event(PcVideo *video, const SDL_Event *event) {
    return open->event(video, event);
}

const PcScreen PcScreenPokestar = { Owner, Reset, Draw, Filter, Event };
