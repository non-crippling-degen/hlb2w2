#include "scenery.h"
#include "constants/zones.h"
#include <SDL3/SDL.h>

// A place that looks out over far country has it on standing pictures, which end just past the sides of the console's
// screen. A wider scene goes on past them: there each is drawn again, turned over about the line it ends on, so that it
// carries on without a seam. The game looks straight along Z in such a place.
enum {
    TURN_OVER, // drawn again beyond each of its sides, turned over
    TURN_ROUND, // the same to the north, and beyond the corners there
    DRAW_OUT,  // its ends, which are cut to the console's screen, moved outwards
};
// What to carry on is known from where it stands and from how much of it a single triangle covers at least: the ground
// round a standing picture is flat, a tree narrow.
typedef struct {
    u16 zone;
    u8 rule;
    // Between these, x, y and z
    float low[3], high[3], size[3];
    // DRAW_OUT: what is past innerRight, or at the left side, moves by reach
    float innerRight, reach;
} Picture;
enum { ANY = 100000 };
static const Picture pictures[] = {
    // A sheet of haze before the lookout's far country, leaning away; then the mountains, the clouds and the trees,
    // behind which there is a wider plain sky
    { ZONE_ASPERTIA_CITY, DRAW_OUT, { 112, -ANY, 10740 }, { 992, ANY, 11057 }, { 70, 30, 30 }, 865, 1000 },
    { ZONE_ASPERTIA_CITY, TURN_OVER, { 66, -ANY, 10660 }, { 1066, ANY, 10670 }, { 64, 20, 0 }, 0, 0 },
    { ZONE_ASPERTIA_CITY, TURN_OVER, { 112, -ANY, 10684 }, { 1031, ANY, 10692 }, { 64, 20, 0 }, 0, 0 },
    { ZONE_ASPERTIA_CITY, TURN_OVER, { 112, -ANY, 10705 }, { 1031, ANY, 10713 }, { 64, 20, 0 }, 0, 0 },
    { ZONE_ASPERTIA_CITY, TURN_OVER, { 112, -ANY, 10723 }, { 1031, ANY, 10731 }, { 64, 20, 0 }, 0, 0 },
    { ZONE_ASPERTIA_CITY, TURN_OVER, { 112, -ANY, 10780 }, { 1031, ANY, 10788 }, { 64, 20, 0 }, 0, 0 },
    // The clouds under the tower's top
    { ZONE_CELESTIAL_TOWER, TURN_ROUND, { -320, -270, -320 }, { 832, -230, 1080 }, { 0, 0, 0 }, 0, 0 },
};

static bool Known(u32 zone) {
    for (u32 i = 0; i < SDL_arraysize(pictures); i++)
        if (pictures[i].zone == zone)
            return true;
    return false;
}
static const Picture *Find(u32 zone, float corners[3][3]) {
    float low[3], high[3];
    for (int axis = 0; axis < 3; axis++) {
        low[axis] = SDL_min(SDL_min(corners[0][axis], corners[1][axis]), corners[2][axis]);
        high[axis] = SDL_max(SDL_max(corners[0][axis], corners[1][axis]), corners[2][axis]);
    }
    for (u32 i = 0; i < SDL_arraysize(pictures); i++) {
        const Picture *picture = &pictures[i];
        bool same = picture->zone == zone;
        for (int axis = 0; axis < 3; axis++)
            same = same && low[axis] >= picture->low[axis] - (axis ? 0 : 1) && high[axis] <= picture->high[axis] + (axis ? 0 : 1) &&
                   high[axis] - low[axis] >= picture->size[axis];
        if (same)
            return picture;
    }
    return NULL;
}
bool PcSceneryPictures_Has(u32 zone, float corners[3][3]) {
    return Known(zone) && Find(zone, corners);
}

void PcSceneryPictures_CarryOn(const PcSceneryView *view, u32 zone, u32 count) {
    if (!Known(zone) || view->rotation[0][0] < 0.999f)
        return;
    for (u32 i = 0; i + 2 < count; i += 3) {
        PcGxVertex *from = &PcGx.vertices[i];
        float at[3][3];
        for (int corner = 0; corner < 3; corner++)
            PcSceneryView_ToMap(view, from[corner].clip, at[corner]);
        const Picture *picture = Find(zone, at);
        if (!picture)
            continue;
        if (picture->rule == DRAW_OUT) {
            for (int corner = 0; corner < 3; corner++)
                if (at[corner][0] < picture->low[0] + 1 || at[corner][0] > picture->innerRight)
                    from[corner].clip[0] += (at[corner][0] > picture->innerRight ? picture->reach : -picture->reach) * view->across;
            continue;
        }
        for (int north = 0; north < (picture->rule == TURN_ROUND ? 2 : 1); north++)
            for (int side = -1; side < 2 && PcGx.vertex_count + 3 <= PC_GX_SCENE_VERTICES; side++) {
                if (!north && !side)
                    continue;
                const bool other = north == (side != 0); // turned over twice, it is wound as before
                for (int corner = 0; corner < 3; corner++) {
                    const int source = other ? corner : 2 - corner;
                    PcGxVertex *to = &PcGx.vertices[PcGx.vertex_count++];
                    float map[3] = { at[source][0], at[source][1], at[source][2] };
                    if (side)
                        map[0] = 2 * (side > 0 ? picture->high[0] : picture->low[0]) - map[0];
                    if (north)
                        map[2] = 2 * picture->low[2] - map[2];
                    *to = from[source];
                    PcSceneryView_ToClip(view, map, to->clip);
                }
            }
    }
}
