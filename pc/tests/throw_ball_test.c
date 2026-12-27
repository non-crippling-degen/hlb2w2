#include "../ball_throw/ball_throw.h"
#include "check.h"
#include <math.h>
#include <string.h>

#define DEG 0.017453293f
enum { KINDS = 25, SIDE = 104 };

static PcThrowMesh mesh, other;
// The picture that a mesh is, by its pixels: 0 for nothing, or its colour. The ball's middle is the corner of the four
// in the middle.
static u32 picture[SIDE][SIDE], before[SIDE][SIDE];

static PcThrowView View(float pitch, float yaw) {
    float p = pitch * DEG, y = yaw * DEG;
    return (PcThrowView){ { 0, 0.5f, 3 },
                          { cosf(y), 0, sinf(y) },
                          { sinf(y) * sinf(p), cosf(p), -cosf(y) * sinf(p) },
                          { sinf(y) * cosf(p), -sinf(p), -cosf(y) * cosf(p) } };
}

static float Along(const PcThrowBall *pose, const PcThrowVertex *vertex, const float axis[3]) {
    float sum = 0;
    for (int i = 0; i < 3; i++)
        sum += (vertex->at[i] - pose->at[i]) * axis[i];
    return sum / PC_THROW_PIXEL;
}

// Builds the ball and reads the picture back, seeing that it is made of whole pixels on a plane that faces the view
static void Draw(const PcThrowBall *pose, unsigned ball, const PcThrowView *view) {
    mesh.count = 0;
    PcThrowBall_Build(pose, ball, view, &mesh);
    CHECK(mesh.count > 0 && mesh.count < 12000 && mesh.count % 6 == 0);
    memset(picture, 0, sizeof(picture));

    for (u32 first = 0; first < mesh.count; first += 6) {
        const PcThrowVertex *v = &mesh.vertices[first];
        float low[2] = { 1000, 1000 }, high[2] = { -1000, -1000 };
        for (int i = 0; i < 6; i++) {
            float at[2] = { Along(pose, &v[i], view->right), Along(pose, &v[i], view->up) };
            // In front of the ball's middle, by less than its radius
            float toward = -Along(pose, &v[i], view->forward);
            CHECK(toward > 0.5f && toward < PC_THROW_BALL_PIXELS / 2);
            CHECK(!memcmp(v[i].color, v[0].color, sizeof(v[0].color)) && v[i].color[3] == 1);
            for (int j = 0; j < 2; j++) {
                CHECK(fabsf(at[j] - roundf(at[j])) < 0.03f);
                low[j] = fminf(low[j], roundf(at[j]));
                high[j] = fmaxf(high[j], roundf(at[j]));
            }
        }
        CHECK(high[0] > low[0] && high[1] == low[1] + 1);
        u32 color = 1u << 24;
        for (int j = 0; j < 3; j++) {
            CHECK(v[0].color[j] >= 0 && v[0].color[j] <= 1);
            color |= (u32)(v[0].color[j] * 255 + 0.5f) << (16 - 8 * j);
        }
        int row = (int)low[1] + SIDE / 2;
        for (int column = (int)low[0] + SIDE / 2; column < (int)high[0] + SIDE / 2; column++) {
            CHECK(row > 0 && row < SIDE - 1 && column > 0 && column < SIDE - 1 && !picture[row][column]);
            picture[row][column] = color;
        }
    }
}

static int Brightness(u32 color) { return (int)((color >> 16 & 255) + (color >> 8 & 255) + (color & 255)); }

// Every pixel at the picture's edge is of the outline's one dark colour
static void CheckOutline(void) {
    u32 outline = 0;
    for (int y = 1; y < SIDE - 1; y++) {
        for (int x = 1; x < SIDE - 1; x++) {
            if (!picture[y][x] || (picture[y][x - 1] && picture[y][x + 1] && picture[y - 1][x] && picture[y + 1][x]))
                continue;
            outline = outline ? outline : picture[y][x];
            CHECK(picture[y][x] == outline && Brightness(outline) < 150);
        }
    }
    CHECK(outline);
}

static int Top(void) {
    for (int y = SIDE - 1; y >= 0; y--) {
        for (int x = 0; x < SIDE; x++) {
            if (picture[y][x])
                return y - SIDE / 2 + 1;
        }
    }
    return -SIDE;
}

static bool Red(u32 color) { return (color >> 16 & 255) > 230 && (color >> 8 & 255) < 60 && (color & 255) < 60; }

// The middle of the button, which alone is so red on a Great Ball's lower half and belt, in pixels from the ball's
static void CheckButton(float spin, float lean, float x, float y) {
    PcThrowBall pose = { .shown = true, .at = { 1, 2, 3 }, .spin = spin, .lean = lean, .button = 1 };
    PcThrowView view = View(5, 0);
    float sum[2] = { 0, 0 };
    int count = 0;

    Draw(&pose, 3, &view);
    for (int row = 0; row < SIDE; row++) {
        for (int column = 0; column < SIDE; column++) {
            if (Red(picture[row][column])) {
                sum[0] += column - SIDE / 2 + 0.5f;
                sum[1] += row - SIDE / 2 + 0.5f;
                count++;
            }
        }
    }
    CHECK(count >= 8 && fabsf(sum[0] / count - x) < 1.2f && fabsf(sum[1] / count - y) < 1.2f);
}

