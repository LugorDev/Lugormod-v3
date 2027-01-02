// Exercises real account parsing/serialization and target logic through a mock
// engine syscall boundary. No server data or external files are read or written.
#include "../game/g_local.h"
#include "../game/bg_vehicles.h"
#include "../game/Lmd_Professions.h"
#include "../game/Lmd_Accounts_Core.h"
#include "../game/Lmd_Accounts_CustomSkills.h"
#include "../game/Lmd_Accounts_Stats.h"
#include "../game/Lmd_Checksum.h"
#include "../game/Lmd_SpecialSkills.h"
#include "../game/Lmd_Commands_Core.h"
#include "../game/Lmd_Commands_Auths.h"
#include "../game/Lmd_HiRuns.h"
#include "../game/Lmd_Inventory.h"
void Accounts_Inventory_Register(void);
void Auths_LoadDefaults(void);
extern iObjectDef_t Item_Medpack;
iObject_t *Inventory_LoadObject(iObjectDef_t *def,char *data);
qboolean Inventory_Player_AquireItem(gentity_t *p,iObject_t *obj);
#ifdef _WIN32
#include <windows.h>
#include <dbghelp.h>
static LONG WINAPI reportException(EXCEPTION_POINTERS *exception) {
    struct { SYMBOL_INFO info; char name[256]; } storage = {0};
    SYMBOL_INFO *symbol = &storage.info;
    DWORD64 displacement;
    symbol->SizeOfStruct = sizeof(*symbol);
    symbol->MaxNameLen = 255;
    SymInitialize(GetCurrentProcess(), NULL, TRUE);
    if (SymFromAddr(GetCurrentProcess(), (DWORD64)exception->ExceptionRecord->ExceptionAddress, &displacement, symbol))
        fprintf(stderr, "Exception in %s + %llu\n", symbol->Name, (unsigned long long)displacement);
#ifdef _WIN64
    STACKFRAME64 frame = {0};
    CONTEXT context = *exception->ContextRecord;
    frame.AddrPC.Offset = context.Rip;
    frame.AddrFrame.Offset = context.Rbp;
    frame.AddrStack.Offset = context.Rsp;
    frame.AddrPC.Mode = frame.AddrFrame.Mode = frame.AddrStack.Mode = AddrModeFlat;
    for (int i = 0; i < 12 && StackWalk64(IMAGE_FILE_MACHINE_AMD64, GetCurrentProcess(), GetCurrentThread(),
        &frame, &context, NULL, SymFunctionTableAccess64, SymGetModuleBase64, NULL); i++) {
        if (SymFromAddr(GetCurrentProcess(), frame.AddrPC.Offset, &displacement, symbol))
            fprintf(stderr, "  %s + %llu\n", symbol->Name, (unsigned long long)displacement);
    }
#endif
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

void dllEntry(int (QDECL *callback)(int, ...));
void Accounts_Prof_Register(void);
void Accounts_Stats_Register(void);
void Accounts_CustomSkills_Register(void);
qboolean parseAccount(char *name, char *buffer);
void Use_Target_Fp(gentity_t *ent, gentity_t *other, gentity_t *activator);
extern vmCvar_t lmd_accBaseDays;
extern vmCvar_t lmd_accMaxDays;
extern vmCvar_t lmd_specialSkills;
extern vmCvar_t lmd_skillCreditCost;
extern vmCvar_t lmd_startingLevel;
int Professions_StartingLevel(void);

static char saved[65536];
static size_t savedLength;
static int failOpen;
static int checks;
#include "../game/Lmd_EntityCore.h"
void Cmd_Achievements(gentity_t *p,int admin);
void Cmd_Spawnstring_f(gentity_t *ent,int arg);
void Editor_Disconnect(int slot);
static const char *terminalInfo="";
static char panelLog[8192];
static char timerStart[MAX_CLIENTS][128];
static int timerCancels[MAX_CLIENTS];
static const char *commandArgs[12];
static char screens[MAX_CLIENTS][MAX_STRING_CHARS + 32];
static char lastPrint[MAX_STRING_CHARS + 32];
#define CHECK(condition) do { checks++; if (!(condition)) { \
  fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); exit(1); } } while (0)

static int mindHit;
static qboolean rescueWall,rescueFloor,rescueSnag,doorRider;
static int QDECL mockEngine(int call, ...) {
    va_list args;
    va_start(args, call);
    switch (call) {
    case G_GET_CONFIGSTRING: {
        (void)va_arg(args,int);
        char *buf=va_arg(args,char *);
        if(va_arg(args,int)>0)buf[0]=0;
        break;
    }
    case G_SET_CONFIGSTRING: break;
    case G_TRACE: {
        trace_t *tr=va_arg(args,trace_t *);
        memset(tr,0,sizeof(*tr));
        tr->fraction=rescueWall?0:1;
        if(mindHit){tr->entityNum=mindHit;tr->fraction=.3f;}
        if(rescueWall)tr->startsolid=qtrue;
        if(rescueFloor){
            const float *from=va_arg(args,const float *);
            (void)va_arg(args,const float *);
            const float *hi=va_arg(args,const float *);
            const float *to=va_arg(args,const float *);
            VectorCopy(to,tr->endpos);
            if(hi && hi[2]<0 && from[2]>to[2] && !rescueSnag){
                tr->fraction=0;
                tr->plane.normal[2]=1;
                VectorCopy(from,tr->endpos);
                tr->entityNum=ENTITYNUM_WORLD;
            }
        }
        break;
    }
    case G_ENTITIES_IN_BOX:
        if (doorRider) {
            (void)va_arg(args, const float *);
            (void)va_arg(args, const float *);
            va_arg(args, int *)[0] = 0;
            va_end(args);
            return 1;
        }
        // fall through
    case G_POINT_CONTENTS:
        va_end(args);
        return 0;
    case G_LINKENTITY:
    case G_UNLINKENTITY: {
        gentity_t *ent = va_arg(args, gentity_t *);
        ent->r.linked = call == G_LINKENTITY;
        ent->s.solid = doorRider && ent->s.number == MAX_CLIENTS ? 24 | (1 << 8) | (72 << 16) : 0;
        break;
    }
    case G_ICARUS_MAINTAINTASKMANAGER:
    case G_ICARUS_FREEENT:
    case G_LOCATE_GAME_DATA:
        break;
    case G_CVAR_REGISTER:
    case G_FS_GETFILELIST:
        break;
    case G_ARGC: {
        int count=1;
        while (count<ARRAY_LEN(commandArgs) && commandArgs[count]) count++;
        va_end(args);
        return count;
    }
    case G_ARGV: {
        int index = va_arg(args, int);
        char *out = va_arg(args, char *);
        int size = va_arg(args, int);
        Q_strncpyz(out, index >= 0 && index < ARRAY_LEN(commandArgs) && commandArgs[index] ? commandArgs[index] : "", size);
        break;
    }
    case G_GET_USERINFO: {
        int slot=va_arg(args,int);
        char *info=va_arg(args,char*);
        Q_strncpyz(info,terminalInfo,va_arg(args,int));
        break;
    }
    case G_SEND_SERVER_COMMAND: {
        int client = va_arg(args, int);
        const char *message = va_arg(args, const char *);
        if (client>=0 && client<MAX_CLIENTS && !strcmp(message,"lmdpanel cancel"))
            timerCancels[client]++;
        if (client>=0 && client<MAX_CLIENTS && !strncmp(message,"lmdpanel start ",15))
            Q_strncpyz(timerStart[client],message,sizeof(timerStart[client]));
        if (!strncmp(message,"lmdpanel ",9) || !strncmp(message,"jof_dialogue ",13)) {
            Q_strcat(panelLog,sizeof(panelLog),message);
            Q_strcat(panelLog,sizeof(panelLog),"\n");
        }
        if (!strncmp(message, "print ", 6))
            Q_strncpyz(lastPrint, message, sizeof(lastPrint));
        if (client >= 0 && client < MAX_CLIENTS && !strncmp(message, "cp ", 3))
            Q_strncpyz(screens[client], message, sizeof(screens[client]));
        break;
    }
    case G_REAL_TIME: {
        qtime_t *now = va_arg(args, qtime_t *);
        memset(now, 0, sizeof(*now));
        now->tm_year = 126;
        break;
    }
    case G_PRINT:
        fputs(va_arg(args, const char *), stdout);
        break;
    case G_ERROR:
        fprintf(stderr, "Engine error: %s\n", va_arg(args, const char *));
        exit(2);
    case G_FS_FOPEN_FILE: {
        const char *path = va_arg(args, const char *);
        fileHandle_t *handle = va_arg(args, fileHandle_t *);
        int mode = va_arg(args, int);
        if (mode == FS_READ) {
            if (!strncmp(path, "models/players/", 15)) {
                CHECK(!strncmp(path, "models/players/jedi_hm/", 23));
                *handle = (!strcmp(path, "models/players/jedi_hm/head_a1.skin") ||
                           !strcmp(path, "models/players/jedi_hm/torso_b1.skin") ||
                           !strcmp(path, "models/players/jedi_hm/lower_b1.skin")) ? 3 : 0;
                va_end(args);
                return *handle ? 100 : -1;
            }
            if(strstr(path,"/builder/") || !strcmp(path,"prof_titles.txt")){*handle=0;va_end(args);return -1;}
            CHECK(!strcmp(path, LMD_HIRUNS_FILE));
            *handle = 2;
            va_end(args);
            return (int)savedLength;
        }
        CHECK(mode == FS_WRITE);
        *handle = failOpen ? 0 : 1;
        if (!failOpen) savedLength = 0;
        break;
    }
    case G_FS_READ: {
        void *bytes = va_arg(args, void *);
        int length = va_arg(args, int);
        CHECK(va_arg(args, int) == 2);
        memcpy(bytes, saved, min((size_t)length, savedLength));
        break;
    }
    case G_FS_WRITE: {
        const char *bytes = va_arg(args, const char *);
        int length = va_arg(args, int);
        CHECK(savedLength + length < sizeof(saved));
        memcpy(saved + savedLength, bytes, length);
        savedLength += length;
        saved[savedLength] = 0;
        break;
    }
    case G_FS_FCLOSE_FILE:
        break;
    default:
        fprintf(stderr, "Unexpected engine syscall %d\n", call);
        exit(3);
    }
    va_end(args);
    return 0;
}

static void shopInput(gentity_t *player, gentity_t *shop, int movement, int buttons) {
    usercmd_t command = {0};
    command.forwardmove = movement;
    command.buttons = buttons;
    SSkills_ShopMenu(player, shop, &command);
}

static void shopInteract(gentity_t *shop, gentity_t *player) {
    SSkills_ShopOpen(shop, player);
}

#ifdef LMD_NEW_FORCEPOWERS
#include "../game/Lmd_Force.h"
static void testForceCastSnapshots(void) {
    static gclient_t cl;
    gentity_t ent = {0};
    animation_t *previous = bgAllAnims[0].anims;
    const int powers[] = {FP_RAGE, FP_PROTECT, FP_ABSORB, FP_TELEPATHY, FP_HEAL, FP_HEAL};
    const int poses[] = {BOTH_FORCE_RAGE, BOTH_FORCE_PROTECT_FAST, BOTH_FORCE_ABSORB,
                         BOTH_MINDTRICK1, BOTH_FORCEHEAL_QUICK, BOTH_FORCEHEAL_START};
    bgAllAnims[0].anims = bgHumanoidAnimations;
    ent.client = &cl;
    ent.health = cl.ps.stats[STAT_HEALTH] = 100;
    cl.ps.legsAnim = cl.ps.torsoAnim = BOTH_STAND1;
    cl.ps.groundEntityNum = ENTITYNUM_WORLD;
    for (int i = 0; i < 6; ++i) {
        animation_t *a = &bgHumanoidAnimations[poses[i]];
        animation_t saved = *a;
        a->numFrames = 10;
        a->frameLerp = 50;
        cl.ps.fd.forcePowerLevel[FP_HEAL] = i == 5 ? FORCE_LEVEL_3 : FORCE_LEVEL_1;
        Force_StartCastPose(&ent, powers[i]);
        BG_PlayerStateToEntityState(&cl.ps, &ent.s, qfalse);
        Force_ApplyCastPose(&ent);
        CHECK(ent.s.legsAnim == poses[i] && ent.s.torsoAnim == poses[i]);
        CHECK(cl.ps.stats[STAT_LMD_CAST_POSE] == poses[i]);
        CHECK(cl.ps.legsAnim == BOTH_STAND1 && cl.ps.torsoAnim == BOTH_STAND1 && !cl.ps.legsTimer);
        BG_PlayerStateToEntityStateExtraPolate(&cl.ps, &ent.s, 0, qfalse);
        if (i % 2) ent.s.eFlags |= EF_FIRING;
        else cl.Lmd.forceCastUntil = level.time;
        Force_ApplyCastPose(&ent);
        CHECK(!cl.Lmd.forceCastAnim && ent.s.legsAnim == BOTH_STAND1);
        CHECK(cl.ps.stats[STAT_LMD_CAST_POSE] == 0);
        *a = saved;
    }
    ent.s.torsoAnim = BOTH_FORCEGRIP_HOLD;
    ent.s.forcePowersActive = 1 << FP_DRAIN;
    Force_ApplyCastPose(&ent);
    CHECK(ent.s.torsoAnim == BOTH_FORCE_DRAIN_HOLD);
    CHECK(cl.ps.stats[STAT_LMD_CAST_POSE] == BOTH_FORCE_DRAIN_HOLD);
    bgAllAnims[0].anims = previous;
}
#endif

