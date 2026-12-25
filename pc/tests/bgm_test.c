// The BGM's control over stand-in sequence players: a fade never stops a sequence, a pushed BGM comes back where it
// was, a change of BGM fades out and in, and the sound effects' players are left alone throughout.
#include "../bgm.h"
#include "../sequence.h"
#include "check.h"

static struct {
    bool active, paused;
    uint32_t sequence;
    unsigned volume, starts;
} players[PC_BGM_PLAYERS];

void PcSequence_Stop(unsigned player) {
    players[player].active = players[player].paused = false;
}
void PcSequence_Pause(unsigned player, bool paused) {
    players[player].paused = paused;
}
bool PcSequence_Active(unsigned player) {
    return players[player].active;
}
void PcSequence_Volume(unsigned player, unsigned volume) {
    players[player].volume = volume;
}
static unsigned masks[16];
void PcSequence_ChannelMask(unsigned player, unsigned mask) {
    masks[player] = mask;
}
void PcBgm_StartSequence(uint32_t sequence, unsigned player) {
    players[player].active = true;
    players[player].paused = false;
    players[player].sequence = sequence;
    players[player].starts++;
    PcBgm_SetVolume(player, 100);
}

static void Ticks(unsigned count) {
    while (count--)
        PcBgm_Update();
}
// Sounding: started, not held and not at volume 0
static bool Heard(unsigned player, uint32_t sequence) {
    return players[player].active && !players[player].paused && players[player].volume > 0 &&
           players[player].sequence == sequence;
}
enum { FIELD = 1104, JINGLE = 1327, BATTLE = 1200, LOW_HP = 1201, TOWN = 1105, EFFECT_PLAYER = 1 };

