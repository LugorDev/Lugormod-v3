#include "g_local.h"
#include "Lmd_Entities_Public.h"
#include "Lmd_Accounts_Core.h"
#include "Lmd_Accounts_Data.h"
#include "Lmd_Professions.h"
#include "Lmd_Arrays.h"
#include "Lmd_Achievements.h"
#include "Lmd_HiRuns.h"
#include <time.h>
#include <limits.h>

void Ach_ImportStats(Account_t *acc, int totals[4]);
#define MAX_ACH 192
#define MAX_ROWS 512
#define ACH_ID 32
#define PAID 1
#define PIN 2
#define IMPORT 4

typedef struct {
    char id[ACH_ID];
    int progress, unlocked, flags;
} row_t;
typedef struct { unsigned int count; row_t *rows; } journal_t;
typedef struct {
    char id[ACH_ID], title[48], text[96], category[20], event[24], icon[ACH_ID];
    int goal, rarity, points, credits, secret, announce;
} definition_t;

static definition_t defs[MAX_ACH];
static int total, module = -1;
static const char *rarities[] = {"common","uncommon","rare","epic","legendary","mythic"};
static const int points[] = {5,10,25,50,100,250};
static vmCvar_t protocol;
static int version;
typedef struct {
    int account, nextSend, nextScan, nextCommand, streak, duelStreak;
    Character_t *hudCharacter;
    int questNext,questTime;
    unsigned int questDirty;
    int nextHud, balance, rank, carried, score;
    int victim[MAX_CLIENTS], duelOpponent[MAX_CLIENTS];
    qboolean capable, catalog, ready, panel, dialogue;
    int rescue;
    byte dirty[MAX_ACH], toast[MAX_ACH];
} session_t;
static session_t sessions[MAX_CLIENTS];

static journal_t *Journal(Account_t *acc) {
    return module<0 || !acc ? NULL : Lmd_Accounts_GetAccountCategoryData(acc,module);
}
static qboolean Token(const char *id) {
    if (!id[0] || strlen(id)>=ACH_ID) return qfalse;
    for (;*id;id++)
        if (!((*id>='a' && *id<='z') || (*id>='0' && *id<='9') || *id=='_')) return qfalse;
    return qtrue;
}
static row_t *Row(journal_t *j,const char *id,qboolean create) {
    if (!j) return NULL;
    for (unsigned int i=0;i<j->count;i++)
        if (!strcmp(j->rows[i].id,id)) return &j->rows[i];
    if (!create || j->count>=MAX_ROWS || !Token(id)) return NULL;
    unsigned int n=Lmd_Arrays_AddArrayElement((void **)&j->rows,sizeof(row_t),&j->count);
    row_t *r=&j->rows[n];
    memset(r,0,sizeof(*r));
    Q_strncpyz(r->id,id,sizeof(r->id));
    return r;
}
static qboolean ParseRow(char *key,char *value,void *data,void *args) {
    row_t r={0};
    if (sscanf(value,"%31s %d %d %d",r.id,&r.progress,&r.unlocked,&r.flags)!=4 ||
        !Token(r.id) || r.progress<0 || r.unlocked<0) return qfalse;
    row_t *dst=Row(data,r.id,qtrue);
    if (!dst) return qfalse;
    *dst=r;
    return qtrue;
}
static DataWriteResult_t WriteRow(void *data,char key[],int ks,char value[],int vs,void **state,void *args) {
    journal_t *j=data;
    if (!j->count) return DWR_NODATA;
    if (!*state) *state=G_Alloc(sizeof(int));
    int *i=*state;
    row_t *r=&j->rows[(*i)++];
    Com_sprintf(value,vs,"%s %d %d %d",r->id,r->progress,r->unlocked,r->flags);
    if (*i<(int)j->count) return DWR_CONTINUE;
    G_Free(*state);
    *state=NULL;
    return DWR_COMPLETE;
}
static void FreeJournal(void *data) {
    journal_t *j=data;
    Lmd_Arrays_RemoveAllElements((void **)&j->rows);
    j->count=0;
}
#define AchFields_Base(_m) _m##_FUNC(achievement, ParseRow, WriteRow, NULL)
AchFields_Base(DEFINE_FIELD_PRE)
DATAFIELDS_BEGIN(AchFields)
AchFields_Base(DEFINE_FIELD_LIST)
DATAFIELDS_END
static accDataModule_t accountModule = {
    AchFields, DATAFIELDS_COUNT(AchFields), sizeof(journal_t), NULL, FreeJournal, NULL
};