#include "../game/Lmd_ModelPrediction.h"
#include "../qcommon/qfiles.h"

// Two stacked, unnamed rectangular surfaces. No asset files or model names.
static void testModelGeometry(void) {
    struct {
        md3Header_t header;
        md3Frame_t frame;
        md3Surface_t surface;
        md3Triangle_t triangles[4];
        md3XyzNormal_t verts[8];
    } mesh = {0};
    gentity_t prop = {0};
    predictionTile_t tiles[PRED_TILES];
    const int indices[4][3] = {{0,1,2},{0,2,3},{4,5,6},{4,6,7}};
    mesh.header.ident = mesh.surface.ident = MD3_IDENT;
    mesh.header.version = MD3_VERSION;
    mesh.header.numFrames = mesh.surface.numFrames = 1;
    mesh.header.numSurfaces = 1;
    mesh.header.ofsSurfaces = sizeof(mesh.header) + sizeof(mesh.frame);
    mesh.header.ofsEnd = sizeof(mesh);
    mesh.surface.ofsEnd = sizeof(mesh) - mesh.header.ofsSurfaces;
    mesh.surface.numTriangles = 4;
    mesh.surface.numVerts = 8;
    mesh.surface.ofsTriangles = sizeof(mesh.surface);
    mesh.surface.ofsXyzNormals = sizeof(mesh.surface) + sizeof(mesh.triangles);
    memcpy(mesh.triangles, indices, sizeof(indices));
    for (int i=0; i<8; ++i) {
        mesh.verts[i].xyz[0] = (i%4==0 || i%4==3 ? -1 : 1) * (i<4 ? 12 : 6) * 64;
        mesh.verts[i].xyz[1] = (i%4<2 ? -1 : 1) * 16 * 64;
        mesh.verts[i].xyz[2] = (i<4 ? 20 : 25) * 64;
    }
    for (int scale=5; scale<=10; ++scale) {
        for (int yaw=0; yaw<=180; yaw+=90) {
            int x = yaw==90 ? 16 : 12, y = yaw==90 ? 12 : 16;
            prop.modelScale[0] = scale;
            prop.s.angles[1] = yaw;
            VectorSet(prop.r.mins,-x*scale,-y*scale,0);
            VectorSet(prop.r.maxs,x*scale,y*scale,25*scale);
            int n=Lmd_BuildModelGeometry(&prop,(byte *)&mesh,sizeof(mesh),tiles);
            CHECK(n>0 && n<=PRED_TILES);
            for (int step=0; step<=10; step+=10) {
                float surface=-1;
                for (int i=0; i<n; ++i) {
                    int r=tiles[i].solid & 255;
                    if (fabsf(tiles[i].center[yaw==90]-step*scale)>r ||
                        fabsf(tiles[i].center[yaw!=90])>r) continue;
                    float z=tiles[i].center[2]+(tiles[i].solid>>16)-32;
                    if (z>surface) surface=z;
                }
                CHECK(surface == (step ? 20 : 25)*scale);
            }
        }
    }
    CHECK(!Lmd_BuildModelGeometry(&prop,(byte *)&mesh,sizeof(mesh)-1,tiles));
    mesh.triangles[0].indexes[0]=8;
    CHECK(!Lmd_BuildModelGeometry(&prop,(byte *)&mesh,sizeof(mesh),tiles));
}

static void testModelPrediction(void) {
    predictionTile_t tiles[PRED_TILES];
    vec3_t deskMin = {-25, -45, 0}, deskMax = {24, 47, 40};
    int count = Lmd_ModelTiles(deskMin, deskMax, tiles);
    CHECK(count == 4);
    CHECK(tiles[0].center[1] == -21 && tiles[3].center[1] == 23);
    CHECK(tiles[0].center[0] == -1 && tiles[1].center[0] == 0);
    CHECK(tiles[0].solid == (24 | (20 << 8) | (52 << 16)));
    for (int i = 0; i < count; ++i) {
        int r = tiles[i].solid & 255;
        for (int axis = 0; axis < 2; ++axis) {
            CHECK(tiles[i].center[axis] - r >= deskMin[axis]);
            CHECK(tiles[i].center[axis] + r <= deskMax[axis]);
        }
    }
    VectorSet(deskMin, -47, -25, -20);
    VectorSet(deskMax, 45, 24, 20);
    CHECK(Lmd_ModelTiles(deskMin, deskMax, tiles) == 4);
    CHECK(tiles[0].center[0] == -23 && tiles[1].center[0] == 21);
    deskMax[0] = 900;
    CHECK(Lmd_ModelTiles(deskMin, deskMax, tiles) == 0);
    // Wide + tall props must split on all axes without emitting SOLID_BMODEL.
    VectorSet(deskMin, -320, -292, 0);
    VectorSet(deskMax, 320, 298, 637);
    CHECK(Lmd_ModelTiles(deskMin, deskMax, tiles) == 8);
    for (int i = 0; i < 8; ++i) {
        CHECK(tiles[i].solid != SOLID_BMODEL && (tiles[i].solid & 255) == 255);
        CHECK(tiles[i].center[2] + (tiles[i].solid >> 16) - 32 <= 637);
        CHECK(tiles[i].center[2] - ((tiles[i].solid >> 8) & 255) >= 0);
    }
    CHECK(tiles[0].center[2] + (tiles[0].solid >> 16) - 32 == 637);
    CHECK(tiles[7].center[2] - ((tiles[7].solid >> 8) & 255) == 0);
    VectorSet(deskMax, 190, 218, 478);
    CHECK(Lmd_ModelTiles(deskMin, deskMax, tiles) == 2);
    CHECK(tiles[0].solid != SOLID_BMODEL && tiles[1].solid != SOLID_BMODEL);
}

void SP_misc_model_breakable(gentity_t *ent);

static void testModelLessPrediction(void) {
    gclient_t client = {0};
    gentity_t *prop = &g_entities[MAX_CLIENTS];
    gentity_t *box = prop + 1;
    level.maxclients = 1;
    level.num_entities = MAX_CLIENTS + 1;
    g_entities[0].inuse = qtrue;
    g_entities[0].client = &client;
    for (int i = 0; i < 4; ++i) {
        memset(prop, 0, sizeof(*prop));
        prop->inuse = qtrue;
        prop->s.number = MAX_CLIENTS;
        prop->classname = "misc_model_breakable";
        prop->spawnflags = i == 0 ? 0 : i == 1 ? 4097 : 1;
        if (i == 2) prop->model = "";
        VectorSet(prop->s.origin, 20, 32, 0);
        VectorSet(prop->r.mins, -16, -24, -4);
        VectorSet(prop->r.maxs, 16, 40, 60);
        SP_misc_model_breakable(prop);
        CHECK(prop->r.linked && !prop->s.modelindex);
        if (i < 2) {
            CHECK(!prop->Lmd.predictModel);
            CHECK(prop->r.contents == (i ? CONTENTS_TRIGGER : 0));
            continue;
        }
        CHECK(prop->Lmd.predictModel && prop->r.contents == CONTENTS_SOLID);
        CHECK(!prop->Lmd.geometryCount);
    }
    // The mock linker does not pack solids. Simulate the engine's square.
    const int packed = 16 | (4 << 8) | (92 << 16);
    prop->s.solid = packed;
    Lmd_UpdateModelPrediction();
    CHECK(!prop->s.solid && prop->r.contents == CONTENTS_SOLID);
    CHECK(prop->r.mins[1] == -24 && prop->r.maxs[1] == 40);
    CHECK(level.num_entities == MAX_CLIENTS + 3);
    for (int i = 0; i < 2; ++i) {
        CHECK(box[i].r.linked && !box[i].r.contents && box[i].Lmd.predictionHelper);
        CHECK(box[i].r.currentOrigin[0] == 20 && box[i].r.currentOrigin[1] == 24 + 32*i);
        CHECK((box[i].s.solid & 255) == 16);
        CHECK(box[i].r.currentOrigin[2] - ((box[i].s.solid >> 8) & 255) == -4);
        CHECK(box[i].r.currentOrigin[2] + (box[i].s.solid >> 16) - 32 == 60);
    }
    // An already representable square must not consume any helper snapshots.
    prop->r.mins[1] = -16;
    prop->r.maxs[1] = 16;
    Lmd_UpdateModelPrediction();
    CHECK(prop->s.solid == packed && !box[0].r.linked && !box[1].r.linked);
    memset(g_entities, 0, sizeof(gentity_t) * level.num_entities);
    level.num_entities = level.maxclients = 0;
}

static void testPredictionPool(void) {
    gclient_t client = {0};
    gentity_t *desk = &g_entities[MAX_CLIENTS];
    gentity_t *box = desk + 1;
    level.maxclients = 1;
    level.num_entities = MAX_CLIENTS + 1;
    g_entities[0].inuse = qtrue;
    g_entities[0].client = &client;
    desk->s.number = MAX_CLIENTS;
    desk->classname = "misc_model_breakable";
    desk->inuse = desk->r.linked = desk->Lmd.predictModel = qtrue;
    desk->r.contents = CONTENTS_SOLID;
    desk->s.solid = 24 | (1 << 8) | (72 << 16);
    VectorSet(desk->r.mins, -25, -45, 0);
    VectorSet(desk->r.maxs, 24, 47, 40);
    Lmd_UpdateModelPrediction();
    CHECK(level.num_entities == MAX_CLIENTS + 5 && !desk->s.solid);
    CHECK(box[0].r.linked && box[3].r.linked);
    CHECK(!box->r.contents && box->s.solid && desk->r.contents == CONTENTS_SOLID);
    CHECK(desk->r.mins[0] == -25 && desk->r.maxs[0] == 24);
    // A non-square lift must keep its footprint and mover timing through both stops.
    desk->classname = "lmd_door";
    desk->s.eType = ET_MOVER;
    int oldTime = level.time;
    doorRider = qtrue;
    g_entities[0].s.eType = ET_PLAYER;
    g_entities[0].s.groundEntityNum = client.ps.groundEntityNum = desk->s.number;
    VectorSet(client.ps.origin, 0, 0, 64);
    for (int pass = 0; pass < 2; ++pass) {
        desk->s.pos.trType = pass ? TR_NONLINEAR_STOP : TR_LINEAR_STOP;
        desk->s.pos.trTime = 500 + pass * 1000;
        desk->s.pos.trDuration = 1000;
        VectorSet(desk->s.pos.trBase, pass*32, 0, pass*100);
        VectorSet(desk->s.pos.trDelta, pass ? -32 : 32, 0, pass ? -100 : 100);
        for (int t = 0; t <= 1000; t += 50) {
            int now = desk->s.pos.trTime + t;
            level.time = now;
            G_RunMover(desk);
            CHECK(fabsf(client.ps.origin[2] - desk->r.currentOrigin[2] - 64) < 0.001f);
            CHECK(fabsf(client.ps.origin[0] - desk->r.currentOrigin[0]) < 0.001f);
            Lmd_UpdateModelPrediction();
            CHECK(!desk->s.solid && level.num_entities == MAX_CLIENTS + 5);
            for (int j = 0; j < 4; j++) {
                vec3_t at;
                CHECK(box[j].r.linked && !box[j].r.contents && box[j].s.eType == ET_MOVER);
                CHECK(box[j].s.pos.trTime == desk->s.pos.trTime);
                BG_EvaluateTrajectory(&box[j].s.pos, now, at);
                CHECK(Distance(at, box[j].r.currentOrigin) < 0.001f);
                CHECK(fabsf(at[2] + (box[j].s.solid >> 16) - 32 - desk->r.currentOrigin[2] - 40) < 0.001f);
            }
        }
    }
    desk->classname = "misc_model_breakable";
    doorRider = qfalse;
    level.time = oldTime;
    VectorClear(client.ps.origin);
    desk->s.eType = ET_GENERAL;
    G_SetOrigin(desk, vec3_origin);
    Lmd_UpdateModelPrediction();
    CHECK(box->s.eType == ET_GENERAL && box->s.pos.trType == TR_STATIONARY);
    client.ps.origin[0] = 24 + 256;
    Lmd_UpdateModelPrediction();
    CHECK(!box[0].r.linked && !box[3].r.linked);
    CHECK(desk->s.solid == (24 | (1 << 8) | (72 << 16)));
    client.ps.origin[0] = 24 + 255;
    Lmd_UpdateModelPrediction();
    CHECK(level.num_entities == MAX_CLIENTS + 5 && box[0].r.linked && box[3].r.linked);
    desk->inuse = qfalse;
    Lmd_UpdateModelPrediction();
    CHECK(!box[0].r.linked && !box[3].r.linked);
    // Seventeen four-tile desks fit sixteen complete sets. The last
    // desk retains stock prediction until another set is released.
    client.ps.origin[0] = 0;
    desk->inuse = qtrue;
    desk->s.solid = desk->Lmd.savedSolid;
    desk->Lmd.savedSolid = 0;
    level.num_entities = MAX_CLIENTS + 17;
    for (int i = 1; i < 17; i++) {
        desk[i] = *desk;
        desk[i].s.number = MAX_CLIENTS + i;
        desk[i].r.currentOrigin[0] = i * 10;
    }
    Lmd_UpdateModelPrediction();
    CHECK(level.num_entities == MAX_CLIENTS + 17 + 64);
    CHECK(!desk[15].s.solid && desk[16].s.solid);
    desk->inuse = qfalse;
    Lmd_UpdateModelPrediction();
    CHECK(!desk[16].s.solid && level.num_entities == MAX_CLIENTS + 17 + 64);
    memset(g_entities, 0, sizeof(gentity_t) * level.num_entities);
    level.num_entities = level.maxclients = 0;
}

