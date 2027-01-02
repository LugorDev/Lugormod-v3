// Terminal conversations are private, single-use server sessions. The client
// sends only a serial and a zero-based choice, never an entity or target name.
typedef struct {
    unsigned serial,generation;
    int entity,opened;
    qboolean frozen,hadGod;
    vec3_t origin;
    Account_t *account;
    Character_t *character;
} terminalDialogue_t;
static terminalDialogue_t terminalDialogs[MAX_CLIENTS];
static unsigned terminalSerial,terminalGeneration[MAX_GENTITIES];

void lmd_menu_exit(gentity_t *p);
void lmd_menu_enter(gentity_t *p,gentity_t *menu);
void lmd_terminal_use(gentity_t *self,gentity_t *other,gentity_t *activator);

static void TerminalStop(gentity_t *p,qboolean release){
    int slot=p->s.number;
    if(slot<0 || slot>=MAX_CLIENTS)return;
    terminalDialogue_t d=terminalDialogs[slot];
    if(!d.serial)return;
    memset(&terminalDialogs[slot],0,sizeof(d));
    trap_SendServerCommand(slot,va("jof_dialogue stop %u",d.serial));
    if(release && d.frozen && p->client && p->client->Lmd.lmdMenu.entityNum==d.entity){
        lmd_menu_exit(p);
        if(d.hadGod)p->flags|=FL_GODMODE;
    }
}
void Lmd_TerminalDisconnect(int slot){
    if(slot>=0 && slot<MAX_CLIENTS) memset(&terminalDialogs[slot],0,sizeof(terminalDialogs[slot]));
}
// Read userinfo only on use. The normal panel hello may be throttled on join.
static qboolean TerminalSupported(gentity_t *p){
    if(!p || !p->client || p->s.number<0 || p->s.number>=MAX_CLIENTS)return qfalse;
    if(Lmd_HasDialogue(p))return qtrue;
    char info[MAX_INFO_STRING];
    trap_GetUserinfo(p->s.number,info,sizeof(info));
    return !strcmp(Info_ValueForKey(info,"lmdDlg"),"1");
}
static qboolean TerminalPlayer(gentity_t *p){
    return p->client && p->inuse && p->client->pers.connected==CON_CONNECTED &&
        p->health>0 && p->client->sess.sessionTeam!=TEAM_SPECTATOR &&
        !(p->client->ps.pm_flags&PMF_FOLLOW) && !level.intermissiontime;
}
static qboolean TerminalCurrent(gentity_t *p,terminalDialogue_t *d){
    if(!d->serial || !TerminalPlayer(p) || level.time<d->opened || level.time-d->opened>=90000 ||
       d->account!=p->client->pers.Lmd.account || d->character!=p->client->pers.Lmd.character ||
       DistanceSquared(d->origin,p->r.currentOrigin)>64*64) return qfalse;
    gentity_t *menu=&g_entities[d->entity];
    return menu->inuse && menu->use==lmd_terminal_use && !(menu->flags&FL_INACTIVE) &&
        d->generation==terminalGeneration[d->entity] &&
        p->client->Lmd.lmdMenu.entityNum==(d->frozen?d->entity:0);
}
qboolean Lmd_TerminalFrame(gentity_t *p){
    if(!p || p->s.number<0 || p->s.number>=MAX_CLIENTS)return qfalse;
    terminalDialogue_t *d=&terminalDialogs[p->s.number];
    if(!d->serial)return qfalse;
    if(!TerminalCurrent(p,d)) {TerminalStop(p,qtrue);return qfalse;}
    return d->frozen;
}

