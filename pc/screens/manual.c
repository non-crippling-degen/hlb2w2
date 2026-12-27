// The game's manual. The console had a list on the lower screen, then a page's words there and its picture on the upper
// one. Here the two ways to look something up are tabs, the list stands at the left with what the row in hand holds at
// the right, and a page has its words at the left and its picture at the right. A page without a picture has the
// contents of its category there.
#include "app/manual.h"
#include "gfl/arc_util.h"
#include "gfl/heap.h"
#include "gfl/key.h"
#include "gfl/msg.h"
#include "gfl/ui.h"
#include "menu_apps.h"
#include "screens.h"
#include "text/system/title_7.h"
#include "ui_frame.h"
#include "ui_motion.h"
#include "ui_space.h"
#include "ui_widgets.h"

enum {
    TAB_CATEGORIES,
    TAB_ALL,
    TITLES_MAX = 96,
    TITLE_ROWS = 9,
    CATEGORY_ROWS = 7,
    // How far L and R go in the game's list, whose screen holds six
    GAME_ROWS = 6,
    PICTURE_WIDTH = 256,
    PICTURE_HEIGHT = 192,
    RIGHT_WIDTH = 2 * PICTURE_WIDTH + 2 * PC_UI_SPACE_LG,
    SCROLL_WIDTH = 14,
    PULSE_TICKS = 40,
};
#define PAGE_SCALE 2.2f
#define PAGE_LINE 40

typedef struct {
    u16 ids[TITLES_MAX];
    u32 count;
} Entries;

static ManualNativeState manual;
static Font *font;
static PcUiInput input;
static PcUiWalk walk = { .target = -1 };
// Whether the row walked to is opened, or only shown (the scroll bar)
static bool walkOpens;
// A tab that was clicked, and the row under it to open then; -1 for none
static int wantedTab = -1, wantedRow = -1;
static u32 pulse, pulseScene;
static u32 listStart;
static bool dragging;
static PcUiRect scrollTrack;
static u32 scrollCount;
static u16 picture = MANUAL_IMAGE_NONE;

static bool IsOpen(u16 title) {
    ManualData *data = manual.common->data;
    return ManualData_IsOpen(data, ManualData_GetTitleCondition(data, title), manual.common->gameData);
}
static bool IsRead(u16 title) {
    ManualData *data = manual.common->data;
    return ManualData_IsRead(data, ManualData_GetTitleReadFlag(data, title), manual.common->gameData);
}
// The titles the player can read, of a category or of all: what the game's list has
static Entries Titles(u16 category) {
    ManualData *data = manual.common->data;
    const bool all = category == MANUAL_NATIVE_ALL;
    const u16 count = all ? ManualData_GetTitleCount(data) : ManualData_GetCategoryTitleCount(data, category);
    Entries entries = { .count = 0 };
    for (u16 i = 0; i < count && entries.count < TITLES_MAX; i++) {
        const u16 title = all ? i : ManualData_GetCategoryTitle(data, category, i);
        if (IsOpen(title))
            entries.ids[entries.count++] = title;
    }
    return entries;
}
static Entries Categories(void) {
    Entries entries = { .count = 0 };
    for (u16 i = 0; i < ManualData_GetCategoryCount(manual.common->data); i++)
        if (Titles(i).count)
            entries.ids[entries.count++] = i;
    return entries;
}
static u16 CategoryOf(u16 title) {
    ManualData *data = manual.common->data;
    for (u16 i = 0; i < ManualData_GetCategoryCount(data); i++)
        for (u16 j = 0; j < ManualData_GetCategoryTitleCount(data, i); j++)
            if (ManualData_GetCategoryTitle(data, i, j) == title)
                return i;
    return 0;
}

static float Middle(PcUiTextRole role, float center) {
    return PcUi_RoleLineTop(font, role, PcUi_Style(role)->scale, center);
}
static float New(float right, float center) {
    const float left = right - PcUi_RoleLabelWidth(font, "NEW", PC_UI_TEXT_CAPTION);
    PcUi_LineLabel(font, "NEW", left, Middle(PC_UI_TEXT_CAPTION, center), right + 1, PC_UI_DANGER, PC_UI_TEXT_CAPTION);
    return left - PC_UI_SPACE_MD;
}