static int terminalHits[3];
static void TestOutput(gentity_t *self,gentity_t *other,gentity_t *player){
    terminalHits[self->s.number-44]++;
}
void lmd_terminal_use(gentity_t*,gentity_t*,gentity_t*);
void lmd_terminal_interact(gentity_t*,gentity_t*);
static void TestTerminal(gentity_t *p){
    level.num_entities=47;
    level.time+=2000;
    p->health=100;
    p->client->sess.sessionTeam=TEAM_FREE;
    p->client->ps.groundEntityNum=ENTITYNUM_WORLD;
    p->flags&=~FL_GODMODE;
    gentity_t *t=&g_entities[43];
    memset(t,0,sizeof(*t)*4);
    t->s.number=43;t->inuse=qtrue;t->classname="lmd_terminal";
    t->use=lmd_terminal_use;t->count=6;t->message="Welcome";
    t->Lmd.customIndex=2;
    for(int i=0;i<6;i++)t->GenericStrings[i]="Inspect";
    char *names[]={"opened","six","global"};
    t->GenericStrings[7]=names[0];t->target6=names[1];t->GenericStrings[8]=names[2];
    for(int i=0;i<3;i++){
        gentity_t *o=&g_entities[44+i];
        o->classname="target_print";o->targetname=names[i];o->use=TestOutput;
        o->s.number=44+i;o->inuse=qtrue;
    }
    panelLog[0]=0;
    memset(commandArgs,0,sizeof(commandArgs));
    lmd_terminal_use(t,p,p);
    CHECK(!strstr(panelLog,"jof_dialogue") && terminalHits[0]==1);
    commandArgs[1]="6";
    lmd_terminal_interact(t,p);
    CHECK(terminalHits[1]==1 && terminalHits[2]==1);
    terminalInfo="\\lmdDlg\\1";
    level.time+=2000;
    lmd_terminal_use(t,p,p);
    CHECK(strstr(panelLog,"jof_dialogue begin ") && terminalHits[0]==2);
    char serial[24];
    CHECK(sscanf(strstr(panelLog,"jof_dialogue begin "),"jof_dialogue begin %23s",serial)==1);
    CHECK(strstr(panelLog," 5 496e7370656374") && strstr(panelLog,"jof_dialogue show "));
    commandArgs[0]="dialogueresponse";commandArgs[1]="0";commandArgs[2]="5";
    Lmd_TerminalResponse(p);
    commandArgs[1]=serial;commandArgs[2]="6";Lmd_TerminalResponse(p);
    CHECK(terminalHits[1]==1 && terminalHits[2]==1);
    commandArgs[2]="5";Lmd_TerminalResponse(p);Lmd_TerminalResponse(p);
    CHECK(terminalHits[1]==2 && terminalHits[2]==2);
    t->spawnflags=4;
    level.time+=2000;panelLog[0]=0;
    lmd_terminal_use(t,p,p);
    CHECK(Lmd_TerminalFrame(p) && (p->flags&FL_GODMODE));
    CHECK(sscanf(panelLog,"jof_dialogue begin %23s",serial)==1);
    commandArgs[2]="-1";Lmd_TerminalResponse(p);
    CHECK(!p->client->Lmd.lmdMenu.entityNum && !(p->flags&FL_GODMODE) && terminalHits[2]==2);
    level.time+=2000;
    lmd_terminal_use(t,p,p);
    CHECK(Lmd_TerminalFrame(p));
    level.time+=90001;
    CHECK(!Lmd_TerminalFrame(p) && !(p->flags&FL_GODMODE));
}

void Use_Target_Weapons(gentity_t *ent,gentity_t *other,gentity_t *activator);
void ClientSpawn_ResetClient(gentity_t *ent,int index);
static void testQuestRescue(gentity_t *body,gclient_t *clients){
    static gentity_t target;
    gclient_t *prev=level.clients,*cl=body->client;
    level.clients=clients;
    target.target2="blaster17";
    Use_Target_Weapons(&target,NULL,body);
    CHECK(cl->Lmd.targetWeaponsUsed && cl->ps.weapon==WP_BLASTER);
    target.target2="push4.pull0";
    target.modelScale[0]=1.5f;
    Use_Target_Fp(&target,NULL,body);
    cl->ps.stats[STAT_WEAPONS]|=1<<WP_SABER;
    cl->Lmd.lockSaber=qtrue;
    cl->Lmd.canPickUpWeapons=1<<WP_BLASTER;
    cl->ps.weapon=WP_SABER;
    cl->ps.fd.saberAnimLevel=SS_MEDIUM;
    cl->ps.fd.forcePowerSelected=FP_PUSH;
    Q_strncpyz(cl->sess.saberType[0],"single_2",sizeof(cl->sess.saberType[0]));
    Q_strncpyz(cl->sess.saberType[1],"none",sizeof(cl->sess.saberType[1]));
    Rescue_Death(body,MOD_BLASTER);
    cl->ps.weapon=WP_NONE;
    cl->ps.stats[STAT_WEAPONS]=0;
    rescueLoadout_t saved=Rescue_TakeLoadout(body);
    CHECK(saved.weapons && saved.powers && !Rescue_Pending(1));
    ClientSpawn_ResetClient(body,1);
    memset(&cl->ps.fd,0,sizeof(cl->ps.fd));
    cl->ps.stats[STAT_HEALTH]=30;
    cl->ps.stats[STAT_WEAPONS]=1<<WP_ROCKET_LAUNCHER;
    Rescue_ApplyLoadout(body,&saved);
    CHECK(cl->ps.stats[STAT_WEAPONS]==((1<<WP_BLASTER)|(1<<WP_SABER)));
    CHECK(cl->ps.ammo[weaponData[WP_BLASTER].ammoIndex]==17);
    CHECK(cl->ps.weapon==WP_SABER && body->s.weapon==WP_SABER && cl->ps.fd.saberAnimLevel==SS_MEDIUM);
    CHECK(cl->Lmd.lockSaber && cl->Lmd.canPickUpWeapons==(1<<WP_BLASTER));
    CHECK(!strcmp(cl->sess.saberType[0],"single_2") && !strcmp(cl->sess.saberType[1],"none"));
    CHECK(cl->Lmd.targetFpUsed && cl->Lmd.customForceRegenSpeedMultiplier==1.5f);
    CHECK(cl->ps.fd.forcePowerLevel[FP_PUSH]==4 && !cl->ps.fd.forcePowerLevel[FP_PULL]);
    CHECK(cl->ps.fd.forcePowersKnown==(1<<FP_PUSH) && cl->ps.fd.forcePowerSelected==FP_PUSH);
    CHECK(cl->ps.stats[STAT_HEALTH]==30 && !cl->ps.stats[STAT_ARMOR]);
    CHECK(!Rescue_TakeLoadout(body).weapons);
    Rescue_Death(body,MOD_BLASTER);
    Rescue_Clear(1);
    CHECK(!Rescue_TakeLoadout(body).powers);
    Rescue_Death(body,MOD_BLASTER);
    cl->sess.sessionTeam=TEAM_RED;
    CHECK(!Rescue_TakeLoadout(body).weapons);
    memset(cl,0,sizeof(*cl));
    cl->pers.connected=CON_CONNECTED;
    cl->bodyGrabIndex=ENTITYNUM_NONE;
    level.clients=prev;
}

extern forceTelepathy_t Force_Telepathy_Levels[5];
qboolean Force_Telepathy_Start(gentity_t *self,const void *data);
static void testMind(void){
    static gclient_t cl[3];
    static gNPC_t ai;
    int oldMax=level.maxclients,oldNum=level.num_entities,oldTime=level.time;
    level.maxclients=2;level.num_entities=MAX_CLIENTS+1;level.time=9000;
    gentity_t *p=g_entities,*n=&p[MAX_CLIENTS];
    memset(p,0,sizeof(*p)*level.num_entities);
    for(int i=0;i<3;i++){
        gentity_t *e=i==2?n:&p[i];
        e->client=&cl[i];e->s.number=e-p;e->inuse=qtrue;e->health=100;
        cl[i].pers.connected=CON_CONNECTED;
        cl[i].ps.stats[STAT_HEALTH]=100;
        cl[i].ps.fd.forcePowerLevel[FP_TELEPATHY]=3;
        cl[i].ps.fd.forcePower=100;
        cl[i].ps.weapon=WP_SABER;
    }
    n->s.eType=ET_NPC;n->NPC=&ai;
    cl[2].playerTeam=NPCTEAM_ENEMY;
    cl[2].NPC_class=CLASS_STORMTROOPER;
    n->s.weapon=cl[2].ps.weapon=WP_BLASTER;
    cl[2].ps.origin[0]=100;cl[2].ps.viewheight=22;
    ai.scriptFlags=SCF_NO_MIND_TRICK;
    CHECK(!Mind_Take(p,n,15000));
    ai.scriptFlags=0;
    cl[0].ps.fd.forcePowerLevel[FP_TELEPATHY]=2;
    CHECK(!Mind_Take(p,n,15000));
    cl[0].ps.fd.forcePowerLevel[FP_TELEPATHY]=3;
    mindHit=MAX_CLIENTS;
    CHECK(Force_Telepathy_Start(p,&Force_Telepathy_Levels[2]));
    mindHit=0;
    CHECK(Mind_Driving(0) && !Mind_Take(p+1,n,15000));
    CHECK(cl[0].ps.fd.forcePower==80 && !ai.charmedTime);
    cl[0].ps.fd.forcePowersActive|=1<<FP_TELEPATHY;
    usercmd_t drive, *cmd=&cl[0].pers.cmd;
    cmd->angles[YAW]=ANGLE2SHORT(45);cmd->forwardmove=127;
    cmd->buttons=BUTTON_ATTACK|BUTTON_FORCEPOWER;
    Cine_Input(p);
    CHECK(!cmd->buttons && !cmd->forwardmove);
    CHECK(Mind_NPCCommand(n,&drive));
    CHECK(drive.forwardmove==127 && drive.buttons==BUTTON_ATTACK && drive.weapon==WP_BLASTER);
    CHECK(drive.angles[YAW]==ANGLE2SHORT(45));
    Cine_EndSimulation(qtrue);
    CHECK(fabs(cl[0].ps.origin[0]-(100-88*.70710678))<.1 && fabs(cl[0].ps.origin[2]-38)<.1);
    CHECK(!(n->r.svFlags&SVF_NOTSINGLECLIENT) && n->nextthink==level.time+1);
    Cine_BeginSimulation();
    rescueWall=qtrue;
    Cine_EndSimulation(qtrue);
    rescueWall=qfalse;
    CHECK(cl[0].ps.origin[0]==100 && cl[0].ps.origin[2]==22);
    Cine_BeginSimulation();
    level.time+=300;
    CHECK(Mind_NPCCommand(n,&drive) && !drive.buttons && !drive.forwardmove);
    cmd->buttons=BUTTON_USE;Cine_Input(p);
    CHECK(!Mind_Driving(0) && !(n->r.svFlags&SVF_NOTSINGLECLIENT) && !Mind_NPCCommand(n,&drive));
    CHECK(cl[0].ps.origin[0]==0 && cl[0].ps.weapon==WP_SABER);
    cl[2].NPC_class=CLASS_KYLE;
    cl[2].playerTeam=NPCTEAM_PLAYER;
    cl[2].ps.weapon=n->s.weapon=WP_SABER;
    cl[2].ps.saberHolstered=2;
    mindHit=MAX_CLIENTS;
    CHECK(Force_Telepathy_Start(p,&Force_Telepathy_Levels[2]));
    mindHit=0;
    CHECK(Mind_Driving(0) && Mind_Owner(MAX_CLIENTS)==0);
    cl[0].ps.fd.forcePowersActive|=1<<FP_TELEPATHY;
    cmd->buttons=BUTTON_ATTACK;cmd->rightmove=127;Cine_Input(p);
    CHECK(Mind_NPCCommand(n,&drive) && drive.weapon==WP_SABER && drive.rightmove==127);
    CHECK(drive.buttons==BUTTON_ATTACK);
    Cine_Stop(0);
    CHECK(Mind_Owner(MAX_CLIENTS)==-1);
    // Returning to AI should leave the next level.time - 50 command usable.
    CHECK(cl[2].ps.commandTime<level.time-FRAMETIME/2);
    for(int repeat=0;repeat<3;repeat++){
        level.time+=500;
        cl[2].ps.commandTime=level.time+5000; // AI fallback advanced beyond the server
        cl[0].ps.fd.forcePower=100;
        mindHit=MAX_CLIENTS;
        CHECK(Force_Telepathy_Start(p,&Force_Telepathy_Levels[2]));
        mindHit=0;
        cl[0].ps.fd.forcePowersActive|=1<<FP_TELEPATHY;
        level.time+=25;
        cmd->buttons=0;cmd->forwardmove=127;Cine_Input(p);
        CHECK(Mind_NPCCommand(n,&drive) && drive.forwardmove==127);
        CHECK(drive.serverTime-cl[2].ps.commandTime==25);
        cl[2].ps.commandTime=drive.serverTime;
        cmd->buttons=BUTTON_USE;Cine_Input(p);
        CHECK(!Mind_Driving(0) && cl[2].ps.commandTime<level.time-FRAMETIME/2);
    }
    for(int j=0;j<4;j++){
        CHECK(Mind_Take(p,n,15000));
        cl[0].ps.fd.forcePowersActive|=1<<FP_TELEPATHY;
        if(!j)level.time+=15000;
        if(j==1)cl[0].ps.damageEvent++;
        if(j==2)Mind_FreeNPC(n->s.number);
        if(j==3)n->health=0;
        Cine_EndSimulation(qtrue);
        CHECK(!Mind_Driving(0) && !(n->r.svFlags&SVF_NOTSINGLECLIENT));
        Cine_BeginSimulation();
    }
    memset(p,0,sizeof(*p)*level.num_entities);
    level.maxclients=oldMax;level.num_entities=oldNum;level.time=oldTime;
}