typedef struct {
    const char *event,*category,*title,*text;
    int goals[5];
} series_t;
static const series_t series[] = {
    {"kill","Combat","Hunter","Defeat opponents", {1,25,100,1000,10000}},
    {"saber","Combat","Blade dancer","Get saber kills",{1,10,50,250,1000}},
    {"melee","Combat","Bare hands","Get melee kills",{1,5,20,50,200}},
    {"rocket","Mercenary","Demolition","Get rocket kills",{1,10,25,100,500}},
    {"sniper","Mercenary","Sharpshooter","Get disruptor kills",{1,10,50,100,500}},
    {"dark","Force","Dark current","Get dark Force kills",{1,5,25,100,500}},
    {"streak","Combat","Unstoppable","Defeat opponents in one life",{3,5,10,15,25}},
    {"duel","Dueling","En garde","Play duels",{1,10,50,250,1000}},
    {"win","Dueling","Duel master","Win duels",{1,10,50,100,500}},
    {"winning","Dueling","Undefeated","Win consecutive duels",{2,3,5,10,20}},
    {"clutch","Dueling","Last breath","Win duels with under 10 HP",{1,3,10,25,50}},
    {"stash","Economy","Smuggler","Deliver stashes",{1,10,50,100,1000}},
    {"bounty","Economy","Bounty hunter","Collect bounties",{1,5,25,100,500}},
    {"run","Racing","Finish line","Complete timed runs",{1,5,25,100,500}},
    {"wealth","Economy","Fortune","Hold credits on one character",{1000,10000,100000,500000,1000000}},
    {"jedi","Force","Force adept","Reach Force user level",{2,5,10,20,40}},
    {"merc","Mercenary","Veteran","Reach mercenary level",{2,5,10,20,40}},
    {"maps","Exploration","Cartographer","Visit different maps",{2,5,10,25,50}},
    {"find","Exploration","Pathfinder","Discover unique map secrets",{1,3,5,10,25}},
    {"survivor","Secret","Against the odds","Defeat opponents while below 10 HP",{1,3,10,25,100}}
};

static int Index(const char *id) {
    for (int i=0;i<total;i++) if (!Q_stricmp(defs[i].id,id)) return i;
    return -1;
}
static void Defaults(void) {
    const char *tiers[]={"I","II","III","IV","V"};
    total=0;
    memset(defs,0,sizeof(defs));
    for (unsigned int i=0;i<ARRAY_LEN(series);i++) for(int k=0;k<5;k++) {
        const series_t *s=&series[i];
        definition_t *d=&defs[total++];
        Com_sprintf(d->id,sizeof(d->id),"%s_%d",s->event,k+1);
        Com_sprintf(d->title,sizeof(d->title),"%s %s",s->title,tiers[k]);
        if (!i && !k) Q_strncpyz(d->title,"First blood",sizeof(d->title));
        Q_strncpyz(d->event,s->event,sizeof(d->event));
        Q_strncpyz(d->category,s->category,sizeof(d->category));
        Q_strncpyz(d->text,s->text,sizeof(d->text));
        Q_strncpyz(d->icon,s->event,sizeof(d->icon));
        d->goal=s->goals[k];
        d->secret=!strcmp(d->category,"Secret");
        d->rarity=d->secret ? k+1 : k;
        d->points=points[d->rarity];
    }
}
static qboolean ValidText(const char *s) {
    for (;*s;s++) if ((unsigned char)*s<32 || *s=='"' || *s=='\\' || *s==';' || *s=='^' || *s=='%') return qfalse;
    return qtrue;
}
static qboolean ParseCatalog(char *name,char *buf) {
    const char *cursor=buf;
    const char *v;
    while ((v=COM_Parse(&cursor))[0]) {
        definition_t d={0};
        d.points=-1;
        if (strcmp(v,"{")) goto invalid;
        for (;;) {
            char key[32];
            Q_strncpyz(key,COM_Parse(&cursor),sizeof(key));
            if (!strcmp(key,"}")) break;
            v=COM_Parse(&cursor);
            if (!v[0] || !ValidText(v)) goto invalid;
#define STRFIELD(k,f) if (!Q_stricmp(key,k)) { if (strlen(v)>=sizeof(d.f)) goto invalid; Q_strncpyz(d.f,v,sizeof(d.f)); continue; }
            STRFIELD("id",id)
            STRFIELD("name",title)
            STRFIELD("description",text)
            STRFIELD("category",category)
            STRFIELD("event",event)
            STRFIELD("icon",icon)
#undef STRFIELD
            if (!Q_stricmp(key,"rarity")) {
                int i;
                for (i=0;i<6;i++) if (!Q_stricmp(v,rarities[i])) break;
                if (i==6) goto invalid;
                d.rarity=i;
                continue;
            }
            char *end;
            long number=strtol(v,&end,10);
            if (*end || number<0 || number>100000000) goto invalid;
            if (!Q_stricmp(key,"requirement")) d.goal=number;
            else if (!Q_stricmp(key,"points")) d.points=number;
            else if (!Q_stricmp(key,"credits")) d.credits=number;
            else if (!Q_stricmp(key,"hidden")) d.secret=number!=0;
            else if (!Q_stricmp(key,"announce")) d.announce=number!=0;
            else goto invalid;
        }
        if (!Token(d.id) || !strncmp(d.id,"sys_",4) || !Token(d.event) || !d.goal ||
            !d.title[0] || !d.category[0] || !d.text[0] || d.points>10000 ||
            (d.icon[0] && !Token(d.icon))) goto invalid;
        qboolean known=!strcmp(d.event,"trigger");
        for (int i=0;i<(int)ARRAY_LEN(series);i++) if (!strcmp(series[i].event,d.event)) known=qtrue;
        if (!known) goto invalid;
        if (d.points<0) d.points=points[d.rarity];
        if (!d.icon[0]) Q_strncpyz(d.icon,d.event,sizeof(d.icon));
        int index=Index(d.id);
        if (index<0 && total==MAX_ACH) goto invalid;
        defs[index<0?total++:index]=d;
    }
    return qtrue;
invalid:
    G_Printf("Invalid achievement in %s.ach\n",name);
    return qfalse;
}