// A page's words with the game's own lines, which make its lists: one at a time, as a page is longer than PcUi_Text reads
static void DrawWords(u16 title, u16 page, PcUiRect area, float scale, float pitch, u32 color) {
    u16 text[1024];
    GFL_MsgDataLoadRawStr(manual.common->msgManual, ManualData_GetPageMsg(manual.common->data, title, page), text, SDL_arraysize(text));
    const u16 *line = text;
    for (u32 i = 0; i < SDL_arraysize(text) && line; i++) {
        const u16 code = text[i];
        const bool last = !code || code == 0xffff;
        if (!last && code != '\n' && code != 0xfffe)
            continue;
        text[i] = 0;
        PcUi_Text(font, line, area.x, area.y, area.x + area.width, area.y + 16 * scale + 1, color, scale, PC_UI_FONT_BOLD);
        area.y += pitch;
        line = last ? NULL : &text[i + 1];
    }
}

static bool HasPicture(u16 image) {
    return image != MANUAL_IMAGE_NONE && image != ManualData_GetDefaultImage(manual.common->data);
}
// Twice the game's size, or the nearest whole number of the window's pixels under it, so that every pixel is a square
static void DrawPicture(u16 image, PcUiRect area) {
    if (picture != image) {
        u32 size;
        u16 *pixels = GFL_ArcToolReadHeapNewLZGetLen(manual.common->imageArc, image, TRUE, HEAPID_USER, &size);
        SDL_memcpy(PcUiTextures + PC_UI_PICTURE_BASE, pixels, SDL_min(size, PICTURE_WIDTH * PICTURE_HEIGHT * sizeof(u16)));
        GFL_HeapFree(pixels);
        picture = image;
    }
    const PcUiSpace *space = PcUiSpace_Get();
    const float unit = PcUiSpace_PixelsPerUnit(space, PC_UI_ANCHOR_FRAME);
    float scale = area.width / PICTURE_WIDTH;
    if (SDL_floorf(scale * unit) >= 0.8f * scale * unit)
        scale = SDL_floorf(scale * unit) / unit;
    const PcUiRect rect = PcUi_CenterRect(area, PICTURE_WIDTH * scale, PICTURE_HEIGHT * scale);
    float x, y;
    PcUiSpace_ToPixels(space, PC_UI_ANCHOR_FRAME, rect.x, rect.y, &x, &y);
    PcUiSpace_ToLogical(space, PC_UI_ANCHOR_FRAME, SDL_roundf(x), SDL_roundf(y), &x, &y);
    PcUi_Quad(x, y, rect.width, rect.height, -0.42f, 1, 1, 1, PcUi_PictureTexture(), 0, 0, PICTURE_WIDTH, PICTURE_HEIGHT);
}

static void DrawContents(u16 category, int current, PcUiRect area) {
    const Entries titles = Titles(category);
    const float step = SDL_min(36.0f, area.height / SDL_max(titles.count, 1u));
    for (u32 i = 0; i < titles.count; i++) {
        const float center = area.y + (i + 0.5f) * step;
        const bool lit = titles.ids[i] == current, read = IsRead(titles.ids[i]);
        if (lit)
            PcUi_Fill(area.x, center - step / 2 + 2, area.width, step - 4, -0.42f, PcUi_Category()->deep, 1);
        const float right = read ? area.x + area.width - PC_UI_SPACE_SM : New(area.x + area.width - PC_UI_SPACE_SM, center);
        PcMenu_Name(font, manual.common->msgManual, ManualData_GetTitleMsg(manual.common->data, titles.ids[i]), area.x + PC_UI_SPACE_SM,
                    Middle(PC_UI_TEXT_BODY, center), right, lit ? PC_UI_WHITE : PC_UI_SECONDARY, PC_UI_TEXT_BODY);
    }
}