static void testCinematic(void){
    static gclient_t cl[2];
    int oldMax=level.maxclients, oldNum=level.num_entities, oldTime=level.time;
    level.maxclients=2;level.num_entities=MAX_CLIENTS+3;level.time=1000;
    gentity_t *p=g_entities,*a=p+MAX_CLIENTS,*b=a+1,*focus=b+1;
    memset(p,0,sizeof(*p)*level.num_entities);
    for(int i=0;i<level.num_entities;i++)p[i].s.number=i;
    for(int i=0;i<2;i++){
        p[i].client=&cl[i];p[i].inuse=qtrue;p[i].health=100;
        cl[i].pers.connected=CON_CONNECTED;
        cl[i].ps.weapon=WP_SABER;
        cl[i].ps.stats[STAT_WEAPONS]=1<<WP_SABER;
        cl[i].ps.origin[0]=77+i;cl[i].ps.viewangles[1]=15;
    }
    a->inuse=b->inuse=focus->inuse=qtrue;
    a->targetname="start";a->target=b->targetname="end";
    a->wait=b->wait=1; a->s.angles[1]=350;b->s.angles[1]=10;
    VectorSet(a->s.origin,100,10,5);VectorSet(b->s.origin,300,10,5);
    SP_lmd_camera(a);SP_lmd_camera(b);
    a->use(a,NULL,p); a->use(a,NULL,p+1);
    level.time=1500;Cine_EndSimulation(qtrue);
    CHECK((cl[0].ps.pm_flags&PMF_FOLLOW) && cl[0].ps.origin[0]==200 && cl[1].ps.origin[0]==200);
    CHECK(fabs(AngleNormalize180(cl[0].ps.viewangles[1]))<0.1);
    CHECK(cl[0].ps.pm_type==PM_SPECTATOR && (cl[0].ps.eFlags&EF_NODRAW));
    CHECK(!(p->s.eFlags&EF_NODRAW) && cl[0].sess.sessionTeam==TEAM_FREE);
    playerState_t projected=cl[0].ps;
    entityState_t predicted={0};
    BG_PlayerStateToEntityState(&projected,&predicted,qfalse);
    CHECK(predicted.eType==ET_INVISIBLE && (predicted.eFlags&EF_NODRAW));
    Cine_BeginSimulation();
    CHECK(cl[0].ps.origin[0]==77 && cl[0].ps.weapon==WP_SABER && cl[0].ps.viewangles[1]==15);
    CHECK(cl[0].ps.pm_type==PM_NORMAL && !(cl[0].ps.eFlags&EF_NODRAW));
    usercmd_t *cmd=&cl[0].pers.cmd;
    cmd->buttons=BUTTON_ATTACK|BUTTON_USE;cmd->forwardmove=127;cmd->angles[1]=14000;
    Cine_Input(p);
    CHECK(!cmd->buttons && !cmd->forwardmove && cmd->angles[1]+cl[0].ps.delta_angles[1]==ANGLE2SHORT(15));
    Cine_EndSimulation(qfalse);
    CHECK(cl[0].ps.pm_flags&PMF_FOLLOW);
    Cine_BeginSimulation();Cine_Input(p);cmd->buttons=BUTTON_USE;Cine_Input(p);
    Cine_EndSimulation(qfalse);
    CHECK(!(cl[0].ps.pm_flags&PMF_FOLLOW) && cl[0].ps.origin[0]==77 && cl[1].ps.origin[0]==200);
    CHECK(cl[0].ps.pm_type==PM_NORMAL && !(cl[0].ps.eFlags&EF_NODRAW));
    CHECK(cl[1].ps.pm_type==PM_SPECTATOR && (cl[1].ps.eFlags&EF_NODRAW));
    Cine_BeginSimulation();level.time=3000;Cine_EndSimulation(qtrue);
    CHECK(!(cl[1].ps.pm_flags&PMF_FOLLOW) && cl[1].ps.origin[0]==78);
    Cine_BeginSimulation();
    a->spawnflags=1;a->target2=focus->targetname="eye";
    VectorSet(focus->r.currentOrigin,100,100,5);
    a->use(a,NULL,p);level.time+=500;Cine_EndSimulation(qtrue);
    CHECK(cl[0].ps.origin[0]==100 && fabs(cl[0].ps.viewangles[1]-90)<.1);
    Cine_BeginSimulation();VectorSet(focus->r.currentOrigin,200,10,5);
    Cine_EndSimulation(qtrue);CHECK(fabs(cl[0].ps.viewangles[1])<.1);
    Cine_BeginSimulation();level.time+=500;Cine_EndSimulation(qtrue);
    CHECK(cl[0].ps.origin[0]==300);
    Cine_BeginSimulation();cl[0].ps.damageEvent++;Cine_EndSimulation(qtrue);
    CHECK(!(cl[0].ps.pm_flags&PMF_FOLLOW));
    Cine_BeginSimulation();b->target="start";a->use(a,NULL,p);Cine_EndSimulation(qtrue);
    CHECK(!(cl[0].ps.pm_flags&PMF_FOLLOW));
    Cine_BeginSimulation();b->target=NULL;a->use(a,NULL,p);Cine_Stop(0);Cine_EndSimulation(qtrue);
    CHECK(!(cl[0].ps.pm_flags&PMF_FOLLOW));
    memset(p,0,sizeof(*p)*level.num_entities);
    level.maxclients=oldMax;level.num_entities=oldNum;level.time=oldTime;
}

static void testRescue(void) {
    extern vmCvar_t lmd_rescue,lmd_rescueTime,lmd_reviveTime;
    static gclient_t cl[3];
    gentity_t *med=&g_entities[0],*body=&g_entities[1],*other=&g_entities[2];
    int oldGame=g_gametype.integer,oldMax=level.maxclients;
    g_gametype.integer=GT_FFA;
    level.maxclients=3;
    level.time=1000;
    for(int i=0;i<3;i++){
        g_entities[i].client=&cl[i];
        g_entities[i].inuse=qtrue;
        g_entities[i].s.number=i;
        g_entities[i].health=100;
        cl[i].pers.connected=CON_CONNECTED;
        cl[i].bodyGrabIndex=ENTITYNUM_NONE;
    }
    body->health=0;
    VectorSet(cl[1].ps.origin,55,0,0);
    usercmd_t cmd={0};
    lmd_rescue.integer=1;
    testQuestRescue(body,cl);
    VectorSet(cl[1].ps.origin,55,0,0);
    Rescue_Death(body,MOD_BLASTER);
    cmd.buttons=BUTTON_USE;Rescue_Input(med,&cmd);
    CHECK(!Rescue_Busy(0) && (cmd.buttons&BUTTON_USE));
    cmd.buttons=0;Rescue_Input(med,&cmd);
    cmd.buttons=BUTTON_USE;Rescue_Input(body,&cmd);
    CHECK(!cmd.buttons);
    rescueWall=qtrue;
    cmd.buttons=BUTTON_USE;Rescue_Input(med,&cmd);
    CHECK(!Rescue_Busy(0));
    rescueWall=qfalse;
    cmd.buttons=0;Rescue_Input(med,&cmd);
    cmd.buttons=BUTTON_USE;Rescue_Input(med,&cmd);
    CHECK(Rescue_Busy(0) && !cmd.buttons);
    cmd.buttons=BUTTON_USE;Rescue_Input(other,&cmd);
    CHECK(!Rescue_Busy(2));
    Rescue_Hurt(med);
    CHECK(!Rescue_Busy(0));
    cmd.buttons=0;Rescue_Input(med,&cmd);
    cmd.buttons=BUTTON_USE;Rescue_Input(med,&cmd);
    level.time+=80;
    cmd.buttons=0;Rescue_Input(med,&cmd);
    CHECK(!Rescue_Busy(0));
    cmd.buttons=BUTTON_USE;cmd.forwardmove=-127;Rescue_Input(med,&cmd);
    CHECK(Rescue_Busy(0) && cl[0].ps.forceHandExtend==HANDEXTEND_DRAGGING);
    cmd.forwardmove=0;cmd.buttons=BUTTON_USE;Rescue_Input(med,&cmd);
    CHECK(Rescue_Busy(0) && cl[0].ps.forceHandExtend==HANDEXTEND_NONE);
    cmd.rightmove=127;cmd.buttons=BUTTON_USE|BUTTON_ATTACK;Rescue_Input(med,&cmd);
    CHECK(Rescue_Busy(0) && !(cmd.buttons&BUTTON_ATTACK));
    CHECK(cl[0].ps.forceHandExtend==HANDEXTEND_DRAGGING);
    cmd.rightmove=0;
    Rescue_Clear(1);
    CHECK(!Rescue_Busy(0));
    g_gametype.integer=GT_TEAM;
    cl[0].sess.sessionTeam=TEAM_BLUE;cl[1].sess.sessionTeam=TEAM_RED;
    cl[0].ps.forceHandExtend=HANDEXTEND_NONE;
    Rescue_Death(body,MOD_BLASTER);
    cmd.buttons=BUTTON_USE;Rescue_Input(med,&cmd);
    CHECK(!Rescue_Busy(0));
    cl[0].sess.sessionTeam=TEAM_RED;
    cmd.buttons=0;Rescue_Input(med,&cmd);
    cmd.buttons=BUTTON_USE;Rescue_Input(med,&cmd);
    CHECK(Rescue_Busy(0));
    Rescue_Clear(0);
    CHECK(!Rescue_Busy(0));
    level.time+=61000;
    cmd.buttons=BUTTON_USE;Rescue_Input(med,&cmd);
    CHECK(!Rescue_Busy(0));
    for(int i=0;i<3;i++)Rescue_Clear(i);
    // Downed runners cannot finish, and a normal respawn/timeout cancels.
    g_gametype.integer=GT_FFA;
    HiRuns_TimerStart(body,"SoloRescue",1);
    Rescue_Death(body,MOD_BLASTER);
    HiRuns_PlayerDied(body);
    CHECK(Rescue_Pending(1) && cl[1].Lmd.hiRuns.running);
    level.time+=500;
    HiRuns_TimerStop(body,"SoloRescue");
    CHECK(cl[1].Lmd.hiRuns.running && !cl[1].Lmd.hiRuns.pendingStop);
    Rescue_Clear(1);
    CHECK(!cl[1].Lmd.hiRuns.runIndex);
    HiRuns_TimerStart(body,"SoloRescue",1);
    Rescue_Death(body,MOD_SUICIDE);
    HiRuns_PlayerDied(body);
    CHECK(!Rescue_Pending(1) && !cl[1].Lmd.hiRuns.running);

    // A finish mark made before death cannot score while awaiting rescue.
    HiRuns_TimerStart(med,"DuoRescue",2);
    HiRuns_TimerStart(body,"DuoRescue",2);
    level.time+=500;
    HiRuns_TimerStop(body,"DuoRescue");
    Rescue_Death(body,MOD_BLASTER);
    HiRuns_PlayerDied(body);
    HiRuns_TimerStop(med,"DuoRescue");
    CHECK(cl[0].Lmd.hiRuns.pendingStop && cl[1].Lmd.hiRuns.pendingStop);
    Rescue_Clear(1);
    CHECK(!cl[0].Lmd.hiRuns.running && !cl[1].Lmd.hiRuns.running);
    HiRuns_TimerStart(body,"DuoRescue",2);
    Rescue_Death(body,MOD_BLASTER);
    HiRuns_PlayerDied(body);
    CHECK(!cl[1].Lmd.hiRuns.pendingStart);
    Rescue_Clear(1);

    // Drag across simulated ground. A missed floor trace must not cancel aid.
    // Reject standing clearance at the chosen deadline to exercise completion.
    memset(commandArgs,0,sizeof(commandArgs));
    commandArgs[1]="hello";commandArgs[2]="1";commandArgs[3]="panel1";
    commandArgs[4]="dlg1";commandArgs[5]="res1";commandArgs[6]="res2";commandArgs[7]="res3";
    commandArgs[8]="res4";
    lmd_rescueTime.value=7.5f;
    lmd_reviveTime.value=2.5f;
    Cmd_Achievements(med,0);Cmd_Achievements(body,0);
    cl[0].ps.forceHandExtend=HANDEXTEND_NONE;
    cl[0].ps.groundEntityNum=ENTITYNUM_WORLD;
    cl[1].ps.pm_type=PM_DEAD;
    VectorSet(cl[1].ps.origin,40,0,0);
    g_forcerespawn.integer=0;
    cmd.buttons=0;Rescue_Input(med,&cmd);
    Rescue_Death(body,MOD_BLASTER);
    panelLog[0]=0;
    Rescue_Frame();
    CHECK(strstr(panelLog,"lmdpanel rescue 1 -1 ")!=NULL);
    CHECK(strstr(panelLog," hold 0 7500 0")!=NULL);
    lmd_rescueTime.value=1; // Existing death keeps its original window.
    cmd.buttons=BUTTON_USE;Rescue_Input(med,&cmd);
    CHECK(!Rescue_Busy(0));
    cmd.buttons=BUTTON_USE;Rescue_Input(body,&cmd);
    level.time+=100;
    rescueFloor=qtrue;
    animation_t *previous=bgAllAnims[0].anims;
    bgAllAnims[0].anims=bgHumanoidAnimations;
    int started=level.time;
    for(int tick=0;tick<=100;tick++){
        level.time=started+tick*25;
        level.previousTime=level.time-25;
        rescueSnag=tick==16;
        cmd.buttons=BUTTON_USE;cmd.forwardmove=tick>=40 && tick<55?0:-127;
        if(cmd.forwardmove)cl[0].ps.origin[0]-=3;
        Rescue_Input(med,&cmd);
        panelLog[0]=0;
        Rescue_Frame();
        if(tick==0){
            CHECK(strstr(panelLog,"lmdpanel rescue 7 1 ")!=NULL);
            CHECK(strstr(panelLog,"lmdpanel rescue 8 0 ")!=NULL);
            CHECK(strstr(panelLog," hold -1 7500 2500")!=NULL);
            CHECK(strstr(panelLog," hold 0 7500 2500")!=NULL);
            lmd_reviveTime.value=1; // Existing hold keeps its original duration.
        }
        CHECK(!!Rescue_Busy(0)==(tick<100));
    }
    CHECK(cl[1].ps.origin[0]<-180);
    rescueFloor=qfalse;
    bgAllAnims[0].anims=previous;
    CHECK(Rescue_Pending(1) && body->health<=0);
    Rescue_Clear(0);Rescue_Clear(1);
    Rescue_Death(body,MOD_BLASTER);
    level.time+=999;Rescue_Frame();CHECK(Rescue_Pending(1));
    level.time++;Rescue_Frame();CHECK(!Rescue_Pending(1));
    // Start with just 200ms left. Drag beyond the original deadline and
    // interrupt between frames. Only the unused 200ms should remain.
    lmd_rescueTime.value=0;
    lmd_reviveTime.value=0;
    Rescue_Clear(0);
    cl[0].ps.forceHandExtend=HANDEXTEND_NONE;
    VectorClear(cl[0].ps.origin);
    VectorSet(cl[1].ps.origin,40,0,0);
    Rescue_Death(body,MOD_BLASTER);
    level.time+=59800;
    cmd.buttons=BUTTON_USE;Rescue_Input(body,&cmd);
    for(int tick=0;tick<=15;tick++){
        cmd.buttons=BUTTON_USE;cmd.forwardmove=-127;
        Rescue_Input(med,&cmd);
        panelLog[0]=0;
        Rescue_Frame();
        CHECK(Rescue_Busy(0) && Rescue_Pending(1));
        if(!tick)CHECK(strstr(panelLog," hold 0 60000 8000")!=NULL);
        level.time+=tick==15?400:500;
    }
    cmd.buttons=0;Rescue_Input(med,&cmd);
    CHECK(!Rescue_Busy(0));
    level.time+=199;Rescue_Frame();CHECK(Rescue_Pending(1));
    level.time++;Rescue_Frame();CHECK(!Rescue_Pending(1));
    cl[0].ps.forceHandExtend=HANDEXTEND_NONE;
    g_forcerespawn.integer=2;
    cl[1].respawnTime=level.time+500;
    Rescue_Death(body,MOD_BLASTER);
    level.time+=100;panelLog[0]=0;Rescue_Frame();
    CHECK(strstr(panelLog," 2500 0\n")!=NULL);
    cmd.buttons=BUTTON_USE;Rescue_Input(body,&cmd);
    for(int tick=0;tick<6;tick++){
        cmd.buttons=BUTTON_USE;Rescue_Input(med,&cmd);
        Rescue_Frame();CHECK(Rescue_Busy(0));
        level.time+=400;
    }
    Rescue_Frame();CHECK(!Rescue_Pending(1) && !Rescue_Busy(0));
    g_forcerespawn.integer=0;
    Rescue_Clear(1);
    memset(g_entities,0,sizeof(*g_entities)*3);
    lmd_rescue.integer=0;g_gametype.integer=oldGame;level.time=0;level.maxclients=oldMax;
}

