#include "Lmd_HiRuns.h"

// One rescue per live client slot. Reset on spawn, disconnect and map init.
// partner is slot+1. The downed side owns consent and the deadline.
enum { R_OFF, R_CALL, R_WAIT, R_MARK, R_NEAR, R_DRAG, R_PULL, R_AID, R_RECEIVE, R_BLOCK, R_HIT, R_UP, R_SAVED, R_DEAD };
enum { AID_POSE_DELAY=300 };

// Sample durations once so a cvar change never moves an active deadline.
static int RescueDuration(float seconds,int fallback){
    if(!(seconds>0))return fallback;
    return (int)(Com_Clamp(.1f,3600.f,seconds)*1000.f+.5f);
}
static int RescueForcedDeadline(const gclient_t *cl){
    if(!cl || cl->respawnTime<=0 || g_forcerespawn.integer<=0)return 0;
    long long end=cl->respawnTime+1000LL*g_forcerespawn.integer;
    return end>2147483647LL?2147483647:(int)end;
}
typedef struct {
    int diedAt,until,pausedMs,partner,start,holdMs,lastCmd,notice,noticeUntil,lastMode,lastPeer,nextHud,nextPick;
    qboolean consent,drag,pressed,consume,respawnHeld;
    rescueLoadout_t loadout;
} rescue_t;
static rescue_t rescues[MAX_CLIENTS];
static int nextRescueScan;
extern vec3_t playerMins,playerMaxs;

static qboolean RescueEnabled(void){
    return lmd_rescue.integer && !level.intermissiontime &&
        (g_gametype.integer==GT_FFA || g_gametype.integer==GT_TEAM);
}
static qboolean RescuePlayer(gentity_t *p){
    return p && p->s.number>=0 && p->s.number<level.maxclients && p->inuse && p->client &&
        p->client->pers.connected==CON_CONNECTED && !(p->r.svFlags&SVF_BOT) &&
        p->client->sess.sessionTeam!=TEAM_SPECTATOR && !p->client->ps.m_iVehicleNum &&
        !p->client->ps.emplacedIndex && !p->client->noclip && !duelInProgress(&p->client->ps) &&
        !p->client->ps.fallingToDeath && !(p->client->ps.eFlags&(EF_DISINTEGRATION|EF_NODRAW)) &&
        !(p->client->ps.eFlags2&(EF2_SHIP_DEATH|EF2_HELD_BY_MONSTER));
}
static void RescueNotice(int i,int mode){
    rescues[i].notice=mode;
    rescues[i].noticeUntil=level.time+1400;
}
// Preserve the remaining window, including between the last frame and
// an interruption. Move its origin too so the HUD fraction stays constant.
static void RescueRefreshWindow(rescue_t *patient){
    if(!patient->pausedMs)return;
    int end=level.time>2147483647-patient->pausedMs?2147483647:level.time+patient->pausedMs;
    patient->diedAt+=end-patient->until;
    patient->until=end;
}
static void RescueRelease(int i){
    rescue_t *s=&rescues[i];
    int j=s->partner-1;
    if(j<0)return;
    s->partner=s->start=s->drag=0;
    if(rescues[j].partner==i+1){
        rescue_t *patient=s->until?s:&rescues[j];
        RescueRefreshWindow(patient);
        patient->pausedMs=0;
        rescues[j].partner=rescues[j].start=rescues[j].drag=0;
    }
    int helper=s->until?j:i;
    gclient_t *cl=g_entities[helper].client;
    if(cl && cl->ps.forceHandExtend==HANDEXTEND_DRAGGING){
        cl->ps.forceHandExtend=HANDEXTEND_WEAPONREADY;
        cl->ps.forceHandExtendTime=level.time;
    }
}
qboolean Rescue_Pending(int i){
    return i>=0 && i<MAX_CLIENTS && rescues[i].until!=0;
}
static void Rescue_Reset(int i){
    if(i<0 || i>=MAX_CLIENTS)return;
    RescueRelease(i);
    if(rescues[i].lastMode && Lmd_RescueVersion(&g_entities[i]))
        trap_SendServerCommand(i,"lmdpanel rescue 0 -1 0 0");
    memset(&rescues[i],0,sizeof(rescues[i]));
}
void Rescue_Clear(int i){
    qboolean abandoned=Rescue_Pending(i);
    Rescue_Reset(i);
    if(abandoned)HiRuns_PlayerDied(&g_entities[i]);
}
static void Rescue_SaveLoadout(rescueLoadout_t *out,const gclient_t *cl){
    const playerState_t *ps=&cl->ps;
    out->account=cl->pers.Lmd.account;
    out->character=cl->pers.Lmd.character;
    out->team=cl->sess.sessionTeam;
    out->weapons=cl->Lmd.targetWeaponsUsed;
    out->powers=cl->Lmd.targetFpUsed;
    if(out->weapons){
        out->mask=ps->stats[STAT_WEAPONS];
        memcpy(out->ammo,ps->ammo,sizeof(out->ammo));
        out->pickups=cl->Lmd.canPickUpWeapons;
        out->lockSaber=cl->Lmd.lockSaber;
        out->weapon=ps->weapon;
        out->stance=ps->fd.saberAnimLevel;
        out->base=ps->fd.saberAnimLevelBase;
        out->draw=ps->fd.saberDrawAnimLevel;
        out->sessionStyle=cl->sess.saberLevel;
        out->holstered=ps->saberHolstered;
    }
    if(out->powers){
        out->known=ps->fd.forcePowersKnown;
        memcpy(out->levels,ps->fd.forcePowerLevel,sizeof(out->levels));
        // Enlightenment temporarily replaces levels and grants extra known powers.
        if(ps->fd.forceUsingAdded){
            memcpy(out->levels,ps->fd.forcePowerBaseLevel,sizeof(out->levels));
            for(int i=0;i<NUM_FORCE_POWERS;i++){
                if(!out->levels[i])out->known&=~(1<<i);
            }
        }
        // Re-evaluate the current jump restriction at the rescue location.
        if(cl->Lmd.backupJumpLevel)out->levels[FP_LEVITATION]=cl->Lmd.backupJumpLevel;
        out->selected=ps->fd.forcePowerSelected;
        out->regen=cl->Lmd.customForceRegenSpeedMultiplier;
    }
}

