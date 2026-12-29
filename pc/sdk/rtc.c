// What the console's ARM7 keeps: the clock and the owner's settings, and the random numbers' first seed
#include "nitro/rtc.h"
#include "nitro/os.h"
#include <SDL3/SDL.h>

// SDL reads the host's clock when it is asked: there is nothing to start
void RTC_Init(void) {
}

// Test aid: POKEBW2_TEST_CLOCK=MONTH:HOUR reads the clock as that month (the season follows it: 1 spring, 2
// summer, 3 autumn, 4 winter) and that hour of the day.
static void ApplyTestClock(RTCDate *date, RTCTime *time) {
    const char *clock = SDL_getenv("POKEBW2_TEST_CLOCK");
    int month, hour;
    if (clock && SDL_sscanf(clock, "%d:%d", &month, &hour) == 2 && month >= 1 && month <= 12 && hour >= 0 &&
        hour < 24) {
        date->month = (u32)month;
        date->day = 15;
        time->hour = (u32)hour;
    }
}

// The host's local time; the console's clock counts the years from 2000 and has no other century
static RTCResult ReadClock(RTCDate *date, RTCTime *time) {
    SDL_Time now;
    SDL_DateTime local;
    if (!SDL_GetCurrentTime(&now) || !SDL_TimeToDateTime(now, &local, true))
        return RTC_RESULT_FATAL_ERROR;
    if (local.year < 2000 || local.year > 2099)
        return RTC_RESULT_ILLEGAL_PARAMETER;
    *date = (RTCDate){ (u32)(local.year - 2000), (u32)local.month, (u32)local.day, (RTCWeek)local.day_of_week };
    *time = (RTCTime){ (u32)local.hour, (u32)local.minute, (u32)local.second };
    ApplyTestClock(date, time);
    return RTC_RESULT_SUCCESS;
}

RTCResult RTC_GetDateTimeAsync(RTCDate *date, RTCTime *time, RTCCallback callback, void *arg) {
    const RTCResult result = date && time ? ReadClock(date, time) : RTC_RESULT_ILLEGAL_PARAMETER;
    // The game is only called back for an answer; a refusal is what it gets from this call
    if (result == RTC_RESULT_SUCCESS && callback)
        callback(result, arg);
    return result;
}

RTCResult RTC_GetDate(RTCDate *date) {
    RTCTime time;
    return RTC_GetDateTimeAsync(date, &time, NULL, NULL);
}

RTCResult RTC_GetTime(RTCTime *time) {
    RTCDate date;
    return RTC_GetDateTimeAsync(&date, time, NULL, NULL);
}

// The host's clock needs none of the firmware's correction
s64 OS_GetOwnerRtcOffset(void) {
    return 0;
}

// The console's owner: a player of no particular name, English, born on new year's day
static const OSOwnerInfo Owner = {
    .language = 1,
    .birthday = { 1, 1 },
    .nickName = { 'P', 'l', 'a', 'y', 'e', 'r' },
    .nickNameLength = 6,
};

void OS_GetOwnerInfo(OSOwnerInfo *info) {
    *info = Owner;
}

void OS_GetOwnerInfoEx(OSOwnerInfoEx *info) {
    SDL_zerop(info);
    info->language = Owner.language;
    info->birthday = Owner.birthday;
    info->nickNameLength = Owner.nickNameLength;
    SDL_memcpy(info->nickName, Owner.nickName, sizeof(info->nickName));
}

OSTWLParentalControl *OS_GetParentalControlInfoPtr(void) {
    return NULL;
}

void OS_GetMacAddress(u8 *address) {
    SDL_memset(address, 0, 6);
}

void OS_GetLowEntropyData(u32 buffer[8]) {
    SDL_Time now = 0;
    SDL_GetCurrentTime(&now);
    // Test aid: POKEBW2_TEST_SEED=N deals the game the same random numbers in every run, so that two builds can be
    // compared picture by picture.
    const char *seed = SDL_getenv("POKEBW2_TEST_SEED");
    Uint64 state = seed ? SDL_strtoull(seed, NULL, 10) : (Uint64)now ^ SDL_GetPerformanceCounter();
    for (unsigned i = 0; i < 8; i++)
        buffer[i] = SDL_rand_bits_r(&state);
}
