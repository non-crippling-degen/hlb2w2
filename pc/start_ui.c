#include "start_ui.h"
#include "app/start_menu.h"
#include "app/title.h"
#include "constants/arc.h"
#include "constants/sound.h"
#include "gfl/arc_util.h"
#include "gfl/heap.h"
#include "gfl/key.h"
#include "gfl/msg.h"
#include "gfl/proc.h"
#include "gfl/sound.h"
#include "gx_backend.h"
#include "menu_skin.h"
#include "nitro/host_card.h"
#include "save.h"
#include "ui_assets.h"
#include "pml/poke_party.h"
#include "save/player_info.h"
#include "save/save_control.h"
#include "save/save_table.h"
#include "save/trainer_data_savedata.h"
#include "save/trainer_game_info.h"
#include "settings.h"
#include "settings_ui.h"
#include "system/gf_font.h"
#include "text/system/startmenu_fieldmap_ctrl_hybrid.h"
#include "ui_components.h"
#include "ui_draw.h"
#include "ui_frame.h"
#include "ui_motion.h"
#include "ui_theme.h"
#include "ui_widgets.h"

// The title screen and the menu after it are one stretch of the port's own: the title's scene is the game's, at the
// full width of the window, under a prompt that any key, button or click answers; the menu is the game's own list,
// laid out as a card for the saved game beside a column of commands, with the host's settings and a way out added.

// The port's two entries after the game's own
enum { HOST_SAVES, HOST_SETTINGS, HOST_EXIT, HOST_ITEMS };
// Whose picture the card holds (-1: none read yet); read again when the menu opens
static int portraitSex;
enum { OWNER_MENU = 1, OWNER_SAVES };
static const char *const hostNames[HOST_ITEMS] = { "SAVE DATA", "SETTINGS", "EXIT GAME" };

static Font *titleFont;
static Uint16 titlePress;
// Where the cursor is among the port's entries, or -1 while it is on one of the game's
static int hostFocus = -1;
static bool confirmExit, exitRequested;
// The answer the cursor is on while the exit question is up: 0 EXIT, 1 STAY. It opens on STAY.
static int exitAnswer;
static PcUiInput input;
static PcUiWalk walk = { .target = -1 };
static Uint64 menuOpened;
// How long the menu's parts wait for what goes before them: the title's white, or the saves' panel on its way out,
// which left at savesClosed (0 for never)
static unsigned menuWait;
static Uint64 savesClosed;
// The save last copied to, named or deleted, whose row is lit for a moment
static struct {
    unsigned row;
    Uint64 since;
} changed;
// The saves and the kept copies of the one being played: the row the cursor is on, the profiles first, and the copy
// the player is being asked about, or 0
static struct {
    bool open, restart;
    unsigned row, asking, answer, restore;
    char save[1024];
    // What the last thing asked for came to, shown until the next key
    char note[200];
    bool failed;
    // The save being copied and the one it would replace, counted from 1, or 0
    unsigned copying, replacing;
    // The save the player is asked about deleting, counted from 1, or 0
    unsigned deleting;
    // The save being named, counted from 1, or 0. The keyboard types; a pad turns the last letter with up and down.
    unsigned naming, held;
    // Whether a key has gone down since: the one that opened the name may still be held, and repeat as a letter
    bool typing;
    char name[PC_SAVE_NAME_LENGTH + 1];
    Uint16 nameKeys, namePad;
} saves;
static SDL_Window *window;
// The entry of the list that was left for the saved game's card, which the way back returns to. The list's entries are
// counted as the game counts its own, from the card, with the port's after them.
static u32 leftAt = 1;

static bool ReducedMotion(void) {
    return PcUi_ReducedMotion();
}

Font *PcStartUi_HostFont(void) {
    if (!titleFont)
        titleFont = GFL_FontCreate(ARCID_FONT, 0, 0, FALSE, HEAPID_SYSTEM);
    return titleFont;
}

bool PcTitleUi_IsActive(void) {
    return GCTX_ProcMgrCurrentFunctions() == &TITLE_PROC_FUNCTIONS;
}

// The title's logo is up once the game has switched the lower screen's sprites on, and gone again once it leaves
static bool TitleWaiting(void) {
    return PcTitleUi_IsActive() && (PcGxSubDisplay & (1u << 12)) != 0;
}

bool PcTitleUi_HandleEvent(const SDL_Event *event) {
    if (!PcTitleUi_IsActive())
        return false;
    // Keys and buttons the player has bound reach the game as themselves, which keeps its own combinations working.
    // Anything else stands for the button the title waits for.
    if (event->type == SDL_EVENT_KEY_DOWN && !event->key.repeat && !PcSettings_Key(event->key.scancode) &&
        event->key.scancode != SDL_SCANCODE_ESCAPE && event->key.scancode < SDL_SCANCODE_F1) {
        titlePress = PAD_BUTTON_A;
        return true;
    }
    if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN || event->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN)
        titlePress = PAD_BUTTON_A;
    return false;
}

Uint16 PcTitleUi_FilterKeys(Uint16 keys) {
    if (!PcTitleUi_IsActive()) {
        titlePress = 0;
        return keys;
    }
    keys |= titlePress;
    titlePress = 0;
    return keys;
}

// A value that goes from 0 to 1 and back over the period, in milliseconds, by the clock and not by frames
static float Pulse(unsigned period) {
    float phase = (float)(SDL_GetTicks() % period) / period;
    return phase < 0.5f ? phase * 2 : 2 - phase * 2;
}

// Small lights that rise through the scene: ice in Black 2, embers in White 2. Each has its own column, speed and
// size, fixed by its number, so nothing is kept from frame to frame.
static void Motes(float alpha) {
    const unsigned count = 14;
    Uint64 now = ReducedMotion() ? 0 : SDL_GetTicks();
    for (unsigned i = 0; i < count; i++) {
        unsigned seed = i * 2654435761u;
        float x = 40 + (float)(seed % 1200);
        float speed = 14 + (float)((seed >> 8) % 22);
        float size = 6 + (float)((seed >> 16) % 3) * 3;
        float travel = (float)((now * (Uint64)speed / 1000 + (seed >> 4)) % 760);
        float y = PC_UI_HEIGHT + 20 - travel;
        // Brightest in the middle of its rise
        float fade = travel < 380 ? travel / 380 : (760 - travel) / 380;
        PcUi_Fill(x, y, size, size, -0.40f, i % 3 ? PC_UI_ACCENT_PALE : PC_UI_ACCENT, alpha * fade * 0.7f);
    }
}

// The corners of the frame: two short lines meeting, with a facet of the accent between them
static void Corners(float alpha) {
    const float inset = 28, length = 120, line = 3;
    PcUi_Fill(inset, inset, length, line, -0.40f, PC_UI_ACCENT, alpha);
    PcUi_Fill(inset, inset, line, length * 0.5f, -0.40f, PC_UI_ACCENT, alpha);
    PcUi_Fill(inset + length + 8, inset, 20, line, -0.40f, PC_UI_ACCENT_PALE, alpha * 0.7f);
    PcUi_Fill(PC_UI_WIDTH - inset - length, PC_UI_HEIGHT - inset - line, length, line, -0.40f, PC_UI_ACCENT, alpha);
    PcUi_Fill(PC_UI_WIDTH - inset - line, PC_UI_HEIGHT - inset - length * 0.5f, line, length * 0.5f, -0.40f,
              PC_UI_ACCENT, alpha);
    PcUi_Fill(PC_UI_WIDTH - inset - length - 28, PC_UI_HEIGHT - inset - line, 20, line, -0.40f, PC_UI_ACCENT_PALE,
              alpha * 0.7f);
}

bool PcTitleUi_Draw(void) {
    if (!PcTitleUi_IsActive() || !PcUi_Begin())
        return false;
    // The title's own font goes with its screen, so the port keeps one for its prompt
    PcStartUi_HostFont();
    PcGx.battle_ui = true; // drawn over the scene, which stays
    bool waiting = TitleWaiting();
    Motes(waiting ? 1 : 0.5f);
    if (!waiting)
        return true;
    Corners(0.85f);
    // The prompt breathes between the accent and white, on a strip dark enough to read it against the ice
    const PcUiRect strip = { 400, 592, 480, 52 };
    PcUi_CutPanel(strip.x, strip.y, strip.width, strip.height, PC_UI_CUT, PC_UI_PANEL, 0.72f, PC_UI_ACCENT, 2, -0.41f);
    float glow = ReducedMotion() ? 1 : Pulse(1600);
    PcUi_BoxLabel(titleFont, "PRESS ANY BUTTON", strip, 16, PcUi_Mix(PC_UI_ACCENT, PC_UI_PURE_WHITE, glow), PC_UI_TEXT_CARD_TITLE);
    return true;
}