// Consume before spawn clears this slot. A blocked rescue never reaches this point.
rescueLoadout_t Rescue_TakeLoadout(gentity_t *body){
    int i=body->s.number;
    rescueLoadout_t empty={0};
    if(!Rescue_Pending(i))return empty;
    rescueLoadout_t saved=rescues[i].loadout;
    Rescue_Reset(i);
    const gclient_t *cl=body->client;
    if(saved.account!=cl->pers.Lmd.account || saved.character!=cl->pers.Lmd.character ||
       saved.team!=cl->sess.sessionTeam)return empty;
    return saved;
}

void Rescue_ApplyLoadout(gentity_t *body,const rescueLoadout_t *saved){
    gclient_t *cl=body->client;
    playerState_t *ps=&cl->ps;
    if(saved->weapons){
        cl->Lmd.targetWeaponsUsed=qtrue;
        cl->Lmd.canPickUpWeapons=saved->pickups;
        cl->Lmd.lockSaber=saved->lockSaber;
        ps->stats[STAT_WEAPONS]=saved->mask;
        memcpy(ps->ammo,saved->ammo,sizeof(saved->ammo));
        int weapon=saved->weapon;
        if(weapon<=WP_NONE || weapon>=WP_NUM_WEAPONS || !(saved->mask&(1<<weapon))){
            weapon=WP_NONE;
            for(int w=1;w<WP_NUM_WEAPONS;w++){
                if(saved->mask&(1<<w)){weapon=w;break;}
            }
        }
        body->s.weapon=ps->weapon=cl->pers.cmd.weapon=weapon;
        ps->weaponstate=WEAPON_READY;
        ps->weaponTime=0;
        ps->fd.saberAnimLevel=saved->stance;
        ps->fd.saberAnimLevelBase=saved->base;
        ps->fd.saberDrawAnimLevel=saved->draw;
        cl->sess.saberLevel=saved->sessionStyle;
        cl->saberCycleQueue=0;
        ps->saberHolstered=saved->holstered;
    }
    if(saved->powers){
        cl->Lmd.targetFpUsed=qtrue;
        cl->Lmd.customForceRegenSpeedMultiplier=saved->regen;
        ps->fd.forcePowersKnown=saved->known;
        memcpy(ps->fd.forcePowerLevel,saved->levels,sizeof(saved->levels));
        ps->fd.forceUsingAdded=0;
        memcpy(ps->fd.forcePowerBaseLevel,saved->levels,sizeof(saved->levels));
        ps->fd.forcePowerSelected=saved->selected;
    }
}
void Rescue_Death(gentity_t *p,int mod){
    int i=p->s.number;
    if(i<0 || i>=MAX_CLIENTS)return;
    Rescue_Clear(i);
    if(!RescueEnabled() || !RescuePlayer(p) || mod==MOD_SUICIDE || mod==MOD_TELEFRAG ||
       mod==MOD_TRIGGER_HURT || mod==MOD_LAVA || mod==MOD_SLIME || mod==MOD_WATER ||
       mod==MOD_FALLING || p->client->noCorpse)return;
    rescue_t *s=&rescues[i];
    Rescue_SaveLoadout(&s->loadout,p->client);
    s->diedAt=level.time;
    int window=RescueDuration(lmd_rescueTime.value,60000);
    s->until=level.time>2147483647-window?2147483647:level.time+window;
    s->consent=g_gametype.integer==GT_TEAM;
    s->pressed=!!(p->client->pers.cmd.buttons&BUTTON_USE);
    s->respawnHeld=!!(p->client->pers.cmd.buttons&(BUTTON_ATTACK|BUTTON_USE_HOLDABLE));
}
void Rescue_Hurt(gentity_t *p){
    int i=p->s.number;
    if(i<0 || i>=MAX_CLIENTS || !rescues[i].partner || rescues[i].until)return;
    RescueRelease(i);
    RescueNotice(i,R_HIT);
}
static qboolean RescueHelper(gentity_t *p){
    return RescuePlayer(p) && p->health>0 && p->client->ps.pm_type==PM_NORMAL &&
        !p->client->jetPackOn && p->client->bodyGrabIndex==ENTITYNUM_NONE &&
        (p->client->ps.forceHandExtend==HANDEXTEND_NONE || p->client->ps.forceHandExtend==HANDEXTEND_DRAGGING);
}
static qboolean RescueVisible(gentity_t *p,gentity_t *body,float range,qboolean aim){
    rescue_t *s=&rescues[body->s.number];
    if(!s->consent || s->until<=level.time || !RescuePlayer(body) || body->health>0 ||
       (g_gametype.integer==GT_TEAM && p->client->sess.sessionTeam!=body->client->sess.sessionTeam) ||
       DistanceSquared(p->client->ps.origin,body->client->ps.origin)>range*range)return qfalse;
    vec3_t eye,point,dir,forward;
    VectorCopy(p->client->ps.origin,eye);eye[2]+=p->client->ps.viewheight;
    VectorCopy(body->client->ps.origin,point);point[2]-=12;
    if(aim){
        VectorSubtract(point,eye,dir);VectorNormalize(dir);
        AngleVectors(p->client->ps.viewangles,forward,NULL,NULL);
        if(DotProduct(dir,forward)<.91f)return qfalse;
    }
    trace_t tr;
    trap_Trace(&tr,eye,NULL,NULL,point,p->s.number,MASK_SOLID);
    return !tr.startsolid && tr.fraction==1;
}
static int RescuePick(gentity_t *p,qboolean aim){
    if(!RescueHelper(p))return -1;
    int best=-1;
    float dist=aim?80:600;
    for(int j=0;j<level.maxclients;j++){
        if(!rescues[j].until || rescues[j].partner || !RescueVisible(p,&g_entities[j],dist,aim))continue;
        best=j;dist=Distance(p->client->ps.origin,g_entities[j].client->ps.origin);
    }
    return best;
}
qboolean Rescue_Busy(int i){
    return i>=0 && i<MAX_CLIENTS && rescues[i].partner && !rescues[i].until;
}
void Rescue_Input(gentity_t *p,usercmd_t *cmd){
    int i=p->s.number;
    if(i<0 || i>=MAX_CLIENTS || !RescueEnabled())return;
    rescue_t *s=&rescues[i];
    qboolean use=!!(cmd->buttons&BUTTON_USE);
    qboolean tap=use && !s->pressed;
    s->pressed=use;
    s->lastCmd=level.time;
    if(s->until){
        // A button held through the killing blow should not cause an accidental respawn.
        if(s->respawnHeld){
            if(!(cmd->buttons&(BUTTON_ATTACK|BUTTON_USE_HOLDABLE)))s->respawnHeld=qfalse;
            cmd->buttons&=~(BUTTON_ATTACK|BUTTON_USE_HOLDABLE);
        }
        if(tap){
            s->consent=!s->consent;
            if(!s->consent)RescueRelease(i);
        }
        cmd->buttons&=~BUTTON_USE;
        return;
    }
    // A held Use can acquire a casualty as soon as aim and consent line up.
    // Once acquired, interruptions still require a fresh press.
    if(use && (tap || level.time>=s->nextPick) && !s->partner && !s->consume &&
       !(cmd->buttons&(BUTTON_ATTACK|BUTTON_ALT_ATTACK|BUTTON_TALK))){
        s->nextPick=level.time+100;
        int j=RescuePick(p,qtrue);
        if(j>=0){
            s->partner=j+1;rescues[j].partner=i+1;
            rescues[j].pausedMs=rescues[j].until-level.time;
            s->consume=qtrue;s->start=level.time;
            s->holdMs=RescueDuration(lmd_reviveTime.value,8000);
            s->noticeUntil=0;
        }
    }
    if(!use){
        if(s->partner)RescueRelease(i);
        s->consume=qfalse;
    }
    if(s->consume || s->partner)cmd->buttons&=~BUTTON_USE;
    if(!s->partner)return;
    cmd->buttons&=~(BUTTON_ATTACK|BUTTON_ALT_ATTACK|BUTTON_FORCEPOWER|BUTTON_USE_HOLDABLE);
    if(cmd->upmove>0)cmd->upmove=0;
    // Movement changes the pose and pulls the body, never the hold timer.
    if(cmd->forwardmove || cmd->rightmove){
        s->drag=qtrue;
    }else if(s->drag){
        s->drag=qfalse;
        if(p->client->ps.forceHandExtend==HANDEXTEND_DRAGGING){
            p->client->ps.forceHandExtend=HANDEXTEND_NONE;
            p->client->ps.forceHandExtendTime=0;
        }
    }
    if(s->drag){
        p->client->ps.forceHandExtend=HANDEXTEND_DRAGGING;
        p->client->ps.forceHandExtendTime=level.time+300;
    }else if(level.time-s->start>=AID_POSE_DELAY){
        cmd->upmove=-127;
        p->client->ps.weaponTime=max(p->client->ps.weaponTime,200);
        if(p->client->ps.torsoAnim!=BOTH_BUTTON_HOLD)
            G_SetAnim(p,SETANIM_TORSO,BOTH_BUTTON_HOLD,SETANIM_FLAG_OVERRIDE|SETANIM_FLAG_HOLD,120);
        p->client->ps.torsoTimer=220;
    }
}
static qboolean RescueSafe(const vec3_t pos,int slot){
    vec3_t feet,lo,hi;
    int hits[MAX_GENTITIES];
    VectorCopy(pos,feet);feet[2]+=DEFAULT_MINS_2+2;
    if(trap_PointContents(feet,slot)&(CONTENTS_LAVA|CONTENTS_SLIME|CONTENTS_NODROP))return qfalse;
    VectorAdd(pos,playerMins,lo);VectorAdd(pos,playerMaxs,hi);
    int n=trap_EntitiesInBox(lo,hi,hits,ARRAY_LEN(hits));
    for(int k=0;k<n;k++){
        gentity_t *e=&g_entities[hits[k]];
        if(e->classname && (!Q_stricmp(e->classname,"trigger_hurt") || !Q_stricmp(e->classname,"trigger_teleport")) &&
           trap_EntityContact(lo,hi,e))return qfalse;
    }
    return qtrue;
}
static qboolean RescuePull(gentity_t *p,gentity_t *body){
    // Follow the line of tension rather than teleporting on camera turns.
    vec3_t dir,end,high={15,15,-8};
    playerState_t *ps=&body->client->ps;
    VectorSubtract(p->client->ps.origin,ps->origin,dir);dir[2]=0;
    float distance=VectorNormalize(dir);
    if(distance<=42)return qtrue;
    float step=Com_Clamp(0,0.08f,(level.time-level.previousTime)*.001f);
    VectorMA(ps->origin, min(distance-42,step*185),dir,end);
    trace_t tr;
    int slot=body->s.number;
    trap_Trace(&tr,ps->origin,playerMins,high,end,slot,MASK_PLAYERSOLID&~CONTENTS_BODY);
    if(tr.startsolid || tr.allsolid)return qfalse;
    if(tr.fraction<1){
        // Try the same step height as player movement. Sweep all three legs
        // with the prone hull so the body cannot pass through a wall or lintel.
        vec3_t raised;
        VectorCopy(ps->origin,raised);
        raised[2]+=STEPSIZE;
        trap_Trace(&tr,ps->origin,playerMins,high,raised,slot,MASK_PLAYERSOLID&~CONTENTS_BODY);
        if(tr.startsolid || tr.allsolid || tr.fraction<=0)return qfalse;
        VectorCopy(tr.endpos,raised);
        end[2]=raised[2];
        trap_Trace(&tr,raised,playerMins,high,end,slot,MASK_PLAYERSOLID&~CONTENTS_BODY);
        if(tr.startsolid || tr.allsolid || tr.fraction<1)return qfalse;
    }
    vec3_t floor;
    VectorCopy(end,floor);floor[2]=ps->origin[2]-20;
    trap_Trace(&tr,end,playerMins,high,floor,slot,MASK_PLAYERSOLID&~CONTENTS_BODY);
    if(tr.startsolid || tr.fraction>=1 || tr.plane.normal[2]<.7f || !RescueSafe(tr.endpos,slot))return qfalse;
    VectorCopy(tr.endpos,ps->origin);
    VectorClear(ps->velocity);
    VectorCopy(ps->origin,body->r.currentOrigin);
    VectorCopy(ps->origin,body->s.pos.trBase);
    trap_LinkEntity(body);
    return qtrue;
}
static qboolean RescueSpot(int slot,const vec3_t start,vec3_t pos){
    trace_t tr;
    vec3_t floor;
    VectorCopy(start,floor);floor[2]-=16;
    trap_Trace(&tr,start,playerMins,playerMaxs,floor,slot,MASK_PLAYERSOLID);
    if(tr.startsolid || tr.allsolid || tr.fraction==1 || tr.plane.normal[2]<.7f ||
        tr.entityNum<MAX_CLIENTS)return qfalse;
    VectorCopy(tr.endpos,pos);
    // A floor hit at fraction zero ends OpenJK's trace before entity tests.
    trap_Trace(&tr,pos,playerMins,playerMaxs,pos,slot,MASK_PLAYERSOLID);
    return !tr.startsolid && !tr.allsolid && tr.fraction==1 && RescueSafe(pos,slot);
}
static qboolean RescueRoom(gentity_t *body,vec3_t pos){
    static const float dirs[][2]={{1,0},{-1,0},{0,1},{0,-1},
        {.7071f,.7071f},{-.7071f,.7071f},{.7071f,-.7071f},{-.7071f,-.7071f}};
    const float *origin=body->client->ps.origin;
    int slot=body->s.number;
    if(RescueSpot(slot,origin,pos))return qtrue;

    // Sweep the prone hull so the fallback cannot cross walls. Only ignore
    // players during this sweep. Each destination needs full standing room.
    vec3_t start,end,high={15,15,-8},inset;
    trace_t tr;
    // A corpse slightly embedded in the floor starts every full sweep solid.
    // Trim only the bottom two units for the upward clearance check. All
    // horizontal sweeps and the final ground/occupancy checks use full feet.
    VectorCopy(playerMins,inset);
    inset[2]+=2;
    VectorCopy(origin,start);start[2]+=2;
    trap_Trace(&tr,origin,inset,high,start,slot,MASK_PLAYERSOLID&~CONTENTS_BODY);
    if(tr.startsolid || tr.allsolid)return qfalse;
    VectorCopy(tr.endpos,start);
    if(RescueSpot(slot,start,pos))return qtrue;
    for(int radius=10;radius<=40;radius+=10){
        for(int k=0;k<ARRAY_LEN(dirs);k++){
            VectorCopy(start,end);
            end[0]+=radius*dirs[k][0];
            end[1]+=radius*dirs[k][1];
            trap_Trace(&tr,start,playerMins,high,end,slot,MASK_PLAYERSOLID&~CONTENTS_BODY);
            if(!tr.startsolid && !tr.allsolid && tr.fraction==1 && RescueSpot(slot,end,pos))
                return qtrue;
        }
    }
    return qfalse;
}
static void RescueUpdate(int i){
    rescue_t *s=&rescues[i];
    int j=s->partner-1;
    gentity_t *p=&g_entities[i], *body=&g_entities[j];
    if(!RescueHelper(p) || level.time-s->lastCmd>500 || rescues[j].partner!=i+1 ||
       !RescueVisible(p,body,100,qfalse)){
        RescueRelease(i);return;
    }
    // A blocked pull leaves the body in its last safe spot. Keep administering
    // aid while in reach and in sight. Standing clearance is checked below.
    if(s->drag)RescuePull(p,body);
    if(level.time-s->start<s->holdMs || p->client->ps.groundEntityNum==ENTITYNUM_NONE)return;
    vec3_t pos;
    if(!RescueRoom(body,pos)){
        G_LogPrintf("Rescue blocked: map %s, slot %d at %.2f %.2f %.2f, helper %d at %.2f %.2f %.2f\n",
            level.rawmapname,j,body->client->ps.origin[0],body->client->ps.origin[1],body->client->ps.origin[2],
            i,p->client->ps.origin[0],p->client->ps.origin[1],p->client->ps.origin[2]);
        RescueRelease(i);RescueNotice(i,R_BLOCK);return;
    }
    // Only an in-place revival may carry an active attempt into the new life.
    ClientRevive(body,pos);
    if(body->health<=0){
        HiRuns_PlayerDied(body);
        return;
    }
    HiRuns_PlayerRevived(body);
    G_SetAnim(body,SETANIM_BOTH,BOTH_GETUP1,SETANIM_FLAG_OVERRIDE|SETANIM_FLAG_HOLD,100);
    body->client->ps.weaponTime=max(body->client->ps.weaponTime,body->client->ps.torsoTimer);
    RescueNotice(i,R_SAVED);RescueNotice(j,R_UP);
    G_Sound(body,CHAN_AUTO,G_SoundIndex("sound/items/use_bacta.wav"));
}
static qboolean RescueDeadHud(gentity_t *p){
    return p->inuse && p->client && p->client->pers.connected==CON_CONNECTED &&
        p->client->ps.pm_type==PM_DEAD && p->client->sess.sessionTeam!=TEAM_SPECTATOR &&
        !level.intermissiontime && (g_gametype.integer==GT_FFA || g_gametype.integer==GT_TEAM) &&
        Lmd_RescueVersion(p)>=3;
}
static void RescueHud(int i){
    static const char *const prompts[]={"","Use to request rescue","Help requested. Use to cancel",
        "Someone nearby needs help","Hold Use to revive. Move to drag.","Keep holding Use to revive.",
        "Being moved. Use to cancel","Hold Use to revive. Move to drag.","Being revived","Blocked. Move to open ground",
        "Revive interrupted by damage","Revived","Rescue complete"};
    rescue_t *s=&rescues[i];
    int mode=R_OFF,peer=s->partner-1,end=s->until,start=0;
    gentity_t *p=&g_entities[i];
    if(!p->inuse || !p->client || p->client->pers.connected!=CON_CONNECTED)return;
    int version=Lmd_RescueVersion(p);
    int forced=RescueForcedDeadline(p->client);
    if(s->until){
        mode=s->consent?R_WAIT:R_CALL;
        if(peer>=0){
            start=rescues[peer].start;
            mode=R_RECEIVE;
        }
    }else if(RescueDeadHud(p)){
        mode=R_DEAD;
        start=RescueEnabled()?0:-1; // No progress clock. Distinguish disabled rescue from ineligible deaths.
    }
    else if(peer>=0){
        mode=R_AID;start=s->start;end=rescues[peer].until;
    }else if(s->noticeUntil>level.time)mode=s->notice;
    else if(RescueEnabled()){
        peer=RescuePick(p,qtrue);
        if(peer>=0)mode=R_NEAR;
        else if((peer=RescuePick(p,qfalse))>=0)mode=R_MARK;
        if(peer>=0)end=rescues[peer].until;
    }
    if(mode==s->lastMode && (!mode || (peer==s->lastPeer && s->nextHud>level.time)))return;
    s->lastMode=mode;s->lastPeer=peer;s->nextHud=level.time+1000;
    // Graphical clients expire a panel at its deadline. During aid the
    // progress clock replaces the countdown, even for a last-instant grab.
    int windowEnd=end;
    if(version && (mode==R_RECEIVE || mode==R_AID) && end-level.time<1750 &&
       level.time<2147483647-1750)end=level.time+1750;
    if(version>=4 && end){
        const rescue_t *patient=s->until?s:&rescues[peer];
        int hold=mode==R_AID?s->holdMs:mode==R_RECEIVE?rescues[peer].holdMs:0;
        trap_SendServerCommand(i,va("lmdpanel rescue %d %d %d %d hold %d %d %d",
            mode,peer,end,start,s->until?forced:-1,windowEnd-patient->diedAt,hold));
    }else if(version>=3 && (s->until || mode==R_DEAD))
        trap_SendServerCommand(i,va("lmdpanel rescue %d %d %d %d hold %d",mode,peer,end,start,forced));
    else if(version>=2)
        trap_SendServerCommand(i,va("lmdpanel rescue %d %d %d %d hold",mode,peer,end,start));
    else if(version==1 && (s->until || !mode))
        trap_SendServerCommand(i,va("lmdpanel rescue %d %d %d %d",mode,peer,end,start));
    else if(mode){
        if(s->until && forced)trap_SendServerCommand(i,va("cp \"^5%s  ^7%ds\nForced respawn in %ds\"",prompts[mode],max(0,(end-level.time+999)/1000),max(0,(forced-level.time+999)/1000)));
        else if(end)trap_SendServerCommand(i,va("cp \"^5%s  ^7%ds\"",prompts[mode],max(0,(end-level.time+999)/1000)));
        else trap_SendServerCommand(i,va("cp \"^5%s\"",prompts[mode]));
    }
}
void Rescue_Frame(void){
    qboolean active=qfalse;
    for(int i=0;i<level.maxclients;i++){
        rescue_t *s=&rescues[i];
        if(s->until){
            gentity_t *p=&g_entities[i];
            RescueRefreshWindow(s);
            int forced=RescueForcedDeadline(p->client);
            if(forced && forced<s->until){
                s->until=forced;
                if(s->pausedMs)s->pausedMs=max(0,forced-level.time);
            }
            if(!RescueEnabled() || !RescuePlayer(p) || p->health>0 || s->until<=level.time ||
                p->client->noCorpse)Rescue_Clear(i);
            else active=qtrue;
        }
    }
    for(int i=0;i<level.maxclients;i++)if(Rescue_Busy(i))RescueUpdate(i);
    if(level.time<nextRescueScan)return;
    nextRescueScan=level.time+100;
    for(int i=0;i<level.maxclients;i++)
        if(active || RescueDeadHud(&g_entities[i]) || rescues[i].lastMode || rescues[i].noticeUntil>level.time)RescueHud(i);
}
