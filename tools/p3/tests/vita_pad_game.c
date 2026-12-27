/* See vita_pad_game.h. H_Pad_Update, K_VPad_UpdateTask and K_FldStick_GetHeading are the decompilation's; what they call is a stand-in. */
/* the result screens: their layout needs the PS2 compiler, and the pad task has no use for them */
#define BR_ROOT_H
#include "../../../decomp/src/Kosaka/k_vpad.c"
#include "vita_pad_game.h"

extern s32 func_00511138(s32 mode);
extern s32 func_00511590(s32 port, s32 slot, u_long128* buffer);
extern s32 func_00511a58(s32 port, s32 slot);
extern s32 func_00511fb8(s32 port, s32 slot, s32 mode, s32 lock);
extern s32 func_00511c50(s32 port, s32 slot, s32 actuator, s32 command);
extern s32 func_00512138(s32 port, s32 slot, u8* align);
extern s32 func_00511bc0(s32 port, s32 slot, u16 state);
extern s32 func_00512070(s32 port, s32 slot, u8* data);

static GamePadRead sRead;
static GameField sField;
static s32 sInvert;

s32 scePadInit(s32 mode) { return func_00511138(mode); }
s32 scePadPortOpen(s32 port, s32 slot, u_long128* buffer) { return func_00511590(port, slot, buffer); }
s32 scePadGetState(s32 port, s32 slot) { return func_00511a58(port, slot); }
s32 scePadSetMainMode(s32 port, s32 slot, s32 mode, s32 lock) { return func_00511fb8(port, slot, mode, lock); }
s32 scePadInfoAct(s32 port, s32 slot, s32 actuator, s32 command) { return func_00511c50(port, slot, actuator, command); }
s32 scePadSetActAlign(s32 port, s32 slot, u8* align) { return func_00512138(port, slot, align); }
s32 scePadGetReqState(s32 port, s32 slot) { return func_00511bc0(port, slot, 0); }
s32 scePadSetActDirect(s32 port, s32 slot, u8* data) { return func_00512070(port, slot, data); }
s32 scePadRead(s32 port, s32 slot, u8* data) { return sRead(port, slot, data); }

u32 datGetFlag(s32 flag) { return flag == FLG_OPT_CAMERA_INVERT ? sInvert : 0; }

u32 datGetBadStatusNoDown(s16 id) { return 0; }
void datSetFlag(s32 bit, u32 enabled) {}

/* ---- the field around the pad task: the camera looks along the world's axes and the hero already faces the stick's way ---- */
f32 gFldPadRunSpeedScale = 0.2f, gFldPadCameraTurnStep = 4.0f; /* a town's (k_field.c) */
static RwFrame sCameraFrame, sHeroFrame;
static RwCamera sCamera;
static Field sFieldTasks;
static PcRotateWork sRotate;
static KwlnTask sRotateTask, sPadTask;
static VPadWork sPadWork;

static void headingMatrix(RwMatrix* matrix, f32 degrees)
{
    const f32 angle = degrees * 3.1415927f / 180.0f;

    matrix->right.x = cosf(angle);
    matrix->right.z = -sinf(angle);
}

Field* K_Field_Get(void) { return &sFieldTasks; }
RwCamera* kwlnGetMainCamera(void) { return &sCamera; }
RwMatrix* RwFrameGetLTM(RwFrame* frame) { return &frame->modelling; }
RwFrame* mdlGetClumpFrame(Model* mdl) { return &sHeroFrame; }
RwMatrix* func_004c2fb0(RwMatrix* out, RwMatrix* in) { return out; }
RwMatrix* RwMatrixRotate(RwMatrix* matrix, const RwV3d* axis, RwReal angle, RwOpCombineType combineOp) { return matrix; }
f32 KDraw_MatrixYawDeg(const RwMatrix* matrix) { return 0.0f; }
RwReal RwV3dLength(const RwV3d* in) { return sqrtf(in->x * in->x + in->y * in->y + in->z * in->z); }
RwReal RwV3dNormalize(RwV3d* out, const RwV3d* in)
{
    const RwReal length = RwV3dLength(in);

    out->x = in->x / length;
    out->y = in->y / length;
    out->z = in->z / length;
    return length;
}
u32 kwlnTaskExists(KwlnTask* task) { return 0; }
void K_FldEvent_SetInputLocked(KwlnTask* task, u32 locked) {}
u32 K_FldCamera_GetType(KwlnTask* task) { return 0; }
void K_FldCamera_RotateAroundUp(KwlnTask* task, f32 amount) { sField.camera = amount; }
KwlnTask* K_FldCamera_CreateRotationToHeadingTask(KwlnTask* parent, s32 duration, s32 heading)
{
    sField.step = heading > 180 ? 1 : -1; /* from 180 */
    return NULL;
}
KwlnTask* K_FldCamera_CreateRotationToPlayerHeadingTask(KwlnTask* parent, s32 duration, s32 offset)
{
    sField.step = 2;
    return NULL;
}
void K_FldFrame_CtlUpdateMdlMat(KwlnTask* task, const RwMatrix* mat) {}
void K_FldFrame_CtlMoveForward(KwlnTask* task, f32 distance) { sField.speed = distance; }
u32 K_Support_GetIdleAnimId(s32 id) { return 1; }
s32 K_Support_GetWalkAnimId(s32 id) { return 2; }
s32 K_Support_GetRunAnimId(s32 id) { return 3; }
s32 K_Support_GetFidgetAnimId(s32 id) { return 4; }
u32 mdlAnimSet(Model* mdl, u16 slot, s16 id, u16 blend, u16 flags) { return 0; }
s16 mdlAnimGetId(Model* mdl, u16 slot) { return 1; }

void game_start(GamePadRead read)
{
    sRead = read;
    H_Pad_Init();
}

GamePad game_frame(void)
{
    const HPad* pad = &gPads[HPAD_PORT_1];

    H_Pad_Update();
    memcpy(gPads, gWorkPads, HPAD_PORT_MAX * sizeof(HPad)); /* what kwlnTaskUpdate gives each task */
    return (GamePad){pad->btn.pressed, pad->btn.justPressed, pad->btn.justPressedRepeat, pad->virtualBtn.pressed, pad->virtualBtn.justPressed,
                     pad->virtualBtn.justPressedRepeat, pad->lstickX, pad->lstickY, pad->rstickX, pad->rstickY};
}

GameField game_field(int invertCamera)
{
    memset(&sField, 0, sizeof sField);
    memset(&sPadWork, 0, sizeof sPadWork);
    memset(&sRotate, 0, sizeof sRotate);
    sField.heading = K_FldStick_GetHeading(HPAD_PORT_1, 0);
    headingMatrix(&sCameraFrame.modelling, 0.0f);
    headingMatrix(&sHeroFrame.modelling, sField.heading);
    ((RwObject*)&sCamera)->parent = &sCameraFrame;
    sRotateTask.workData = &sRotate;
    sPadTask.workData = &sPadWork;
    sPadWork.state = 1;
    sPadWork.cameraHeading = 180.0f;
    sPadWork.rotateTask = &sRotateTask;
    sInvert = invertCamera;
    K_VPad_UpdateTask(&sPadTask);
    return sField;
}
