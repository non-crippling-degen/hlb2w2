#include "app/mb_parent.h"
#include "app/wifi_login.h"
#include "dwc/error.h"
#include "gfl/nhttp_rap.h"
#include "gfl/std.h"
#include "nitro/std.h"
#include "system/main.h"
#include "fatal.h"

/* The host has no wireless or internet service. Screens that can go online link against these so that their offline
   paths run. The login says so and answers as if the player had given up, which every caller of it goes back from; what
   can only be reached past a login stops the game with the name of what was asked for. */
#define UNAVAILABLE(name) GFL_DebugAssertFailEx(__FILE__, __LINE__, "The host has no network service: %s", name)

void DWC_ClearError(void) {
}

MBDataConv *MBDataConv_Create(HeapID heapId) {
    (void)heapId;
    UNAVAILABLE("MBDataConv_Create");
    return NULL;
}
void MBDataConv_Delete(MBDataConv *conv) {
    (void)conv;
}
void MBDataConv_Update(MBDataConv *conv) {
    (void)conv;
}
BOOL MBDataConv_Request(MBDataConv *conv, u32 request) {
    (void)conv;
    (void)request;
    UNAVAILABLE("MBDataConv_Request");
    return FALSE;
}
BOOL MBDataConv_IsIdle(MBDataConv *conv) {
    (void)conv;
    return TRUE;
}
void MBDataConv_SetGameInfo(MBDataConv *conv, StrBuf *name, StrBuf *intro) {
    (void)conv;
    (void)name;
    (void)intro;
}
u32 MBDataConv_GetResult(MBDataConv *conv) {
    (void)conv;
    return 0;
}
void *MBDataConv_GetReceivedData(MBDataConv *conv) {
    (void)conv;
    return NULL;
}

NHttpRap *NHttpRap_Create(HeapID heapId, s32 profileId, void *loginBuffer) {
    (void)heapId;
    (void)profileId;
    (void)loginBuffer;
    UNAVAILABLE("NHttpRap_Create");
    return NULL;
}
void NHttpRap_Destroy(NHttpRap *rap) {
    (void)rap;
}
BOOL NHttpRap_SendRequest(u32 index, NHttpRap *rap) {
    (void)index;
    (void)rap;
    UNAVAILABLE("NHttpRap_SendRequest");
    return FALSE;
}
BOOL NHttpRap_SendRequestWithId(u32 index, u32 id, NHttpRap *rap) {
    (void)index;
    (void)id;
    (void)rap;
    UNAVAILABLE("NHttpRap_SendRequestWithId");
    return FALSE;
}
int NHttpRap_StartRequest(NHttpRap *rap) {
    (void)rap;
    UNAVAILABLE("NHttpRap_StartRequest");
    return 0;
}
void NHttpRap_EndRequest(NHttpRap *rap) {
    (void)rap;
}
int NHttpRap_Poll(NHttpRap *rap) {
    (void)rap;
    return 0;
}
void *NHttpRap_GetAnswer(NHttpRap *rap) {
    (void)rap;
    return NULL;
}
int NHttpRap_GetStatus(NHttpRap *rap) {
    (void)rap;
    return 0;
}
void NHttpRap_SetAnswerBuffer(NHttpRap *rap, void *buffer, u32 size) {
    (void)rap;
    (void)buffer;
    (void)size;
}
void NHttpRap_ResetAnswerBuffer(NHttpRap *rap) {
    (void)rap;
}

static BOOL Nothing(GameProc *process, u32 *state, void *param, void *work) {
    (void)process;
    (void)state;
    (void)param;
    (void)work;
    return TRUE;
}
static BOOL GiveUp(GameProc *process, u32 *state, void *param, void *work) {
    WifiLoginParam *login = param;
    (void)process;
    (void)state;
    (void)work;
    login->result = 1;
    if (PcTell)
        PcTell("No connection", "Online play is not in this version of the game.");
    return TRUE;
}
const GameProcFunctions WIFILOGIN_PROC_FUNCTIONS = { Nothing, GiveUp, Nothing };
const GameProcFunctions WIFILOGOUT_PROC_FUNCTIONS = { Nothing, Nothing, Nothing };

int STD_CompareString(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

/* The DS gave one processor priority on main memory while a screen streamed; the host has one address space. */
void SetMainMemoryPriorityBlocked(BOOL blocked) {
    (void)blocked;
}