static Account_t *Player(gentity_t *p);
#include "Lmd_Journal.inc"
static void Reload(void) {
    QuestLoad();
    Defaults();
    Lmd_Data_ProcessFiles("achievements",".ach",ParseCatalog,Q3_INFINITE);
    version++;
    G_Printf("Loaded %d achievements\n",total);
}
void Ach_Register(void) {
    module=Lmd_Accounts_AddDataCategory(&accountModule);
    Defaults();
}
void Ach_Init(void) {
    memset(sessions,0,sizeof(sessions));
    trap_Cvar_Register(&protocol,"lmdAch","1",CVAR_SERVERINFO|CVAR_ROM);
    static vmCvar_t rescueProtocol,inspectProtocol;
    trap_Cvar_Register(&inspectProtocol,"lmdInspect","1",CVAR_SERVERINFO|CVAR_ROM);
    trap_Cvar_Register(&rescueProtocol,"lmdRescueVersion","5",CVAR_SERVERINFO|CVAR_ROM);
    Reload();
}
qboolean Lmd_HasPanel(gentity_t *p) {
    return p && p->client && p->s.number>=0 && p->s.number<MAX_CLIENTS && sessions[p->s.number].panel;
}
int Lmd_RescueVersion(gentity_t *p) {
    return Lmd_HasPanel(p) ? sessions[p->s.number].rescue : 0;
}
qboolean Lmd_HasDialogue(gentity_t *p) {
    return Lmd_HasPanel(p) && sessions[p->s.number].dialogue;
}
void Ach_Disconnect(int slot) {
    Lmd_TerminalDisconnect(slot);
    if (slot>=0 && slot<MAX_CLIENTS) memset(&sessions[slot],0,sizeof(session_t));
}
static Account_t *Player(gentity_t *p) {
    if (!p || !p->client || p->s.number<0 || p->s.number>=MAX_CLIENTS ||
        p->client->pers.connected!=CON_CONNECTED || (p->r.svFlags&SVF_BOT) ||
        !p->client->pers.Lmd.character) return NULL;
    return p->client->pers.Lmd.account;
}
static void Summary(journal_t *j,int *done,int *ap,int *pins) {
    *done=*ap=*pins=0;
    for (unsigned int k=0;j && k<j->count;k++) {
        row_t *r=&j->rows[k];
        if (!r->unlocked && !(r->flags&PIN)) continue;
        int i=Index(r->id);
        if (i<0) continue;
        if (r->flags&PIN) (*pins)++;
        if (r->unlocked) { (*done)++; *ap+=defs[i].points; }
    }
}
static void Progress(gentity_t *p,int i,int value,qboolean absolute,qboolean historical) {
    Account_t *acc=Player(p);
    if (!acc || value<=0) return;
    definition_t *d=&defs[i];
    row_t *r=Row(Journal(acc),d->id,qtrue);
    if (!r || r->unlocked) return;
    if (absolute && value<=r->progress && r->progress<d->goal) return;
    r->progress=absolute ? min(value,d->goal) : r->progress+min(value,d->goal-r->progress);
    session_t *s=&sessions[p->s.number];
    Lmd_Accounts_Modify(acc);
    s->dirty[i]=1;
    if (r->progress<d->goal) return;
    r->unlocked=(int)time(NULL);
    qboolean pay=!historical && !(r->flags&PAID);
    r->flags=(r->flags&~PIN)|PAID;
    if (historical) r->flags|=IMPORT;
    if (pay && d->credits>0) {
        int credits=Accounts_GetCredits(acc);
        Accounts_SetCredits(acc,credits>INT_MAX-d->credits ? INT_MAX : credits+d->credits);
    }
    if (!historical) {
        s->toast[i]=pay?2:1;
        if (d->announce)
            trap_SendServerCommand(-1,va("print \"^3%s^7 earned %s\n\"",p->client->pers.netname,d->title));
        G_LogPrintf("Achievement %s account %d credits %d\n",d->id,Accounts_GetId(acc),pay?d->credits:0);
    }
}
static void Event(gentity_t *p,const char *event,int value,qboolean absolute,qboolean historical) {
    if (!Player(p) || value<=0) return;
    for (int i=0;i<total;i++)
        if (!strcmp(defs[i].event,event)) Progress(p,i,value,absolute,historical);
}
static qboolean Eligible(gentity_t *p) {
    return Player(p) && !(p->flags&FL_GODMODE) && !p->client->noclip &&
        !g_cheats.integer && p->client->sess.sessionTeam!=TEAM_SPECTATOR;
}
void Ach_Event(gentity_t *p,const char *event) {
    if (Eligible(p)) {
        Event(p,event,1,qfalse,qfalse);
        QuestAdvance(p,event);
    }
}
static qboolean Opponents(gentity_t *p,gentity_t *other) {
    return Eligible(p) && Player(other) && Player(p)!=Player(other) &&
        !(other->flags&FL_GODMODE) && !other->client->noclip && !OnSameTeam(p,other);
}
void Ach_Kill(gentity_t *p,gentity_t *victim,int mod) {
    if (Player(victim)) sessions[victim->s.number].streak=0;
    if (!Opponents(p,victim)) return;
    session_t *s=&sessions[p->s.number];
    int *cd=&s->victim[victim->s.number];
    if (*cd>level.time) return;
    *cd=level.time+30000;
    Ach_Event(p,"kill");
    Event(p,"streak",++s->streak,qtrue,qfalse);
    if (p->health>0 && p->health<10) Ach_Event(p,"survivor");
    switch(mod) {
    case MOD_SABER: Ach_Event(p,"saber"); break;
    case MOD_MELEE: Ach_Event(p,"melee"); break;
    case MOD_FORCE_DARK: Ach_Event(p,"dark"); break;
    case MOD_DISRUPTOR: case MOD_DISRUPTOR_SNIPER: case MOD_DISRUPTOR_SPLASH:
        Ach_Event(p,"sniper"); break;
    case MOD_ROCKET: case MOD_ROCKET_SPLASH: case MOD_ROCKET_HOMING: case MOD_ROCKET_HOMING_SPLASH:
        Ach_Event(p,"rocket"); break;
    }
}
void Ach_Duel(gentity_t *p,gentity_t *other) {
    if (Player(other)) sessions[other->s.number].duelStreak=0;
    if (!Opponents(p,other)) return;
    session_t *s=&sessions[p->s.number];
    if (s->duelOpponent[other->s.number]>level.time) return;
    s->duelOpponent[other->s.number]=level.time+30000;
    Ach_Event(p,"win");
    Event(p,"winning",++s->duelStreak,qtrue,qfalse);
    if (p->health>0 && p->health<10) Ach_Event(p,"clutch");
}
static qboolean Unique(gentity_t *p,const char *key) {
    journal_t *j=Journal(Player(p));
    if (!j || Row(j,key,qfalse)) return qfalse;
    row_t *r=Row(j,key,qtrue);
    if (!r) return qfalse;
    r->progress=1;
    PlayerAcc_Modify(p);
    return qtrue;
}
static void Attach(gentity_t *p) {
    Account_t *acc=Player(p);
    session_t *s=&sessions[p->s.number];
    int id=acc?Accounts_GetId(acc):0;
    if (s->account==id) return;
    qboolean capable=s->capable, panel=s->panel, dialogue=s->dialogue;
    int rescue=s->rescue;
    memset(s,0,sizeof(*s));
    s->capable=capable;
    s->panel=panel;
    s->dialogue=dialogue;
    s->rescue=rescue;
    s->account=id;
    if (capable) {
        trap_SendServerCommand(p->s.number,"lmdach reset");
        HiRuns_SyncTimer(p);
    }
    if (!acc) return;
    if (Unique(p,"sys_import")) {
        int stats[4]={0};
        Ach_ImportStats(acc,stats);
        Event(p,"kill",stats[0],qtrue,qtrue);
        Event(p,"duel",stats[1],qtrue,qtrue);
        Event(p,"win",stats[2],qtrue,qtrue);
        Event(p,"stash",stats[3],qtrue,qtrue);
        Event(p,"wealth",Accounts_GetCredits(acc),qtrue,qtrue);
        int prof=PlayerAcc_Prof_GetProfession(p);
        if (prof==PROF_JEDI || prof==PROF_MERC)
            Event(p,prof==PROF_JEDI?"jedi":"merc",PlayerAcc_Prof_GetLevel(p),qtrue,qtrue);
    }
    journal_t *j=Journal(acc);
    for (int i=0;i<total;i++) {
        row_t *r=Row(j,defs[i].id,qfalse);
        if (r && (r->flags&PIN)) s->dirty[i]=1;
    }
}
static void SyncRow(gentity_t *p,int i,row_t *r,int notify) {
    definition_t *d=&defs[i];
    qboolean hidden=d->secret && (!r || !r->unlocked);
    trap_SendServerCommand(p->s.number,va("lmdach row %d %d %s %d %d %d %d %d %d %d %d %d %s \"%s\" \"%s\" \"%s\"",
        version,i,hidden?"hidden":d->id,hidden||!r?0:r->progress,hidden?0:d->goal,
        r?r->unlocked:0,r?r->flags:0,d->rarity,d->points,hidden?0:d->credits,notify,d->secret,
        hidden?"lock":d->icon,hidden?"Secret":d->category,hidden?"Secret achievement":d->title,
        hidden?"Discover this achievement through play.":d->text));
}
static void Pump(gentity_t *p) {
    session_t *s=&sessions[p->s.number];
    if (s->nextSend>level.time) return;
    s->nextSend=level.time+75;
    journal_t *j=Journal(Player(p));
    if (!j) return;
    int sent=0;
    for (int pass=0;pass<2;pass++) {
        for (int i=0;i<total;i++) {
            if (pass==0 ? !s->toast[i] : !s->dirty[i]) continue;
            row_t *r=Row(j,defs[i].id,qfalse);
            if (s->capable && (s->catalog || s->ready || s->toast[i] || (r && (r->flags&PIN))))
                SyncRow(p,i,r,s->toast[i]);
            else if (s->toast[i])
                Disp(p,va("^3Achievement unlocked ^7%s ^2+%d AP  +%d CR",defs[i].title,defs[i].points,
                    s->toast[i]==2?defs[i].credits:0));
            else {
                s->dirty[i]=0;
                continue;
            }
            s->dirty[i]=s->toast[i]=0;
            if (++sent==3) return;
        }
    }
    if (s->catalog) {
        trap_SendServerCommand(p->s.number,va("lmdach end %d",version));
        s->ready=qtrue;
        s->catalog=qfalse;
    }
}
void Ach_Frame(void) {
    if (module<0 || !total) return;
    for (int slot=0;slot<level.maxclients;slot++) {
        gentity_t *p=&g_entities[slot];
        if (!p->inuse || !p->client || p->client->pers.connected!=CON_CONNECTED) continue;
        Attach(p);
        if (!Player(p)) continue;
        session_t *s=&sessions[slot];
        if (s->panel && level.time>=s->questTime &&
            ((s->questNext>0 && s->questNext<=questCount) || s->questDirty)) {
            int qi=0;
            if (s->questNext>0 && s->questNext<=questCount) qi=s->questNext++-1;
            else while (qi<questCount && !(s->questDirty&(1u<<qi))) qi++;
            if (qi>=questCount) { s->questDirty=0; continue; }
            s->questDirty&=~(1u<<qi);
            QuestSend(p,qi,QuestRow(Player(p),&quests[qi],qfalse));
            s->questTime=level.time+100;
        }
        if (s->panel && level.time>=s->nextHud) {
            s->nextHud=level.time+500;
            gentity_t *stash=p->client->Lmd.moneyStash;
            int carried=-1;
            if (stash && stash->inuse && stash->classname &&
                (!Q_stricmp(stash->classname,"lmd_stash") || !Q_stricmp(stash->classname,"money_stash")))
                carried=(stash->spawnflags&4096) ? max(0,stash->count) : 0;
            int balance=PlayerAcc_GetCredits(p), rank=PlayerAcc_Prof_GetLevel(p);
            qboolean changed=s->hudCharacter!=p->client->pers.Lmd.character;
            int score=PlayerAcc_GetScore(p);
            if (changed || score!=s->score || balance!=s->balance || rank!=s->rank || carried!=s->carried) {
                trap_SendServerCommand(slot,va("lmdpanel hud %d %d %d %d %d",changed,balance,rank,carried,score));
                s->score=score;
                s->hudCharacter=p->client->pers.Lmd.character;
                s->balance=balance;
                s->rank=rank;
                s->carried=carried;
            }
        }
        if (s->nextScan<=level.time && Eligible(p)) {
            s->nextScan=level.time+2000;
            if (level.rawmapname[0]) {
                unsigned int hash=2166136261u;
                for (char *c=level.rawmapname;*c;c++) hash=(hash^(unsigned char)*c)*16777619u;
                if (Unique(p,va("sys_map_%08x",hash))) Ach_Event(p,"maps");
            }
            int prof=PlayerAcc_Prof_GetProfession(p);
            if (prof==PROF_JEDI || prof==PROF_MERC)
                Event(p,prof==PROF_JEDI?"jedi":"merc",PlayerAcc_Prof_GetLevel(p),qtrue,qfalse);
            Event(p,"wealth",PlayerAcc_GetCredits(p),qtrue,qfalse);
        }
        Pump(p);
    }
}

