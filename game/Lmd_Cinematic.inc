/* Server-driven camera. Project only while the engine owns the snapshot.
 * Simulation always sees the player's real position, team, weapon and angles. */
#define CINE_MAX_POINTS 16
typedef struct {
    vec3_t pos, angles;
    int ms, cut, focus;
    char focusName[MAX_QPATH];
} cinePoint_t;
typedef struct {
    int count, start, team, damage, index;
    int puppet, inputTime, lastAngles[2];
    usercmd_t drive;
    qboolean armed, projected;
    cinePoint_t points[CINE_MAX_POINTS];
    vec3_t eye, angles;
    vec3_t origin, viewangles, velocity;
    int viewheight, weapon, flags, pmType, eFlags;
} cineView_t;
static cineView_t cineViews[MAX_CLIENTS];
static int cineCount;

static void Cine_Unproject(int slot){
    cineView_t *v=&cineViews[slot];
    if(!v->projected)return;
    playerState_t *ps=&g_entities[slot].client->ps;
    VectorCopy(v->origin,ps->origin);
    VectorCopy(v->viewangles,ps->viewangles);
    VectorCopy(v->velocity,ps->velocity);
    ps->viewheight=v->viewheight;
    ps->weapon=v->weapon;
    ps->pm_flags=v->flags;
    ps->pm_type=v->pmType;
    ps->eFlags=v->eFlags;
    v->projected=qfalse;
}

void Cine_Stop(int slot){
    if(slot<0 || slot>=MAX_CLIENTS || !cineViews[slot].count)return;
    Cine_Unproject(slot);
    if(cineViews[slot].puppet){
        gentity_t *npc=&g_entities[cineViews[slot].puppet];
        // AI timestamps its next movement command half a frame in the past.
        // Leave it one normal step so it won't synthesize repeated +100 ms steps.
        if(npc->inuse && npc->NPC && npc->client && npc->health>0)
            npc->client->ps.commandTime=level.time-FRAMETIME;
        cineViews[slot].puppet=0;
        if(g_entities[slot].client){
            forcedata_t *fd=&g_entities[slot].client->ps.fd;
            fd->forcePowerDuration[FP_TELEPATHY]=0;
            fd->forcePowersActive&=~(1<<FP_TELEPATHY);
        }
    }
    cineViews[slot].count=0;
    --cineCount;
    if(g_entities[slot].client)g_entities[slot].client->ps.eFlags^=EF_TELEPORT_BIT;
}

static qboolean Cine_Eligible(gentity_t *p){
    return p && p->client && p->s.number>=0 && p->s.number<level.maxclients &&
        p->inuse && p->health>0 && !(p->r.svFlags&SVF_BOT) &&
        p->client->pers.connected==CON_CONNECTED && p->client->sess.sessionTeam!=TEAM_SPECTATOR &&
        !level.intermissiontime && !p->client->ps.m_iVehicleNum && !p->client->ps.emplacedIndex &&
        !(p->client->ps.pm_flags&PMF_FOLLOW) && !duelInProgress(&p->client->ps) &&
        !p->client->Lmd.hiRuns.running && !p->client->ps.fallingToDeath;
}