// The list, whose first row stands at the panel's top but for a heading
static void DrawList(const Entries *rows, bool categories, u32 cursor, bool inHand, PcUiRect area) {
    // Which list this is: the categories, or the titles of one of them or of all
    const unsigned list = categories ? 0 : 1u + manual.category;
    const u32 shown = categories ? CATEGORY_ROWS : TITLE_ROWS;
    const float step = SDL_floorf((area.height + PC_UI_SPACE_SM) / shown);
    listStart = PcUi_ListStart(listStart, cursor, shown, rows->count);
    scrollCount = rows->count > shown ? rows->count : 0;
    const float width = area.width - (scrollCount ? SCROLL_WIDTH + PC_UI_SPACE_MD : 0);
    for (u32 row = 0; row < shown && listStart + row < rows->count; row++) {
        const u32 index = listStart + row;
        const u16 id = rows->ids[index];
        const PcUiRect rect = { area.x, area.y + row * step, width, step - PC_UI_SPACE_SM };
        const float center = rect.y + rect.height / 2;
        const bool lit = inHand && index == cursor;
        const PcUiMotion motion = PcUi_MotionBegin();
        PcUi_SkinControl(PC_MENU_ROW, rect, lit, (PcUiAction){ PC_UI_ACTION_ROW, index });
        float right = rect.x + rect.width - PC_UI_SPACE_LG;
        if (!categories && !IsRead(id))
            right = New(right, center);
        const PcUiTextRole role = categories ? PC_UI_TEXT_VALUE : PC_UI_TEXT_BUTTON;
        PcMenu_Name(font, manual.common->msgManual,
                    categories ? ManualData_GetCategoryMsg(manual.common->data, id) : ManualData_GetTitleMsg(manual.common->data, id),
                    rect.x + PC_UI_SPACE_LG, Middle(role, center), right, PC_UI_WHITE, role);
        // The rows come up one after another; a list that scrolls stays
        const float in = PcUi_Shown(&listStart, list << 4 | row, SDL_min(row, 8u) * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
        PcUi_MotionEnd(motion, (in - 1) * PC_UI_MOTION_TRAVEL, 0, in);
    }
    if (scrollCount) {
        scrollTrack = (PcUiRect){ area.x + area.width - SCROLL_WIDTH, area.y, SCROLL_WIDTH, shown * step - PC_UI_SPACE_SM };
        const float thumb = scrollTrack.height * shown / rows->count;
        PcUi_Fill(scrollTrack.x, scrollTrack.y, scrollTrack.width, scrollTrack.height, -0.42f, PC_UI_BUTTON, 1);
        const float at = PcUi_Glide(&scrollTrack, list, (float)listStart / (rows->count - shown), PC_UI_MOTION_VALUE);
        PcUi_Fill(scrollTrack.x + 2, scrollTrack.y + (scrollTrack.height - thumb) * at, scrollTrack.width - 4,
                  thumb, -0.43f, dragging ? PcUi_Category()->pale : PcUi_Category()->accent, 1);
        PcUi_Control((PcUiShape){ .rect = scrollTrack }, (PcUiAction){ PC_UI_ACTION_CUSTOM, 0 });
    }
}

// Under the picture: how many pages there are, or their arrows and number while they are read
static void DrawFoot(u16 title, int page, PcUiRect area) {
    char text[32];
    const u16 count = ManualData_GetTitlePageCount(manual.common->data, title);
    const float center = area.y + area.height / 2;
    if (page < 0 || count < 2) {
        SDL_snprintf(text, sizeof(text), "%u %s", count, count == 1 ? "PAGE" : "PAGES");
        PcUi_LineLabel(font, text, area.x, Middle(PC_UI_TEXT_BODY, center), area.x + area.width / 2, PC_UI_SECONDARY, PC_UI_TEXT_BODY);
        return;
    }
    const float width = 168;
    const PcUiRect back = { area.x, area.y, width, area.height }, next = { area.x + area.width - width, area.y, width, area.height };
    PcUi_CenteredButtonLabel(font, "PREVIOUS", back, false, page > 0,
                             (PcUiAction){ page > 0 ? PC_UI_ACTION_KEY : PC_UI_ACTION_NONE, PAD_KEY_LEFT });
    PcUi_CenteredButtonLabel(font, "NEXT", next, false, page + 1 < count,
                             (PcUiAction){ page + 1 < count ? PC_UI_ACTION_KEY : PC_UI_ACTION_NONE, PAD_KEY_RIGHT });
    SDL_snprintf(text, sizeof(text), "%d/%u", page + 1, count);
    PcUi_BoxLabel(font, text, (PcUiRect){ area.x + width, area.y, area.width - 2 * width, area.height }, 0, PC_UI_WHITE, PC_UI_TEXT_VALUE);
}

static void DrawTitle(u16 title, int page, PcUiRect area) {
    const u16 image = ManualData_GetPageImage(manual.common->data, title, SDL_max(page, 0));
    const PcUiRect foot = { area.x, area.y + area.height - 40, area.width, 40 };
    const PcUiRect body = { area.x, area.y, area.width, area.height - foot.height - PC_UI_SPACE_MD };
    if (HasPicture(image))
        DrawPicture(image, (PcUiRect){ body.x, body.y, body.width, body.width * PICTURE_HEIGHT / PICTURE_WIDTH });
    else if (page < 0)
        DrawWords(title, 0, body, PcUi_Style(PC_UI_TEXT_BODY)->scale, 32, PC_UI_SECONDARY);
    else
        DrawContents(CategoryOf(title), title, body);
    DrawFoot(title, page, foot);
}

static int Tab(void) {
    if (manual.scene == MANUAL_NATIVE_TOP)
        return manual.cursor;
    return manual.scene == MANUAL_NATIVE_CATEGORY || manual.category != MANUAL_NATIVE_ALL ? TAB_CATEGORIES : TAB_ALL;
}
static bool ListsCategories(void) {
    return manual.scene == MANUAL_NATIVE_CATEGORY || (manual.scene == MANUAL_NATIVE_TOP && manual.cursor == TAB_CATEGORIES);
}
static Entries Rows(void) {
    return ListsCategories() ? Categories() : Titles(manual.category);
}

static void DrawManual(void) {
    const Entries all = Titles(MANUAL_NATIVE_ALL);
    u32 read = 0;
    for (u32 i = 0; i < all.count; i++)
        read += IsRead(all.ids[i]);
    char counter[32];
    SDL_snprintf(counter, sizeof(counter), "%u/%u READ", read, all.count);
    PcUiMenuFrame frame = PcUiFrame_Panel(font, "MANUAL", NULL, counter, PC_UI_CATEGORY_VERSION, NULL);
    const bool reading = manual.scene == MANUAL_NATIVE_EXPLAIN;
    PcUiFrame_Footer(font,
                     reading ? ManualData_GetTitlePageCount(manual.common->data, manual.title) > 1 ? "{B}: Back   {L}/{R}: Page" : "{B}: Back"
                     : manual.scene == MANUAL_NATIVE_TOP ? "{A}: Select   {B}: Back   Left/Right: Browse   {X}: Close"
                                                         : "{A}: Select   {B}: Back   Up/Down: Browse   {L}/{R}: Skip",
                     "", false, false);
    static const u32 tabs[] = { Title7_Text_ViewCategories, Title7_Text_ShowAll };
    for (u32 i = 0; i < SDL_arraysize(tabs); i++) {
        const PcUiRect rect = PcUi_TabRect(frame.content, SDL_arraysize(tabs), i);
        u16 text[32];
        GFL_MsgDataLoadRawStr(manual.common->msgSystem, tabs[i], text, SDL_arraysize(text));
        const bool lit = Tab() == (int)i;
        PcUi_SkinControl(PC_MENU_TAB, rect, lit, (PcUiAction){ PC_UI_ACTION_TAB, i });
        PcUi_BoxText(font, text, rect, PC_UI_SPACE_LG, lit ? PC_UI_INK : PC_UI_MUTED, PC_UI_TEXT_TAB);
    }
    const float top = frame.content.y + PC_UI_TAB_HEIGHT + PC_UI_SPACE_MD, height = frame.content.y + frame.content.height - top;
    const PcUiRect right = { frame.content.x + frame.content.width - RIGHT_WIDTH, top, RIGHT_WIDTH, height };
    const PcUiRect left = { frame.content.x, top, right.x - PC_UI_SPACE_LG - frame.content.x, height };
    PcUiFrame_SubPanel(left);
    PcUiFrame_SubPanel(right);
    PcUiRect words = PcUi_InsetRect(left, PC_UI_SPACE_LG);
    const PcUiRect beside = PcUi_InsetRect(right, PC_UI_SPACE_LG);
    // The heading: the title that is read, the category whose titles these are, or what the game asks
    const float heading = words.y + 14;
    const u32 accent = PcUi_Category()->accent;
    if (reading || manual.category != MANUAL_NATIVE_ALL)
        PcMenu_Name(font, manual.common->msgManual,
                    reading ? ManualData_GetTitleMsg(manual.common->data, manual.title)
                            : ManualData_GetCategoryMsg(manual.common->data, manual.category),
                    words.x, Middle(PC_UI_TEXT_SECTION, heading), words.x + words.width, accent, PC_UI_TEXT_SECTION);
    else
        PcMenu_Name(font, manual.common->msgSystem, ListsCategories() ? Title7_Text_PleaseSelectCategory : Title7_Text_PleaseSelectWhatWant, words.x,
                    Middle(PC_UI_TEXT_BODY, heading), words.x + words.width, PC_UI_SECONDARY, PC_UI_TEXT_BODY);
    words.y += 40;
    words.height -= 40;
    scrollCount = 0;
    if (reading) {
        PcUi_Fill(words.x, words.y - 6, words.width, 1, -0.42f, PC_UI_DIVIDER, 1);
        words.y += PC_UI_SPACE_SM;
        words.height -= PC_UI_SPACE_SM;
        DrawWords(manual.title, manual.cursor, words, PAGE_SCALE, PAGE_LINE, PC_UI_WHITE);
        DrawTitle(manual.title, manual.cursor, beside);
    } else {
        const Entries rows = Rows();
        const bool inHand = manual.scene != MANUAL_NATIVE_TOP;
        const u32 cursor = inHand ? manual.cursor : 0;
        DrawList(&rows, ListsCategories(), cursor, inHand, words);
        if (cursor < rows.count) {
            // What another row holds fades in; another list's comes with its page
            const PcUiMotion motion = PcUi_MotionBegin();
            const unsigned list = ListsCategories() ? 0 : 1u + manual.category;
            const float alpha = 1 - PcUi_Changed(&walk, list, rows.ids[cursor], PC_UI_MOTION_PANEL);
            if (ListsCategories())
                DrawContents(rows.ids[cursor], -1, beside);
            else
                DrawTitle(rows.ids[cursor], -1, beside);
            PcUi_MotionEnd(motion, 0, 0, alpha);
        }
    }
    const PcUiRect body = { frame.content.x, top, frame.content.width, height };
    PcUiFrame_Page(reading ? 0x100u + manual.cursor : Tab() * 2u + ListsCategories(), reading ? body : right);
}

static const void *Owner(void) {
    if (!Manual_GetNativeState(&manual))
        return NULL;
    font = manual.common->font;
    PcUiInput_Sync(&input, manual.common, manual.scene);
    return manual.common;
}
static void Reset(void) {
    input = (PcUiInput){ 0 };
    walk = (PcUiWalk){ .target = -1 };
    wantedTab = wantedRow = -1;
    listStart = pulse = 0;
    dragging = false;
    picture = MANUAL_IMAGE_NONE;
}
static bool Draw(void) {
    PcUi_BeginControls(input.owner, input.phase);
    DrawManual();
    return true;
}

static bool Event(PcVideo *video, const SDL_Event *event) {
    float x, y;
    const bool down = event->type == SDL_EVENT_MOUSE_BUTTON_DOWN && event->button.button == SDL_BUTTON_LEFT;
    if (down)
        dragging = PcUi_PointerAction(video, event, input.owner, input.phase).kind == PC_UI_ACTION_CUSTOM;
    else if (event->type == SDL_EVENT_MOUSE_BUTTON_UP)
        dragging = false;
    if (dragging && scrollCount && (down || event->type == SDL_EVENT_MOUSE_MOTION) &&
        PcVideo_PointerLogical(video, down ? event->button.x : event->motion.x, down ? event->button.y : event->motion.y, PC_UI_ANCHOR_FRAME,
                               &x, &y)) {
        const float at = SDL_clamp((y - scrollTrack.y) / scrollTrack.height, 0.0f, 1.0f);
        walk = (PcUiWalk){ .target = SDL_min((int)(at * scrollCount), (int)scrollCount - 1) };
        walkOpens = false;
        return true;
    }
    return PcUiInput_Event(&input, video, event);
}

// The keys that bring the game to the tab asked for: back until its first screen, there to the tab's button and in
static Uint16 GoToTab(void) {
    if (pulseScene != manual.scene) {
        pulseScene = manual.scene;
        pulse = 0;
        walk = (PcUiWalk){ .target = -1 };
    }
    if (manual.scene == MANUAL_NATIVE_TOP) {
        walk.target = wantedTab;
        return PcUiWalk_Keys(&walk, manual.cursor, 0, PAD_KEY_UP, PAD_KEY_DOWN);
    }
    // One press for each screen: a second could reach the first screen and leave the manual
    return pulse++ % PULSE_TICKS < 2 ? PAD_BUTTON_B : 0;
}

static Uint16 Filter(Uint16 keys) {
    Uint16 pressed;
    PcUiAction action;
    keys = PcUiInput_Read(&input, keys, &pressed, &action);
    // A click has nothing to wake the cursor from: the game's list would swallow the first key after a touch
    if (keys || action.kind != PC_UI_ACTION_NONE)
        GCTX_HIDSetUsingTouch(FALSE);
    if (pressed) {
        walk.target = -1;
        wantedTab = wantedRow = -1;
    }
    if (action.kind == PC_UI_ACTION_TAB || (action.kind == PC_UI_ACTION_ROW && manual.scene == MANUAL_NATIVE_TOP)) {
        wantedTab = action.kind == PC_UI_ACTION_TAB ? action.value : manual.cursor;
        wantedRow = action.kind == PC_UI_ACTION_ROW ? action.value : -1;
        pulse = 0;
        walk = (PcUiWalk){ .target = -1 };
    } else if (action.kind == PC_UI_ACTION_ROW) {
        walk = (PcUiWalk){ .target = action.value };
        walkOpens = true;
    }
    if (wantedTab >= 0) {
        const bool there = wantedTab == TAB_CATEGORIES ? manual.scene == MANUAL_NATIVE_CATEGORY
                                                       : manual.scene == MANUAL_NATIVE_TITLE && manual.category == MANUAL_NATIVE_ALL;
        if (!there)
            return GoToTab();
        walk = (PcUiWalk){ .target = wantedRow };
        walkOpens = true;
        wantedTab = wantedRow = -1;
    }
    if (walk.target < 0 || (manual.scene != MANUAL_NATIVE_CATEGORY && manual.scene != MANUAL_NATIVE_TITLE))
        return keys;
    const bool far = SDL_abs(walk.target - manual.cursor) >= GAME_ROWS;
    keys = PcUiWalk_Keys(&walk, manual.cursor, keys, far ? PAD_BUTTON_L : PAD_KEY_UP, far ? PAD_BUTTON_R : PAD_KEY_DOWN);
    return walkOpens ? keys : keys & ~PAD_BUTTON_A;
}
const PcScreen PcScreenManual = { Owner, Reset, Draw, Filter, Event };