static void Stats(gentity_t *p,Account_t *a) {
    int done,ap,pins;
    Summary(Journal(a),&done,&ap,&pins);
    Disp(p,va("^3%s ^7- %d/%d achievements, ^2%d AP",Accounts_GetName(a),done,total,ap));
}
static void Top(gentity_t *p) {
    Account_t *best[10]={0};
    int scores[10]={0};
    for (unsigned int i=0;i<Accounts_Count();i++) {
        Account_t *a=Accounts_Get(i);
        int n,ap,pins;
        Summary(Journal(a),&n,&ap,&pins);
        if (!ap || ap<=scores[9]) continue;
        int j=9;
        while (j && ap>scores[j-1]) { best[j]=best[j-1]; scores[j]=scores[j-1]; --j; }
        best[j]=a; scores[j]=ap;
    }
    Disp(p,"^3Achievement leaderboard");
    for(int i=0;i<10 && best[i];i++)
        Disp(p,va("^7%d. %s ^2%d AP",i+1,Accounts_GetName(best[i]),scores[i]));
}
static void List(gentity_t *p,Account_t *a,int page,qboolean recent) {
    journal_t *j=Journal(a);
    int order[MAX_ACH],n=0;
    for (int i=0;i<total;i++) {
        row_t *r=Row(j,defs[i].id,qfalse);
        if (recent && (!r || !r->unlocked)) continue;
        int k=n++;
        if (recent) while (k && Row(j,defs[order[k-1]].id,qfalse)->unlocked<r->unlocked) {
            order[k]=order[k-1]; k--;
        }
        order[k]=i;
    }
    Stats(p,a);
    int pages=(n+7)/8;
    if (page<1 || page>pages) page=1;
    for (int k=(page-1)*8;k<n && k<page*8;k++) {
        definition_t *d=&defs[order[k]];
        row_t *r=Row(j,d->id,qfalse);
        if (d->secret && (!r || !r->unlocked)) Disp(p,"^5Secret achievement");
        else Disp(p,va("%s%s ^7[%s] %s %d/%d ^3%d AP",r&&r->unlocked?"^2":"^7",
            d->title,d->id,d->text,r?r->progress:0,d->goal,d->points));
    }
    Disp(p,va("^3Page %d/%d  ^7/ach list <page> | stats | recent | track <id> | top",page,max(1,pages)));
}
gentity_t *ClientFromArg(gentity_t *to,int argNum);
#include "Lmd_Inspect.inc"
void Cmd_Achievements(gentity_t *p,int admin) {
    char op[24],arg[64],id[ACH_ID],value[16];
    if (!p || !p->client || module<0) return;
    trap_Argv(1,op,sizeof(op));
    trap_Argv(2,arg,sizeof(arg));
    trap_Argv(3,id,sizeof(id));
    trap_Argv(4,value,sizeof(value));
    session_t *s=&sessions[p->s.number];
    Attach(p);
    if (!admin && !Q_stricmp(op,"hello") && !strcmp(arg,"1")) {
        s->capable=qtrue;
        s->panel=!strcmp(id,"panel1");
        s->dialogue=s->panel && !strcmp(value,"dlg1");
        trap_Argv(5,value,sizeof(value));
        s->rescue=s->panel && !strcmp(value,"res1");
        trap_Argv(6,value,sizeof(value));
        if(s->rescue && !strcmp(value,"res2"))s->rescue=2;
        trap_Argv(7,value,sizeof(value));
        if(s->rescue==2 && !strcmp(value,"res3"))s->rescue=3;
        trap_Argv(8,value,sizeof(value));
        if(s->rescue==3 && !strcmp(value,"res4"))s->rescue=4;
        HiRuns_SyncTimer(p);
        s->hudCharacter=NULL;
        s->ready=s->catalog=qfalse;
        memset(s->dirty,1,sizeof(s->dirty));
        return;
    }
    if (s->nextCommand>level.time) return;
    s->nextCommand=level.time+250;
    if (!admin && !Q_stricmp(op,"inspect")) {
        if(s->panel && *arg && *id && *value && strlen(arg)<=3 && strlen(id)<=2 && strlen(value)<=9 &&
           strspn(arg,"0123456789")==strlen(arg) && strspn(id,"0123456789")==strlen(id) &&
           strspn(value,"0123456789")==strlen(value)) InspectPage(p,atoi(arg),atoi(id),atoi(value));
        return;
    }
    if (admin) {
        if (!Q_stricmp(op,"reload")) {
            Reload();
            for (int k=0;k<MAX_CLIENTS;k++) {
                session_t *slot=&sessions[k];
                if (slot->capable && g_entities[k].inuse) {
                    trap_SendServerCommand(k,"lmdach reset");
                    HiRuns_SyncTimer(&g_entities[k]);
                }
                slot->ready=slot->catalog=qfalse;
                memset(slot->toast,0,sizeof(slot->toast));
                memset(slot->dirty,1,sizeof(slot->dirty));
            }
            G_LogPrintf("Achievements reloaded by slot %d\n",p->s.number);
            Disp(p,va("Loaded %d achievements.",total));
            return;
        }
        gentity_t *target=arg[0]?ClientFromArg(p,2):NULL;
        Account_t *a=Player(target);
        if (!a) { Disp(p,"/achadmin grant|revoke|progress|inspect <online player> <id> [value] | reload"); return; }
        Attach(target);
        if (!Q_stricmp(op,"inspect")) { List(p,a,atoi(id),qfalse); return; }
        int i=Index(id);
        if (i<0) { Disp(p,"Unknown achievement ID."); return; }
        definition_t *d=&defs[i];
        row_t *r=Row(Journal(a),d->id,qtrue);
        if (!r) return;
        if (!Q_stricmp(op,"revoke")) {
            r->progress=r->unlocked=0;
            r->flags=PAID;
            sessions[target->s.number].toast[i]=0;
        } else if (!Q_stricmp(op,"grant")) Progress(target,i,d->goal,qtrue,qfalse);
        else if (!Q_stricmp(op,"progress") && value[0] && !r->unlocked) {
            char *end;
            long v=strtol(value,&end,10);
            if (*end || v<0 || v>d->goal) { Disp(p,"Progress outside range."); return; }
            r->progress=0;
            Progress(target,i,v,qtrue,qfalse);
        } else { Disp(p,"Invalid action or already unlocked."); return; }
        Lmd_Accounts_Modify(a);
        sessions[target->s.number].dirty[i]=1;
        G_LogPrintf("achadmin slot %d %s account %d %s progress %d\n",p->s.number,op,Accounts_GetId(a),d->id,r->progress);
        Disp(p,va("%s %d/%d",d->title,r->progress,d->goal));
        return;
    }
    Account_t *a=Player(p);
    if (!a) { Disp(p,"Log in and select a character to view achievements."); return; }
    if (!op[0] && s->capable) {
        if (!s->ready && !s->catalog) {
            s->catalog=qtrue;
            memset(s->dirty,1,sizeof(s->dirty));
            trap_SendServerCommand(p->s.number,va("lmdach begin %d %d",version,total));
        }
        trap_SendServerCommand(p->s.number,"lmdach open");
    } else if (!Q_stricmp(op,"top")) { s->nextCommand=level.time+3000; Top(p); }
    else if (!Q_stricmp(op,"stats")) Stats(p,a);
    else if (!Q_stricmp(op,"player")) {
        gentity_t *t=ClientFromArg(p,2);
        if (Player(t)) Stats(p,Player(t)); else Disp(p,"Player unavailable.");
    } else if (!Q_stricmp(op,"track") || !Q_stricmp(op,"untrack")) {
        int i=Index(arg),done,ap,pins;
        if (i<0 || defs[i].secret) { Disp(p,"Unknown or secret achievement."); return; }
        journal_t *j=Journal(a);
        row_t *r=Row(j,defs[i].id,qtrue);
        if (!r || r->unlocked) { Disp(p,"Already completed."); return; }
        Summary(j,&done,&ap,&pins);
        if (!Q_stricmp(op,"untrack")) r->flags &= ~PIN;
        else if (pins>=3) { Disp(p,"Already tracking three achievements."); return; }
        else r->flags |= PIN;
        Lmd_Accounts_Modify(a);
        if (s->capable) SyncRow(p,i,r,0);
        else Disp(p,va("%s %s",op,defs[i].title));
    } else List(p,a,atoi(arg),!Q_stricmp(op,"recent"));
}