qboolean Mind_Driving(int slot){
    return slot>=0 && slot<MAX_CLIENTS && cineViews[slot].puppet!=0;
}
int Mind_Owner(int target){
    if(cineCount && target>=MAX_CLIENTS && target<ENTITYNUM_WORLD)
        for(int i=0;i<MAX_CLIENTS;i++)if(cineViews[i].puppet==target)return i;
    return -1;
}
void Mind_FreeNPC(int target){
    int i=Mind_Owner(target);
    if(i>=0)Cine_Stop(i);
}
static qboolean Mind_Target(gentity_t *n){
    if(!n || !n->inuse || n->s.number<MAX_CLIENTS || n->s.number>=ENTITYNUM_WORLD ||
       n->s.eType!=ET_NPC || !n->NPC || !n->client || n->health<=0 ||
       n->client->ps.m_iVehicleNum || n->client->ps.emplacedIndex ||
       (n->client->ps.weapon==WP_NONE && n->client->NPC_class!=CLASS_KYLE) ||
       (n->client->ps.weapon==WP_SABER && n->client->NPC_class!=CLASS_KYLE) ||
       n->NPC->charmedTime>level.time || (n->r.svFlags&(SVF_NOCLIENT|SVF_ICARUS_FREEZE|SVF_SINGLECLIENT)) ||
       (n->NPC->scriptFlags&(SCF_NO_FORCE|SCF_NO_MIND_TRICK|SCF_FORCED_MARCH|SCF_DONT_FIRE)))return qfalse;
    switch(n->client->NPC_class){
    case CLASS_KYLE:
    case CLASS_STORMTROOPER: case CLASS_SWAMPTROOPER: case CLASS_IMPERIAL:
    case CLASS_BESPIN_COP: case CLASS_COMMANDO: case CLASS_REBEL: case CLASS_GRAN:
    case CLASS_RODIAN: case CLASS_TRANDOSHAN: case CLASS_WEEQUAY: case CLASS_IMPWORKER:
        return qtrue;
    default:return qfalse;
    }
}

// Trace the camera from the NPC, not the caster. Keep aim independent of wall distance.
static void Mind_Chase(cineView_t *v){
    const playerState_t *ps=&g_entities[v->puppet].client->ps;
    vec3_t pivot, goal, forward, up;
    vec3_t mins={-4,-4,-4},maxs={4,4,4};
    trace_t hit;
    VectorCopy(ps->origin,pivot);
    pivot[2]+=ps->viewheight;
    AngleVectors(v->angles,forward,NULL,up);
    VectorMA(pivot,-88.f,forward,goal);
    VectorMA(goal,16.f,up,goal);
    trap_Trace(&hit,pivot,mins,maxs,goal,v->puppet,MASK_SOLID|CONTENTS_PLAYERCLIP);
    if(hit.startsolid || hit.allsolid)VectorCopy(pivot,v->eye);
    else if(hit.fraction<1.f)VectorCopy(hit.endpos,v->eye);
    else VectorCopy(goal,v->eye);
}

qboolean Mind_Take(gentity_t *p,gentity_t *n,int duration){
    if(!Cine_Eligible(p) || p->NPC || !Mind_Target(n) || duration<=0 ||
       p->client->ps.fd.forcePowerLevel[FP_TELEPATHY]<FORCE_LEVEL_3 ||
       (n->r.svFlags&SVF_NOTSINGLECLIENT) || Mind_Owner(n->s.number)>=0)return qfalse;
    cineView_t *v=&cineViews[p->s.number];
    if(v->count)return qfalse;
    memset(v,0,sizeof(*v));
    v->count=1; ++cineCount;
    v->start=v->inputTime=level.time;
    v->points[0].ms=duration;
    v->team=p->client->sess.sessionTeam;
    v->damage=p->client->ps.damageEvent;
    v->puppet=n->s.number;
    // A prior AI command can be ahead of real time. Start on the server
    // clock once per takeover so the next tick accepts movement immediately.
    n->client->ps.commandTime=level.time;
    VectorCopy(n->client->ps.viewangles,v->angles);
    v->angles[PITCH]=AngleNormalize180(v->angles[PITCH]);
    v->angles[ROLL]=0;
    Mind_Chase(v);
    for(int k=0;k<2;k++)v->lastAngles[k]=p->client->pers.cmd.angles[k];
    p->client->ps.eFlags^=EF_TELEPORT_BIT;
    return qtrue;
}

static qboolean Mind_Valid(int i){
    cineView_t *v=&cineViews[i];
    gentity_t *p=&g_entities[i],*n=&g_entities[v->puppet];
    return Cine_Eligible(p) && p->client->ps.damageEvent==v->damage &&
        p->client->sess.sessionTeam==v->team && level.time>=v->start &&
        level.time-v->start<v->points[0].ms && Mind_Target(n) &&
        p->client->ps.fd.forcePowerLevel[FP_TELEPATHY]>=FORCE_LEVEL_3 &&
        (p->client->ps.fd.forcePowersActive&(1<<FP_TELEPATHY)) &&
        !(n->r.svFlags&SVF_NOTSINGLECLIENT);
}

