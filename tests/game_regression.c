// Exercises real account parsing/serialization and target logic through a mock
// engine syscall boundary. No server data or external files are read or written.
#include "../game/g_local.h"
#include "../game/Lmd_Professions.h"
#include "../game/Lmd_Accounts_Core.h"
#include "../game/Lmd_Accounts_CustomSkills.h"
#include "../game/Lmd_Accounts_Stats.h"
#include "../game/Lmd_Checksum.h"
#include "../game/Lmd_SpecialSkills.h"
#include "../game/Lmd_Commands_Core.h"
#include "../game/Lmd_Commands_Auths.h"
#include "../game/Lmd_HiRuns.h"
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
static const char *commandArgs[4];
static char screens[MAX_CLIENTS][MAX_STRING_CHARS + 32];
#define CHECK(condition) do { checks++; if (!(condition)) { \
  fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); exit(1); } } while (0)

static int QDECL mockEngine(int call, ...) {
    va_list args;
    va_start(args, call);
    switch (call) {
    case G_LINKENTITY:
    case G_UNLINKENTITY: {
        gentity_t *ent = va_arg(args, gentity_t *);
        ent->r.linked = call == G_LINKENTITY;
        ent->s.solid = 0;
        break;
    }
    case G_ICARUS_FREEENT:
    case G_LOCATE_GAME_DATA:
        break;
    case G_ARGV: {
        int index = va_arg(args, int);
        char *out = va_arg(args, char *);
        int size = va_arg(args, int);
        Q_strncpyz(out, index < 4 && commandArgs[index] ? commandArgs[index] : "", size);
        break;
    }
    case G_SEND_SERVER_COMMAND: {
        int client = va_arg(args, int);
        const char *message = va_arg(args, const char *);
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
        (void)path;
        CHECK(mode == FS_WRITE);
        *handle = failOpen ? 0 : 1;
        if (!failOpen) savedLength = 0;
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

int main(void) {
#ifdef _WIN32
    SetUnhandledExceptionFilter(reportException);
#endif
    dllEntry(mockEngine);
    testModelGeometry();
    testModelPrediction();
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
    CHECK(meleeState.eType == ET_PLAYER && meleeState.userInt3 == 1);
    meleePlayer.weapon = WP_SABER;
    BG_PlayerStateToEntityStateExtraPolate(&meleePlayer, &meleeState, 100, qfalse);
    CHECK(meleeState.userInt3 == 0);
    meleePlayer.weapon = WP_MELEE;
    BG_PlayerStateToEntityStateExtraPolate(&meleePlayer, &meleeState, 200, qfalse);
    CHECK(meleeState.userInt3 == 1);
    meleePlayer.stats[STAT_PROFESSION] = PROF_MERC;
    BG_PlayerStateToEntityState(&meleePlayer, &meleeState, qfalse);
    CHECK(meleeState.userInt3 == 0);
    level.time = 1000;
    lmd_accBaseDays.integer = 100000;
    lmd_accMaxDays.integer = 0;
    Accounts_Prof_Register();
    Accounts_Stats_Register();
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
    CHECK(Accounts_SaveChecked(acc));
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
    g_entities[0].client = NULL;

    printf("Passed %d checks.\n", checks);
    return 0;
}
