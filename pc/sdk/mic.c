#include "nitro/mic.h"
#include "../microphone.h"
#include "nitro/pm.h"
#include "twl/sndex.h"
#include <SDL3/SDL.h>

static struct {
    SDL_AudioStream *stream; // open while the game samples
    MICAutoParam request;
    u32 filled;
    PMAmpSwitch amplifier;
} mic;

void PcMic_Shutdown(void) {
    SDL_DestroyAudioStream(mic.stream);
    mic.stream = NULL;
}

void MIC_Init(void) {
    PcMic_Shutdown();
    SDL_zero(mic.request);
    mic.filled = 0;
}

u32 PM_SetAmp(PMAmpSwitch amp) {
    mic.amplifier = amp;
    if (amp == PM_AMP_OFF)
        PcMic_Shutdown();
    return PM_RESULT_SUCCESS;
}

// The DS's amplifier is not there: the host's device has its own gain
u32 PM_SetAmpGain(PMAmpGain gain) {
    (void)gain;
    return PM_RESULT_ERROR;
}

SNDEXResult SNDEXi_SetIirFilter(SNDEXIirFilterTarget target, const SNDEXIirFilterParam *param) {
    (void)target;
    (void)param;
    return SNDEX_RESULT_ILLEGAL_STATE;
}

static MICResult CheckRequest(const MICAutoParam *request) {
    if (mic.stream)
        return MIC_RESULT_BUSY;
    if (!request || !request->buffer || !request->size || request->rate < MIC_SAMPLING_RATE_LIMIT ||
        request->type != MIC_SAMPLING_TYPE_SIGNED_8BIT)
        return MIC_RESULT_ILLEGAL_PARAMETER;
    return mic.amplifier == PM_AMP_ON ? MIC_RESULT_SUCCESS : MIC_RESULT_ILLEGAL_STATUS;
}

MICResult MIC_StartLimitedSampling(const MICAutoParam *param) {
    const MICResult checked = CheckRequest(param);
    if (checked != MIC_RESULT_SUCCESS)
        return checked;
    // The rate is how many of the console's timer ticks lie between two samples
    const SDL_AudioSpec spec = { .format = SDL_AUDIO_S8, .channels = 1, .freq = 33513982 / param->rate };
    mic.stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &spec, NULL, NULL);
    if (!mic.stream || !SDL_ResumeAudioStreamDevice(mic.stream)) {
        PcMic_Shutdown();
        return MIC_RESULT_FATAL_ERROR;
    }
    mic.request = *param;
    mic.filled = 0;
    return MIC_RESULT_SUCCESS;
}

// Tells the game when its buffer is full, or that the device has failed
void PcMic_Update(void) {
    if (!mic.stream)
        return;
    const int got =
        SDL_GetAudioStreamData(mic.stream, (u8 *)mic.request.buffer + mic.filled, (int)(mic.request.size - mic.filled));
    if (got >= 0) {
        mic.filled += (u32)got;
        if (mic.filled < mic.request.size)
            return;
    }
    if (got >= 0 && mic.request.loop_enable)
        mic.filled = 0;
    else
        PcMic_Shutdown();
    if (mic.request.full_callback)
        mic.request.full_callback(got < 0 ? MIC_RESULT_FATAL_ERROR : MIC_RESULT_SUCCESS, mic.request.full_arg);
}