qboolean Mind_NPCCommand(gentity_t *n,usercmd_t *out){
    int i=Mind_Owner(n->s.number);
    if(i<0)return qfalse;
    if(!Mind_Valid(i)){Cine_Stop(i);return qfalse;}
    cineView_t *v=&cineViews[i];
    // Do not replay held fire or movement on packet loss.
    memset(out,0,sizeof(*out));
    if(level.time-v->inputTime<250)*out=v->drive;
    // AI ordinarily runs at 20 Hz. A controlled NPC should follow the server tick.
    n->nextthink=level.time+1;
    out->serverTime=level.time;
    out->weapon=n->client->ps.weapon;
    for(int k=0;k<3;k++)out->angles[k]=ANGLE2SHORT(v->angles[k])-n->client->ps.delta_angles[k];
    return qtrue;
}

static void Cine_Sample(cineView_t *v,int elapsed){
    int i=0;
    while(i<v->count && elapsed>=v->points[i].ms)elapsed-=v->points[i++].ms;
    if(i==v->count){Cine_Stop((int)(v-cineViews));return;}
    cinePoint_t *a=&v->points[i],*b=i+1<v->count?&v->points[i+1]:a;
    if(i!=v->index && v->points[v->index].cut)
        g_entities[v-cineViews].client->ps.eFlags^=EF_TELEPORT_BIT;
    v->index=i;
    float t=a->cut?0.f:(float)elapsed/a->ms;
    t=t*t*(3.f-2.f*t);
    for(int k=0;k<3;k++){
        v->eye[k]=a->pos[k]+t*(b->pos[k]-a->pos[k]);
        v->angles[k]=LerpAngle(a->angles[k],b->angles[k],t);
    }
    if(a->focusName[0]){
        gentity_t *f=&g_entities[a->focus];
        if(!f->inuse || !f->targetname || Q_stricmp(f->targetname,a->focusName))return;
        vec3_t dir;
        VectorSubtract(f->r.currentOrigin,v->eye,dir);
        if(f->client)dir[2]+=f->client->ps.viewheight;
        if(VectorLengthSquared(dir)>0.01f)vectoangles(dir,v->angles);
    }
}

static void Cine_Use(gentity_t *self,gentity_t *other,gentity_t *p){
    if(!Cine_Eligible(p))return;
    cineView_t *v=&cineViews[p->s.number];
    if(v->count)return;
    memset(v,0,sizeof(*v));
    gentity_t *seen[CINE_MAX_POINTS];
    int n=0,total=0;
    for(gentity_t *node=self;node;){
        if(n==CINE_MAX_POINTS || !node->inuse || node->use!=Cine_Use)return;
        for(int i=0;i<n;i++)if(seen[i]==node)return;
        seen[n]=node;
        cinePoint_t *a=&v->points[n++];
        VectorCopy(node->s.origin,a->pos);
        VectorCopy(node->s.angles,a->angles);
        a->ms=node->wait>=.1f && node->wait<=30.f?(int)(node->wait*1000):3000;
        total+=a->ms;
        if(total>60000)return;
        a->cut=node->spawnflags&1;
        if(node->target2 && *node->target2){
            gentity_t *focus=G_Find(NULL,FOFS(targetname),node->target2);
            if(!focus || focus->s.number<0 || focus->s.number>=MAX_GENTITIES)return;
            a->focus=focus->s.number;
            Q_strncpyz(a->focusName,node->target2,sizeof(a->focusName));
        }
        if(!node->target || !*node->target)break;
        node=G_Find(NULL,FOFS(targetname),node->target);
        if(!node)return;
    }
    v->count=n;
    ++cineCount;
    v->team=p->client->sess.sessionTeam;
    v->start=level.time;
    v->damage=p->client->ps.damageEvent;
    p->client->ps.eFlags^=EF_TELEPORT_BIT;
    Cine_Sample(v,0);
}