static int stationFired[MAX_CLIENTS];
static void stationHit(gentity_t *self,gentity_t *other,gentity_t *activator) {
    stationFired[activator->s.number]++;
}
static void testStationTargets(void) {
    extern void target_modify_use(gentity_t *,gentity_t *,gentity_t *);
    extern void target_kill_use(gentity_t *,gentity_t *,gentity_t *);
    extern void lmd_flagplayer_use(gentity_t *,gentity_t *,gentity_t *);
    static gentity_t action;
    static gclient_t client;
    gentity_t *runtime=&g_entities[MAX_CLIENTS];
    level.num_entities=MAX_CLIENTS+1;
    runtime->s.number=MAX_CLIENTS;
    runtime->inuse=qtrue;
    runtime->targetname="q_start";
    action.inuse=qtrue;
    action.target="q_start";
    action.target2="lmyureset";
    action.target3="1";
    target_modify_use(&action,NULL,NULL);
    CHECK(runtime->inuse && runtime->targetname && !runtime->Lmd.spawnData);
    action.count=4;
    lmd_flagplayer_use(&action,NULL,NULL);
    target_kill_use(&action,NULL,NULL);
    runtime->client=&client;
    runtime->inuse=qfalse;
    lmd_flagplayer_use(&action,NULL,runtime);
    CHECK(!client.Lmd.playerFlags);
    runtime->inuse=qtrue;
    lmd_flagplayer_use(&action,NULL,runtime);
    CHECK(client.Lmd.playerFlags==4);
    memset(runtime,0,sizeof(*runtime));
    level.num_entities=0;
}

static void testStationDrops(void) {
    extern void lmd_drop_use(gentity_t *,gentity_t *,gentity_t *);
    extern void SP_target_cleardrops(gentity_t *);
    extern void target_counter_use(gentity_t *,gentity_t *,gentity_t *);
    static gentity_t spawner,reset,gate;
    level.time=5000;
    level.num_entities=MAX_CLIENTS+3;
    gentity_t *cells=&g_entities[MAX_CLIENTS];
    for(int i=0;i<3;i++){
        cells[i].s.number=MAX_CLIENTS+i;
        cells[i].classname="lmd_drop";
        cells[i].targetname="q_comp";
        cells[i].target=i==2?"q_pickupsah3":"q_pickupsah";
        cells[i].delay=-1000;
        cells[i].inuse=qtrue;
        cells[i].use=lmd_drop_use;
    }
    reset.inuse=qtrue;
    reset.target="Q_COMP";
    SP_target_cleardrops(&reset);
    spawner.targetname="other_quest";
    lmd_drop_use(&spawner,NULL,NULL);
    gentity_t *unrelated=&cells[3];
    CHECK(unrelated->inuse);
    for(int run=0;run<3;run++){
        gate.inuse=qtrue;gate.count=1;gate.target="q_comp";
        target_counter_use(&gate,NULL,NULL);
        target_counter_use(&gate,NULL,NULL);
        int live=0,ambush=0;
        for(int i=MAX_CLIENTS+4;i<level.num_entities;i++){
            gentity_t *drop=&g_entities[i];
            if(!drop->inuse)continue;
            live++;
            CHECK(drop->target && !strcmp(drop->classname,"lmd_drop_object"));
            if(!strcmp(drop->target,"q_pickupsah3"))ambush++;
        }
        CHECK(live==3 && ambush==1);
        reset.use(&reset,NULL,NULL);
        reset.use(&reset,NULL,NULL);
        CHECK(unrelated->inuse && cells[0].inuse && cells[1].inuse && cells[2].inuse);
        for(int i=MAX_CLIENTS+4;i<level.num_entities;i++)CHECK(!g_entities[i].inuse);
        level.time+=2000;
    }
    G_FreeEntity(unrelated);
    memset(cells,0,sizeof(*cells)*(level.num_entities-MAX_CLIENTS));
    level.num_entities=level.time=0;
}

static void testStationDelay(void) {
    extern void Use_Target_Delay(gentity_t *,gentity_t *,gentity_t *);
    static gclient_t clients[2];
    static gentity_t delay;
    int slots[]={0,MAX_CLIENTS-1};
    level.time=100;
    level.num_entities=MAX_CLIENTS+1;
    gentity_t *dest=&g_entities[MAX_CLIENTS];
    dest->inuse=qtrue;dest->targetname="q_conn_fire";dest->classname="target_relay";dest->use=stationHit;
    delay.inuse=qtrue;delay.spawnflags=2;delay.wait=2;delay.target="q_conn_fire";
    delay.classname="target_delay";
    for(int i=0;i<2;i++){
        gentity_t *p=&g_entities[slots[i]];
        p->s.number=slots[i];p->inuse=qtrue;p->client=&clients[i];
        p->client->pers.connected=CON_CONNECTED;
        Use_Target_Delay(&delay,NULL,p);
        level.time+=100;
    }
    CHECK(!delay.health && !delay.locationDamage[HL_MAX-1]);
    CHECK(delay.nextthink==2100);
    level.time=2100;delay.nextthink=0;delay.think(&delay);
    CHECK(stationFired[0]==1 && !stationFired[MAX_CLIENTS-1] && delay.nextthink==2200);
    level.time=2200;delay.nextthink=0;delay.think(&delay);
    CHECK(stationFired[MAX_CLIENTS-1]==1 && !delay.nextthink);
    Use_Target_Delay(&delay,NULL,NULL);
    CHECK(!delay.nextthink);
    for(int i=0;i<2;i++)Use_Target_Delay(&delay,NULL,&g_entities[slots[i]]);
    clients[0].pers.connected=CON_DISCONNECTED;
    clients[1].pers.enterTime=3000;
    level.time=4200;delay.nextthink=0;delay.think(&delay);
    CHECK(stationFired[0]==1 && stationFired[MAX_CLIENTS-1]==1);
    memset(g_entities,0,sizeof(*g_entities)*(MAX_CLIENTS+1));
    level.num_entities=level.time=0;
}

static void testVehicleState(void) {
    extern void G_SetSpeederVehicleFunctions(vehicleInfo_t *);
    extern void SetupGameGhoul2Model(gentity_t *, char *, char *);
    extern void NPC_Spawn_Tjo(gentity_t *);
    static vehicleInfo_t info;
    static Vehicle_t vehicle;
    static bgEntity_t parent, pilot;
    static playerState_t state, rider;
    static gentity_t orphan;
    vec3_t angles={0,0,0};
    G_SetSpeederVehicleFunctions(&info);
    vehicle.m_pVehicleInfo=&info;
    vehicle.m_vOrientation=angles;
    info.ProcessMoveCommands(&vehicle);
    info.ProcessOrientCommands(&vehicle);
    vehicle.m_pParentEntity=&parent;
    info.ProcessMoveCommands(&vehicle);
    info.ProcessOrientCommands(&vehicle);
    parent.playerState=&state;
    vehicle.m_pPilot=&pilot;
    vehicle.m_fTimeModifier=1;
    info.speedMax=100;
    info.turningSpeed=10;
    state.speed=100;
    state.viewangles[YAW]=30;
    info.ProcessOrientCommands(&vehicle);
    CHECK(angles[YAW]>0);
    pilot.playerState=&rider;
    rider.viewangles[YAW]=-30;
    info.ProcessOrientCommands(&vehicle);
    CHECK(angles[YAW]<1);
    vehicle.m_vOrientation=NULL;
    info.ProcessMoveCommands(&vehicle);
    info.ProcessOrientCommands(&vehicle);
    vehicle.m_vOrientation=angles;
    vehicle.m_pVehicleInfo=NULL;
    info.ProcessMoveCommands(&vehicle);
    info.ProcessOrientCommands(&vehicle);
    orphan.s.number=MAX_CLIENTS;
    orphan.ghoul2=&orphan;
    SetupGameGhoul2Model(&orphan,"kyle",NULL);
    CHECK(orphan.ghoul2==&orphan);
    orphan.ghoul2=NULL;
    orphan.alt_fire=qtrue;
    NPC_Spawn_Tjo(&orphan);
    CHECK(!orphan.NPC_type && !orphan.nextthink);
    orphan.NPC_type="";
    NPC_Spawn_Tjo(&orphan);
    CHECK(!orphan.nextthink);
}

extern vmCvar_t g_checkSkin;
qboolean ClientModelChanged(gentity_t *ent, char *userinfo, char *model);