static void Message(const StartMenuNativeState *menu, u32 id, float x, float y, float right, float bottom, u32 color,
                    PcUiTextRole role) {
    u16 text[512];
    GFL_MsgDataLoadRawStr(menu->msgData, id, text, SDL_arraysize(text));
    PcUi_RoleParagraph(menu->font, text, x, y, right, bottom, color, role);
}

// The saved game's card is the menu's Continue, when the game offers one
static bool HasContinue(const StartMenuNativeState *menu) {
    return menu->saved && menu->count && menu->names[0] == StartmenuFieldmapCtrlHybrid_Text_Continue;
}

// A notice or a question covers the menu and takes every key itself
static bool Covered(const StartMenuNativeState *menu) {
    return menu->notice || menu->message || menu->asking;
}

// While a save is named every key is a letter's, but for Enter, Escape and Backspace
static bool NamingEvent(const SDL_Event *event) {
    size_t length = SDL_strlen(saves.name);
    if (event->type == SDL_EVENT_TEXT_INPUT) {
        const size_t was = length;
        for (const char *c = event->text.text; saves.typing && *c && length < PC_SAVE_NAME_LENGTH; c++)
            if (*c >= ' ' && *c <= '~')
                saves.name[length++] = *c;
        saves.name[length] = 0;
        if (length > was)
            PcUi_Sound(PC_UI_SOUND_CHOOSE);
        return true;
    }
    if (event->type != SDL_EVENT_KEY_DOWN)
        return false;
    saves.typing = saves.typing || !event->key.repeat;
    if (event->key.scancode == SDL_SCANCODE_BACKSPACE && length) {
        saves.name[length - 1] = 0;
        PcUi_Sound(PC_UI_SOUND_BACK);
    } else if (event->key.scancode == SDL_SCANCODE_RETURN && !event->key.repeat)
        saves.nameKeys |= PAD_BUTTON_A;
    else if (event->key.scancode == SDL_SCANCODE_ESCAPE && !event->key.repeat)
        saves.nameKeys |= PAD_BUTTON_B;
    return true;
}

bool PcStartUi_HandleEvent(PcVideo *video, const SDL_Event *event) {
    StartMenuNativeState menu;
    if (PcTitleUi_HandleEvent(event))
        return true;
    if (!StartMenu_GetNativeState(&menu))
        return false;
    if (PcSettingsUi_HostOpen())
        return PcSettingsUi_HandleEvent(video, event);
    window = video->window;
    if (saves.open && saves.naming && NamingEvent(event))
        return true;
    PcUiInput_Sync(&input, &menuOpened, saves.open ? OWNER_SAVES : OWNER_MENU);
    return PcUiInput_Event(&input, video, event);
}

bool PcStartUi_RestartRequested(char save[1024], unsigned *number) {
    if (!saves.restart)
        return false;
    saves.restart = false;
    SDL_strlcpy(save, saves.save, 1024);
    *number = saves.restore;
    return true;
}

// When a file was last written, as a date and a time, or false if there is no such file
static bool FileDate(const char *path, char *text, size_t size) {
    SDL_PathInfo info;
    SDL_DateTime date;
    if (!SDL_GetPathInfo(path, &info) || info.type != SDL_PATHTYPE_FILE ||
        !SDL_TimeToDateTime(info.modify_time, &date, true))
        return false;
    SDL_snprintf(text, size, "%04d-%02d-%02d  %02d:%02d", date.year, date.month, date.day, date.hour, date.minute);
    return true;
}

// What the saves' screen lists, read from the files when the screen opens and not again while it is up: looking a
// save over reads the whole of it.
static struct {
    unsigned profiles, copyCount, copies[PC_CARD_BACKUPS];
    bool exists[PC_SAVE_PROFILES], unusable[PC_SAVE_PROFILES], damaged[PC_CARD_BACKUPS];
    char dates[PC_SAVE_PROFILES][32], copyDates[PC_CARD_BACKUPS][32];
    char names[PC_SAVE_PROFILES][PC_SAVE_NAME_LENGTH + 1], details[PC_SAVE_PROFILES][96];
} listing;

// Whose save it is and how far it has come, or nothing for one the game could not load
static void Details(const char *path, char *text, size_t size) {
    TrainerDataSave trainer;
    TrainerGameInfoSave info;
    text[0] = 0;
    if (!PcCard_ReadBlock(path, &save_block_data, SAVE_BLOCK_TRAINER_DATA, &trainer, sizeof(trainer)) ||
        !PcCard_ReadBlock(path, &save_block_data, SAVE_BLOCK_TRAINER_GAME_INFO, &info, sizeof(info)))
        return;
    // The game keeps the trainer's name before the first real save, and offers no Continue for it
    if (trainer.isIntroSave) {
        SDL_strlcpy(text, "Not saved yet", size);
        return;
    }
    unsigned length = 0, badges = 0;
    while (length < SDL_arraysize(trainer.playerInfo.name) && trainer.playerInfo.name[length] != 0xffff)
        length++;
    for (u32 i = 0; i < TRAINER_GAME_INFO_GYM_COUNT; i++)
        badges += info.badges >> i & 1;
    char *name = SDL_iconv_string("UTF-8", "UTF-16LE", (const char *)trainer.playerInfo.name, length * sizeof(u16));
    SDL_snprintf(text, size, "%s   %u:%02u   %u badge%s", name ? name : "", trainer.playTime.hours, trainer.playTime.minutes,
                 badges, badges == 1 ? "" : "s");
    SDL_free(name);
}

static void ReadListing(void) {
    char played[1024], path[1024];
    SDL_zero(listing);
    listing.profiles = PcSave_HasProfiles() ? PC_SAVE_PROFILES : 1;
    for (unsigned i = 0; i < listing.profiles; i++)
    {
        listing.exists[i] = PcSave_ProfilePath(i, path, sizeof(path)) && PcCard_ValidImage(path) &&
                            FileDate(path, listing.dates[i], sizeof(listing.dates[i]));
        PcSave_Name(i, listing.names[i]);
        if (listing.exists[i])
            Details(path, listing.details[i], sizeof(listing.details[i]));
        // A file in a save's place that is not a save of this port's size cannot be opened, and is not offered
        SDL_PathInfo info;
        listing.unusable[i] = !listing.exists[i] && SDL_GetPathInfo(path, &info) &&
                              (info.type != SDL_PATHTYPE_FILE || info.size < 512 * 1024 || info.size > 512 * 1024 + 544);
    }
    if (!PcSave_Path(played, sizeof(played)))
        return;
    for (unsigned number = 1; number <= PC_CARD_BACKUPS; number++) {
        if (PcCard_BackupPath(played, number, path, sizeof(path)) &&
            FileDate(path, listing.copyDates[listing.copyCount], sizeof(listing.copyDates[0]))) {
            listing.damaged[listing.copyCount] = !PcCard_LoadableImage(path, &save_block_data);
            listing.copies[listing.copyCount++] = number;
        }
    }
}

// The rows of the saves' screen: one for each save, then one for each kept copy of the save being played
static unsigned SaveRows(unsigned *profiles, unsigned copies[PC_CARD_BACKUPS]) {
    *profiles = listing.profiles;
    SDL_memcpy(copies, listing.copies, sizeof(listing.copies));
    return listing.profiles + listing.copyCount;
}

static void Changed(unsigned row) {
    changed.row = row;
    changed.since = SDL_GetTicks();
}

// What the last thing asked for came to, which is heard as well
static void Note(bool failed, const char *text) {
    PcUi_Sound(failed ? PC_UI_SOUND_REFUSE : PC_UI_SOUND_CHOOSE);
    saves.failed = failed;
    SDL_strlcpy(saves.note, text, sizeof(saves.note));
}

static void CopyTo(unsigned target) {
    char from[1024], to[1024], text[sizeof(saves.note)];
    const unsigned source = saves.copying - 1;
    bool copied = PcSave_ProfilePath(source, from, sizeof(from)) && PcSave_ProfilePath(target, to, sizeof(to)) &&
                  PcCard_CopySave(from, to, &save_block_data);
    if (copied) {
        Changed(target);
        SDL_snprintf(text, sizeof(text), "Save %u was copied to save %u.", source + 1, target + 1);
        if (!PcSave_SetName(target, listing.names[source]))
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Naming save %u: %s", target + 1, SDL_GetError());
    } else
        SDL_snprintf(text, sizeof(text), "Save %u could not be copied: %s", source + 1, SDL_GetError());
    Note(!copied, text);
    saves.copying = saves.replacing = 0;
    ReadListing();
}