int main(void) {
    PcBgm_Reset();
    // A sound effect plays on its own player the whole time
    PcBgm_StartSequence(1351, EFFECT_PLAYER);

    PcBgm_Play(FIELD, 0xffff);
    CHECK(PcBgm_Player() == 0 && PcBgm_Id() == FIELD && PcBgm_IsPlaying() && Heard(0, FIELD));

    // The field's fanfare: fade out, hold, push, play, then pop, let go and fade in. The fade leaves the field's BGM
    // started, at volume 0, which is the only reason there is anything to come back to.
    PcBgm_FadeOut(30);
    CHECK(PcBgm_IsFading());
    Ticks(15);
    CHECK(players[0].volume > 0 && players[0].volume < 100);
    Ticks(15);
    CHECK(!PcBgm_IsFading() && players[0].active && players[0].volume == 0 && PcBgm_IsPlaying());
    PcBgm_SetPaused(true);
    PcBgm_Push();
    CHECK(PcBgm_Depth() == 1 && PcBgm_Id() == 0 && !PcBgm_IsPlaying());
    PcBgm_Play(JINGLE, 0xffff);
    CHECK(PcBgm_Player() == PC_BGM_STACK_PLAYER && Heard(PC_BGM_STACK_PLAYER, JINGLE) && players[0].paused);
    // The fanfare ends by itself
    PcSequence_Stop(PC_BGM_STACK_PLAYER);
    CHECK(!PcBgm_IsPlaying());
    PcBgm_Pop();
    PcBgm_SetPaused(false);
    PcBgm_FadeIn(20);
    CHECK(PcBgm_Depth() == 0 && PcBgm_Player() == 0 && PcBgm_Id() == FIELD && players[0].volume == 0);
    Ticks(20);
    CHECK(Heard(0, FIELD) && players[0].volume == 100 && players[0].starts == 1);

    // A fade left unfinished below a pushed level ends where it was going: it is not frozen part of the way
    PcBgm_FadeOut(30);
    Ticks(10);
    PcBgm_SetPaused(true);
    PcBgm_Push();
    PcBgm_Play(JINGLE, 0xffff);
    PcBgm_FadeOut(10);
    Ticks(10);
    PcSequence_Stop(PC_BGM_STACK_PLAYER);
    PcBgm_Pop();
    PcBgm_SetPaused(false);
    CHECK(PcBgm_Player() == 0 && players[0].volume == 0);
    PcBgm_FadeIn(10);
    Ticks(10);
    CHECK(Heard(0, FIELD) && players[0].volume == 100);

    // A fade out over no frames is silence at once, still not a stop
    PcBgm_FadeOut(0);
    CHECK(!PcBgm_IsFading() && players[0].active && players[0].volume == 0);
    PcBgm_FadeIn(0);
    CHECK(Heard(0, FIELD) && players[0].volume == 100);

    // Low HP in battle: two levels, and the lower one is popped back without a fade in of its own being lost
    PcBgm_SetPaused(true);
    PcBgm_Push();
    PcBgm_Play(BATTLE, 0xffff);
    PcBgm_FadeOut(8);
    Ticks(8);
    PcBgm_SetPaused(true);
    PcBgm_Push();
    PcBgm_Play(LOW_HP, 0xffff);
    CHECK(PcBgm_Depth() == 2 && Heard(PC_BGM_STACK_PLAYER + 1, LOW_HP) && !Heard(PC_BGM_STACK_PLAYER, BATTLE));
    PcBgm_FadeOut(8);
    Ticks(8);
    PcBgm_Pop();
    PcBgm_SetPaused(false);
    PcBgm_FadeIn(24);
    Ticks(24);
    CHECK(PcBgm_Depth() == 1 && Heard(PC_BGM_STACK_PLAYER, BATTLE) && !players[PC_BGM_STACK_PLAYER + 1].active);
    // A pop alone leaves the game's own pause in place until the game lifts it
    PcBgm_Pop();
    CHECK(PcBgm_Depth() == 0 && players[0].active && players[0].paused && PcBgm_IsPlaying());
    PcBgm_SetPaused(false);
    CHECK(Heard(0, FIELD));
    // Popping an empty stack does nothing
    PcBgm_Pop();
    CHECK(PcBgm_Depth() == 0 && Heard(0, FIELD));

    // A change of BGM: the old one fades out and is replaced, the new one fades in
    PcBgm_RequestChange(TOWN, 0xffff, 10, 10);
    Ticks(5);
    CHECK(players[0].sequence == FIELD && players[0].volume > 0 && players[0].volume < 100);
    Ticks(6);
    CHECK(PcBgm_Id() == TOWN && players[0].sequence == TOWN && players[0].volume == 0);
    Ticks(11);
    CHECK(Heard(0, TOWN) && players[0].volume == 100);
    // A change that asks for some channels only gets them when it fades through to its end, as when it is cut short
    PcBgm_RequestChange(FIELD, 0x00ff, 4, 4);
    Ticks(12);
    CHECK(Heard(0, FIELD) && masks[0] == 0x00ff);
    PcBgm_RequestChange(TOWN, 0xffff, 4, 4);
    Ticks(12);
    CHECK(Heard(0, TOWN));
    // A change cut short by a push happens at once, on the level it was asked for
    PcBgm_RequestChange(FIELD, 0xffff, 60, 60);
    Ticks(3);
    PcBgm_SetPaused(true);
    PcBgm_Push();
    CHECK(players[0].sequence == FIELD && players[0].volume == 100 && !players[PC_BGM_STACK_PLAYER].active);
    Ticks(200);
    CHECK(!players[PC_BGM_STACK_PLAYER].active);
    PcBgm_Pop();
    PcBgm_SetPaused(false);
    CHECK(Heard(0, FIELD));

    // Stopping is the only thing that stops
    PcBgm_StopImmediate();
    CHECK(!players[0].active && PcBgm_Id() == 0 && !PcBgm_IsPlaying());
    // The second BGM has a player of its own
    PcBgm_PlaySecond(JINGLE);
    CHECK(PcBgm_Player() == PC_BGM_SECOND_PLAYER && Heard(PC_BGM_SECOND_PLAYER, JINGLE));

    // A fade belongs to the sequence it was started on: a BGM started while one runs is heard in full
    PcBgm_Play(FIELD, 0xffff);
    PcBgm_FadeOut(60);
    Ticks(10);
    PcBgm_Play(TOWN, 0xffff);
    Ticks(60);
    CHECK(Heard(0, TOWN) && players[0].volume == 100);
    PcBgm_FadeOut(4);
    Ticks(4);
    PcBgm_StartCurrent(BATTLE);
    CHECK(Heard(0, BATTLE) && players[0].volume == 100 && PcBgm_Id() == BATTLE);
    PcBgm_StopImmediate();

    // BGM 0 is none: asking for it stops the music and starts nothing
    unsigned starts = players[PC_BGM_SECOND_PLAYER].starts + players[0].starts;
    PcBgm_Play(0, 0xffff);
    CHECK(PcBgm_Id() == 0 && !PcBgm_IsPlaying() && !players[0].active);
    PcBgm_Play(FIELD, 0xffff);
    PcBgm_RequestChange(0, 0xffff, 4, 4);
    Ticks(6);
    CHECK(PcBgm_Id() == 0 && !players[0].active);
    PcBgm_Play(FIELD, 0xffff);
    PcBgm_RequestChange(0, 0xffff, 60, 60);
    PcBgm_SetPaused(false);
    CHECK(PcBgm_Id() == 0 && !players[0].active);
    CHECK(players[PC_BGM_SECOND_PLAYER].starts + players[0].starts == starts + 2);

    // None of it touched the sound effect
    CHECK(Heard(EFFECT_PLAYER, 1351) && players[EFFECT_PLAYER].volume == 100 && players[EFFECT_PLAYER].starts == 1);
    return 0;
}
