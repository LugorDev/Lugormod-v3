// Builder workspaces live on the server for one connection/map. Never accept
// client-supplied spawnstrings, entity lists, or history as authoritative.
#define WORK_MAX 12
#define WORK_TEXT 2048
#define WORK_PAGE 8
typedef struct {
    int id;
    SpawnData_t *identity;
    char text[WORK_TEXT];
    vec3_t pos,ang;
    qboolean save;
} workItem_t;
typedef struct { int n; workItem_t item[WORK_MAX]; } workSet_t;
#define WORK_HISTORY 5
typedef struct {
    workSet_t before,after;
    qboolean stamp;
} workEntry_t;
typedef struct {
    Account_t *owner;
    workSet_t selection,slots[3],graph;
    unsigned char connected[12500];
    int events[64][4],pending,dropped;
    int trace,graphVersion,watchUntil,nextPulse,pulseTime,pulses;
    qboolean editable[WORK_MAX];
    workEntry_t changes[WORK_HISTORY];
    workItem_t receiver;
    char receiverName[64];
    int at,count,seen,account,loaded;
    char last[48];
} workSpace_t;
static workSpace_t workspaces[MAX_CLIENTS];
static int stampSerial;
int Lmd_logic_count(void);
static char *workKeys[]={"target","target2","target3","target4","target5","target6","opentarget","closetarget",
    "killtarget","deathtarget","globaltarget","exittarget","paintarget","usetarget","NPC_target","target7","target8","target9","goaltarget","rofftarget"};
