#ifndef POKEBW2_PC_BALL_THROW_H
#define POKEBW2_PC_BALL_THROW_H

// A Poké Ball thrown at a wild Pokémon, seen from close by. The game's own effect script runs as ever underneath: it
// decides what happens and when, plays the sounds and is what the battle waits for. Only the picture is the port's:
//   throw.c     listens to the script, holds the view and puts the picture together
//   timeline.c  what stands where at each tick: the ball, the camera and the light
//   ball.c      the ball's body
//   light.c     the Pokémon's light, the glow, rings, dust and stars
//   sprite.c    the Pokémon's picture among the scene's triangles: its pixels, and hiding it
//   draw.c      hands triangles to the renderer
// battle_world/clearing.c takes the grass from round the ball and says whether the view is clear.
//
// Throw space: the origin is the ground under the Pokémon, one unit is PC_THROW_UNIT battle units (about a Pokémon's
// height), and the axes are the battle's: x to the right, y up, z toward the player's side.

#include "types.h"
#include <stdbool.h>

#define PC_THROW_UNIT 3.2f
// The ball's radius, in throw space
#define PC_THROW_RADIUS 0.13f
// All that is drawn for a throw is pixel art: the ball is this many pixels across, its outline among them, and light, dust
// and stars are made of squares of the same size
enum { PC_THROW_BALL_PIXELS = 32 };
#define PC_THROW_PIXEL (2 * PC_THROW_RADIUS / PC_THROW_BALL_PIXELS)

// What has happened so far, in ticks (sixtieths of a second) since the throw. -1 for what has not.
enum { PC_THROW_SHAKES = 3 };
// How long after it breaks out the game has grown the Pokémon back to its size: until then it is only light
enum { PC_THROW_FORMED = 50 };
typedef struct {
    int now;
    int hit;                     // the ball reaches the Pokémon
    int drop;                    // it begins to fall
    int land;                    // it first touches the ground
    int shake[PC_THROW_SHAKES];  // each shake begins
    int caught;                  // the click
    int out;                     // the Pokémon is free again
    int home;                    // the game's own view is wanted back
    int wobble;                  // of a critical throw: it shivers in the air
    // Known from the start
    int shakes;                  // how many there will be, 0 to 3
    bool catches, critical;
} PcThrowCues;

typedef struct {
    float look[3], pitch, yaw, distance; // what it looks at; degrees, down and round to the right; throw units
} PcThrowCamera;

typedef struct {
    bool shown;
    float at[3];                 // its middle
    float spin, lean, open;      // degrees: end over end, to the side, and the lid on its hinge at the back
    float glow, button;          // 0 to 1: how white it is, and how red its button
} PcThrowBall;

typedef struct {
    PcThrowBall ball;
    PcThrowCamera camera;
    float follow;                // 0 the game's own view, 1 the camera above
    float shade;                 // how dark the scene is, 0 to 1
    float light, body;           // the Pokémon's picture: how far it has turned to light, and how solid it is
} PcThrowPose;

// Where the throw is, in battle space
typedef struct {
    float foot[3];               // the ground under the Pokémon
    float from[3];               // where the ball leaves the thrower
} PcThrowPlace;

// The eye a frame is drawn from, in throw space
typedef struct {
    float eye[3], right[3], up[3], forward[3];
} PcThrowView;

typedef struct {
    float at[3], color[4];
} PcThrowVertex;
// Triangles in throw space. Of a full mesh what is added is dropped.
enum { PC_THROW_VERTICES = 24576 };
typedef struct {
    PcThrowVertex vertices[PC_THROW_VERTICES];
    u32 count;
} PcThrowMesh;

// The Pokémon's picture as points on the plane it stands in
enum { PC_THROW_PIXELS = 1200 };
typedef struct {
    float at[2], color[3];       // x and y in throw space
} PcThrowPixel;
typedef struct {
    PcThrowPixel pixels[PC_THROW_PIXELS];
    u32 count;
    float size;                  // the side of the square each stands for
} PcThrowPixels;

// timeline.c: a pure function of the cues
void PcThrowTimeline_At(const PcThrowCues *cues, const float from[3], PcThrowPose *pose);
void PcThrowTimeline_View(const PcThrowCamera *camera, PcThrowView *view);

// ball.c: ball is the game's number for the kind, 1 to 25 (PML_ItemGetMonsBallID); any other is a Poke Ball. It is a flat
// picture that faces the view, made anew for the way the ball is held.
void PcThrowBall_Build(const PcThrowBall *pose, unsigned ball, const PcThrowView *view, PcThrowMesh *mesh);
// The two colours that tell the kind: its upper half's, and its marking's or, for a plain one, a lighter shade
void PcThrowBall_Colors(unsigned ball, float top[3], float mark[3]);

// light.c: also a pure function of what it is given. Everything it draws is see-through and faces the view, but for
// the rings and the shadow, which lie on the ground.
void PcThrowLight_Build(const PcThrowCues *cues, const PcThrowPose *pose, const PcThrowView *view,
                        const PcThrowPixels *pixels, PcThrowMesh *mesh);

// sprite.c: of the scene's vertices from first to end, the ones that show the Pokémon standing at foot
bool PcThrowSprite_Find(u32 first, u32 end, const float foot[3], u32 range[2]);
void PcThrowSprite_Sample(const u32 range[2], const float foot[3], PcThrowPixels *pixels);
// Turns it toward light and lets it fade; at a body of 0 it is not drawn at all
void PcThrowSprite_Fade(const u32 range[2], float light, float body);

// draw.c: adds a mesh to the scene, in front of and behind what is there by its depth
void PcThrowDraw_Solid(const PcThrowMesh *mesh, const PcThrowPlace *place);
void PcThrowDraw_Light(const PcThrowMesh *mesh, const PcThrowPlace *place);
// Darkens all that has been drawn so far, more toward the picture's edges
void PcThrowDraw_Shade(float strength);

// throw.c. Whether a throw is being shown, and with it whether the game's own ball and lights are left out
bool PcThrow_Active(void);
void PcThrow_Reset(void);

// sendout.c: a Pokémon sent out of its ball, seen by the game's own camera. A pure function of the cues, as the throw is.
typedef struct {
    int now;                     // ticks since the ball was thrown
    int open;                    // the lid opens, or -1
    bool foe;                    // thrown from the far side
} PcSendCues;
typedef struct {
    PcThrowBall ball;
    float body;                  // how solid the game's own picture of the Pokémon is: 0 while the port's light stands for it
} PcSendPose;
// from: where the ball leaves the thrower; to: where it opens. Both in throw space, whose origin is the Pokémon's foot
void PcSendOut_At(const PcSendCues *cues, const float from[3], const float to[3], PcSendPose *pose);
// All but the ball itself. pixels: the Pokémon's picture at its full size, in throw space; none before it is known
void PcSendOut_Light(const PcSendCues *cues, const PcSendPose *pose, unsigned ball, const PcThrowView *view,
                     const PcThrowPixels *pixels, PcThrowMesh *mesh);

#endif
