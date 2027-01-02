// Account rows use the reserved sys_q_ namespace. Low achievement bits stay clear.
typedef struct { char event[32], text[96]; int count; } objective_t;
typedef struct {
    char id[24], name[48], story[144];
    int credits, steps;
    objective_t step[6];
} quest_t;
static quest_t quests[24];
static int questCount;
#define QUEST_ACTIVE 8
#define QUEST_STAGE 16

static int QuestIndex(const char *id) {
    for (int i=0;i<questCount;i++) if (!strcmp(quests[i].id,id)) return i;
    return -1;
}
static qboolean QuestText(const char **cursor,char *out,int size) {
    const char *s=COM_Parse(cursor);
    if (!*s || strlen(s)>=size || !ValidText(s)) return qfalse;
    Q_strncpyz(out,s,size);
    return qtrue;
}
static int QuestNumber(const char **cursor) {
    const char *s=COM_Parse(cursor);
    if (!*s || strlen(s)>7 || strspn(s,"0123456789")!=strlen(s)) return -1;
    return atoi(s);
}
// One definition per file. Each step is an event, goal and player-facing objective.
static qboolean QuestFile(char *name,char *data) {
    const char *cursor=data;
    quest_t q={0};
    if (!QuestText(&cursor,q.id,sizeof(q.id)) || !Token(q.id) ||
        !QuestText(&cursor,q.name,sizeof(q.name)) || !QuestText(&cursor,q.story,sizeof(q.story))) goto invalid;
    q.credits=QuestNumber(&cursor);
    if (q.credits<0) goto invalid;
    for (;;) {
        const char *event=COM_Parse(&cursor);
        if (!event[0]) break;
        if (q.steps>=6 || !Token(event)) goto invalid;
        objective_t *o=&q.step[q.steps++];
        Q_strncpyz(o->event,event,sizeof(o->event));
        o->count=QuestNumber(&cursor);
        if (o->count<=0 || !QuestText(&cursor,o->text,sizeof(o->text))) goto invalid;
    }
    if (!q.steps) goto invalid;
    int index=QuestIndex(q.id);
    if (index<0 && questCount>=ARRAY_LEN(quests)) goto invalid;
    quests[index<0?questCount++:index]=q;
    return qtrue;
invalid:
    G_Printf("Invalid or excess quest %s.quest\n",name);
    return qfalse;
}
static void QuestLoad(void) {
    questCount=0;
    QuestFile("trial","trial \"Trial by combat\" \"Prove yourself in the arena, then win a duel.\" 250 kill 3 \"Defeat three opponents\" win 1 \"Win a duel\"");
    QuestFile("courier","courier \"Courier route\" \"Build a reputation by delivering two stashes.\" 150 stash 2 \"Deliver stashes\"");
    QuestFile("sprint","sprint \"Against the clock\" \"Learn the local time trials.\" 100 run 2 \"Finish two timed runs\"");
    Lmd_Data_ProcessFiles("quests",".quest",QuestFile,Q3_INFINITE);
}
static row_t *QuestRow(Account_t *acc,quest_t *q,qboolean create) {
    char key[ACH_ID];
    Com_sprintf(key,sizeof(key),"sys_q_%s",q->id);
    return Row(Journal(acc),key,create);
}
static int QuestState(quest_t *q,row_t *r) {
    if (!r) return 0;
    if (r->unlocked) return 3;
    if (r->flags/QUEST_STAGE>=q->steps) return 2;
    return (r->flags&QUEST_ACTIVE)?1:0;
}
static void QuestSend(gentity_t *p,int i,row_t *r) {
    quest_t *q=&quests[i];
    int state=QuestState(q,r),step=r?r->flags/QUEST_STAGE:0;
    if (step<0 || step>q->steps) return;
    if (Lmd_HasPanel(p)) {
        trap_SendServerCommand(p->s.number,va("lmdpanel quest %d %s %d %d %d %d %d \"%s\" \"%s\"",
            i,q->id,state,step,q->steps,r?r->progress:0,q->credits,q->name,q->story));
        char line[768];
        Com_sprintf(line,sizeof(line),"lmdpanel objectives %d",i);
        for (int k=0;k<q->steps;k++)
            Q_strcat(line,sizeof(line),va(" %d \"%s\"",q->step[k].count,q->step[k].text));
        trap_SendServerCommand(p->s.number,line);
    }
}
static qboolean QuestAdvance(gentity_t *p,const char *event) {
    Account_t *acc=Player(p);
    if (!acc) return qfalse;
    qboolean advanced=qfalse;
    for (int i=0;i<questCount;i++) {
        quest_t *q=&quests[i];
        row_t *r=QuestRow(acc,q,qfalse);
        if (QuestState(q,r)!=1 || r->flags<0) continue;
        objective_t *o=&q->step[r->flags/QUEST_STAGE];
        if (strcmp(event,o->event)) continue;
        advanced=qtrue;
        if (++r->progress>=o->count) {
            r->flags+=QUEST_STAGE;
            r->progress=0;
            Disp(p,"^3%s ^7- %s",q->name,QuestState(q,r)==2?"Complete! Claim your reward in /journal.":"New objective available.");
        }
        Lmd_Accounts_Modify(acc);
        if (Lmd_HasPanel(p)) sessions[p->s.number].questDirty|=1u<<i;
    }
    return advanced;
}
void Cmd_Journal(gentity_t *p,int unused) {
    Account_t *acc=Player(p);
    if (!acc) { Disp(p,"Log in and select a character first."); return; }
    char op[20],id[40];
    trap_Argv(1,op,sizeof(op));
    trap_Argv(2,id,sizeof(id));
    if (!*op) {
        if (Lmd_HasPanel(p)) {
            trap_SendServerCommand(p->s.number,va("lmdpanel quests %d",questCount));
            sessions[p->s.number].questNext=1;
            return;
        }
        for (int i=0;i<questCount;i++) {
            quest_t *q=&quests[i];
            row_t *r=QuestRow(acc,q,qfalse);
            static const char *status[]={"Available","Active","Reward ready","Completed"};
            Disp(p,"^3%s ^7[%s] %s  %d CR",q->name,q->id,status[QuestState(q,r)],q->credits);
            if (r && r->flags>=0 && QuestState(q,r)==1) {
                objective_t *o=&q->step[r->flags/QUEST_STAGE];
                Disp(p,"%s (%d/%d)",o->text,r->progress,o->count);
            }
        }
        Disp(p,"/journal start|pause|claim <id>");
        return;
    }
    int i=QuestIndex(id);
    if (i<0) { Disp(p,"Unknown quest."); return; }
    quest_t *q=&quests[i];
    row_t *r=QuestRow(acc,q,!strcmp(op,"start"));
    int state=QuestState(q,r);
    if (!r || r->flags<0) { Disp(p,"Quest unavailable."); return; }
    if (!strcmp(op,"start") && !state) r->flags|=QUEST_ACTIVE;
    else if (!strcmp(op,"pause") && state==1) r->flags&=~QUEST_ACTIVE;
    else if (!strcmp(op,"claim") && state==2) {
        int credits=Accounts_GetCredits(acc);
        if (credits>INT_MAX-q->credits) { Disp(p,"Insufficient room for reward."); return; }
        r->unlocked=(int)time(NULL);
        r->flags&=~QUEST_ACTIVE;
        Accounts_SetCredits(acc,credits+q->credits);
        G_LogPrintf("Quest %s account %d claimed %d\n",id,Accounts_GetId(acc),q->credits);
    } else { Disp(p,"Action unavailable."); QuestSend(p,i,r); return; }
    Lmd_Accounts_Modify(acc);
    QuestSend(p,i,r);
    Disp(p,"%s - %s",q->name,op);
}