static qboolean WorkCan(gentity_t *p,char *name) {
    cmdEntry_t *c=Commands_GetEntry(name);
    return c && Commands_PlayerCanUseCommand(p,c) && Auths_PlayerHasCommand(p,c);
}
static qboolean WorkEntity(gentity_t *e) {
    return e && e->inuse && !e->client && e->s.number>=MAX_CLIENTS && e->Lmd.spawnData &&
        (e->s.number<ENTITYNUM_WORLD || e->Lmd.logical);
}
void Lmd_EditorFields(SpawnData_t *data,char *out,int size);
SpawnData_t *Lmd_WorkParse(char *text);
static qboolean WorkCapture(workItem_t *it,gentity_t *e) {
    if (!WorkEntity(e) || Lmd_Entites_GetSpawnstringLen(e->Lmd.spawnData)>=WORK_TEXT-1) return qfalse;
    it->id=e->s.number;
    it->identity=e->Lmd.spawnData;
    it->save=Lmd_Entities_IsSaveable(e);
    Lmd_EditorFields(it->identity,it->text,sizeof(it->text));
    VectorCopy(e->r.currentOrigin,it->pos);
    VectorCopy(e->s.angles,it->ang);
    return qtrue;
}
static qboolean WorkCurrent(workSet_t *set) {
    workItem_t check;
    for (int i=0;i<set->n;i++) {
        workItem_t *it=&set->item[i];
        if (!WorkCapture(&check,GetEnt(it->id)) || check.identity!=it->identity ||
            check.save!=it->save || strcmp(check.text,it->text)) return qfalse;
    }
    return qtrue;
}
static void WorkToken(char *dst,int size,const char *src) {
    int n=0;
    for (;src && *src && n<size-1;src++) {
        unsigned char c=*src;
        dst[n++]=(c>32 && c<127 && !strchr("\";\\%^",c))?c:'_';
    }
    dst[n]=0;
}
static void WorkAsset(workItem_t *it,char *model,int cap,float *scale) {
    char *ptr=it->text;
    *model=0;
    *scale=1;
    while (*ptr){
        char *end=strchr(ptr,',');
        if(!end) break;
        char *v=end+1,*next=strchr(v,',');
        if(!next) break;
        if(end-ptr==5 && !Q_stricmpn(ptr,"model",5) && next-v<cap) Q_strncpyz(model,v,(int)(next-v)+1);
        if(end-ptr==10 && !Q_stricmpn(ptr,"modelscale",10)) *scale=atof(v);
        ptr=next+1;
    }
    if(!*model || strspn(model,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_/*-.")!=strlen(model)) Q_strncpyz(model,"-",cap);
}
static void WorkState(gentity_t *p,workSpace_t *w) {
    int slot=p->s.number;
    trap_SendServerCommand(slot,va("lmdpanel work %d %d %d %d %d",w->selection.n,
        (w->at?1:0)|(w->at<w->count?2:0),w->slots[0].n,w->slots[1].n,w->slots[2].n));
    for (int j=0;j<w->selection.n;j++) {
        workItem_t *it=&w->selection.item[j];
        char model[MAX_QPATH];
        float scale;
        WorkAsset(it,model,sizeof(model),&scale);
        trap_SendServerCommand(slot,va("lmdpanel member %d %d %.3f %.3f %.3f %.3f %.3f %.3f %.3f %s",j,it->id,
            it->pos[0],it->pos[1],it->pos[2],it->ang[0],it->ang[1],it->ang[2],scale,model));
    }
}
static qboolean WorkFile(workSet_t *set,int account,int index,qboolean save);
int Accounts_GetId(Account_t *acc);
static void WorkReport(gentity_t *p,gentity_t *e) {
    int slot=p->s.number;
    workSpace_t *w=&workspaces[slot];
    int account=Accounts_GetId(p->client->pers.Lmd.account);
    if (w->owner!=p->client->pers.Lmd.account || account!=w->account) memset(w,0,sizeof(*w));
    if(!w->loaded) {
        w->account=account;
        for(int i=0;i<3;i++) WorkFile(&w->slots[i],account,i,qfalse);
        w->loaded=1;
    }
    w->owner=p->client->pers.Lmd.account;
    w->seen=level.time;
    vec3_t lo,hi;
    for(int j=0;j<3;j++){
        lo[j]=e->r.linked?e->r.absmin[j]:e->r.currentOrigin[j]+e->r.mins[j];
        hi[j]=e->r.linked?e->r.absmax[j]:e->r.currentOrigin[j]+e->r.maxs[j];
    }
    trap_SendServerCommand(slot,va("lmdpanel bounds %d %.2f %.2f %.2f %.2f %.2f %.2f %d",e->s.number,
        lo[0],lo[1],lo[2],hi[0],hi[1],hi[2],e->r.contents));
    WorkState(p,w);
    for(int i=0;i<level.maxclients;i++){
        if(i==slot || editors[i].data!=e->Lmd.spawnData || !workspaces[i].seen ||
           level.time-workspaces[i].seen>120000 || !g_entities[i].client) continue;
        char who[48];
        WorkToken(who,sizeof(who),g_entities[i].client->pers.netname);
        trap_SendServerCommand(slot,va("lmdpanel workmsg \"Also selected recently by %s. Reload before editing.\"",who));
        break;
    }
}
static void WorkFeedback(gentity_t *p,const char *msg) {
    trap_SendServerCommand(p->s.number,va("lmdpanel workmsg \"%s\"",msg));
}
static void WorkRow(gentity_t *p,int *total,int first,int id,vec3_t pos,const char *type,const char *detail) {
    int ix=(*total)++-first;
    if (ix<0 || ix>=WORK_PAGE) return;
    char label[48],text[88];
    WorkToken(label,sizeof(label),type);
    WorkToken(text,sizeof(text),detail);
    trap_SendServerCommand(p->s.number,va("lmdpanel result %d %d %.2f %.2f %.2f \"%s\" \"%s\"",ix,id,pos[0],pos[1],pos[2],label,text));
}
static int WorkCompareNames(const void *a,const void *b) {
    return Q_stricmp(*(const char *const *)a,*(const char *const *)b);
}
// A target fires every receiver of a name. Collapse shared names into a
// single vertex and walk the graph iteratively, so long chains use no C stack.
typedef struct {int first,color,parent,component,order;} workVertex_t;
typedef struct {int dest,next,id,key,from;} workEdge_t;
// With a proposed connection, start at a synthetic receiver vertex. If its
// downstream targets reach the source, reject the connection before respawning.
static qboolean WorkLoops(gentity_t *p,int first,int limit,int *total,const char **names,int count,
                          gentity_t *source,gentity_t *receiver){
    if(!count) return qtrue;
    workVertex_t *vertices=calloc(count+1,sizeof(*vertices));
    workEdge_t *edges=malloc((size_t)(count+1)*ARRAY_LEN(workKeys)*sizeof(*edges));
    if(!vertices || !edges){free(vertices);free(edges);WorkFeedback(p,"Cannot scan cycles.");return qfalse;}
    int used=0,finished=0;
    for(int id=MAX_CLIENTS;id<limit;id++){
        gentity_t *t=GetEnt(id);
        if(!WorkEntity(t)) continue;
        workVertex_t *v=&vertices[count];
        if(t!=receiver){
            if(!t->targetname || !*t->targetname) continue;
            const char **src=bsearch(&t->targetname,names,count,sizeof(*names),WorkCompareNames);
            if(!src) continue;
            v=&vertices[src-names];
        }
        for(int k=0;k<ARRAY_LEN(workKeys);k++) {
            char dest[MAX_STRING_CHARS];
            if(!Lmd_Entities_getSpawnstringKey(t->Lmd.spawnData,workKeys[k],dest,sizeof(dest)) ||
                !*dest || (t->targetname && !Q_stricmp(t->targetname,dest))) continue;
            const char *name=dest;
            const char **to=bsearch(&name,names,count,sizeof(*names),WorkCompareNames);
            if(!to) continue;
            workEdge_t *edge=&edges[used++];
            edge->from=(int)(v-vertices);edge->id=id;edge->key=k;edge->dest=(int)(to-names);
            edge->next=v->first;v->first=used;
        }
    }
    for(int i=receiver?count:0;i<count+(receiver?1:0);i++){
        if(vertices[i].color)continue;
        int cur=i;
        vertices[cur].parent=-1;
        while(cur>=0){
            workVertex_t *v=&vertices[cur];
            v->color=1;
            if(!v->first){vertices[finished++].order=cur;v->color=2;cur=v->parent;continue;}
            workEdge_t *edge=&edges[v->first-1];
            v->first=edge->next;
            if(source && !Q_stricmp(source->targetname,names[edge->dest])){
                free(vertices);free(edges);
                WorkFeedback(p,"Connection refused. The destination already leads back to the source.");
                return qfalse;
            }
            workVertex_t *next=&vertices[edge->dest];
            if(!next->color) {next->parent=cur;cur=edge->dest;}
        }
    }
    // Reverse the graph in finish order. Every edge inside a strongly
    // connected component is part of a cycle, even across graph windows.
    if(!source){
        for(int i=0;i<used;i++){
            workEdge_t *edge=&edges[i];
            edge->next=vertices[edge->dest].first;
            vertices[edge->dest].first=i+1;
        }
        int component=0;
        while(finished){
            int cur=vertices[--finished].order;
            if(vertices[cur].component)continue;
            vertices[cur].parent=-1;
            component++;
            while(cur>=0){
                workVertex_t *v=&vertices[cur];
                v->component=component;
                if(!v->first){cur=v->parent;continue;}
                workEdge_t *edge=&edges[v->first-1];
                v->first=edge->next;
                if(!vertices[edge->from].component){
                    vertices[edge->from].parent=cur;
                    cur=edge->from;
                }
            }
        }
        for(int j=0;j<used;j++){
            workEdge_t *edge=&edges[j];
            if(vertices[edge->from].component!=vertices[edge->dest].component)continue;
            gentity_t *t=GetEnt(edge->id);
            vec3_t pos;
            EditorCenter(t,pos);
            WorkRow(p,total,first,edge->id,pos,t->classname,va("Loop-%s:%s",workKeys[edge->key],names[edge->dest]));
        }
    }
    free(vertices);free(edges);
    return qtrue;
}
static int WorkNames(int limit,const char **names) {
    int count=0;
    for(int id=MAX_CLIENTS;id<limit;id++) {
        gentity_t *t=GetEnt(id);
        if(t && t->inuse && t->targetname && *t->targetname) names[count++]=t->targetname;
    }
    qsort(names,count,sizeof(*names),WorkCompareNames);
    return count;
}
static int WorkBuilder(gentity_t *e){
    char id[16];
    if(!Lmd_Entities_getSpawnstringKey(e->Lmd.spawnData,"lmd_builder",id,sizeof(id)) ||
       !*id || strspn(id,"0123456789")!=strlen(id))return 0;
    return max(0,atoi(id));
}
typedef struct {int id;float dist;} workNearby_t;
static int WorkDistance(const void *a,const void *b) {
    const workNearby_t *x=a,*y=b;
    return x->dist<y->dist?-1:x->dist>y->dist?1:x->id-y->id;
}
static qboolean WorkContains(const char *text,const char *part){
    int n=(int)strlen(part);
    for(;*text;text++) if(!Q_stricmpn(text,part,n)) return qtrue;
    return qfalse;
}
// Private, on-demand overlay. No map changes or snapshot entities.
static void WorkMarkers(gentity_t *p,qboolean triggersOnly) {
    enum { MAX_MARKERS=32, PER_PACKET=6 };
    workNearby_t nearest[MAX_MARKERS];
    int count=0,limit=MAX_GENTITIES+Lmd_logic_count();
    for(int id=MAX_CLIENTS;id<limit;id++){
        gentity_t *e=GetEnt(id);
        if(!WorkEntity(e) || !e->classname)continue;
        qboolean trigger=(e->r.contents&CONTENTS_TRIGGER) || !Q_stricmpn(e->classname,"trigger_",8);
        if(triggersOnly && !trigger)continue;
        if(!trigger && !e->Lmd.logical && e->model && *e->model && !(e->r.svFlags&SVF_NOCLIENT))continue;
        vec3_t pos;
        EditorCenter(e,pos);
        float dist=DistanceSquared(p->r.currentOrigin,pos);
        if(!(dist<=2048*2048))continue;
        int i=count;
        while(i && nearest[i-1].dist>dist){
            if(i<MAX_MARKERS)nearest[i]=nearest[i-1];
            --i;
        }
        if(i==MAX_MARKERS)continue;
        nearest[i].id=id;nearest[i].dist=dist;
        if(count<MAX_MARKERS)count++;
    }
    int slot=p->s.number;
    for(int start=0;start<count || !start;start+=PER_PACKET){
        char packet[768];
        Com_sprintf(packet,sizeof(packet),"lmdpanel markers %d %d",start,count);
        for(int i=start;i<count && i<start+PER_PACKET;i++){
            gentity_t *e=GetEnt(nearest[i].id);
            char type[32];vec3_t lo,hi;
            Q_strncpyz(type,e->classname,sizeof(type));
            for(char *c=type;*c;c++)if(!((*c>='a'&&*c<='z')||(*c>='A'&&*c<='Z')||(*c>='0'&&*c<='9'))) *c='_';
            for(int j=0;j<3;j++){
                lo[j]=e->r.linked?e->r.absmin[j]:e->r.currentOrigin[j]+e->r.mins[j];
                hi[j]=e->r.linked?e->r.absmax[j]:e->r.currentOrigin[j]+e->r.maxs[j];
                lo[j]=max(-131072,min(131072,lo[j]));
                hi[j]=max(-131072,min(131072,hi[j]));
            }
            Q_strcat(packet,sizeof(packet),va(" %d %s %d %.0f %.0f %.0f %.0f %.0f %.0f",nearest[i].id,type,
                !!((e->r.contents&CONTENTS_TRIGGER)||!Q_stricmpn(type,"trigger_",8)),lo[0],lo[1],lo[2],hi[0],hi[1],hi[2]));
        }
        trap_SendServerCommand(slot,packet);
    }
}
static void WorkNearby(gentity_t *p,int first,int limit,int *total,int arg) {
    char buf[40],filter[40];
    trap_Argv(arg,buf,sizeof(buf));
    int range=atoi(buf);
    if(range!=256 && range!=512 && range!=1024 && range!=8192 && range!=-1) range=2048;
    trap_Argv(arg+1,buf,sizeof(buf));
    int type=atoi(buf);
    trap_Argv(arg+2,filter,sizeof(filter));
    if(!strcmp(filter,"-")) *filter=0;
    trap_Argv(arg+3,buf,sizeof(buf));
    int owner=atoi(buf); // -1 unknown, -2 mine, positive account number
    if(owner==-2) owner=p->client->pers.Lmd.account?Accounts_GetId(p->client->pers.Lmd.account):-3;
    workNearby_t *found=malloc((size_t)limit*sizeof(*found));
    if(!found){WorkFeedback(p,"Cannot list nearby objects.");return;}
    int n=0;
    for(int id=MAX_CLIENTS;id<limit;id++){
        gentity_t *t=GetEnt(id);
        if(!WorkEntity(t) || !t->classname) continue;
        if(owner && (owner==-1?WorkBuilder(t)!=0:WorkBuilder(t)!=owner))continue;
        if((type==1 && !t->Lmd.logical) || (type==2 && !(t->r.contents&CONTENTS_TRIGGER) && Q_stricmpn(t->classname,"trigger_",8)) ||
           (type==3 && !t->r.bmodel) || (type==4 && (!t->model || *t->model=='*'))) continue;
        vec3_t pos;
        EditorCenter(t,pos);
        float dist=DistanceSquared(p->r.currentOrigin,pos);
        if(range>0 && dist>range*range)continue;
        if(*filter && !WorkContains(t->classname,filter) && (!t->targetname || !WorkContains(t->targetname,filter)) &&
            (!t->model || !WorkContains(t->model,filter)) && strcmp(va("%d",id),filter)) continue;
        found[n].id=id;found[n++].dist=dist;
    }
    qsort(found,n,sizeof(*found),WorkDistance);
    for(int i=0;i<n;i++){
        if(i<first || i>=first+WORK_PAGE){(*total)++;continue;}
        gentity_t *t=GetEnt(found[i].id);
        vec3_t pos;
        EditorCenter(t,pos);
        WorkRow(p,total,first,t->s.number,pos,t->classname,va("%.0fu/%s%s%s",sqrtf(found[i].dist),WorkBuilder(t)?va("@%d",WorkBuilder(t)):"?",t->targetname?"-":"",t->targetname?t->targetname:""));
    }
    free(found);
}
// Build an index on demand. Include runtime targets without editor data too.
static void WorkCheck(gentity_t *p,int first,int limit,int *total) {
    const char **names=malloc(sizeof(*names)*limit);
    if (!names) { WorkFeedback(p,"Map check unavailable."); return; }
    int count=WorkNames(limit,names);
    for(int id=MAX_CLIENTS;id<limit;id++) {
        gentity_t *t=GetEnt(id);
        if(!WorkEntity(t) || !t->classname) continue;
        vec3_t pos;
        EditorCenter(t,pos);
        if(!Q_stricmpn(t->classname,"NPC_",4) && !t->Lmd.logical) {
            trace_t tr;
            vec3_t mins={-15,-15,-24},maxs={15,15,32};
            trap_Trace(&tr,t->r.currentOrigin,mins,maxs,t->r.currentOrigin,id,MASK_SOLID);
            if(tr.startsolid || tr.allsolid) WorkRow(p,total,first,id,pos,t->classname,"Check-NPC-clearance");
        }
        if(!Q_stricmp(t->classname,"func_static") && t->model && *t->model=='*' && !t->r.bmodel)
            WorkRow(p,total,first,id,pos,t->classname,"Check-brush");
        for(int j=0;j<ARRAY_LEN(workKeys);j++) {
            char value[MAX_STRING_CHARS];
            if(!Lmd_Entities_getSpawnstringKey(t->Lmd.spawnData,workKeys[j],value,sizeof(value)) || !*value) continue;
            const char *key=value;
            if(t->targetname && !Q_stricmp(value,t->targetname))
                WorkRow(p,total,first,id,pos,t->classname,va("Self-%s",workKeys[j]));
            else if(!bsearch(&key,names,count,sizeof(*names),WorkCompareNames))
                WorkRow(p,total,first,id,pos,t->classname,va("Missing-%s:%s",workKeys[j],value));
        }
    }
    WorkLoops(p,first,limit,total,names,count,NULL,NULL);
    free(names);
}
static void WorkBrowse(gentity_t *p,gentity_t *e,char *mode,int first) {
    int total=0,limit=MAX_GENTITIES+Lmd_logic_count();
    vec3_t center;
    char name[192]={0},outs[ARRAY_LEN(workKeys)][192]={{0}};
    int matches[ARRAY_LEN(workKeys)]={0};
    if (e && !strcmp(mode,"wires")) {
        Lmd_Entities_getSpawnstringKey(e->Lmd.spawnData,"targetname",name,sizeof(name));
        for(int i=0;i<ARRAY_LEN(workKeys);i++)
            Lmd_Entities_getSpawnstringKey(e->Lmd.spawnData,workKeys[i],outs[i],sizeof(outs[i]));
    }
    if (!strcmp(mode,"near")) WorkNearby(p,first,limit,&total,e?6:4);
    else if (!strcmp(mode,"check")) WorkCheck(p,first,limit,&total);
    else if (!strcmp(mode,"team")) {
        for(int i=0;i<level.maxclients;i++){
            editor_t *other=&editors[i];
            workSpace_t *peer=&workspaces[i];
            if (!other->revision || !peer->seen || level.time-peer->seen>120000 ||
                !g_entities[i].client || other->owner!=g_entities[i].client->pers.Lmd.account) continue;
            gentity_t *obj=GetEnt(other->id);
            if(!WorkEntity(obj) || obj->Lmd.spawnData!=other->data) continue;
            EditorCenter(obj,center);
            char user[64];
            Q_strncpyz(user,g_entities[i].client->pers.netname,sizeof(user));
            Q_CleanStr(user);
            WorkRow(p,&total,first,other->id,center,user,*peer->last?peer->last:"Selected");
        }
    } else for(int id=MAX_CLIENTS;id<limit;id++){
        gentity_t *t=GetEnt(id);
        if (!WorkEntity(t)) continue;
        EditorCenter(t,center);
        char dest[192]={0},key[192];
        Lmd_Entities_getSpawnstringKey(t->Lmd.spawnData,"targetname",dest,sizeof(dest));
        for(int j=0;j<ARRAY_LEN(workKeys);j++) {
            if (*dest && *outs[j] && !Q_stricmp(dest,outs[j])) {
                matches[j]++;
                WorkRow(p,&total,first,id,center,t->classname,va("%s:%s",t==e?"SELF":"TO",workKeys[j]));
            }
            if (*name && t!=e && Lmd_Entities_getSpawnstringKey(t->Lmd.spawnData,workKeys[j],key,sizeof(key)) && !Q_stricmp(name,key))
                WorkRow(p,&total,first,id,center,t->classname,va("FROM:%s",workKeys[j]));
        }
    }
    if (!strcmp(mode,"wires")) for(int j=0;j<ARRAY_LEN(workKeys);j++) if (*outs[j] && matches[j]!=1)
        WorkRow(p,&total,first,-1,e->r.currentOrigin,matches[j]?"Shared":"Missing",va("%s:%s",workKeys[j],outs[j]));
    trap_SendServerCommand(p->s.number,va("lmdpanel results %d %d",first,total));
}
static void WorkClear(int slot) { memset(&workspaces[slot],0,sizeof(workSpace_t)); }
qboolean Lmd_Entities_WorkspaceSafe(SpawnData_t *data);
static qboolean WorkText(SpawnData_t *data,char *out) {
    unsigned len=Lmd_Entites_GetSpawnstringLen(data);
    if (!Lmd_Entities_WorkspaceSafe(data) || len>=WORK_TEXT-1 || len>=MAX_SPAWN_VARS_CHARS-1) return qfalse;
    Lmd_EditorFields(data,out,WORK_TEXT);
    int parts=0;
    for(char *p=out;*p;p++) if (*p==',') parts++;
    if (parts%2 || parts>=2*MAX_SPAWN_VARS || strchr(out,'"') || strlen(out)+1!=len) return qfalse;
    // Reject data that cannot round-trip through the map format.
    SpawnData_t *copy=Lmd_WorkParse(out);
    char check[WORK_TEXT];
    Lmd_EditorFields(copy,check,sizeof(check));
    removeSpawnstring(copy);
    return !strcmp(out,check);
}
static qboolean WorkClass(const char *classname) {
    // Limit batch respawns to predictable, repeatable entities.
    static const char *names[]={"func_static","misc_model_breakable","misc_stuff","lmd_door","t2_door","lmd_mover",
        "trigger_multiple","trigger_once","trigger_teleport","trigger_push","trigger_hurt","lmd_terminal","lmd_playercheck",
        "target_activate","target_deactivate","target_position","target_relay","target_print","target_delay","target_teleporter","info_notnull","lmd_light",
        "lmd_countcheck","lmd_event","lmd_gate","lmd_restrict","lmd_timer","lmd_achievement","lmd_pwterminal","lmd_rentterminal"};
    if (!classname) return qfalse;
    for (int i=0;i<ARRAY_LEN(names);i++) if (!Q_stricmp(names[i],classname)) return qtrue;
    return qfalse;
}
static qboolean WorkSupported(gentity_t *e) {
    char type[64];
    return WorkEntity(e) && WorkClass(e->classname) &&
        Lmd_Entities_getSpawnstringKey(e->Lmd.spawnData,"classname",type,sizeof(type)) &&
        !Q_stricmp(type,e->classname);
}
// Store only portable layout data, never pointers or editor revisions. Inline
// brush indices depend on the live map and stay in the current session.
int Accounts_GetId(Account_t *acc);
static qboolean WorkPortable(char *s) {
    if (!*s || strchr(s,'*') || strchr(s,'"') || strchr(s,'\r') || strchr(s,'\n')) return qfalse;
    int pairs=0;
    for(char *p=s;*p;) {
        char *end=strchr(p,',');
        if(!end || end-p>=MAX_STRING_CHARS-1 || (!(pairs%2) && end==p)) return qfalse;
        p=end+1;
        pairs++;
    }
    if(pairs%2 || pairs<2 || pairs>=MAX_SPAWN_VARS*2) return qfalse;
    SpawnData_t *d=Lmd_WorkParse(s);
    char type[64],copy[WORK_TEXT];
    qboolean ok=Lmd_Entities_getSpawnstringKey(d,"classname",type,sizeof(type)) &&
        WorkClass(type) && WorkText(d,copy) && !strcmp(copy,s);
    removeSpawnstring(d);
    return ok;
}
static qboolean WorkFile(workSet_t *set,int account,int index,qboolean save) {
    if(account<=0) return qfalse;
    char dir[128],path[180],buf[WORK_MAX*(WORK_TEXT+144)+32];
    Lmd_Data_GetDataPath("builder",dir,sizeof(dir));
    Com_sprintf(path,sizeof(path),"%s/%d_%d.lmd",dir,account,index);
    fileHandle_t file=0;
    if(save) {
        Com_sprintf(buf,sizeof(buf),"LMDSET1 %d\n",set->n);
        for(int i=0;i<set->n;i++) {
            workItem_t *it=&set->item[i];
            if(!WorkPortable(it->text)) return qfalse;
            Q_strcat(buf,sizeof(buf),va("%.3f %.3f %.3f %.3f %.3f %.3f\n",it->pos[0],it->pos[1],it->pos[2],it->ang[0],it->ang[1],it->ang[2]));
            Q_strcat(buf,sizeof(buf),it->text);
            Q_strcat(buf,sizeof(buf),"\n");
        }
        trap_FS_FOpenFile(path,&file,FS_WRITE);
        if(!file) return qfalse;
        trap_FS_Write(buf,strlen(buf),file);
        trap_FS_FCloseFile(file);
        return qtrue;
    }
    int len=trap_FS_FOpenFile(path,&file,FS_READ);
    if(!file) return qfalse;
    if(len<=0 || len>=sizeof(buf)){trap_FS_FCloseFile(file);return qfalse;}
    trap_FS_Read(buf,len,file);
    trap_FS_FCloseFile(file);
    buf[len]=0;
    int count=0;
    if(sscanf(buf,"LMDSET1 %d",&count)!=1 || count<1 || count>WORK_MAX) return qfalse;
    char *s=strchr(buf,'\n');
    for(int i=0;i<count;i++){
        workItem_t *it=&set->item[i];
        memset(it,0,sizeof(*it));
        if(!s || sscanf(s+1,"%f %f %f %f %f %f",it->pos,it->pos+1,it->pos+2,it->ang,it->ang+1,it->ang+2)!=6) return qfalse;
        for(int j=0;j<3;j++) if(!(fabsf(it->pos[j])<65536 && fabsf(it->ang[j])<65536)) return qfalse;
        char *line=strchr(s+1,'\n');
        if(!line) return qfalse;
        line++;
        s=strchr(line,'\n');
        if(!s || s-line>=WORK_TEXT) return qfalse;
        *s=0;
        if(!WorkPortable(line)) return qfalse;
        Q_strncpyz(it->text,line,sizeof(it->text));
    }
    set->n=count;
    return qtrue;
}
static qboolean WorkBake(workItem_t *it,SpawnData_t *d) {
    qboolean ok=WorkText(d,it->text);
    removeSpawnstring(d);
    return ok;
}
static gentity_t *WorkReplace(workItem_t *it,gentity_t *e) {
    SpawnData_t *d=Lmd_WorkParse(it->text);
    Lmd_Entities_SetSaveable(d,it->save);
    if(e && e->Lmd.spawnData) { removeSpawnstring(e->Lmd.spawnData); e->Lmd.spawnData=NULL; }
    gentity_t *out=spawnEntity(e,d);
    level.spawning=qfalse;
    return out;
}
static qboolean WorkCommit(gentity_t *p,workSet_t *from,workSet_t *to,qboolean stamp) {
    if (!WorkCurrent(from)) { WorkFeedback(p,"Another edit changed the selection. Reload and review."); return qfalse; }
    if ((stamp || from->n!=to->n) && (!WorkCan(p,"Place") || !WorkCan(p,"DelEnt"))) {
        WorkFeedback(p,"Stamping and undo require Place and DelEnt permissions."); return qfalse;
    }
    if (stamp && !to->n) {
        for(int i=from->n-1;i>=0;i--) G_FreeEntity(GetEnt(from->item[i].id));
        return qtrue;
    }
    if(stamp || to->n>from->n) {
        int freeSlots=0;
        for(int i=MAX_CLIENTS;i<ENTITYNUM_WORLD;i++) if(!g_entities[i].inuse) freeSlots++;
        if (freeSlots<to->n+16) { WorkFeedback(p,"Not enough free entity slots."); return qfalse; }
    }
    for(int i=0;i<to->n;i++) {
        workItem_t *it=&to->item[i];
        qboolean adding=i>=from->n;
        if (adding) it->save=Auths_PlayerHasAuthFlag(p,AUTH_SAVEPLACED);
        gentity_t *e=WorkReplace(it,adding?NULL:GetEnt(from->item[i].id));
        if (!WorkCapture(it,e)) {
            int failed=0;
            if(adding && e && e->inuse)G_FreeEntity(e);
            for(int j=i-1;j>=from->n;j--)G_FreeEntity(GetEnt(to->item[j].id));
            for(int j=min(i,from->n-1);j>=0;j--) {
                workItem_t *old=&from->item[j];
                if (!WorkCapture(old,WorkReplace(old,GetEnt(old->id)))) failed++;
            }
            WorkFeedback(p,failed?"Restore failed. Inspect the affected entities.":"Edit rejected. Changes rolled back.");
            return qfalse;
        }
    }
    // A connection can include a generated target_activate/deactivate.
    // Undo removes it only after the source has been restored.
    for(int i=from->n-1;i>=to->n;i--) G_FreeEntity(GetEnt(from->item[i].id));
    return qtrue;
}
static qboolean WorkNumber(int arg,float *v) {
    char text[48],tail;
    trap_Argv(arg,text,sizeof(text));
    return sscanf(text,"%f%c",v,&tail)==1 && *v>=-65536 && *v<=65536;
}
static qboolean WorkTransform(gentity_t *p,workSet_t *base,workSet_t *result,int repeat,int mirror) {
    vec3_t delta,pivot;
    float yaw;
    if (!base->n || repeat<1 || repeat>WORK_MAX/base->n) return qfalse;
    for (int i=0;i<3;i++) if(!WorkNumber(5+i,&delta[i]) || !WorkNumber(9+i,&pivot[i])) return qfalse;
    if(!WorkNumber(8,&yaw)) return qfalse;
    int serial=++stampSerial;
    char names[WORK_MAX][192]={{0}};
    for (int i=0;i<base->n;i++) {
        SpawnData_t *d=Lmd_WorkParse(base->item[i].text);
        Lmd_Entities_getSpawnstringKey(d,"targetname",names[i],sizeof(names[i]));
        removeSpawnstring(d);
    }
    for(int k=1;k<=repeat;k++) for(int i=0;i<base->n;i++) {
        workItem_t *it=&result->item[result->n++];
        *it=base->item[i];
        vec3_t diff,xyz;
        VectorSubtract(it->pos,pivot,diff);
        if(mirror) {
            diff[mirror-1]*=-1;
            it->ang[1]=(mirror==1?180:0)-it->ang[1];
        }
        float a=DEG2RAD(yaw*k),c=cosf(a),s=sinf(a);
        xyz[0]=diff[0]*c-diff[1]*s;
        xyz[1]=diff[0]*s+diff[1]*c;
        xyz[2]=diff[2];
        VectorAdd(pivot,xyz,xyz);
        VectorMA(xyz,k,delta,it->pos);
        it->ang[1]+=yaw*k;
        for (int j=0;j<3;j++) if (!(fabsf(it->pos[j])<65536)) return qfalse;
        SpawnData_t *d=Lmd_WorkParse(it->text);
        Lmd_Entities_setSpawnstringKey(d,"origin",va("%.3f %.3f %.3f",it->pos[0],it->pos[1],it->pos[2]));
        if (mirror || yaw) {
            Lmd_Entities_deleteSpawnstringKey(d,"angle");
            Lmd_Entities_setSpawnstringKey(d,"angles",va("%.3f %.3f %.3f",it->ang[0],it->ang[1],it->ang[2]));
            char motion[128];
            char *vectors[]={"movement","ondelta","offdelta"};
            for(int j=0;j<3;j++) if(Lmd_Entities_getSpawnstringKey(d,vectors[j],motion,sizeof(motion))) {
                vec3_t v;
                if(sscanf(motion,"%f %f %f",&v[0],&v[1],&v[2])!=3) continue;
                if(mirror) v[mirror-1]*=-1;
                Lmd_Entities_setSpawnstringKey(d,vectors[j],va("%.3f %.3f %.3f",v[0]*c-v[1]*s,v[0]*s+v[1]*c,v[2]));
            }
        }
        if (!it->identity) {
            Lmd_Entities_setSpawnstringKey(d,"lmd_builder",va("%d",Accounts_GetId(p->client->pers.Lmd.account)));
            for(int j=0;j<=ARRAY_LEN(workKeys);j++) {
                char *key=j==0?"targetname":workKeys[j-1],val[192];
                if(!Lmd_Entities_getSpawnstringKey(d,key,val,sizeof(val)) || !*val) continue;
                for(int m=0;m<base->n;m++) if(*names[m] && !Q_stricmp(names[m],val)) {
                    char fresh[64];
                    Com_sprintf(fresh,sizeof(fresh),"set_%d_%d_%d_%d",level.time,serial,k,m);
                    if(G_Find(NULL,FOFS(targetname),fresh)) {removeSpawnstring(d);return qfalse;}
                    Lmd_Entities_setSpawnstringKey(d,key,fresh);
                    break;
                }
            }
        }
        if (!WorkBake(it,d)) return qfalse;
    }
    return qtrue;
}
static void WorkFocus(gentity_t *p,editor_t *ed,gentity_t *e) {
    memset(ed,0,sizeof(*ed));
    if (!WorkEntity(e)) return;
    ed->id=e->s.number;
    ed->owner=p->client->pers.Lmd.account;
    ed->data=e->Lmd.spawnData;
    Lmd_Entities_getSpawnstring(ed->data,ed->snapshot,sizeof(ed->snapshot));
    EditorReport(p,ed,e);
}
// Respawning can change the SpawnData allocation. Only rebind a history
// reference when the exact old slot, object and serialized data match.
static void WorkRebind(workSet_t *set,workSet_t *old,workSet_t *now) {
    for(int i=0;i<set->n;i++) for(int j=0;j<now->n && j<old->n;j++) {
        workItem_t *it=&set->item[i],*prev=&old->item[j];
        if(it->identity && it->identity==prev->identity && it->id==prev->id &&
           !strcmp(it->text,prev->text)) *it=now->item[j];
    }
}
#include "Lmd_Flow.inc"
static void WorkCommand(gentity_t *p,editor_t *ed,gentity_t *e) {
    workSpace_t *w=&workspaces[p->s.number];
    if (w->owner!=ed->owner || w->account!=Accounts_GetId(ed->owner)) return;
    w->seen=level.time;
    char op[20],arg[32];
    trap_Argv(4,op,sizeof(op));
    trap_Argv(5,arg,sizeof(arg));
    int index=atoi(arg);
    workSet_t *group=&w->selection;
    if (!strcmp(op,"near") || !strcmp(op,"wires") || !strcmp(op,"team") || !strcmp(op,"check")) {
        WorkBrowse(p,e,op,max(0,min(index,99999)));
        return;
    }
    if(!strcmp(op,"flow")) {FlowRead(p,e,w,index);return;}
    if(!strcmp(op,"watch")) {
        if(w->graph.n && index==w->graphVersion){
            trap_Argv(6,arg,sizeof(arg));
            if(!strcmp(arg,"off")){
                w->watchUntil=w->pending=w->dropped=0;
                trap_SendServerCommand(p->s.number,va("lmdpanel stopped %d",index));
                return;
            }
            w->trace=!strcmp(arg,"live");
            w->watchUntil=level.time+(w->trace?90000:30000);
            flowWatchDeadline=max(flowWatchDeadline,w->watchUntil);
            w->nextPulse=0;
            trap_SendServerCommand(p->s.number,va("lmdpanel watching %d",index));
        }
        return;
    }
    if(!strcmp(op,"receiver")) {
        workItem_t receiver;
        if(!WorkSupported(e) || !WorkCapture(&receiver,e) || !WorkText(ed->data,receiver.text)) {
            WorkFeedback(p,"Use Keys to name this destination manually.");return;
        }
        char current[192]={0};
        Lmd_Entities_getSpawnstringKey(ed->data,"targetname",current,sizeof(current));
        if(*current){WorkFeedback(p,"Destination already named. Reload and retry.");return;}
        w->receiver=receiver;
        Com_sprintf(w->receiverName,sizeof(w->receiverName),"lmd_%d_%d_%d",ed->id,level.time,++stampSerial);
        trap_SendServerCommand(p->s.number,va("lmdpanel receiver %d %s",ed->id,w->receiverName));
        return;
    }
    if (!strcmp(op,"clear")) {
        group->n=0;
        WorkState(p,w);
        return;
    }
    if (!strcmp(op,"pick")) {
        if(group->n && !group->item[0].identity) { WorkFeedback(p,"Clear the loaded prefab before editing membership."); return; }
        for(int i=0;i<group->n;i++) if(group->item[i].id==ed->id) {
            memmove(&group->item[i],&group->item[i+1],(group->n-i-1)*sizeof(workItem_t));
            group->n--;
            WorkState(p,w);
            return;
        }
        workItem_t item;
        if(group->n>=WORK_MAX || !WorkSupported(e) || !WorkCapture(&item,e) || !WorkText(ed->data,item.text)) {
            WorkFeedback(p,"Cannot group this class or data. Maximum 12 members."); return;
        }
        group->item[group->n++]=item;
        WorkState(p,w);
        WorkFeedback(p,"Added to group. Select another object or adjust the group.");
        return;
    }
    if(!strcmp(op,"save") || !strcmp(op,"load")) {
        if (index<0 || index>=3) return;
        if (!strcmp(op,"save")) {
            if (!group->n || !WorkCurrent(group)) { WorkFeedback(p,"Select a current group first."); return; }
            w->slots[index]=*group;
            WorkFeedback(p,WorkFile(&w->slots[index],w->account,index,qtrue)?
                "Prefab saved to your server account.":"Saved for this session only. Inline brushes cannot transfer maps.");
        } else {
            if(!w->slots[index].n) { WorkFeedback(p,"Empty prefab slot."); return; }
            *group=w->slots[index];
            for(int i=0;i<group->n;i++) { group->item[i].identity=NULL; group->item[i].id=0; }
            WorkFeedback(p,"Prefab ready. Set the offset, then stamp copies.");
        }
        WorkState(p,w);
        return;
    }
    if (!strcmp(op,"history") || !strcmp(op,"redo")) {
        qboolean redo=!strcmp(op,"redo");
        int n=redo?w->at:w->at-1;
        if(n<0 || n>=w->count){WorkFeedback(p,redo?"Nothing to redo.":"Nothing to undo.");return;}
        workEntry_t *change=&w->changes[n];
        workSet_t *from=redo?&change->before:&change->after,*to=redo?&change->after:&change->before;
        workSet_t old=*to;
        if(!WorkCommit(p,from,to,change->stamp)) return;
        w->at+=redo?1:-1;
        for(int i=0;i<w->count;i++) if(i!=n) {
            WorkRebind(&w->changes[i].before,&old,to);
            WorkRebind(&w->changes[i].after,&old,to);
        }
        if(!change->stamp) WorkRebind(group,from,to);
        else if(!redo) {
            for(int i=0;i<from->n;i++) for(int j=0;j<group->n;j++)
                if(group->item[j].identity && group->item[j].id==from->item[i].id) group->n=0;
        }
        if(to->n) e=GetEnt(to->item[0].id);
        else if (!WorkEntity(e) && group->n && group->item[0].identity) e=GetEnt(group->item[0].id);
        if(!WorkEntity(e)) {
            for(int i=MAX_CLIENTS;i<level.num_entities;i++) if(WorkSupported(&g_entities[i])) {e=&g_entities[i];break;}
        }
        WorkFocus(p,ed,e);
        WorkFeedback(p,redo?"Group change restored.":"Group change undone.");
        return;
    }
    workSet_t before={0},after={0};
    qboolean stamp=!strcmp(op,"stamp");
    if (!strcmp(op,"connect")) {
        qboolean reported=qfalse;
        if(!FlowPrepare(p,w,index,&reported,&before,&after)){
            if(!reported) WorkFeedback(p,"Cannot wire. Refresh, check both entities and use a unique destination name.");
            return;
        }
    } else if (!strcmp(op,"wire")) {
        char requested[80];
        trap_Argv(6,requested,sizeof(requested));
        if(!w->receiver.identity || strcmp(requested,w->receiverName) || index!=w->receiver.id || index==ed->id ||
           !WorkSupported(e) || !WorkCapture(&before.item[0],e) || !WorkText(ed->data,before.item[0].text)){
            WorkFeedback(p,"Choose a supported source and destination again.");return;
        }
        before.item[1]=w->receiver;
        before.n=2;
        if(!WorkCurrent(&before) || G_Find(NULL,FOFS(targetname),w->receiverName)){
            WorkFeedback(p,"Destination changed or name already in use. Select it again.");return;
        }
        after=before;
        for(int i=0;i<2;i++){
            SpawnData_t *d=cloneSpawnstring(before.item[i].identity);
            Lmd_Entities_setSpawnstringKey(d,i?"targetname":"target",w->receiverName);
            if(!WorkBake(&after.item[i],d)){WorkFeedback(p,"The entity data is too large.");return;}
        }
    } else if (!strcmp(op,"patch")) {
        if (!WorkSupported(e) || !WorkCapture(&before.item[0],e) || !WorkText(ed->data,before.item[0].text)) {
            WorkFeedback(p,"This class needs single-key edits in Keys."); return;
        }
        before.n=1;
        after=before;
        if (trap_Argc()<7 || !(trap_Argc()%2)) return;
        SpawnData_t *d=cloneSpawnstring(ed->data);
        for(int i=5;i<trap_Argc();i+=2) {
            char key[MAX_STRING_CHARS],val[MAX_STRING_CHARS];
            trap_Argv(i,key,sizeof(key));
            trap_Argv(i+1,val,sizeof(val));
            if(!*key || strlen(key)>=40 || !*val || strlen(val)>=192 || !EditorSafe(val) || !EditorSafe(key) ||
                !Q_stricmp(key,"classname") || strspn(key,"0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_.")!=strlen(key)){
                removeSpawnstring(d); WorkFeedback(p,"Invalid edit. Check the key and value."); return;
            }
            Lmd_Entities_setSpawnstringKey(d,key,val);
        }
        if(!WorkBake(&after.item[0],d)) { WorkFeedback(p,"Edit too large."); return; }
    } else if (stamp || !strcmp(op,"move")) {
        float count,mirror;
        if(trap_Argc()!=14 || !WorkNumber(12,&count) || !WorkNumber(13,&mirror) || mirror<0 || mirror>2) return;
        if (!group->n) { WorkFeedback(p,"Add objects to the group first."); return; }
        before=*group;
        if(!stamp && !WorkCurrent(&before)) { WorkFeedback(p,"Stale group or prefab. Clear and reselect, or stamp a copy."); return; }
        if(stamp) {
            if(before.item[0].identity && !WorkCurrent(&before)) { WorkFeedback(p,"Group changed. Reload before copying."); return; }
            for(int i=0;i<before.n;i++) before.item[i].identity=NULL;
        }
        if(!WorkTransform(p,&before,&after,stamp?(int)count:1,(int)mirror)) {
            WorkFeedback(p,"Check transform and size. Maximum 12 objects per change."); return;
        }
        if(stamp) before.n=0;
    } else return;
    if(!WorkCommit(p,&before,&after,stamp)) return;
    w->graph.n=w->watchUntil=0;
    if (!strcmp(op,"wire")) w->receiver.identity=NULL;
    if(w->at==WORK_HISTORY) {
        memmove(w->changes,w->changes+1,sizeof(workEntry_t)*(WORK_HISTORY-1));
        w->at--;
    }
    workEntry_t *entry=&w->changes[w->at++];
    entry->before=before;
    entry->after=after;
    entry->stamp=stamp;
    w->count=w->at;
    if(!strcmp(op,"move")) *group=after;
    else if (!stamp) for(int i=0;i<group->n;i++) for(int j=0;j<after.n;j++)
        if(group->item[i].id==after.item[j].id && group->item[i].identity) group->item[i]=after.item[j];
    Q_strncpyz(w->last,va("%s_%d",op,after.n),sizeof(w->last));
    WorkFocus(p,ed,e);
    WorkFeedback(p,stamp?"Copies created with new internal targets.":"Changes applied. Use Group undo to revert.");
}