// Hex keeps player names, quotes, colors and newlines out of command syntax.
// Each reliable message must fit Lugormod's 800-byte server command buffer.
static int TerminalText(const char *s,char *out,int cap){
    const char *digits="0123456789abcdef";
    int n=0;
    while(s && *s && n<cap){
        unsigned char c=(unsigned char)*s++;
        out[2*n]=digits[c>>4];out[2*n+1]=digits[c&15];n++;
    }
    out[2*n]=0;
    if(!n){out[0]='-';out[1]=0;}
    return n;
}
static const char *TerminalLabel(gentity_t *p,char *text){
    if(!strpbrk(text,"@\\"))return text;
    return lmd_processMessagePlaceholders(p,text,NULL);
}
static void TerminalOpen(gentity_t *p,gentity_t *menu){
    int slot=p->s.number;
    terminalDialogue_t *d=&terminalDialogs[slot];
    TerminalStop(p,qtrue);
    if(!++terminalSerial)++terminalSerial;
    d->serial=terminalSerial;
    d->entity=menu->s.number;
    d->generation=terminalGeneration[d->entity];
    d->account=p->client->pers.Lmd.account;
    d->character=p->client->pers.Lmd.character;
    d->opened=level.time;
    d->frozen=(menu->spawnflags&4)!=0;
    d->hadGod=(p->flags&FL_GODMODE)!=0;
    VectorCopy(p->r.currentOrigin,d->origin);
    if(d->frozen) lmd_menu_enter(p,menu);
    char speaker[127],text[641],body[MAX_STRING_CHARS];
    char *title=menu->Lmd.crosshairText;
    TerminalText(title && *title?title:"Terminal",speaker,63);
    Q_strncpyz(body,menu->message && *menu->message?
        TerminalLabel(p,menu->message):"Choose an option.",sizeof(body));
    int offset=TerminalText(body,text,288);
    trap_SendServerCommand(slot,va("jof_dialogue begin %u %s %s lmd",d->serial,speaker,text));
    while(body[offset]){
        offset+=TerminalText(body+offset,text,320);
        trap_SendServerCommand(slot,va("jof_dialogue more %u %s",d->serial,text));
    }
    for(int i=0;i<menu->count && i<6;i++){
        char *choice=menu->GenericStrings[i];
        TerminalText(choice && *choice?TerminalLabel(p,choice):"Unavailable",text,159);
        trap_SendServerCommand(slot,va("jof_dialogue choice %u %d %s",d->serial,i,text));
    }
    trap_SendServerCommand(slot,va("jof_dialogue show %u",d->serial));
}
static void TerminalAnswer(gentity_t *p,int choice){
    terminalDialogue_t *d=&terminalDialogs[p->s.number];
    if(!TerminalCurrent(p,d)){TerminalStop(p,qtrue);return;}
    gentity_t *menu=&g_entities[d->entity];
    if(choice<0){
        if(d->frozen && menu->Lmd.cancelsnd && *menu->Lmd.cancelsnd)
            G_ClientSound(p,CHAN_AUTO,G_SoundIndex(menu->Lmd.cancelsnd));
        TerminalStop(p,qtrue);return;
    }
    if(choice>=6 || choice>=menu->count || !menu->GenericStrings[choice] || !PlayerUseableCheck(menu,p)){
        TerminalStop(p,qtrue);return;
    }
    const char *targets[]={menu->target,menu->target2,menu->target3,menu->target4,menu->target5,menu->target6};
    char target[MAX_STRING_CHARS],global[MAX_STRING_CHARS];
    Q_strncpyz(target,targets[choice]?targets[choice]:"",sizeof(target));
    Q_strncpyz(global,menu->GenericStrings[8]?menu->GenericStrings[8]:"",sizeof(global));
    if(d->frozen && menu->Lmd.selectsnd && *menu->Lmd.selectsnd)
        G_ClientSound(p,CHAN_AUTO,G_SoundIndex(menu->Lmd.selectsnd));
    // Release first so an output can start the next terminal or trainer.
    unsigned generation=d->generation;
    int id=d->entity;
    TerminalStop(p,qtrue);
    if(*target)G_UseTargets2(menu,p,target);
    if(*global && menu->inuse && menu->use==lmd_terminal_use && terminalGeneration[id]==generation)
        G_UseTargets2(menu,p,global);
}
void Lmd_TerminalResponse(gentity_t *p){
    if(!p || p->s.number<0 || p->s.number>=MAX_CLIENTS || trap_Argc()!=3)return;
    char token[24],answer[16];
    trap_Argv(1,token,sizeof(token));
    trap_Argv(2,answer,sizeof(answer));
    terminalDialogue_t *d=&terminalDialogs[p->s.number];
    if(!d->serial || strcmp(token,va("%u",d->serial)))return;
    if(!strcmp(answer,"-1"))TerminalAnswer(p,-1);
    else if(answer[0]>='0' && answer[0]<='5' && !answer[1])TerminalAnswer(p,answer[0]-'0');
}