static void CheckSame(const PcThrowBall *pose, const PcThrowView *view, bool same) {
    memcpy(before, picture, sizeof(picture));
    Draw(pose, 2, view);
    CHECK(!memcmp(before, picture, sizeof(picture)) == same);
}

int main(void) {
    static u32 kinds[KINDS][SIDE][SIDE];
    float colors[KINDS][6];

    for (unsigned ball = 1; ball <= KINDS; ball++) {
        // Closed it is as wide and as high as the ball, whatever way it is held
        for (int pitch = 5; pitch <= 25; pitch += 20) {
            PcThrowView view = View((float)pitch, -7);
            for (int i = 0; i < 12; i++) {
                PcThrowBall pose = { .shown = true, .at = { 0.3f, 0.5f, -0.2f }, .spin = -30 * i,
                                     .lean = 12 * (i % 7 - 3) };
                Draw(&pose, ball, &view);
                CheckOutline();
                for (int y = 0; y < SIDE; y++) {
                    for (int x = 0; x < SIDE; x++) {
                        float across = hypotf(x - SIDE / 2 + 0.5f, y - SIDE / 2 + 0.5f);
                        CHECK((across < PC_THROW_BALL_PIXELS / 2) == (picture[y][x] != 0));
                    }
                }
            }
            // Open, the lid stands up behind it
            PcThrowBall pose = { .shown = true, .open = 78 };
            Draw(&pose, ball, &view);
            CheckOutline();
            CHECK(Top() > PC_THROW_BALL_PIXELS * 3 / 4);
        }

        // Each kind has a picture and colours of its own
        PcThrowBall pose = { .shown = true };
        PcThrowView view = View(5, 0);
        Draw(&pose, ball, &view);
        memcpy(kinds[ball - 1], picture, sizeof(picture));
        PcThrowBall_Colors(ball, colors[ball - 1], colors[ball - 1] + 3);
        for (int i = 0; i < 6; i++)
            CHECK(colors[ball - 1][i] >= 0 && colors[ball - 1][i] <= 1);
        CHECK(memcmp(colors[ball - 1], colors[ball - 1] + 3, 3 * sizeof(float)));
        for (unsigned less = 0; less < ball - 1; less++) {
            int differ = 0;
            for (int y = 0; y < SIDE; y++) {
                for (int x = 0; x < SIDE; x++)
                    differ += kinds[less][y][x] != picture[y][x];
            }
            CHECK(differ > 120);
            CHECK(memcmp(colors[less], colors[ball - 1], sizeof(colors[0])));
        }
    }

    // The button goes up and down with the spin, 16 pixels at most, and is lower as seen from above. Spin comes
    // before lean, which tips the top to the right.
    CheckButton(0, 0, 0, -3.3f);
    CheckButton(-30, 0, 0, 4.9f);
    CheckButton(30, 0, 0, -10.7f);
    CheckButton(0, 36, 0, -3.3f);
    CheckButton(-30, 36, 4.7f, 3.5f);

    // It goes by steps: a little more of anything changes nothing, and more does. Nor does the view, wherever it goes: a
    // ball at rest stays as it is
    PcThrowBall pose = { .shown = true, .at = { 0, 0.13f, 0 } };
    PcThrowView view = View(5, 0);
    Draw(&pose, 2, &view);
    pose = (PcThrowBall){ .at = { 0, 0.13f, 0 }, .spin = 4, .lean = -1.5f, .open = 3, .glow = 0.12f, .button = 0.2f };
    CheckSame(&pose, &view, true);
    view = View(31, -40);
    CheckSame(&pose, &view, true);
    pose.spin = 20;
    CheckSame(&pose, &view, false);
    pose.lean = -10;
    CheckSame(&pose, &view, false);
    pose.open = 12;
    CheckSame(&pose, &view, false);
    pose.glow = 0.5f;
    CheckSame(&pose, &view, false);
    // As light it is white all over
    pose.glow = 1;
    Draw(&pose, 2, &view);
    for (u32 i = 0; i < mesh.count; i++)
        CHECK(mesh.vertices[i].color[0] == 1 && mesh.vertices[i].color[1] == 1 && mesh.vertices[i].color[2] == 1);

    // An unknown number is a Poke Ball
    static const unsigned UNKNOWN[] = { 0, KINDS + 1 };
    pose = (PcThrowBall){ .shown = true };
    for (int i = 0; i < 2; i++) {
        float known[6];
        mesh.count = other.count = 0;
        PcThrowBall_Build(&pose, 4, &view, &mesh);
        PcThrowBall_Build(&pose, UNKNOWN[i], &view, &other);
        CHECK(mesh.count == other.count);
        CHECK(!memcmp(mesh.vertices, other.vertices, mesh.count * sizeof(mesh.vertices[0])));
        PcThrowBall_Colors(UNKNOWN[i], known, known + 3);
        CHECK(!memcmp(known, colors[3], sizeof(known)));
    }

    // A full mesh takes no more, and never a part of a pixel
    mesh.count = PC_THROW_VERTICES - 9;
    PcThrowBall_Build(&pose, 4, &view, &mesh);
    CHECK(mesh.count == PC_THROW_VERTICES - 3);
    return 0;
}
