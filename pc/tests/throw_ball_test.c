#include "../ball_throw/ball_throw.h"
#include "check.h"
#include <math.h>
#include <string.h>

static PcThrowMesh mesh, other;

static void Build(const PcThrowBall *pose, unsigned ball, PcThrowMesh *out) {
    out->count = 0;
    PcThrowBall_Build(pose, ball, out);
    CHECK(out->count > 0 && out->count < 6000 && out->count % 3 == 0);
    for (u32 i = 0; i < out->count; i++) {
        for (int j = 0; j < 3; j++) {
            CHECK(isfinite(out->vertices[i].at[j]));
        }
        for (int j = 0; j < 4; j++) {
            CHECK(out->vertices[i].color[j] >= 0.0f && out->vertices[i].color[j] <= 1.0f);
        }
    }
}

// Of a vertex, how far it is from the ball's middle, in radii
static float Reach(const PcThrowBall *pose, const PcThrowVertex *vertex) {
    float x = vertex->at[0] - pose->at[0], y = vertex->at[1] - pose->at[1], z = vertex->at[2] - pose->at[2];
    return sqrtf(x * x + y * y + z * z) / PC_THROW_RADIUS;
}

// The button is all that stands out past the radius: its middle, in radii from the ball's
static void ButtonAt(const PcThrowBall *pose, float middle[3]) {
    u32 found = 0;

    Build(pose, 4, &mesh);
    middle[0] = middle[1] = middle[2] = 0.0f;
    for (u32 i = 0; i < mesh.count; i++) {
        if (Reach(pose, &mesh.vertices[i]) > 1.01f) {
            found++;
            for (int j = 0; j < 3; j++) {
                middle[j] += (mesh.vertices[i].at[j] - pose->at[j]) / PC_THROW_RADIUS;
            }
        }
    }
    CHECK(found > 0);
    for (int j = 0; j < 3; j++) {
        middle[j] /= found;
    }
}

static void CheckButton(float spin, float lean, float x, float y, float z) {
    PcThrowBall pose = { .shown = true, .at = { 1.0f, 2.0f, 3.0f }, .spin = spin, .lean = lean };
    float middle[3];

    ButtonAt(&pose, middle);
    CHECK(fabsf(middle[0] - x) < 0.02f && fabsf(middle[1] - y) < 0.02f && fabsf(middle[2] - z) < 0.02f);
}

int main(void) {
    for (unsigned ball = 1; ball <= 25; ball++) {
        PcThrowBall pose = { .shown = true, .at = { 0.3f, 0.5f, -0.2f }, .spin = 33.0f, .lean = -20.0f };
        Build(&pose, ball, &mesh);
        u32 closed = mesh.count;
        for (u32 i = 0; i < mesh.count; i++) {
            CHECK(Reach(&pose, &mesh.vertices[i]) < 1.03f);
        }

        pose.spin = pose.lean = 0.0f;
        pose.open = 115.0f;
        pose.glow = 0.5f;
        pose.button = 1.0f;
        Build(&pose, ball, &mesh);
        CHECK(mesh.count > closed);
        float highest = 0.0f;
        for (u32 i = 0; i < mesh.count; i++) {
            const float *at = mesh.vertices[i].at;
            highest = fmaxf(highest, (at[1] - pose.at[1]) / PC_THROW_RADIUS);
            // What is not on the ball is the lid's, never further from the hinge at the back than the ball is wide
            float hinge = hypotf(hypotf(at[0] - pose.at[0], at[1] - pose.at[1]), at[2] - pose.at[2] + PC_THROW_RADIUS);
            CHECK(Reach(&pose, &mesh.vertices[i]) < 1.03f || hinge < 2.05f * PC_THROW_RADIUS);
        }
        CHECK(highest > 1.5f);
    }

    CheckButton(0.0f, 0.0f, 0.0f, 0.0f, 1.01f);
    CheckButton(90.0f, 0.0f, 0.0f, -1.01f, 0.0f);
    CheckButton(0.0f, 90.0f, 0.0f, 0.0f, 1.01f);
    // Spin comes before lean: the button is turned up and then tipped to the right
    CheckButton(-90.0f, 90.0f, 1.01f, 0.0f, 0.0f);

    // The button's middle turns red, and all of the ball toward white
    PcThrowBall pose = { .shown = true };
    for (int red = 0; red <= 1; red++) {
        pose.button = red;
        Build(&pose, 4, &mesh);
        u32 found = 0;
        for (u32 i = 0; i < mesh.count; i++) {
            const PcThrowVertex *vertex = &mesh.vertices[i];
            if (Reach(&pose, vertex) > 1.02f && hypotf(vertex->at[0], vertex->at[1]) < 0.001f) {
                found++;
                CHECK(red ? vertex->color[1] < 0.4f : vertex->color[1] > 0.8f);
            }
        }
        CHECK(found > 0);
    }
    pose.glow = 1.0f;
    Build(&pose, 2, &mesh);
    for (u32 i = 0; i < mesh.count; i++) {
        CHECK(mesh.vertices[i].color[0] > 0.89f && mesh.vertices[i].color[1] > 0.89f);
    }

    // An unknown number is a Poke Ball, and a known one is not
    pose.glow = 0.0f;
    Build(&pose, 4, &mesh);
    Build(&pose, 0, &other);
    CHECK(mesh.count == other.count && !memcmp(mesh.vertices, other.vertices, mesh.count * sizeof(mesh.vertices[0])));
    Build(&pose, 26, &other);
    CHECK(mesh.count == other.count && !memcmp(mesh.vertices, other.vertices, mesh.count * sizeof(mesh.vertices[0])));
    Build(&pose, 3, &other);
    CHECK(memcmp(mesh.vertices, other.vertices, mesh.count * sizeof(mesh.vertices[0])));

    // A full mesh takes no more
    mesh.count = PC_THROW_VERTICES - 1;
    PcThrowBall_Build(&pose, 4, &mesh);
    CHECK(mesh.count == PC_THROW_VERTICES);
    return 0;
}