static void testPlayerSkin(void) {
    static gclient_t client;
    static gentity_t player;
    char model[MAX_QPATH];
    int oldCheck = g_checkSkin.integer;
    player.client = &client;
    g_checkSkin.integer = 1;
    ClientModelChanged(&player, "\\model\\lumaya/head_a1|torso_b3|lower_b1", model);
    CHECK(!strcmp(model, "lumaya/head_a1|torso_b3|lower_b1"));
    ClientModelChanged(&player, "\\model\\jedi_custom/head_a|torso_b|lower_c", model);
    CHECK(!strcmp(model, "jedi_custom/head_a|torso_b|lower_c"));
    ClientModelChanged(&player, "\\model\\jedi_hm/head_a1|torso_b1|lower_b1", model);
    CHECK(!strcmp(model, "jedi_hm/head_a1|torso_b1|lower_b1"));
    ClientModelChanged(&player, "\\model\\jedi_hm/head_a1|torso_b1|lower_missing", model);
    CHECK(!strcmp(model, "kyle"));
    ClientModelChanged(&player, "\\model\\jedi_hm/head_a1|torso_b1", model);
    CHECK(!strcmp(model, "kyle"));
    ClientModelChanged(&player, "\\model\\LuKe/head_a1|torso_b1|lower_b1", model);
    CHECK(!strcmp(model, "kyle"));
    ClientModelChanged(&player, "\\model\\lumaya/default", model);
    CHECK(!strcmp(model, "lumaya/default"));
    g_checkSkin.integer = 0;
    ClientModelChanged(&player, "\\model\\luke/head_a1|torso_b1|lower_b1", model);
    CHECK(!strcmp(model, "luke/head_a1|torso_b1|lower_b1"));
    g_checkSkin.integer = oldCheck;
}