static void Delete(unsigned profile) {
    char path[1024], text[sizeof(saves.note)];
    bool deleted = PcSave_ProfilePath(profile, path, sizeof(path)) && PcCard_DeleteSave(path) && PcSave_SetName(profile, "");
    if (deleted) {
        Changed(profile);
        SDL_snprintf(text, sizeof(text), "Save %u was deleted.", profile + 1);
    } else
        SDL_snprintf(text, sizeof(text), "Save %u could not be deleted: %s", profile + 1, SDL_GetError());
    Note(!deleted, text);
    ReadListing();
}

static void NameKeys(PcUiAction action) {
    static const char letters[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-";
    const Uint16 directions = PAD_KEY_UP | PAD_KEY_DOWN | PAD_KEY_LEFT | PAD_KEY_RIGHT;
    // The pad alone: a key that the keyboard has on a game button types its letter here
    const Uint16 pad = PcSettings_MenuGamepad();
    Uint16 pressed = saves.nameKeys | (pad & ~saves.namePad);
    saves.held = (pad & directions) && (pad & directions) == (saves.namePad & directions) ? saves.held + 1 : 0;
    if (saves.held && PcUi_RepeatHeld(saves.held))
        pressed |= pad & directions;
    saves.namePad = pad;
    saves.nameKeys = 0;
    size_t length = SDL_strlen(saves.name);
    char was[sizeof(saves.name)];
    SDL_strlcpy(was, saves.name, sizeof(was));
    if (pressed & (PAD_KEY_UP | PAD_KEY_DOWN)) {
        const int count = (int)SDL_arraysize(letters) - 1;
        const char *at = length ? SDL_strchr(letters, saves.name[length - 1]) : letters;
        int next = ((at ? (int)(at - letters) : 0) + (pressed & PAD_KEY_UP ? 1 : count - 1)) % count;
        saves.name[length ? length - 1 : 0] = letters[next];
        saves.name[SDL_max(length, 1u)] = 0;
    } else if ((pressed & PAD_KEY_RIGHT) && length < PC_SAVE_NAME_LENGTH) {
        saves.name[length] = 'A';
        saves.name[length + 1] = 0;
    } else if ((pressed & PAD_KEY_LEFT) && length)
        saves.name[length - 1] = 0;
    if (SDL_strcmp(was, saves.name))
        PcUi_Sound(PC_UI_SOUND_MOVE);
    bool done = (pressed & PAD_BUTTON_A) || (action.kind == PC_UI_ACTION_MENU && action.value == 1);
    if (!done && !(pressed & PAD_BUTTON_B) && action.kind != PC_UI_ACTION_MENU)
        return;
    PcUi_Sound(done ? PC_UI_SOUND_CHOOSE : PC_UI_SOUND_CLOSE);
    if (done) {
        char *start = saves.name;
        while (*start == ' ')
            start++;
        for (length = SDL_strlen(start); length && start[length - 1] == ' ';)
            start[--length] = 0;
        if (PcSave_SetName(saves.naming - 1, start))
            Changed(saves.naming - 1);
        else {
            char text[sizeof(saves.note)];
            SDL_snprintf(text, sizeof(text), "The name could not be kept: %s", SDL_GetError());
            Note(true, text);
        }
        ReadListing();
    }
    saves.naming = 0;
    if (window)
        SDL_StopTextInput(window);
}

static void SavesKeys(Uint16 keys, Uint16 pressed, PcUiAction action) {
    static PcUiRepeat repeat;
    const Uint16 steps = PcUiRepeat_Read(&repeat, keys);
    unsigned profiles, copies[PC_CARD_BACKUPS];
    unsigned rows = SaveRows(&profiles, copies);
    if (saves.naming) {
        NameKeys(action);
        return;
    }
    if (saves.asking || saves.replacing || saves.deleting) {
        // Each changes what is in a save's place, so it is asked first, and the answer starts on No
        if (pressed & (PAD_KEY_LEFT | PAD_KEY_RIGHT)) {
            saves.answer ^= 1;
            PcUi_Sound(PC_UI_SOUND_MOVE);
        }
        bool yes = (action.kind == PC_UI_ACTION_MENU && action.value == 1) || ((pressed & PAD_BUTTON_A) && saves.answer);
        bool answered = yes || (pressed & (PAD_BUTTON_A | PAD_BUTTON_B)) || action.kind != PC_UI_ACTION_NONE;
        // What it then comes to may be heard instead
        if (answered)
            PcUi_Sound(yes ? PC_UI_SOUND_CHOOSE : PC_UI_SOUND_CLOSE);
        if (yes && saves.replacing)
            CopyTo(saves.replacing - 1);
        else if (yes && saves.deleting)
            Delete(saves.deleting - 1);
        else if (yes && PcSave_Path(saves.save, sizeof(saves.save))) {
            saves.restore = saves.asking;
            saves.restart = true;
        } else if (yes)
            Note(true, "The copy could not be put back: the save's place was not found.");
        if (answered)
            saves.asking = saves.replacing = saves.deleting = 0;
        return;
    }
    if (action.kind == PC_UI_ACTION_ROW) {
        saves.row = (unsigned)action.value;
        pressed |= PAD_BUTTON_A;
    } else if (action.kind == PC_UI_ACTION_KEY)
        pressed |= (Uint16)action.value;
    if (pressed)
        saves.note[0] = 0;
    if (pressed & PAD_BUTTON_B) {
        if (saves.copying) {
            saves.copying = 0;
            PcUi_Sound(PC_UI_SOUND_BACK);
        } else {
            saves.open = false;
            input.carried = PC_UI_KEYS_CARRIED;
            savesClosed = SDL_GetTicks();
            menuWait = PC_UI_MOTION_MENU_CLOSE;
            PcUi_Sound(PC_UI_SOUND_CLOSE);
        }
        return;
    }
    // Two columns: the saves, and the kept copies of the one in use, which are no place to copy a save to
    saves.row = SDL_min(saves.row, rows - 1);
    const unsigned was = action.kind == PC_UI_ACTION_ROW ? ~0u : saves.row;
    bool right = saves.row >= profiles;
    if ((pressed & (PAD_KEY_LEFT | PAD_KEY_RIGHT)) && rows > profiles && !saves.copying) {
        saves.row = right ? SDL_min(saves.row - profiles, profiles - 1) : profiles + SDL_min(saves.row, rows - profiles - 1);
        right = !right;
    }
    const unsigned first = right ? profiles : 0, count = right ? rows - profiles : profiles;
    if (steps & PAD_KEY_DOWN)
        saves.row = first + (saves.row - first + 1) % count;
    if (steps & PAD_KEY_UP)
        saves.row = first + (saves.row - first + count - 1) % count;
    // A click is heard for what it does, below
    if (was != ~0u && saves.row != was)
        PcUi_Sound(PC_UI_SOUND_MOVE);
    const unsigned played = PcSave_HasProfiles() ? PcSettings_Get()->profile : 0;
    if (saves.copying) {
        if (!(pressed & PAD_BUTTON_A))
            return;
        // A kept copy can be clicked while a place is chosen, and is none
        if (right)
            Note(true, "Choose one of the saves to copy it to.");
        else if (saves.row == saves.copying - 1)
            Note(true, "Choose another save to copy it to.");
        else if (saves.row == played)
            Note(true, "The save in use cannot be replaced. Play another one first.");
        else if (listing.exists[saves.row] || listing.unusable[saves.row]) {
            saves.replacing = saves.row + 1;
            saves.answer = 0;
        } else
            CopyTo(saves.row);
        return;
    }
    if ((pressed & PAD_BUTTON_X) && !right) {
        if (!listing.exists[saves.row])
            Note(true, "There is nothing in this save to copy.");
        else if (profiles < 2)
            Note(true, "There is no other save to copy it to.");
        else {
            saves.copying = saves.row + 1;
            PcUi_Sound(PC_UI_SOUND_CHOOSE);
        }
        return;
    }
    if ((pressed & PAD_BUTTON_SELECT) && !right) {
        if (!listing.exists[saves.row])
            Note(true, "There is nothing in this save to delete.");
        else if (saves.row == played)
            Note(true, "The save in use cannot be deleted. Play another one first.");
        else {
            saves.deleting = saves.row + 1;
            saves.answer = 0;
        }
        return;
    }
    if ((pressed & PAD_BUTTON_Y) && !right) {
        saves.naming = saves.row + 1;
        SDL_strlcpy(saves.name, listing.names[saves.row], sizeof(saves.name));
        saves.typing = false;
        saves.nameKeys = 0;
        saves.namePad = PC_UI_KEYS_CARRIED;
        saves.held = 0;
        if (window)
            SDL_StartTextInput(window);
        return;
    }
    if (!(pressed & PAD_BUTTON_A))
        return;
    if (right) {
        // A copy the game could not load is shown and not offered
        if (!listing.damaged[saves.row - profiles])
            saves.asking = copies[saves.row - profiles];
        else
            PcUi_Sound(PC_UI_SOUND_REFUSE);
        saves.answer = 0;
    } else if (PcSave_HasProfiles() && saves.row != played && !listing.unusable[saves.row]) {
        // Another save: nothing of this one changes, the game starts again with that one
        PcSettings chosen = *PcSettings_Get();
        chosen.profile = (Uint8)saves.row;
        if (PcSettings_Save(&chosen)) {
            saves.restore = 0;
            saves.save[0] = 0;
            saves.restart = true;
            PcUi_Sound(PC_UI_SOUND_CHOOSE);
        } else {
            char text[sizeof(saves.note)];
            SDL_snprintf(text, sizeof(text), "Save %u could not be chosen: %s", saves.row + 1, SDL_GetError());
            Note(true, text);
        }
    } else
        PcUi_Sound(PC_UI_SOUND_REFUSE);
}

static void Row(Font *font, const char *label, const char *detail, PcUiRect rect, float split, bool selected, bool marked,
                PcUiAction action, float light) {
    bool contrast = PcSettings_Get()->highContrast != 0;
    const float lit = selected ? PcUi_Lit(rect) : 0;
    PcUi_CutPanel(rect.x, rect.y, rect.width, rect.height, PC_UI_CUT, PcUi_Mix(PC_UI_PANEL_RAISED, PC_UI_ACCENT_DEEP, lit), 1,
                  PcUi_Mix(PC_UI_PANEL_LINE, contrast ? PC_UI_PURE_WHITE : PC_UI_ACCENT_PALE, lit), 2, -0.42f);
    PcUi_Control(PcUi_CutShape(rect, PC_UI_CUT), action);
    if (light > 0)
        PcUi_Fill(rect.x + 2, rect.y + 2, rect.width - 4, rect.height - 4, -0.43f, PC_UI_ACCENT_PALE, light * 0.4f);
    if (marked)
        PcUi_Fill(rect.x + 14, rect.y + 12, 6, rect.height - 24, -0.44f, PC_UI_ACCENT, 1);
    PcUi_LineLabel(font, label, rect.x + 34, rect.y + 11, rect.x + split - 10, PC_UI_WHITE, PC_UI_TEXT_VALUE);
    PcUi_LineLabel(font, detail, rect.x + split, rect.y + 13, rect.x + rect.width - 12, selected ? PC_UI_WHITE : PC_UI_MUTED,
                   PC_UI_TEXT_BODY);
}

// The rows come up one after another; a panel on its way out has them all in place
static float RowShown(unsigned row, unsigned down, bool leaving) {
    return leaving ? 1 : PcUi_Shown(&listing, row, SDL_min(down, 8u) * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
}

// Leaving, it is only a picture: nothing on it takes a click
static void DrawSaves(Font *font, bool leaving) {
    enum { LEFT = 84, SAVES_WIDTH = 700, COPIES_LEFT = 808, COPIES_WIDTH = 388, TOP = 204, PITCH = 52, HEIGHT = 46 };
    unsigned profiles, copies[PC_CARD_BACKUPS];
    unsigned rows = SaveRows(&profiles, copies);
    char label[48], detail[160];
    saves.row = SDL_min(saves.row, rows - 1);
    // A question stands alone: the rows' text would show through its panel
    const bool alone = saves.asking || saves.replacing || saves.deleting || saves.naming;
    const float in = leaving ? 1 : PcUi_Shown(&saves, 0, 0, PC_UI_MOTION_PANEL);
    const PcUiMotion panel = PcUi_MotionBegin();
    PcUi_CutPanel(50, 90, 1180, 578, PC_UI_CUT + 4, PC_UI_PANEL, 0.97f, PC_UI_ACCENT, 3, -0.40f);
    PcUi_RoleLabel(font, "SAVE DATA", LEFT, 112, 700, 156, PC_UI_WHITE, PC_UI_TEXT_SCREEN_TITLE);
    PcUi_LineLabel(font, "SAVES", LEFT, 176, 600, PC_UI_ACCENT, PC_UI_TEXT_LABEL);
    PcUi_LineLabel(font, "KEPT COPIES OF THE SAVE IN USE", COPIES_LEFT, 176, COPIES_LEFT + COPIES_WIDTH, PC_UI_ACCENT, PC_UI_TEXT_LABEL);
    if (rows == profiles && !alone)
        PcUi_LineLabel(font, "None yet", COPIES_LEFT, TOP + 8, COPIES_LEFT + COPIES_WIDTH, PC_UI_MUTED, PC_UI_TEXT_LABEL);
    if (saves.note[0] && !alone)
        PcUi_LineLabel(font, saves.note, LEFT, 632, 1196, saves.failed ? PC_UI_WARNING : PC_UI_WHITE, PC_UI_TEXT_LABEL);
    else if (saves.copying && !alone) {
        SDL_snprintf(detail, sizeof(detail), "Copy save %u to which save?", saves.copying);
        PcUi_LineLabel(font, detail, LEFT, 632, 1196, PC_UI_ACCENT, PC_UI_TEXT_LABEL);
    }
    PcUi_MotionEnd(panel, 0, (1 - in) * PC_UI_MOTION_TRAVEL, in);
    const unsigned played = PcSave_HasProfiles() ? PcSettings_Get()->profile : 0;
    for (unsigned i = 0; i < profiles && !alone; i++) {
        SDL_snprintf(label, sizeof(label), listing.names[i][0] ? "%u  %s" : "SAVE %u", i + 1, listing.names[i]);
        const char *state = listing.unusable[i] ? "Not a save file" : !listing.exists[i] ? "Empty" : listing.details[i][0] ? listing.details[i] : "Saved game";
        if (i == played)
            SDL_snprintf(detail, sizeof(detail), "%s   In use", listing.exists[i] ? state : "New");
        else
            SDL_snprintf(detail, sizeof(detail), "%s   %.10s", state, listing.dates[i]);
        const float shown = RowShown(i, i, leaving);
        const PcUiMotion motion = PcUi_MotionBegin();
        Row(font, label, detail, (PcUiRect){ LEFT, TOP + (float)i * PITCH, SAVES_WIDTH, HEIGHT }, 290, saves.row == i,
            i == played || i + 1 == saves.copying,
            (PcUiAction){ leaving ? PC_UI_ACTION_NONE : PC_UI_ACTION_ROW, (int)i },
            changed.row == i ? 1 - PcUi_Ease(changed.since, PC_UI_MOTION_FLASH) : 0);
        PcUi_MotionEnd(motion, 0, (1 - shown) * PC_UI_MOTION_TRAVEL, shown);
    }
    for (unsigned i = 0; i < rows - profiles && !alone; i++) {
        SDL_snprintf(label, sizeof(label), "COPY %u", copies[i]);
        SDL_snprintf(detail, sizeof(detail), "%s", listing.damaged[i] ? "Damaged" : listing.copyDates[i]);
        const float shown = RowShown(profiles + i, i, leaving);
        const PcUiMotion motion = PcUi_MotionBegin();
        Row(font, label, detail, (PcUiRect){ COPIES_LEFT, TOP + (float)i * PITCH, COPIES_WIDTH, HEIGHT }, 150,
            saves.row == profiles + i, false,
            (PcUiAction){ leaving ? PC_UI_ACTION_NONE : PC_UI_ACTION_ROW, (int)(profiles + i) }, 0);
        PcUi_MotionEnd(motion, 0, (1 - shown) * PC_UI_MOTION_TRAVEL, shown);
    }
    PcUiModalSpec spec = { .lineCount = 2,
                           .actions = { { PC_UI_ACTION_MENU, 0 }, { PC_UI_ACTION_MENU, 1 } },
                           .answerCount = 2,
                           .chosen = (int)saves.answer,
                           .width = 700,
                           .warning = true,
                           .depth = -0.42f };
    if (saves.asking) {
        spec.title = "Put this copy back as the save?";
        spec.lines[0] = "The save in use now is kept as the newest copy,";
        spec.lines[1] = "and the game starts again at this menu.";
        spec.answers[0] = "KEEP AS IT IS";
        spec.answers[1] = "PUT IT BACK";
    } else if (saves.replacing) {
        SDL_snprintf(label, sizeof(label), "Copy save %u over save %u?", saves.copying, saves.replacing);
        spec.title = label;
        spec.lines[0] = listing.unusable[saves.replacing - 1] ? "The file there is not a save. It is kept beside it under another name."
                                                             : "What is in that save now is kept as its newest copy.";
        spec.lineCount = 1;
        spec.answers[0] = "KEEP AS IT IS";
        spec.answers[1] = "COPY OVER IT";
    } else if (saves.deleting) {
        const unsigned i = saves.deleting - 1;
        SDL_snprintf(label, sizeof(label), listing.names[i][0] ? "Delete save %u, %s?" : "Delete save %u?", i + 1, listing.names[i]);
        SDL_snprintf(detail, sizeof(detail), "%s   %.10s", listing.details[i][0] ? listing.details[i] : "Saved game", listing.dates[i]);
        spec.title = label;
        spec.lines[0] = detail;
        spec.lines[1] = "Deletes this save and its kept copies.";
        spec.lines[2] = "This cannot be undone.";
        spec.lineCount = 3;
        spec.answers[0] = "CANCEL";
        spec.answers[1] = "DELETE";
        spec.danger = true;
    } else if (saves.naming) {
        SDL_snprintf(label, sizeof(label), "Name save %u", saves.naming);
        SDL_snprintf(detail, sizeof(detail), "%s_", saves.name);
        spec.title = label;
        spec.lines[0] = detail;
        spec.lines[1] = PcSettings_UsingController() ? "Up and down: letter. Right: add. Left: remove." : "Type a name. Enter keeps it.";
        spec.answers[0] = "CANCEL";
        spec.answers[1] = "KEEP NAME";
        spec.chosen = 1;
        spec.warning = false;
    }
    if (alone)
        PcUi_Modal(font, &spec);
}

bool PcStartUi_SavesOpen(void) {
    return saves.open;
}
bool PcStartUi_Naming(void) {
    return saves.open && saves.naming;
}
bool PcStartUi_ExitRequested(void) {
    bool requested = exitRequested;
    exitRequested = false;
    return requested;
}

// The cursor goes to an entry at once, with one sound. The game's own follows a step at a time, unseen and unheard, and
// stays where it is while the cursor is on one of the port's.
static void MoveTo(const StartMenuNativeState *menu, u32 entry) {
    walk.target = -1;
    GFL_SndSEPlay(SEQ_SE_SELECT1);
    hostFocus = entry < menu->count ? -1 : (int)(entry - menu->count);
    if (hostFocus < 0 && entry != menu->cursor)
        walk = (PcUiWalk){ .target = (int)entry, .stay = true };
}

Uint16 PcStartUi_FilterKeys(Uint16 keys) {
    static unsigned held;
    StartMenuNativeState menu;
    keys = PcTitleUi_FilterKeys(keys);
    if (!StartMenu_GetNativeState(&menu)) {
        hostFocus = -1;
        confirmExit = false;
        walk.target = -1;
        menuOpened = 0;
        portraitSex = -1;
        if (saves.naming && window)
            SDL_StopTextInput(window);
        saves.open = false;
        saves.naming = 0;
        leftAt = 1;
        held = 0;
        return keys;
    }
    if (PcSettingsUi_HostOpen()) {
        PcSettingsUi_FilterKeys(keys);
        return 0;
    }
    Uint16 pressed;
    PcUiAction action;
    PcUiInput_Sync(&input, &menuOpened, saves.open ? OWNER_SAVES : OWNER_MENU);
    keys = PcUiInput_Read(&input, keys, &pressed, &action);
    if (saves.open) {
        SavesKeys(keys, pressed, action);
        return 0;
    }
    if (Covered(&menu)) {
        // The game's own notice or question: a click on an answer walks to it, anything else is the game's to read
        hostFocus = -1;
        confirmExit = false;
        if (action.kind == PC_UI_ACTION_MENU && menu.asking)
            walk = (PcUiWalk){ .target = action.value };
        else if (action.kind == PC_UI_ACTION_KEY)
            keys |= (Uint16)action.value;
        if (!menu.asking)
            walk.target = -1;
        return PcUiWalk_Keys(&walk, menu.answer, keys, PAD_KEY_UP, PAD_KEY_DOWN);
    }
    if (confirmExit) {
        if (pressed & (PAD_KEY_LEFT | PAD_KEY_RIGHT | PAD_KEY_UP | PAD_KEY_DOWN)) {
            exitAnswer ^= 1;
            PcUi_Sound(PC_UI_SOUND_MOVE);
        }
        if (((pressed & PAD_BUTTON_A) && exitAnswer == 0) ||
            (action.kind == PC_UI_ACTION_CUSTOM && action.value == HOST_EXIT))
            exitRequested = true;
        if ((pressed & (PAD_BUTTON_A | PAD_BUTTON_B)) || action.kind != PC_UI_ACTION_NONE) {
            confirmExit = false;
            if (!exitRequested)
                PcUi_Sound(PC_UI_SOUND_CLOSE);
        }
        return 0;
    }
    if (action.kind == PC_UI_ACTION_ROW) {
        hostFocus = -1;
        walk = (PcUiWalk){ .target = action.value };
    } else if (action.kind == PC_UI_ACTION_CUSTOM) {
        walk.target = -1;
        hostFocus = action.value;
        pressed |= PAD_BUTTON_A;
    } else if (action.kind == PC_UI_ACTION_KEY) {
        keys |= (Uint16)action.value;
        pressed |= (Uint16)action.value;
    }
    const Uint16 directions = PAD_KEY_UP | PAD_KEY_DOWN | PAD_KEY_LEFT | PAD_KEY_RIGHT;
    const Uint16 vertical = keys & (PAD_KEY_UP | PAD_KEY_DOWN);
    held = vertical && !(pressed & vertical) ? held + 1 : 0;
    if (held && PcUi_RepeatHeld(held))
        pressed |= vertical;
    if (walk.target >= 0 && !walk.stay)
        return PcUiWalk_Keys(&walk, menu.cursor, keys, PAD_KEY_UP, PAD_KEY_DOWN);
    // Two columns: the saved game's card, and the list, which goes round by itself. Left and right change between them.
    // The game sees none of it but where its own cursor is to go.
    const u32 first = HasContinue(&menu) ? 1 : 0, entries = menu.count + HOST_ITEMS;
    const u32 entry = hostFocus >= 0 ? menu.count + (u32)hostFocus : walk.target >= 0 ? (u32)walk.target : menu.cursor;
    if (first && (pressed & (PAD_KEY_LEFT | PAD_KEY_RIGHT))) {
        if (entry)
            leftAt = entry;
        MoveTo(&menu, entry ? 0 : leftAt);
    } else if (entry >= first && (pressed & PAD_KEY_DOWN))
        MoveTo(&menu, entry + 1 < entries ? entry + 1 : first);
    else if (entry >= first && (pressed & PAD_KEY_UP))
        MoveTo(&menu, entry > first ? entry - 1 : entries - 1);
    else if (hostFocus < 0 && walk.target >= 0 && (pressed & PAD_BUTTON_A))
        walk.stay = false;
    else if (hostFocus >= 0 && (pressed & PAD_BUTTON_A)) {
        if (hostFocus == HOST_SAVES) {
            saves.open = true;
            // The pad is read another way here (PcStartUi_SavesOpen): a button still held is no new one
            input.carried = PC_UI_KEYS_CARRIED;
            ReadListing();
            saves.row = PcSave_HasProfiles() ? PcSettings_Get()->profile : 0;
            saves.asking = saves.copying = saves.replacing = saves.deleting = saves.naming = 0;
            saves.note[0] = 0;
            PcUi_Sound(PC_UI_SOUND_OPEN);
        } else if (hostFocus == HOST_SETTINGS) {
            // The button that closes Settings is no press here while it is still held
            input.carried = PC_UI_KEYS_CARRIED;
            PcSettingsUi_OpenHost(menu.font);
            menuWait = 0;
            PcUi_Sound(PC_UI_SOUND_OPEN);
        } else if (PcSettings_Get()->quitConfirm) {
            confirmExit = true;
            exitAnswer = 1;
            menuWait = 0;
        }
        else
            exitRequested = true;
    }
    if (hostFocus >= 0)
        return 0;
    return PcUiWalk_Keys(&walk, menu.cursor, keys & ~directions, PAD_KEY_UP, PAD_KEY_DOWN);
}

// The mark beside the selected control: a pointer cut in steps, as the panels' corners are
static void Marker(float x, float y) {
    for (unsigned i = 0; i < 4; i++)
        PcUi_Fill(x + i * 4, y + i * 4, 4, 32 - i * 8, -0.44f, PC_UI_PURE_WHITE, 1);
}

// Section 12: content from 80 to 1200. The saved game's card and the column of commands share a top and a bottom,
// 24 apart; the commands share the column's height with gaps of 8.
enum {
    MENU_TOP = 224,
    MENU_HEIGHT = 400,
    CARD_LEFT = 80,
    CARD_WIDTH = 552,
    CARD_HEADER = 44,
    CARD_PADDING = 16,
    COLUMN_LEFT = 656,
    COLUMN_WIDTH = 544,
    COLUMN_GAP = 8
};

// The n-th of count commands: equal heights, the pixels left over given one each to the first of them, the same
// way every time
static PcUiRect CommandRect(u32 index, u32 count) {
    u32 space = MENU_HEIGHT - (count - 1) * COLUMN_GAP, height = space / count, extra = space % count;
    float y = MENU_TOP + index * (float)(height + COLUMN_GAP) + SDL_min(index, extra);
    return (PcUiRect){ COLUMN_LEFT, y, COLUMN_WIDTH, (float)(height + (index < extra ? 1 : 0)) };
}

// Section 17: a part of the menu comes up after those before it
static float Arrive(const void *key, unsigned at) {
    return PcUi_Shown(key, at, menuWait + SDL_min(at, 8u) * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
}

// One of the column's commands. Selection is the accent's fill, a brighter border and a marker, which the menu draws:
// it does not rest on colour alone, and the command stays where it is.
static void Command(Font *font, const u16 *text, const char *label, PcUiRect rect, bool selected, PcUiAction action) {
    bool contrast = PcSettings_Get()->highContrast != 0;
    const float lit = selected ? PcUi_Lit(rect) : 0;
    PcUi_CutPanel(rect.x, rect.y, rect.width, rect.height, 6, PcUi_Mix(PC_UI_BUTTON, PC_UI_ACCENT_DEEP, lit),
                  selected ? 1 : 0.92f, PcUi_Mix(PC_UI_PANEL_LINE, contrast ? PC_UI_PURE_WHITE : PC_UI_ACCENT_PALE, lit),
                  selected && contrast ? 4 : 2, -0.40f);
    PcUi_Fill(rect.x + 2, rect.y + 6, 4, rect.height - 12, -0.43f, PcUi_Mix(PC_UI_PANEL_LINE, PC_UI_ACCENT_PALE, lit), 1);
    PcUi_Control(PcUi_CutShape(rect, 6), action);
    // The label starts 16 in, after the marker's place whether the marker is shown or not, on the button's middle
    PcUiTextRole role = rect.height >= 40 ? PC_UI_TEXT_CARD_TITLE : PC_UI_TEXT_BODY;
    float scale = PcUi_Style(role)->scale, top = PcUi_RoleLineTop(font, role, scale, rect.y + rect.height / 2);
    float left = rect.x + PC_UI_SPACE_LG + 28;
    if (text)
        PcUi_RoleText(font, text, left, top, rect.x + rect.width - PC_UI_SPACE_LG, top + 16 * scale + 1, PC_UI_WHITE, role);
    else
        PcUi_RoleLabel(font, label, left, top, rect.x + rect.width - PC_UI_SPACE_LG, top + 16 * scale + 1, PC_UI_WHITE, role);
}

// The saved game: who, where, how long, how far, and the party
// The saved trainer's picture, as the Trainer Card shows it: 80 by 88 of the card's own tiles, read from the same
// files the card reads (its characters, the screen for a boy or a girl, a palette)
enum { PORTRAIT_WIDTH = 80, PORTRAIT_HEIGHT = 88 };
static u16 portrait[PORTRAIT_WIDTH * PORTRAIT_HEIGHT];
static int portraitSex = -1;
static void LoadPortrait(u32 sex) {
    if (portraitSex == (int)sex)
        return;
    portraitSex = (int)sex;
    SDL_zero(portrait);
    NNSG2dCharacterData *chars;
    NNSG2dScreenData *screen;
    NNSG2dPaletteData *palette;
    void *charFile = GFL_G2DIOReadBGNCGR(ARCID_TRAINER_CARD_GRA, 36, FALSE, &chars, HEAPID_SYSTEM);
    void *screenFile = GFL_G2DIOReadNSCR(ARCID_TRAINER_CARD_GRA, sex ? 51 : 50, FALSE, &screen, HEAPID_SYSTEM);
    void *paletteFile = GFL_G2DIOReadNCLR(ARCID_TRAINER_CARD_GRA, 8, &palette, HEAPID_SYSTEM);
    if (charFile && screenFile && paletteFile) {
        const u8 *tiles = chars->pRawData;
        const u16 *entries = (const u16 *)screen->rawData;
        const u16 *colors = palette->pRawData;
        bool indexed256 = chars->pixelFmt == GX_TEXFMT_PLTT256;
        for (u32 y = 0; y < PORTRAIT_HEIGHT; y++) {
            for (u32 x = 0; x < PORTRAIT_WIDTH; x++) {
                u32 sx = x + 168, sy = y + 16;
                u16 entry = entries[(sy / 8) * (screen->screenWidth / 8) + sx / 8];
                u32 tx = entry & 0x400 ? 7 - (sx & 7) : sx & 7;
                u32 ty = entry & 0x800 ? 7 - (sy & 7) : sy & 7;
                u32 offset = indexed256 ? (entry & 1023) * 64 + ty * 8 + tx : (entry & 1023) * 32 + ty * 4 + tx / 2;
                if (offset >= chars->szByte)
                    continue;
                u32 index = indexed256 ? tiles[offset] : (tiles[offset] >> ((tx & 1) * 4)) & 15;
                u32 color = (entry >> 12) * (indexed256 ? 256 : 16) + index;
                if (index && color * 2 < palette->szByte)
                    portrait[y * PORTRAIT_WIDTH + x] = colors[color] | 0x8000;
            }
        }
    }
    if (charFile)
        GFL_HeapFree(charFile);
    if (screenFile)
        GFL_HeapFree(screenFile);
    if (paletteFile)
        GFL_HeapFree(paletteFile);
}

static void Card(const StartMenuNativeState *menu, bool selected) {
    Font *font = menu->font;
    bool contrast = PcSettings_Get()->highContrast != 0;
    const PcUiRect card = { CARD_LEFT, MENU_TOP, CARD_WIDTH, MENU_HEIGHT };
    const float left = card.x + CARD_PADDING, right = card.x + card.width - CARD_PADDING;
    const float lit = selected ? PcUi_Lit(card) : 0;
    PcUi_CutPanel(card.x, card.y, card.width, card.height, 10, PcUi_Mix(PC_UI_PANEL, PC_UI_ACCENT_DARK, lit), 0.96f,
                  PcUi_Mix(PC_UI_PANEL_LINE, contrast ? PC_UI_PURE_WHITE : PC_UI_ACCENT, lit), 2, -0.40f);
    // The header, 44 high, in the accent while the card is the cursor's
    PcUi_Fill(card.x + 2, card.y + 2, card.width - 4, CARD_HEADER - 2, -0.42f,
              PcUi_Mix(PC_UI_PANEL_RAISED, PC_UI_ACCENT_DEEP, lit), 1);
    PcUi_Fill(card.x + 2, card.y + CARD_HEADER - 2, card.width - 4, 2, -0.43f, PcUi_Mix(PC_UI_DIVIDER, PC_UI_ACCENT, lit), 1);
    float titleScale = PcUi_Style(PC_UI_TEXT_SECTION)->scale;
    float titleTop = PcUi_RoleLineTop(font, PC_UI_TEXT_SECTION, titleScale, card.y + CARD_HEADER / 2.0f);
    if (HasContinue(menu)) {
        PcUi_Control(PcUi_CutShape(card, 10), (PcUiAction){ PC_UI_ACTION_ROW, 0 });
        u16 name[64];
        GFL_MsgDataLoadRawStr(menu->msgData, menu->names[0], name, SDL_arraysize(name));
        if (selected)
            Marker(left, card.y + (CARD_HEADER - 32) / 2.0f);
        PcUi_RoleText(font, name, left + 28, titleTop, card.x + 400, titleTop + 16 * titleScale + 1, PC_UI_WHITE,
                      PC_UI_TEXT_SECTION);
    } else {
        Message(menu, StartmenuFieldmapCtrlHybrid_Text_SavedGame, left, titleTop, card.x + 400, titleTop + 16 * titleScale + 1,
                PC_UI_MUTED, PC_UI_TEXT_SECTION);
    }
    // Which of the saves this is, where there are several
    if (PcSave_HasProfiles()) {
        char profile[16];
        SDL_snprintf(profile, sizeof(profile), "SAVE %u", PcSettings_Get()->profile + 1);
        PcUi_RightLabel(font, profile, card.x + 400, titleTop, right, titleTop + 16 * titleScale + 1, PC_UI_MUTED,
                        PC_UI_TEXT_SECTION);
    }
    if (!menu->saved) {
        PcUi_RoleCenteredLabel(font, "NO SAVED GAME", left, card.y + 170, right, card.y + 210, PC_UI_MUTED,
                               PC_UI_TEXT_CARD_TITLE);
        PcUi_RoleCenteredLabel(font, "Start a new adventure from the menu.", left, card.y + 218, right, card.y + 248,
                               PC_UI_DISABLED, PC_UI_TEXT_LABEL);
        return;
    }
    // The game words these lines itself: the name, the place, then the time, the Pokédex and the Badges
    static const char *const labels[START_MENU_NATIVE_INFO] = { "PLAYER", "LOCATION", NULL, NULL, NULL };
    float y = card.y + CARD_HEADER + PC_UI_SPACE_MD;
    // The trainer stands at the card's right, twice the picture's size, and the lines keep clear of it
    LoadPortrait(getTrainerGender(SaveControl_GetPlayerInfo(SaveControl_GetInstance())));
    u16 *picture = (u16 *)(PcUiTextures + PC_UI_PICTURE_BASE);
    for (u32 row = 0; row < PORTRAIT_HEIGHT; row++)
        SDL_memcpy(picture + row * 256, portrait + row * PORTRAIT_WIDTH, PORTRAIT_WIDTH * sizeof(u16));
    const float portraitLeft = right - 2 * PORTRAIT_WIDTH;
    PcUi_Quad(portraitLeft, y + PC_UI_SPACE_SM, 2 * PORTRAIT_WIDTH, 2 * PORTRAIT_HEIGHT, -0.45f, 1, 1, 1, PcUi_PictureTexture(), 0, 0,
              PORTRAIT_WIDTH, PORTRAIT_HEIGHT);
    const float textRight = portraitLeft - PC_UI_SPACE_MD;
    for (u32 i = 0; i < START_MENU_NATIVE_INFO; i++) {
        const u16 *line = menu->info[i];
        if (line[0] == 0 || line[0] == 0xffff)
            continue;
        if (labels[i]) {
            PcUi_LineLabel(font, labels[i], left, y, card.x + 260, PC_UI_ACCENT, PC_UI_TEXT_CAPTION);
            PcUi_LineText(font, line, left, y + 20, textRight, PC_UI_WHITE, i ? PC_UI_TEXT_VALUE : PC_UI_TEXT_CARD_TITLE);
            y += 62;
        } else {
            PcUi_LineText(font, line, left, y, textRight, PC_UI_WHITE, PC_UI_TEXT_BODY);
            y += 30;
        }
    }
    // Six equal places for the party along the bottom, on one line, each a cut cell; an empty place is marked
    PokeParty *party = SaveControl_GetPokePartySave(SaveControl_GetInstance());
    u32 count = party ? SDL_min((u32)PokeParty_GetPkmCount(party), 6u) : 0;
    const float cellWidth = (card.width - 2 * CARD_PADDING - 5 * PC_UI_SPACE_SM) / 6.0f, cellHeight = 60;
    const float cellTop = card.y + card.height - CARD_PADDING - cellHeight;
    PcUi_Fill(left, cellTop - PC_UI_SPACE_SM - 2, right - left, 2, -0.42f, selected ? PC_UI_ACCENT : PC_UI_DIVIDER, 1);
    for (u32 i = 0; i < 6; i++) {
        float x = left + i * (cellWidth + PC_UI_SPACE_SM);
        PcUi_CutPanel(x, cellTop, cellWidth, cellHeight, 6, PC_UI_PANEL_RAISED, 0.9f, i < count ? PC_UI_PANEL_LINE : PC_UI_SURFACE,
                      2, -0.42f);
        if (i < count)
            PcUi_PokemonIcon(PokeParty_GetPkm(party, i), i, x + (cellWidth - 64) / 2, cellTop - 4, 64);
        else
            PcUi_BoxLabel(font, "—", (PcUiRect){ x, cellTop, cellWidth, cellHeight }, 0, PC_UI_DISABLED, PC_UI_TEXT_BODY);
    }
}

bool PcStartUi_Draw(void) {
    StartMenuNativeState menu;
    if (PcTitleUi_IsActive())
        return false;
    if (!StartMenu_GetNativeState(&menu))
        return false;
    if (PcSettingsUi_HostOpen())
        return PcUi_Begin() && PcSettingsUi_Draw();
    if (!PcUi_Begin())
        return false;
    if (!menuOpened) {
        menuOpened = SDL_GetTicks();
        menuWait = PC_UI_TRANSITION_MS;
        savesClosed = 0;
    }
    Font *font = menu.font;
    PcUi_BeginControls(&menuOpened, saves.open ? OWNER_SAVES : OWNER_MENU);
    PcMenuSkin_Add(PC_MENU_START, 0, 0, PC_UI_WIDTH, PC_UI_HEIGHT, 0);
    PcUiFrame_FooterStrip();
    if (saves.open) {
        DrawSaves(font, false);
        float hints = PcUiFrame_DirectionHintAt(font, "Move", PcUiFrame_FooterLeft(), PcUiFrame_FooterCenter()) + PC_UI_KEY_GROUP_GAP;
        hints = PcUiFrame_ButtonHintAt(font, PAD_BUTTON_A, "Select", hints, PcUiFrame_FooterCenter()) + PC_UI_KEY_GROUP_GAP;
        const bool asked = saves.asking || saves.replacing || saves.deleting || saves.naming;
        if (!saves.copying && !asked && saves.row < listing.profiles) {
            hints = PcUiFrame_ButtonHintAt(font, PAD_BUTTON_X, "Copy", hints, PcUiFrame_FooterCenter()) + PC_UI_KEY_GROUP_GAP;
            hints = PcUiFrame_ButtonHintAt(font, PAD_BUTTON_Y, "Name", hints, PcUiFrame_FooterCenter()) + PC_UI_KEY_GROUP_GAP;
            hints = PcUiFrame_ButtonHintAt(font, PAD_BUTTON_SELECT, "Delete", hints, PcUiFrame_FooterCenter()) + PC_UI_KEY_GROUP_GAP;
        }
        PcUiFrame_ButtonHintAt(font, PAD_BUTTON_B, saves.copying || asked ? "Cancel" : "Back", hints, PcUiFrame_FooterCenter());
        return true;
    }
    const float gone = savesClosed ? PcUi_Ease(savesClosed, PC_UI_MOTION_MENU_CLOSE) : 1;
    if (gone < 1) {
        const PcUiMotion motion = PcUi_MotionBegin();
        DrawSaves(font, true);
        PcUi_MotionEnd(motion, 0, gone * PC_UI_MOTION_TRAVEL, 1 - gone);
    }
    // The version's heading, in the space above the card, which a notice takes for itself
    if (!menu.notice) {
        const float shown = Arrive(&walk, 0);
        const PcUiMotion motion = PcUi_MotionBegin();
        PcUi_Fill(CARD_LEFT, 152, 8, 40, -0.40f, PC_UI_ACCENT, 1);
        float headingScale = PcUi_Style(PC_UI_TEXT_SCREEN_TITLE)->scale;
        float headingTop = PcUi_RoleLineTop(font, PC_UI_TEXT_SCREEN_TITLE, headingScale, 172);
#ifdef WHITE2
        PcUi_RoleLabel(font, "WHITE VERSION 2", CARD_LEFT + 24, headingTop, 640, headingTop + 16 * headingScale + 1, PC_UI_WHITE,
                       PC_UI_TEXT_SCREEN_TITLE);
#else
        PcUi_RoleLabel(font, "BLACK VERSION 2", CARD_LEFT + 24, headingTop, 640, headingTop + 16 * headingScale + 1, PC_UI_WHITE,
                       PC_UI_TEXT_SCREEN_TITLE);
#endif
        float sectionScale = PcUi_Style(PC_UI_TEXT_LABEL)->scale;
        float sectionTop = PcUi_RoleLineTop(font, PC_UI_TEXT_LABEL, sectionScale, 196);
        PcUi_RoleLabel(font, "MAIN MENU", COLUMN_LEFT, sectionTop, COLUMN_LEFT + COLUMN_WIDTH, sectionTop + 16 * sectionScale + 1,
                       PC_UI_ACCENT, PC_UI_TEXT_LABEL);
        PcUi_MotionEnd(motion, 0, 0, shown);
    }

    bool covered = Covered(&menu);
    bool card = HasContinue(&menu);
    // Where the cursor is going, and not where the game's has got to on its way there
    const u32 cursor = walk.target >= 0 && !covered ? (u32)walk.target : menu.cursor;
    // A notice or the question before leaving stands alone: the menu's text would show through its panel
    bool alone = menu.notice || confirmExit;
    if (!alone) {
        // The card from the left, the commands from the right
        const float shown = Arrive(&portraitSex, 0);
        const PcUiMotion motion = PcUi_MotionBegin();
        Card(&menu, card && hostFocus < 0 && cursor == 0 && !covered);
        PcUi_MotionEnd(motion, (shown - 1) * PC_UI_MOTION_TRAVEL, 0, shown);
    }
    // The column fits whatever the game offers: N commands share its 400 with gaps of 8
    u32 entries = menu.count - (card ? 1 : 0) + HOST_ITEMS, at = 0;
    PcUiRect marked = { 0 };
    float markedShown = 1;
    for (u32 i = card ? 1 : 0; i < menu.count && !alone; i++, at++) {
        u16 name[64];
        GFL_MsgDataLoadRawStr(menu.msgData, menu.names[i], name, SDL_arraysize(name));
        const bool selected = hostFocus < 0 && i == cursor && !covered;
        const PcUiRect rect = CommandRect(at, entries);
        const float shown = Arrive(hostNames, at);
        const PcUiMotion motion = PcUi_MotionBegin();
        Command(font, name, NULL, rect, selected, (PcUiAction){ covered ? PC_UI_ACTION_NONE : PC_UI_ACTION_ROW, (int)i });
        PcUi_MotionEnd(motion, (1 - shown) * PC_UI_MOTION_TRAVEL, 0, shown);
        if (selected) {
            marked = rect;
            markedShown = shown;
        }
    }
    for (int i = 0; i < HOST_ITEMS && !alone; i++, at++) {
        const bool selected = hostFocus == i && !covered;
        const PcUiRect rect = CommandRect(at, entries);
        const float shown = Arrive(hostNames, at);
        const PcUiMotion motion = PcUi_MotionBegin();
        Command(font, NULL, hostNames[i], rect, selected,
                (PcUiAction){ covered ? PC_UI_ACTION_NONE : PC_UI_ACTION_CUSTOM, i });
        PcUi_MotionEnd(motion, (1 - shown) * PC_UI_MOTION_TRAVEL, 0, shown);
        if (selected) {
            marked = rect;
            markedShown = shown;
        }
    }
    // The marker glides from one command to the next, and comes up with the one it is on
    if (marked.height > 0) {
        const PcUiMotion motion = PcUi_MotionBegin();
        Marker(marked.x + PC_UI_SPACE_LG,
               PcUi_Glide(&hostFocus, 0, marked.y + (marked.height - 32) / 2, PC_UI_MOTION_PANEL));
        PcUi_MotionEnd(motion, (1 - markedShown) * PC_UI_MOTION_TRAVEL, 0, markedShown);
    }

    if (menu.notice == START_MENU_NOTICE_NEW_GAME || menu.notice == START_MENU_NOTICE_CGEAR) {
        bool newGame = menu.notice == START_MENU_NOTICE_NEW_GAME;
        const float shown = PcUi_Shown(&menuOpened, menu.notice, 0, PC_UI_MOTION_PANEL);
        const PcUiMotion motion = PcUi_MotionBegin();
        PcUi_CutPanel(160, 140, 960, newGame ? 450 : 290, PC_UI_CUT + 4, PC_UI_PANEL, 1,
                      newGame ? PC_UI_DANGER : PC_UI_WARNING, 4, -0.40f);
        Message(&menu, newGame ? StartmenuFieldmapCtrlHybrid_Text_Warning_2 : StartmenuFieldmapCtrlHybrid_Text_Warning,
                200, 166, 1080, 206, newGame ? PC_UI_DANGER : PC_UI_WARNING, PC_UI_TEXT_CARD_TITLE);
        Message(&menu,
                newGame ? StartmenuFieldmapCtrlHybrid_Text_TheresAlreadySavedGame
                        : StartmenuFieldmapCtrlHybrid_Text_CanEnjoyGameIts,
                200, 222, 1080, newGame ? 460 : 414, PC_UI_WHITE, PC_UI_TEXT_VALUE);
        if (newGame) {
            Message(&menu, StartmenuFieldmapCtrlHybrid_Text_ButtonBeginAdventure, 200, 476, 1080, 514, PC_UI_ACCENT,
                    PC_UI_TEXT_BODY);
            Message(&menu, StartmenuFieldmapCtrlHybrid_Text_BButtonReturnMenu, 200, 518, 1080, 556, PC_UI_ACCENT,
                    PC_UI_TEXT_BODY);
        }
        PcUi_MotionEnd(motion, 0, (1 - shown) * PC_UI_MOTION_TRAVEL, shown);
    }
    if (menu.message) {
        const float shown = PcUi_Shown(&menuWait, 0, 0, PC_UI_MOTION_PANEL);
        const PcUiMotion motion = PcUi_MotionBegin();
        PcMenuSkin_Add(PC_BATTLE_NOTICE, 0, 570, PC_UI_WIDTH, 150, 1);
        PcUi_RoleParagraph(font, menu.message, 30, 592, 820, 664, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_VALUE);
        PcUi_MotionEnd(motion, 0, (1 - shown) * PC_UI_MOTION_TRAVEL, shown);
    }
    if (menu.asking) {
        const float shown = PcUi_Shown(&menuWait, 1, 0, PC_UI_MOTION_PANEL);
        const PcUiMotion motion = PcUi_MotionBegin();
        static const char *const answers[] = { "Yes", "No" };
        for (u32 i = 0; i < 2; i++) {
            PcUi_SkinControl(PC_BATTLE_ACTION, PcUi_AnswerRect(i), menu.answer == i ? 1 : 4,
                             (PcUiAction){ PC_UI_ACTION_MENU, (int)i });
            PcUi_BoxLabel(font, answers[i], PcUi_AnswerRect(i), 22,
                          menu.answer == i ? PC_UI_INK : PC_UI_WHITE, PC_UI_TEXT_VALUE);
        }
        PcUi_MotionEnd(motion, 0, (1 - shown) * PC_UI_MOTION_TRAVEL, shown);
    }
    if (confirmExit) {
        PcUi_Modal(font, &(PcUiModalSpec){ .title = "Exit the game?",
                                           .answers = { "EXIT", "STAY" },
                                           .actions = { { PC_UI_ACTION_CUSTOM, HOST_EXIT }, { PC_UI_ACTION_KEY, PAD_BUTTON_B } },
                                           .answerCount = 2,
                                           .chosen = exitAnswer,
                                           .depth = -0.40f });
    }
    // The game reads these keys itself, so the hints name the ones the player bound
    float hints = PcUiFrame_DirectionHintAt(font, "Move", PcUiFrame_FooterLeft(), PcUiFrame_FooterCenter()) + PC_UI_KEY_GROUP_GAP;
    hints = PcUiFrame_ButtonHintAt(font, PAD_BUTTON_A, "Select", hints, PcUiFrame_FooterCenter()) + PC_UI_KEY_GROUP_GAP;
    PcUiFrame_ButtonHintAt(font, PAD_BUTTON_B, "Back", hints, PcUiFrame_FooterCenter());
    // The title leaves through white, and the menu comes in from it
    float bounds[4];
    PcUiSpace_Visible(PcUiSpace_Get(), PC_UI_ANCHOR_FRAME, bounds);
    Uint64 since = SDL_GetTicks() - menuOpened;
    if (!ReducedMotion() && since < 2 * PC_UI_TRANSITION_MS)
        PcUi_Solid(bounds[0], bounds[1], bounds[2] - bounds[0], bounds[3] - bounds[1], PC_UI_PURE_WHITE, 1 - (float)since / (2 * PC_UI_TRANSITION_MS));
    return true;
}