static void UseAchievement(gentity_t *self,gentity_t *other,gentity_t *p) {
    if (!Eligible(p)) return;
    Attach(p);
    char *id=self->GenericStrings[0], *key=self->GenericStrings[1];
    if (!strncmp(id,"quest_",6)) {
        if (QuestAdvance(p,id)) G_UseTargets(self,p);
        return;
    }
    if (!strcmp(id,"find")) {
        if (key[0] && Unique(p,va("sys_find_%s",key))) {
            Ach_Event(p,"find");
            G_UseTargets(self,p);
        }
        return;
    }
    int i=Index(id);
    if (i<0) return;
    row_t *r=Row(Journal(Player(p)),defs[i].id,qfalse);
    if (self->spawnflags & 1) {
        if (r && r->unlocked) G_UseTargets(self,p);
        return;
    }
    if ((r && r->unlocked) || strcmp(defs[i].event,"trigger")) return;
    if (key[0] && !Unique(p,va("sys_find_%s",key))) return;
    Progress(p,i,self->count>0?self->count:1,qfalse,qfalse);
    r=Row(Journal(Player(p)),defs[i].id,qfalse);
    if (r && r->unlocked) G_UseTargets(self,p);
}
static const entityInfoData_t keys[]={
    {"achievement","Custom trigger achievement ID or find for built-in discoveries."},
    {"collectible","Unique lowercase key, required for find, up to 22 characters."},
    {"count","Progress per activation. Defaults to one."},
    {NULL,NULL}
};
static const entityInfoData_t flags[]={{"Check","Fire target only if already unlocked."},{NULL,NULL}};
entityInfo_t lmd_achievement_info={"Advance or check an account achievement.",flags,keys};
void SP_lmd_achievement(gentity_t *e) {
    G_SpawnString("achievement","",&e->GenericStrings[0]);
    G_SpawnString("collectible","",&e->GenericStrings[1]);
    char *key=e->GenericStrings[1];
    if (!Token(e->GenericStrings[0]) || (key[0] && (!Token(key) || strlen(key)>22)) ||
        (!strcmp(e->GenericStrings[0],"find") && !key[0])) {
        G_FreeEntity(e);
        return;
    }
    e->use=UseAchievement;
}