int main(void) {
#ifdef _WIN32
    SetUnhandledExceptionFilter(reportException);
#endif
    dllEntry(mockEngine);
    testPlayerSkin();
    testVehicleState();
    testStationDelay();
    testStationTargets();
    testStationDrops();
    testModelGeometry();
    testModelPrediction();
    testModelLessPrediction();
    testPredictionPool();
#ifdef LMD_NEW_FORCEPOWERS
    testForceCastSnapshots();
#endif
    playerState_t meleePlayer = {0};
    entityState_t meleeState = {0};
    meleePlayer.stats[STAT_HEALTH] = 100;
    meleePlayer.stats[STAT_PROFESSION] = PROF_JEDI;
    meleePlayer.weapon = WP_MELEE;
    BG_PlayerStateToEntityState(&meleePlayer, &meleeState, qfalse);
    CHECK(meleeState.eType == ET_PLAYER && meleeState.userInt3 == 0);
    meleePlayer.stats[STAT_WEAPONS] = (1 << WP_MELEE) | (1 << WP_SABER);
    BG_PlayerStateToEntityState(&meleePlayer, &meleeState, qfalse);
    CHECK(meleeState.userInt3 == 1);
    meleePlayer.weapon = WP_SABER;
    BG_PlayerStateToEntityStateExtraPolate(&meleePlayer, &meleeState, 100, qfalse);
    CHECK(meleeState.userInt3 == 0);
    meleePlayer.weapon = WP_MELEE;
    BG_PlayerStateToEntityStateExtraPolate(&meleePlayer, &meleeState, 200, qfalse);
    CHECK(meleeState.userInt3 == 1);
    meleePlayer.stats[STAT_WEAPONS] &= ~(1 << WP_SABER);
    BG_PlayerStateToEntityStateExtraPolate(&meleePlayer, &meleeState, 300, qfalse);
    CHECK(meleeState.userInt3 == 0);
    meleePlayer.stats[STAT_WEAPONS] |= (1 << WP_SABER);
    meleePlayer.stats[STAT_PROFESSION] = PROF_MERC;
    BG_PlayerStateToEntityState(&meleePlayer, &meleeState, qfalse);
    CHECK(meleeState.userInt3 == 0);
    level.time = 1000;
    lmd_accBaseDays.integer = 100000;
    lmd_accMaxDays.integer = 0;
    extern void Accounts_Auths_Register(void);
    Accounts_Auths_Register();
    Accounts_Prof_Register();
    Accounts_Stats_Register();
    Accounts_Inventory_Register();
    {
        extern qboolean Accounts_Inventory_Parse(char *, char *, void *, void *);
        extern void Lmd_Arrays_RemoveAllElements(void **);
        iObjectList_t items = {0};
        char first[] = "\"upcount\" {name,Token,property,questA,max,10,count,1}";
        char second[] = "\"upcount\" {name,Token,property,questB,max,10,count,1}";
        CHECK(Accounts_Inventory_Parse("inventory", first, &items, NULL));
        CHECK(Accounts_Inventory_Parse("inventory", second, &items, NULL));
        CHECK(items.count == 2);
        CHECK(Accounts_Inventory_Parse("inventory", first, &items, NULL));
        CHECK(items.count == 2);
        char desc[128];
        items.objects[0]->describe(items.objects[0], desc, sizeof(desc));
        CHECK(strstr(desc, "^22^3 out of"));
        for (unsigned int i = 0; i < items.count; ++i)
            Inventory_DestroyObject(items.objects[i]);
        Lmd_Arrays_RemoveAllElements((void **)&items.objects);
    }
    Ach_Register();
    Ach_Init();
    Accounts_CustomSkills_Register();

    char legacy[] = "id: 101\nname: Legacy\npassword: example\ncredits: 12345\n"
        "profession: 4\nlevel: 27\nkills: 19\nskill_custom_test: unlocked\n";
    CHECK(parseAccount("legacy", legacy));
    Account_t *acc = Accounts_GetById(101);
    CHECK(acc != NULL);
    CHECK(Characters_Get(~0U) == NULL);
    CHECK(Characters_Get(Characters_Count()) == NULL);
    CHECK(Account_GetNumCharacters(acc) == 1);
    CHECK(Accounts_GetCredits(acc) == 12345);
    CHECK(Accounts_Prof_GetLevel(acc) == 27);
    CHECK(Accounts_Stats_GetKills(acc) == 19);
    CHECK(!strcmp(Accounts_Custom_GetValue(acc, "test"), "unlocked"));
    gclient_t achClient={0};
    gentity_t *tester=&g_entities[0];
    tester->client=&achClient;
    tester->inuse=qtrue;
    achClient.pers.connected=CON_CONNECTED;
    achClient.pers.Lmd.account=acc;
    achClient.pers.Lmd.character=Account_GetActiveCharacter(acc);
    level.maxclients=1;
    Ach_Frame();
    Ach_Event(tester,"run");
    Ach_Event(tester,"run");
    tester->flags |= FL_GODMODE;
    Ach_Event(tester,"run");
    tester->flags &= ~FL_GODMODE;
    CHECK(Accounts_SaveChecked(acc));
    CHECK(strstr(saved,"kill_2 19 0") && strstr(saved,"run_2 2 0"));
    CHECK(strstr(saved,"sys_import 1") && strstr(saved,"kill_1 1 "));
    CHECK(Accounts_GetCredits(acc)==12345);
    Ach_Disconnect(0);
    memset(tester,0,sizeof(*tester));
    level.maxclients=0;
    CHECK(strstr(saved, "[character]\n") != NULL);
    char roundtrip[sizeof(saved)];
    strcpy(roundtrip, saved);
    // A distinct id allows both versions to coexist in the in-memory registry.
    char *id = strstr(roundtrip, "101");
    CHECK(id != NULL);
    memcpy(id, "102", 3);
    CHECK(parseAccount("roundtrip", roundtrip));
    Account_t *copy = Accounts_GetById(102);
    CHECK(copy && Accounts_GetCredits(copy) == 12345);
    CHECK(Accounts_Prof_GetLevel(copy) == 27);
    CHECK(Accounts_Stats_GetKills(copy) == 19);
    CHECK(!strcmp(Accounts_Custom_GetValue(copy, "test"), "unlocked"));

    Character_t *first = Account_GetActiveCharacter(copy);
    Character_t *second = Account_NewCharacter(copy, "Second");
    CHECK(second && Account_GetActiveCharacter(copy) == first);
    Account_SetActiveCharacter(copy, second);
    Accounts_SetCredits(copy, 77);
    Accounts_Custom_SetValue(copy, "test", "second");
    Account_SetActiveCharacter(copy, first);
    CHECK(Accounts_GetCredits(copy) == 12345);
    CHECK(!strcmp(Accounts_Custom_GetValue(copy, "test"), "unlocked"));
    CHECK(!Account_MoveCharacter(copy, first, copy));
    CHECK(Account_NewCharacter(copy, "Third") != NULL);
    CHECK(Account_NewCharacter(copy, "Fourth") == NULL);
    CHECK(Accounts_SaveChecked(copy));
    CHECK(strstr(saved,"kill_2 19 0") && strstr(saved,"run_2 2 0"));
    CHECK(strstr(saved, "Second") && strstr(saved, "Third"));
    strcpy(roundtrip, saved);
    id = strstr(roundtrip, "102");
    CHECK(id != NULL);
    memcpy(id, "103", 3);
    CHECK(parseAccount("multi", roundtrip));
    Account_t *multi = Accounts_GetById(103);
    CHECK(multi && Account_GetNumCharacters(multi) == 3);
    Account_SetActiveCharacter(multi, Account_GetCharacter(multi, 1));
    CHECK(Accounts_GetCredits(multi) == 77);
    CHECK(!strcmp(Accounts_Custom_GetValue(multi, "test"), "second"));
    CHECK(Accounts_SaveChecked(multi));
    failOpen = 1;
    CHECK(!Accounts_SaveChecked(copy));
    failOpen = 0;

    static gentity_t target, player;
    static gclient_t client;
    player.client = &client;
    CHECK(!Auths_PlayerHasAuthFlag(&player, AUTH_NO_FLOODPROTECTION));
    char powers[] = "push3.pull2";
    target.target2 = powers;
    Use_Target_Fp(&target, NULL, &player);
    CHECK(client.ps.fd.forcePowerLevel[FP_PUSH] == 3);
    CHECK(client.ps.fd.forcePowerLevel[FP_PULL] == 2);

    lmd_startingLevel.integer = 40;
    CHECK(Professions_StartingLevel() == 40);
    lmd_startingLevel.integer = 200;
    CHECK(Professions_StartingLevel() == 40);
    lmd_startingLevel.integer = -10;
    CHECK(Professions_StartingLevel() == 1);
    lmd_startingLevel.integer = 40;
    lmd_specialSkills.integer = 1;

    cmdEntry_t *shortcut = Commands_GetEntry("forceshield");
    CHECK(shortcut && shortcut->func == SSkills_Command && shortcut->iArg == SKILL_SHIELD + 1);
    int shortcuts = 0;
    for (cmdCategory_t *category = Categories; category->name; category++) {
        for (cmdEntry_t *entry = category->entries; entry->name; entry++) {
            if (entry->func == SSkills_Command && entry->iArg > 0) {
                CHECK(Commands_GetEntry(entry->name) == entry);
                shortcuts++;
            }
        }
    }
    CHECK(shortcuts == NUM_SKILLS);
    lmd_skillCreditCost.integer = 100;
    SSkills_Init();
    SSkills_Reset(&player, qtrue);
    player.inuse = qtrue;
    player.health = client.ps.stats[STAT_HEALTH] = client.ps.stats[STAT_MAX_HEALTH] = 100;
    client.pers.Lmd.account = copy;
    client.pers.Lmd.character = first;
    client.ps.fd.forcePower = client.ps.fd.forcePowerMax = 100;
    client.sess.sessionTeam = TEAM_FREE;
    Accounts_Prof_SetProfession(copy, 3); // Jedi
    Accounts_Prof_SetLevel(copy, 39);
    Accounts_SetCredits(copy, 2000);
    CHECK(!SSkills_Buy(&player, SKILL_SHIELD));
    CHECK(Accounts_GetCredits(copy) == 2000);
    Accounts_Prof_SetLevel(copy, 40);
    CHECK(!SSkills_Buy(&player, SKILL_BACTAS)); // Wrong profession.
    CHECK(SSkills_Buy(&player, SKILL_SHIELD));
    CHECK(Accounts_GetCredits(copy) == 1700);
    CHECK(!SSkills_Buy(&player, SKILL_SHIELD));
    CHECK(Accounts_GetCredits(copy) == 1700);
    CHECK(strstr(saved, "sskill_forceshield: 1") != NULL);
    commandArgs[1] = "forceshield";
    SSkills_Command(&player, 0);
    CHECK(client.ps.fd.forcePower == 20);
    CHECK((player.flags & FL_SHIELDED) != 0);
    CHECK(!SSkills_ForceAllowed(NULL, &player, FP_PUSH));
    SSkills_Reset(&player, qfalse);
    CHECK(!(player.flags & FL_SHIELDED));
    client.ps.fd.forcePower = 100;
    SSkills_Command(&player, 0);
    CHECK(client.ps.fd.forcePower == 100); // Respawn must not bypass cooldown.
    failOpen = 1;
    CHECK(!SSkills_Buy(&player, SKILL_DASH));
    CHECK(Accounts_GetCredits(copy) == 1700);
    CHECK(!SSkills_Has(&player, SKILL_DASH));
    failOpen = 0;
    Account_SetActiveCharacter(copy, second);
    CHECK(!SSkills_Has(&player, SKILL_SHIELD));
    Account_SetActiveCharacter(copy, first);
    CHECK(SSkills_Has(&player, SKILL_SHIELD));
    lmd_specialSkills.integer = 0;
    CHECK(!SSkills_Has(&player, SKILL_SHIELD));
    lmd_specialSkills.integer = 1;
    CHECK(!strcmp(powers, "push3.pull2"));
    client.ps.fd.forcePowerLevel[FP_PULL] = 0;
    Use_Target_Fp(&target, NULL, &player);
    CHECK(client.ps.fd.forcePowerLevel[FP_PULL] == 2);
    target.spawnflags = 1;
    client.ps.fd.forcePowersKnown = 1 << FP_PULL;
    client.ps.fd.forcePowerLevel[FP_PUSH] = 0;
    Use_Target_Fp(&target, NULL, &player);
    CHECK(client.ps.fd.forcePowerLevel[FP_PUSH] == 0);
    CHECK(client.ps.fd.forcePowerLevel[FP_PULL] == 2);

    // Drive the actual on-screen menu using the same input packets as the server.
    gentity_t *shop = &g_entities[MAX_CLIENTS];
    shop->inuse = qtrue;
    shop->s.number = MAX_CLIENTS;
    shop->classname = "lmd_skillshop";
    shop->interact = shopInteract;
    shop->radius = 128;
    shop->Lmd.customIndex = 2; // No console animation needed in the mock engine.
    Accounts_SetCredits(copy, 2000);
    SSkills_ShopOpen(shop, &player);
    CHECK(client.Lmd.lmdMenu.entityNum == shop->s.number);
    CHECK(strstr(screens[0], "Special Skill Shop") && strstr(screens[0], "Force Body"));
    CHECK(strstr(screens[0], "Page 1/4"));
    shopInput(&player, shop, 0, 0); // Release the opening Use press.
    shopInput(&player, shop, 0, BUTTON_USE);
    CHECK(strstr(screens[0], "Buy skill"));
    CHECK(Accounts_GetCredits(copy) == 2000);
    shopInput(&player, shop, 0, BUTTON_USE); // Holding Use cannot buy.
    CHECK(Accounts_GetCredits(copy) == 2000);
    shopInput(&player, shop, 0, 0);
    shopInput(&player, shop, 0, BUTTON_USE);
    CHECK(Accounts_GetCredits(copy) == 1700);
    CHECK(strstr(screens[0], "Skill purchased!") && strstr(screens[0], "Owned"));
    shopInput(&player, shop, 0, BUTTON_USE);
    CHECK(Accounts_GetCredits(copy) == 1700);
    shopInput(&player, shop, 0, 0);
    shopInput(&player, shop, -127, 0); // Destruction.
    shopInput(&player, shop, 0, 0);
    shopInput(&player, shop, 0, BUTTON_ATTACK);
    CHECK(strstr(screens[0], "Force Destruction") && strstr(screens[0], "Buy skill"));
    shopInput(&player, shop, 0, BUTTON_ALT_ATTACK);
    CHECK(!strstr(screens[0], "Buy skill"));
    CHECK(Accounts_GetCredits(copy) == 1700);
    shopInput(&player, shop, 0, 0);
    shopInput(&player, shop, 0, BUTTON_USE);
    lmd_skillCreditCost.integer = 200;
    shopInput(&player, shop, 0, 0);
    shopInput(&player, shop, 0, BUTTON_USE);
    CHECK(strstr(screens[0], "Price changed"));
    CHECK(Accounts_GetCredits(copy) == 1700);
    shopInput(&player, shop, 0, 0);
    shopInput(&player, shop, 0, BUTTON_USE);
    CHECK(Accounts_GetCredits(copy) == 1300);
    for (int i = 0; i < 5; i++) {
        shopInput(&player, shop, 0, 0);
        shopInput(&player, shop, -127, 0);
    }
    CHECK(strstr(screens[0], "Page 2/4"));
    shopInput(&player, shop, 0, BUTTON_ALT_ATTACK);
    CHECK(client.Lmd.lmdMenu.entityNum == 0);
    CHECK(!(player.flags & FL_GODMODE));

    // Each player keeps an independent catalogue and cursor at the same vendor.
    static gentity_t otherPlayer;
    static gclient_t otherClient;
    otherPlayer.inuse = qtrue;
    otherPlayer.client = &otherClient;
    otherPlayer.s.number = 1;
    otherPlayer.health = 100;
    otherClient.sess.sessionTeam = TEAM_FREE;
    otherClient.pers.Lmd.account = acc;
    otherClient.pers.Lmd.character = Account_GetActiveCharacter(acc);
    Accounts_Prof_SetLevel(acc, 40);
    SSkills_ShopOpen(shop, &player);
    SSkills_ShopOpen(shop, &otherPlayer);
    CHECK(strstr(screens[0], "Force Body"));
    CHECK(strstr(screens[1], "Slow Regeneration"));
    shopInput(&player, shop, 0, 0);
    shopInput(&player, shop, -127, 0);
    otherClient.Lmd.lmdMenu.nextUpdateTime = 0;
    shopInput(&otherPlayer, shop, 0, 0);
    CHECK(strstr(screens[1], "[ Slow Regeneration ]"));
    shopInput(&otherPlayer, shop, 0, BUTTON_ALT_ATTACK);
    CHECK(otherClient.Lmd.lmdMenu.entityNum == 0);
    CHECK(client.Lmd.lmdMenu.entityNum == shop->s.number);
    client.pers.Lmd.character = second;
    shopInput(&player, shop, 0, BUTTON_USE);
    CHECK(client.Lmd.lmdMenu.entityNum == 0);
    CHECK(Accounts_GetCredits(copy) == 1300);
    client.pers.Lmd.character = first;

    // Forced closure restores existing godmode and prevents remote purchases.
    player.flags |= FL_GODMODE;
    SSkills_ShopOpen(shop, &player);
    client.ps.origin[0] = 1000;
    shopInput(&player, shop, 0, BUTTON_USE);
    CHECK(client.Lmd.lmdMenu.entityNum == 0);
    CHECK(player.flags & FL_GODMODE);
    CHECK(Accounts_GetCredits(copy) == 1300);
    g_entities[0].client = &client;
    HiRuns_TimerStart(&g_entities[0], "disconnect-regression", 1);
    CHECK(client.Lmd.hiRuns.running);
    HiRuns_ClientDisconnect(&g_entities[0]);
    CHECK(!client.Lmd.hiRuns.running);
    HiRuns_TimerStart(&g_entities[0], "disconnect-regression", 1);
    CHECK(client.Lmd.hiRuns.running);
    HiRuns_ClientDisconnect(&g_entities[0]);
    Q_strncpyz(client.pers.netname, "Runner", sizeof(client.pers.netname));
    HiRuns_TimerStart(&g_entities[0], "course", 1);
    HiRuns_TimerStop(&g_entities[0], "course");
    CHECK(client.Lmd.hiRuns.running);
    level.time += 12345;
    HiRuns_TimerStop(&g_entities[0], "course");
    CHECK(!client.Lmd.hiRuns.running);
    CHECK(strstr(saved, "run: \"course\" 12345 \"Runner\""));
    HiRuns_TimerStart(&g_entities[0], "course2", 1);
    HiRuns_Show(&g_entities[0], "course");
    CHECK(strstr(lastPrint, "0:12.345"));
    HiRuns_Show(&g_entities[0], "cour");
    CHECK(strstr(lastPrint, "course2"));
    HiRuns_ClientDisconnect(&g_entities[0]);
    Q_strncpyz(saved, "run: \"Team Trial\" 32100 \"A + B\"\nrun: \"Team Trial\" 10000 \"C + D\"\n", sizeof(saved));
    savedLength = strlen(saved);
    HiRuns_Load();
    HiRuns_Show(&g_entities[0], "Team Trial");
    CHECK(strstr(lastPrint, "0:10.000") && strstr(lastPrint, "0:32.100"));
    CHECK(strstr(lastPrint, "C + D") && strstr(lastPrint, "A + B"));
    CHECK(strstr(lastPrint, "C + D") < strstr(lastPrint, "A + B"));
    // Journal pauses retain progress. Claiming twice never duplicates credits.
    static gclient_t testClients[2];
    Auths_LoadDefaults();
    level.maxclients=2;
    Account_SetActiveCharacter(copy,first);
    for (int i=0;i<2;i++) {
        gentity_t *p=&g_entities[i];
        memset(p,0,sizeof(*p));
        p->s.number=i;
        p->health=100;
        p->inuse=qtrue;
        p->client=&testClients[i];
        p->client->pers.connected=CON_CONNECTED;
        Account_t *a=i?copy:acc;
        p->client->pers.Lmd.account=a;
        p->client->pers.Lmd.character=Account_GetActiveCharacter(a);
        Accounts_SetCredits(a,1000);
    }
    gentity_t *a=&g_entities[0],*b=&g_entities[1];
    commandArgs[1]="start"; commandArgs[2]="sprint";
    Cmd_Journal(a,0);
    Ach_Event(a,"run");
    commandArgs[1]="pause"; Cmd_Journal(a,0);
    Ach_Event(a,"run");
    commandArgs[1]="claim"; Cmd_Journal(a,0);
    CHECK(Accounts_GetCredits(acc)==1000);
    commandArgs[1]="start"; Cmd_Journal(a,0);
    Ach_Event(a,"run");
    commandArgs[1]="claim"; Cmd_Journal(a,0); Cmd_Journal(a,0);
    CHECK(Accounts_GetCredits(acc)==1100);
    CHECK(Accounts_SaveChecked(acc) && strstr(saved,"sys_q_sprint"));
    // Both sides must accept the same revision, even after a counteroffer.
    commandArgs[1]="offer"; commandArgs[2]="1"; commandArgs[3]="200";
    Cmd_Trade(a,0);
    CHECK(strstr(lastPrint,"Trade #1"));
    commandArgs[1]="accept"; commandArgs[2]="1"; commandArgs[3]=NULL;
    Cmd_Trade(a,0);
    commandArgs[1]="offer"; commandArgs[2]="0"; commandArgs[3]="30";
    Cmd_Trade(b,0);
    commandArgs[1]="accept"; commandArgs[2]="1"; commandArgs[3]=NULL;
    Cmd_Trade(a,0);
    commandArgs[2]="2"; Cmd_Trade(b,0);
    CHECK(Accounts_GetCredits(acc)==1100);
    Cmd_Trade(a,0); Cmd_Trade(a,0);
    CHECK(Accounts_GetCredits(acc)==930 && Accounts_GetCredits(copy)==1170);
    level.time+=2200;
    char itemData[]="";
    iObject_t *pack=Inventory_LoadObject(&Item_Medpack,itemData);
    CHECK(Inventory_Player_AquireItem(a,pack));
    commandArgs[1]="offer"; commandArgs[2]="1"; commandArgs[3]="0"; commandArgs[4]="0";
    pack->fields.noGive=qtrue; Cmd_Trade(a,0);
    CHECK(strstr(lastPrint,"non-transferable"));
    pack->fields.noGive=qfalse;
    commandArgs[5]=va("%d",pack->tradeSerial+1);
    Cmd_Trade(a,0);
    CHECK(strstr(lastPrint,"Item changed") && pack->holder==a);
    commandArgs[5]=va("%d",pack->tradeSerial);
    Cmd_Trade(a,0);
    commandArgs[5]=NULL;
    commandArgs[1]="accept"; commandArgs[2]="3"; commandArgs[3]=commandArgs[4]=NULL;
    Cmd_Trade(b,0); Cmd_Trade(a,0);
    CHECK(pack->holder==b && Inventory_Player_GetInventory(a)->count==0);
    CHECK(Inventory_Player_GetInventory(b)->objects[0]==pack);
    level.time+=2200;
    commandArgs[1]="offer"; commandArgs[2]="1"; commandArgs[3]="100";
    Cmd_Trade(a,0);
    commandArgs[1]="accept"; commandArgs[2]="4"; commandArgs[3]=NULL;
    Cmd_Trade(b,0);
    Accounts_SetCredits(acc,30); Cmd_Trade(a,0);
    CHECK(Accounts_GetCredits(acc)==30 && Accounts_GetCredits(copy)==1170);
    // Real panel commands and server-owned entity snapshots, no map or disk.
    memset(commandArgs,0,sizeof(commandArgs));
    commandArgs[1]="hello";commandArgs[2]="1";commandArgs[3]="panel1";
    Cmd_Achievements(a,0);
    // Inspection stays read-only and returns only the target's public awards.
    level.time+=1300;
    panelLog[0]=0;
    commandArgs[1]="inspect";commandArgs[2]="0";commandArgs[3]="0";commandArgs[4]="27";
    Cmd_Achievements(a,0);
    CHECK(strstr(panelLog,"lmdpanel inspect 27 0 ") && strstr(panelLog,"lmdpanel medals 27 0 0 "));
    CHECK(strstr(panelLog,"Finish line") && !strstr(panelLog,"sys_q_"));
    const char *awards[]={"kill","saber","melee","rocket","sniper","dark","duel","win","stash","bounty","find","survivor"};
    for(int k=0;k<ARRAY_LEN(awards);k++)Ach_Event(a,awards[k]);
    panelLog[0]=0;level.time+=1300;
    commandArgs[3]="1";commandArgs[4]="28";
    Cmd_Achievements(b,0); // No panel handshake yet.
    CHECK(!*panelLog);
    commandArgs[1]="hello";commandArgs[2]="1";commandArgs[3]="panel1";
    Cmd_Achievements(b,0);
    commandArgs[1]="inspect";commandArgs[2]="0";commandArgs[3]="1";
    level.time+=1300;Cmd_Achievements(b,0);
    CHECK(strstr(panelLog,"lmdpanel medals 28 0 0 ") && !strstr(panelLog,"Against the odds"));
    panelLog[0]=0;level.time+=1300;commandArgs[3]="0";Cmd_Achievements(b,0);
    CHECK(strstr(panelLog,"lmdpanel medals 28 0 6 ") && !strstr(panelLog,"Against the odds"));
    commandArgs[4]="27";
    panelLog[0]=0;level.time+=1300;
    commandArgs[2]="-1";Cmd_Achievements(a,0);
    CHECK(!*panelLog);
    level.time+=1300;commandArgs[2]="0";commandArgs[3]="99";Cmd_Achievements(a,0);
    CHECK(!*panelLog);
    level.time+=1300;commandArgs[2]="1";commandArgs[3]="0";b->r.svFlags|=SVF_BOT;Cmd_Achievements(a,0);
    CHECK(strstr(panelLog,"lmdpanel inspect 27 1 -1") && !strstr(panelLog,"medals"));
    b->r.svFlags&=~SVF_BOT;
    memset(commandArgs,0,sizeof(commandArgs));
    commandArgs[1]="hello";commandArgs[2]="1";commandArgs[3]="panel1";
    // Check delivery per recipient, including when slot zero joins last.
    Cmd_Achievements(b,0);
    for(int order=0;order<2;order++){
        gentity_t *firstRunner=order?b:a,*secondRunner=order?a:b;
        memset(timerStart,0,sizeof(timerStart));
        HiRuns_TimerStart(firstRunner,"Duo",2);
        CHECK(!*timerStart[0] && !*timerStart[1]);
        level.time+=2000;
        HiRuns_TimerStart(secondRunner,"Duo",2);
        CHECK(*timerStart[0] && !strcmp(timerStart[0],timerStart[1]));
        CHECK(!strcmp(timerStart[0],va("lmdpanel start %d 0",level.time)));
        HiRuns_ClientDisconnect(firstRunner);
        CHECK(!secondRunner->client->Lmd.hiRuns.running);
    }
    Ach_Disconnect(1);
    memset(timerStart,0,sizeof(timerStart));
    HiRuns_TimerStart(a,"Duo",2);
    HiRuns_TimerStart(b,"Duo",2);
    CHECK(*timerStart[0] && !*timerStart[1]);
    level.time+=1500;
    Cmd_Achievements(b,0);
    CHECK(!strcmp(timerStart[0],timerStart[1]));
    HiRuns_ClientDisconnect(b);
    // Death never scores a run. A pending queue keeps its surviving members.
    memset(timerCancels,0,sizeof(timerCancels));
    HiRuns_TimerStart(a,"SoloDeath",1);
    HiRuns_PlayerDied(b);
    CHECK(a->client->Lmd.hiRuns.running);
    HiRuns_PlayerDied(a);
    HiRuns_PlayerDied(a);
    CHECK(!a->client->Lmd.hiRuns.runIndex && timerCancels[0]==1 && !timerCancels[1]);
    a->client->ps.pm_type=PM_DEAD;
    HiRuns_TimerStart(a,"SoloDeath",1);
    CHECK(!a->client->Lmd.hiRuns.runIndex);
    a->client->ps.pm_type=PM_NORMAL;
    HiRuns_TimerStart(a,"PendingDeath",3);
    HiRuns_TimerStart(b,"PendingDeath",3);
    HiRuns_PlayerDied(b);
    CHECK(a->client->Lmd.hiRuns.pendingStart && !b->client->Lmd.hiRuns.runIndex);
    HiRuns_PlayerDied(a);
    for(int order=0;order<2;order++){
        HiRuns_TimerStart(a,"CoopDeath",2);
        HiRuns_TimerStart(b,"CoopDeath",2);
        CHECK(a->client->Lmd.hiRuns.running && b->client->Lmd.hiRuns.running);
        level.time+=500;
        HiRuns_TimerStop(a,"CoopDeath");
        CHECK(a->client->Lmd.hiRuns.pendingStop);
        HiRuns_PlayerDied(order?a:b);
        CHECK(!a->client->Lmd.hiRuns.runIndex && !b->client->Lmd.hiRuns.runIndex);
        CHECK(!a->client->Lmd.hiRuns.pendingStop && !b->client->Lmd.hiRuns.running);
    }
    CHECK(timerCancels[0]==3 && timerCancels[1]==2);
    HiRuns_Save();
    CHECK(!strstr(saved,"CoopDeath") && !strstr(saved,"SoloDeath"));
    level.num_entities=43;
    char *data[]={
        "classname,lmd_terminal,cmd,Enter,cmd2,Exit,target2,gate,targetname,menu,",
        "classname,lmd_playercheck,targetname,gate,target,menu,",
        "classname,target_print,message,Denied,"
    };
    for(int i=0;i<3;i++){
        gentity_t *obj=&g_entities[40+i];
        memset(obj,0,sizeof(*obj));
        obj->s.number=40+i;
        obj->inuse=qtrue;
        obj->classname=i==0?"lmd_terminal":i==1?"lmd_playercheck":"target_print";
        obj->targetname=i==0?"menu":i==1?"gate":NULL;
        obj->Lmd.spawnData=ParseEntitySpawnstring(data[i]);
        obj->count=2;
        VectorSet(obj->r.currentOrigin,100+200*i,0,0);
    }
    VectorClear(a->r.currentOrigin);
    commandArgs[1]="panel";commandArgs[2]="check";commandArgs[3]="0";
    Cmd_Spawnstring_f(a,0);
    CHECK(strstr(panelLog,"Loop-"));
    panelLog[0]=0;
    // A server-only trigger is selectable without entering snapshots.
    g_entities[42].classname="trigger_multiple";
    VectorSet(g_entities[42].r.mins,-12,-30,-16);
    VectorSet(g_entities[42].r.maxs,12,30,16);
    commandArgs[2]="markers";
    Cmd_Spawnstring_f(a,0);
    CHECK(strstr(panelLog,"lmdpanel markers 0 3") && strstr(panelLog,"42 trigger_multiple 1 488 -30 -16 512 30 16"));
    CHECK(!strstr(panelLog,"lmdpanel entity "));
    panelLog[0]=0;
    level.time+=1000;
    commandArgs[3]="1";
    Cmd_Spawnstring_f(a,0);
    CHECK(strstr(panelLog,"lmdpanel markers 0 1 42 trigger_multiple"));
    commandArgs[3]="0";
    VectorClear(g_entities[42].r.mins);VectorClear(g_entities[42].r.maxs);
    g_entities[42].classname="target_print";
    panelLog[0]=0;
    commandArgs[2]="near";commandArgs[4]="256";commandArgs[5]="0";commandArgs[6]="terminal";
    Cmd_Spawnstring_f(a,0);
    CHECK(strstr(panelLog,"lmdpanel result 0 40 ") && strstr(panelLog,"lmdpanel results 0 1"));
    panelLog[0]=0;
    commandArgs[2]="select";commandArgs[3]="40";commandArgs[4]=commandArgs[5]=commandArgs[6]=NULL;
    Cmd_Spawnstring_f(a,0);
    char rev[24];
    CHECK(strstr(panelLog,"lmdpanel entity 40 "));
    CHECK(sscanf(strstr(panelLog,"lmdpanel entity 40 "),"lmdpanel entity 40 %23s",rev)==1);
    commandArgs[2]="work";commandArgs[3]=rev;commandArgs[4]="flow";commandArgs[5]="0";
    Cmd_Spawnstring_f(a,0);
    CHECK(strstr(panelLog,"lmdpanel flow 1 3 ") && strstr(panelLog,"target2 2 1") &&
          strstr(panelLog,"lmdpanel node 2 42 3"));
    commandArgs[4]="connect";commandArgs[5]="1";commandArgs[6]="0";commandArgs[7]="0";commandArgs[8]="1";
    Cmd_Spawnstring_f(a,0);
    CHECK(strstr(panelLog,"already leads back"));
    Lmd_Entities_setSpawnstringKey(g_entities[42].Lmd.spawnData,"targetname","rename");
    commandArgs[4]="connect";commandArgs[5]="1";commandArgs[6]="1";commandArgs[7]="1";commandArgs[8]="2";
    Cmd_Spawnstring_f(a,0);
    CHECK(strstr(panelLog,"#42 changed") && strstr(panelLog,"(empty) -> rename"));
    char key[64];
    CHECK(!Lmd_Entities_getSpawnstringKey(g_entities[41].Lmd.spawnData,"target2",key,sizeof(key)));
    CHECK(Lmd_Entities_getSpawnstringKey(g_entities[42].Lmd.spawnData,"targetname",key,sizeof(key)) && !strcmp(key,"rename"));
    Auths_AddAccAuthfile(acc,Auths_GetFile("1"));
    // A chain spanning several graph windows must still reject a loop.
    char relayNames[23][24];
    level.num_entities=66;
    for(int i=0;i<23;i++){
        gentity_t *r=&g_entities[43+i];
        memset(r,0,sizeof(*r));r->s.number=43+i;r->inuse=qtrue;r->classname="target_relay";
        Com_sprintf(relayNames[i],24,"relay%d",i);
        r->targetname=relayNames[i];
        r->Lmd.spawnData=ParseEntitySpawnstring(va("classname,target_relay,targetname,relay%d,target,relay%d,",i,i+1));
    }
    Lmd_Entities_setSpawnstringKey(g_entities[41].Lmd.spawnData,"target2","relay0");
    Lmd_Entities_setSpawnstringKey(g_entities[65].Lmd.spawnData,"target","menu");
    Lmd_Entities_setSpawnstringKey(g_entities[65].Lmd.spawnData,"lmd_builder","789");
    memset(commandArgs,0,sizeof(commandArgs));
    commandArgs[0]="spawnstring";commandArgs[1]="panel";commandArgs[2]="work";commandArgs[3]=rev;
    commandArgs[4]="flow";commandArgs[5]="0";commandArgs[6]="2";
    panelLog[0]=0;Cmd_Spawnstring_f(a,0);
    CHECK(strstr(panelLog,"lmdpanel window 2 2 3"));
    commandArgs[4]="watch";commandArgs[5]="2";commandArgs[6]="live";
    Cmd_Spawnstring_f(a,0);
    CHECK(strstr(panelLog,"lmdpanel watching 2"));
    extern void Lmd_FlowFired(gentity_t*,gentity_t*,int);
    extern void Lmd_FlowFlush(gentity_t*);
    for(int i=43;i<65;i++)Lmd_FlowFired(&g_entities[i],&g_entities[i+1],0);
    Lmd_FlowFired(&g_entities[65],NULL,4);
    Lmd_FlowFlush(a);level.time+=150;Lmd_FlowFlush(a);
    CHECK(strstr(panelLog,"lmdpanel events 2 0 43 44 0 ") && strstr(panelLog," 65 -1 4 "));
    commandArgs[4]="flow";commandArgs[5]="43";commandArgs[6]="0";
    panelLog[0]=0;Cmd_Spawnstring_f(a,0);
    CHECK(strstr(panelLog,"lmdpanel node 1 43 "));
    commandArgs[4]="connect";commandArgs[5]="3";commandArgs[6]="0";commandArgs[7]="0";commandArgs[8]="1";
    Cmd_Spawnstring_f(a,0);
    CHECK(strstr(panelLog,"already leads back"));
    commandArgs[2]="check";commandArgs[3]="0";commandArgs[4]=NULL;
    panelLog[0]=0;Cmd_Spawnstring_f(a,0);
    CHECK(strstr(panelLog,"lmdpanel results 0 26"));
    level.time+=1000;
    commandArgs[2]="near";commandArgs[4]="-1";commandArgs[5]="0";commandArgs[6]="relay";commandArgs[7]="789";commandArgs[8]=NULL;
    panelLog[0]=0;Cmd_Spawnstring_f(a,0);
    CHECK(strstr(panelLog,"lmdpanel result 0 65 ") && strstr(panelLog,"@789") && strstr(panelLog,"results 0 1"));
    commandArgs[7]="-1";panelLog[0]=0;Cmd_Spawnstring_f(a,0);
    CHECK(strstr(panelLog,"results 0 22"));
    extern void Lmd_EditorFields(SpawnData_t *,char *,int);
    extern SpawnData_t *Lmd_WorkParse(char *);
    char text[512],value[128];
    Lmd_Entities_setSpawnstringKey(g_entities[65].Lmd.spawnData,"message","Welcome, friend");
    Lmd_EditorFields(g_entities[65].Lmd.spawnData,text,sizeof(text));
    SpawnData_t *encodedCopy=Lmd_WorkParse(text);
    CHECK(Lmd_Entities_getSpawnstringKey(encodedCopy,"message",value,sizeof(value)) && !strcmp(value,"Welcome, friend"));
    removeSpawnstring(encodedCopy);
    for(int i=43;i<66;i++){
        removeSpawnstring(g_entities[i].Lmd.spawnData);
        memset(&g_entities[i],0,sizeof(gentity_t));
    }
    TestTerminal(a);
    Editor_Disconnect(0);
    for(int i=40;i<=42;i++) removeSpawnstring(g_entities[i].Lmd.spawnData);
    g_entities[0].client=g_entities[1].client=NULL;

    testMind();
    testCinematic();
    testRescue();
    printf("Passed %d checks.\n", checks);
    return 0;
}