void Cine_Input(gentity_t *p){
    int i=p->s.number;
    if(!cineCount || i<0 || i>=MAX_CLIENTS || !cineViews[i].count)return;
    cineView_t *v=&cineViews[i];
    usercmd_t *cmd=&p->client->pers.cmd;
    qboolean skip=v->armed && (cmd->buttons&BUTTON_USE);
    if(!(cmd->buttons&BUTTON_USE))v->armed=qtrue;
    if(v->puppet){
        v->inputTime=level.time;
        v->drive.forwardmove=cmd->forwardmove;
        v->drive.rightmove=cmd->rightmove;
        v->drive.upmove=cmd->upmove;
        v->drive.buttons=cmd->buttons&(BUTTON_WALKING|BUTTON_ATTACK|BUTTON_ALT_ATTACK);
        for(int k=0;k<2;k++){
            float change=SHORT2ANGLE((short)(cmd->angles[k]-v->lastAngles[k]));
            v->lastAngles[k]=cmd->angles[k];
            v->angles[k]=AngleNormalize180(v->angles[k]+change);
        }
        v->angles[PITCH]=Com_Clamp(-80,80,v->angles[PITCH]);
    }
    cmd->buttons&=BUTTON_TALK;
    cmd->forwardmove=cmd->rightmove=cmd->upmove=cmd->generic_cmd=0;
    cmd->weapon=p->client->ps.weapon;
    for(int k=0;k<3;k++)
        p->client->ps.delta_angles[k]=ANGLE2SHORT(p->client->ps.viewangles[k])-cmd->angles[k];
    if(skip)Cine_Stop(i);
}

void Cine_BeginSimulation(void){
    if(cineCount)for(int i=0;i<MAX_CLIENTS;i++)Cine_Unproject(i);
}
void Cine_EndSimulation(qboolean frame){
    if(!cineCount)return;
    for(int i=0;i<MAX_CLIENTS;i++){
        cineView_t *v=&cineViews[i];
        if(!v->count)continue;
        gentity_t *p=&g_entities[i];
        if(!Cine_Eligible(p) || p->client->sess.sessionTeam!=v->team ||
            p->client->ps.damageEvent!=v->damage || level.time<v->start){
            Cine_Stop(i);continue;
        }
        if(v->puppet){
            if(!Mind_Valid(i)){Cine_Stop(i);continue;}
            if(frame)Mind_Chase(v);
        }else if(frame)Cine_Sample(v,level.time-v->start);
        if(!v->count)continue;
        playerState_t *ps=&p->client->ps;
        VectorCopy(ps->origin,v->origin);
        VectorCopy(ps->viewangles,v->viewangles);
        VectorCopy(ps->velocity,v->velocity);
        v->viewheight=ps->viewheight;
        v->weapon=ps->weapon;
        v->flags=ps->pm_flags;
        v->pmType=ps->pm_type;
        v->eFlags=ps->eFlags;
        v->projected=qtrue;
        VectorCopy(v->eye,ps->origin);
        VectorCopy(v->angles,ps->viewangles);
        if(v->puppet)ps->viewangles[PITCH]+=2.f; // converge on the aim line at mid-range
        VectorClear(ps->velocity);
        ps->viewheight=0;
        ps->weapon=WP_NONE;
        // Suppress third-person offset and the predicted body only in this viewer's
        // snapshot. The shared world entity and actual team remain unchanged.
        ps->pm_type=PM_SPECTATOR;
        ps->eFlags|=EF_NODRAW;
        ps->pm_flags|=PMF_FOLLOW;
    }
}
void SP_lmd_camera(gentity_t *ent){
    ent->use=Cine_Use;
    ent->r.svFlags|=SVF_NOCLIENT;
    G_SetOrigin(ent,ent->s.origin);
}
