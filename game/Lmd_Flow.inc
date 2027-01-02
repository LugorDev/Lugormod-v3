// On-demand graph. The client can refer only to indices in a server snapshot.
#define FLOW_PORTS 8
static int FlowPorts(gentity_t *e,int *ports) {
    int n=0;
    const char *type=e->classname;
    if(!Q_stricmp(type,"lmd_terminal")) {
        for(int i=0;i<e->count && i<6;i++) ports[n++]=i;
        ports[n++]=13; // usetarget
        ports[n++]=10; // globaltarget
    } else if(!Q_stricmp(type,"lmd_playercheck")) {
        ports[n++]=0; ports[n++]=1;
    } else if(!Q_stricmp(type,"lmd_door") || !Q_stricmp(type,"t2_door")) {
        ports[n++]=0; ports[n++]=6; ports[n++]=1; ports[n++]=7;
    } else if(!Q_stricmp(type,"target_activate") || !Q_stricmp(type,"target_deactivate")){
        for(int i=0;i<6;i++)ports[n++]=i;
    } else if(!Q_stricmp(type,"target_relay") || !Q_stricmp(type,"target_delay") ||
              !Q_stricmp(type,"trigger_multiple") || !Q_stricmp(type,"trigger_once")) ports[n++]=0;
    // Keep existing outputs on other classes visible, even on read-only nodes.
    for(int k=0;k<ARRAY_LEN(workKeys) && n<FLOW_PORTS;k++){
        int i=0;
        while(i<n && ports[i]!=k) i++;
        char value[192];
        if(i==n && Lmd_Entities_getSpawnstringKey(e->Lmd.spawnData,workKeys[k],value,sizeof(value)) && *value) ports[n++]=k;
    }
    return n;
}
static qboolean FlowAdd(workSpace_t *w,gentity_t *e){
    workSet_t *g=&w->graph;
    if(g->n>=WORK_MAX || !WorkEntity(e) || !e->classname) return qfalse;
    for(int i=0;i<g->n;i++) if(g->item[i].id==e->s.number) return qfalse;
    workItem_t *it=&g->item[g->n];
    if(!WorkCapture(it,e)){
        // Large spawnstrings can still participate in navigation and tracing.
        memset(it,0,sizeof(*it));
        it->id=e->s.number;it->identity=e->Lmd.spawnData;
        w->editable[g->n]=qfalse;
    }else w->editable[g->n]=WorkSupported(e) && WorkText(e->Lmd.spawnData,it->text);
    g->n++;
    return qtrue;
}
static int FlowMask(workSet_t *g,const char *name,int *matches) {
    int mask=0;
    *matches=0;
    if(!*name) return 0;
    gentity_t *t=NULL;
    while((t=G_Find(t,FOFS(targetname),name))) {
        (*matches)++;
        for(int i=0;i<g->n;i++) if(g->item[i].id==t->s.number) mask|=1<<i;
    }
    return mask;
}
// Build an undirected index over actual named links. Send one bounded window
// at a time, retaining the root and optional pinned destination on every page.
typedef struct { int id,next; } flowLink_t;
static int FlowWindow(workSpace_t *w,int limit,int *page){
    const char **names=malloc(sizeof(*names)*limit);
    int *head=calloc(limit,sizeof(int)), *queue=malloc(sizeof(int)*limit);
    unsigned char *seen=calloc(limit,1),*visited=calloc(limit,1);
    flowLink_t *links=malloc(sizeof(*links)*(size_t)limit*(ARRAY_LEN(workKeys)+1));
    int pages=0;
    if(names && head && queue && seen && visited && links){
        int count=WorkNames(limit,names),used=0,n=w->graph.n;
        for(int i=0;i<n;i++){queue[i]=w->graph.item[i].id;seen[queue[i]]=1;}
        for(int id=MAX_CLIENTS;id<limit;id++){
            gentity_t *t=GetEnt(id);
            if(!WorkEntity(t))continue;
            for(int k=-1;k<(int)ARRAY_LEN(workKeys);k++){
                char buf[MAX_STRING_CHARS];
                const char *name=t->targetname;
                if(k>=0){
                    if(!Lmd_Entities_getSpawnstringKey(t->Lmd.spawnData,workKeys[k],buf,sizeof(buf)))continue;
                    name=buf;
                }
                if(!name || !*name)continue;
                const char **hit=bsearch(&name,names,count,sizeof(*names),WorkCompareNames);
                if(!hit)continue;
                int index=(int)(hit-names);
                links[used].id=id;links[used].next=head[index];head[index]=++used;
            }
        }
        for(int i=0;i<n;i++){
            gentity_t *t=GetEnt(queue[i]);
            for(int k=0;k<=ARRAY_LEN(workKeys);k++){
                char buf[MAX_STRING_CHARS];
                const char *name=t->targetname;
                if(k<ARRAY_LEN(workKeys)){
                    if(!Lmd_Entities_getSpawnstringKey(t->Lmd.spawnData,workKeys[k],buf,sizeof(buf)))continue;
                    name=buf;
                }
                if(!name || !*name)continue;
                const char **hit=bsearch(&name,names,count,sizeof(*names),WorkCompareNames);
                if(!hit || visited[hit-names])continue;
                visited[hit-names]=1;
                for(int j=head[hit-names];j;j=links[j-1].next){
                    int id=links[j-1].id;
                    if(!seen[id]){queue[n++]=id;seen[id]=1;}
                }
            }
        }
        memset(w->connected,0,sizeof(w->connected));
        for(int i=0;i<n;i++)if(queue[i]<100000)w->connected[queue[i]/8]|=1<<(queue[i]%8);
        w->pending=w->dropped=0;
        int start=w->graph.n,size=WORK_MAX-start;
        pages=max(1,(n-start+size-1)/size);
        *page=max(0,min(*page,pages-1));
        for(int i=start+size*(*page);i<n && i<start+size*(*page+1);i++)FlowAdd(w,GetEnt(queue[i]));
    }
    free(names);free(head);free(queue);free(seen);free(visited);free(links);
    return pages;
}
static void FlowRead(gentity_t *p,gentity_t *root,workSpace_t *w,int pin){
    workSet_t *g=&w->graph;
    g->n=0;
    w->watchUntil=0;
    if(!FlowAdd(w,root)){WorkFeedback(p,"Cannot inspect this entity in the graph.");return;}
    int limit=MAX_GENTITIES+Lmd_logic_count();
    if(pin>=MAX_CLIENTS && pin<limit && pin!=root->s.number) FlowAdd(w,GetEnt(pin));
    char arg[16];
    trap_Argv(6,arg,sizeof(arg));
    int page=atoi(arg),pages=FlowWindow(w,limit,&page);
    if(!pages){WorkFeedback(p,"Cannot index the map.");return;}
    // Nearest useful extra candidates for wiring disconnected objects.
    int linked=g->n,ids[WORK_MAX],count=0;
    float distances[WORK_MAX];
    for(int id=MAX_CLIENTS;id<limit && pages==1 && linked<WORK_MAX;id++){
        gentity_t *t=GetEnt(id);
        if(!WorkSupported(t)) continue;
        int j=0;
        while(j<linked && g->item[j].id!=id) j++;
        if(j<linked) continue;
        vec3_t pos;
        EditorCenter(t,pos);
        float dist=DistanceSquared(p->r.currentOrigin,pos);
        if(dist>2048*2048) continue;
        j=count;
        while(j && distances[j-1]>dist) j--;
        if(j>=WORK_MAX-linked) continue;
        if(count<WORK_MAX-linked) count++;
        for(int a=count-1;a>j;a--){ids[a]=ids[a-1];distances[a]=distances[a-1];}
        ids[j]=id; distances[j]=dist;
    }
    for(int j=0;j<count;j++) FlowAdd(w,GetEnt(ids[j]));
    if(++w->graphVersion>99999999) w->graphVersion=1;
    int slot=p->s.number;
    trap_SendServerCommand(slot,va("lmdpanel flow %d %d %d",w->graphVersion,g->n,linked));
    if(trap_Argc()>=7)trap_SendServerCommand(slot,va("lmdpanel window %d %d %d",w->graphVersion,page,pages));
    for(int i=0;i<g->n;i++) {
        gentity_t *e=GetEnt(g->item[i].id);
        char line[960],label[36],name[40];
        WorkToken(label,sizeof(label),e->classname);
        WorkToken(name,sizeof(name),e->targetname);
        int ports[FLOW_PORTS],n=FlowPorts(e,ports);
        Com_sprintf(line,sizeof(line),"lmdpanel node %d %d %d \"%s\" \"%s\"",i,e->s.number,w->editable[i] | (e->use?0:2),label,*name?name:"-");
        for(int j=0;j<n;j++){
            char dest[MAX_STRING_CHARS]={0},value[32],title[20]={0};
            int matches,k=ports[j];
            Lmd_Entities_getSpawnstringKey(e->Lmd.spawnData,workKeys[k],dest,sizeof(dest));
            int mask=FlowMask(g,dest,&matches);
            // Extended clients can follow an off-page port directly. A negative
            // match count identifies its one inspectable destination.
            if(trap_Argc()>=7 && matches==1 && !mask){
                gentity_t *remote=G_Find(NULL,FOFS(targetname),dest);
                if(WorkEntity(remote) && remote->s.number<100000)matches=-remote->s.number;
            }
            WorkToken(value,sizeof(value),dest);
            if(k<6 && !Q_stricmp(e->classname,"lmd_terminal")){
                char cmd[96]={0};
                Lmd_Entities_getSpawnstringKey(e->Lmd.spawnData,k?va("cmd%d",k+1):"cmd",cmd,sizeof(cmd));
                Q_CleanStr(cmd);
                WorkToken(title,sizeof(title),cmd);
            }
            Q_strcat(line,sizeof(line),va(" %s %d %d \"%s\" \"%s\"",workKeys[k],mask,matches,*value?value:"-",*title?title:"-"));
        }
        trap_SendServerCommand(slot,line);
    }
}
// Describe the first relevant conflict without exposing arbitrary entity fields.
static void FlowConflict(gentity_t *p,workSet_t *set) {
    for(int i=0;i<set->n;i++) {
        workItem_t *old=&set->item[i],now;
        gentity_t *e=GetEnt(old->id);
        if(!WorkCapture(&now,e)){
            WorkFeedback(p,va("#%d is unavailable. Refresh before reconnecting.",old->id));return;
        }
        if(!strcmp(old->text,now.text) && old->identity==now.identity && old->save==now.save)continue;
        if(!strchr(old->text,'"') && old->text[0] && old->text[strlen(old->text)-1]==','){
            SpawnData_t *snapshot=Lmd_WorkParse(old->text);
            for(int j=0;j<=ARRAY_LEN(workKeys);j++){
                char *key=j?workKeys[j-1]:"targetname",a[192]={0},b[192]={0};
                Lmd_Entities_getSpawnstringKey(snapshot,key,a,sizeof(a));
                Lmd_Entities_getSpawnstringKey(e->Lmd.spawnData,key,b,sizeof(b));
                if(!strcmp(a,b)) continue;
                char left[28],right[28];
                WorkToken(left,sizeof(left),*a?a:"(empty)");
                WorkToken(right,sizeof(right),*b?b:"(empty)");
                removeSpawnstring(snapshot);
                WorkFeedback(p,va("#%d changed   %s   %s -> %s. Refresh to review.",old->id,key,left,right));return;
            }
            removeSpawnstring(snapshot);
        }
        WorkFeedback(p,va("#%d was changed or replaced. Refresh to review.",old->id));return;
    }
}
static qboolean FlowPrepare(gentity_t *p,workSpace_t *w,int revision,qboolean *reported,workSet_t *before,workSet_t *after) {
    char arg[24];
    int v[3];
    if((trap_Argc()!=9 && trap_Argc()!=10) || !revision || revision!=w->graphVersion) return qfalse;
    for(int i=0;i<3;i++){
        trap_Argv(i+6,arg,sizeof(arg));
        if(!*arg || strlen(arg)>3 || (strcmp(arg,"-1") && strspn(arg,"0123456789")!=strlen(arg))) return qfalse;
        v[i]=atoi(arg);
    }
    int src=v[0],port=v[1],dst=v[2];
    trap_Argv(9,arg,sizeof(arg));
    int input=!strcmp(arg,"1")?1:!strcmp(arg,"2")?2:0;
    if((!input && *arg && strcmp(arg,"0")) || (input && dst<0))return qfalse;
    workSet_t *g=&w->graph;
    if(src<0 || src>=g->n || !w->editable[src] || dst==src || dst>=g->n || dst< -1 || port<0) return qfalse;
    before->item[0]=g->item[src];before->n=1;
    if(dst>=0) before->item[before->n++]=g->item[dst];
    if(!WorkCurrent(before)){FlowConflict(p,before);*reported=qtrue;return qfalse;}
    gentity_t *e=GetEnt(before->item[0].id);
    int ports[FLOW_PORTS];
    if(!WorkSupported(e) || port>=FlowPorts(e,ports)) return qfalse;
    char *key=workKeys[ports[port]],name[192]={0},old[MAX_STRING_CHARS]={0};
    Lmd_Entities_getSpawnstringKey(e->Lmd.spawnData,key,old,sizeof(old));
    if(dst>=0){
        gentity_t *t=GetEnt(before->item[1].id);
        if(t->targetname && *t->targetname) {
            if(strlen(t->targetname)>=sizeof(name) || !EditorSafe(t->targetname) ||
               G_Find(NULL,FOFS(targetname),t->targetname)!=t || G_Find(t,FOFS(targetname),t->targetname)) return qfalse;
            Q_strncpyz(name,t->targetname,sizeof(name));
            before->n=1; // named receiver is unchanged
        } else {
            if(!w->editable[dst] || !WorkSupported(t)) return qfalse;
            Com_sprintf(name,sizeof(name),"lmd_%d_%d_%d",t->s.number,level.time,++stampSerial);
            if(G_Find(NULL,FOFS(targetname),name)) return qfalse;
        }
    }
    char relay[64]={0};
    if(input){
        if(!Q_stricmp(e->classname,"target_activate") || !Q_stricmp(e->classname,"target_deactivate") ||
           !Q_stricmp(e->classname,"target_teleporter") || !Q_stricmp(key,"killtarget")){
            WorkFeedback(p,"This output addresses an entity directly. Use its In socket.");*reported=qtrue;return qfalse;
        }
        Com_sprintf(relay,sizeof(relay),"lmd_switch_%d_%d",level.time,++stampSerial);
        if(G_Find(NULL,FOFS(targetname),relay))return qfalse;
    }
    if(!input && !Q_stricmp(old,name)){
        WorkFeedback(p,"This output already has that connection.");
        *reported=qtrue;return qfalse;
    }
    if(dst>=0 && e->targetname && *e->targetname){
        int limit=MAX_GENTITIES+Lmd_logic_count();
        const char **names=malloc(sizeof(*names)*limit);
        if(!names) return qfalse;
        int count=WorkNames(limit,names);
        qboolean safe=WorkLoops(p,0,limit,NULL,names,count,e,GetEnt(g->item[dst].id));
        free(names);
        if(!safe){*reported=qtrue;return qfalse;}
    }
    *after=*before;
    for(int i=0;i<after->n;i++){
        SpawnData_t *d=cloneSpawnstring(before->item[i].identity);
        if(dst<0) Lmd_Entities_deleteSpawnstringKey(d,key);
        else Lmd_Entities_setSpawnstringKey(d,i?"targetname":key,!i && input?relay:name);
        if(!WorkBake(&after->item[i],d)) return qfalse;
    }
    if(input){
        // Native logical switches survive map saves and require no extra snapshot entity.
        SpawnData_t *d=ParseEntitySpawnstring(input==1?"classname,target_activate,":"classname,target_deactivate,");
        Lmd_Entities_setSpawnstringKey(d,"targetname",relay);
        Lmd_Entities_setSpawnstringKey(d,"target",name);
        Lmd_Entities_setSpawnstringKey(d,"lmd_builder",va("%d",w->account));
        workItem_t *it=&after->item[after->n++];
        memset(it,0,sizeof(*it));
        if(!WorkBake(it,d))return qfalse;
    }
    return qtrue;
}

// Passive, short-lived listening only. No extra snapshot entities or activator data.
static int flowWatchDeadline;
void Lmd_FlowFired(gentity_t *source,gentity_t *dest,int reason) {
    if(level.time>=flowWatchDeadline || !source) return;
    for(int i=0;i<level.maxclients;i++){
        workSpace_t *w=&workspaces[i];
        if(level.time>=w->watchUntil) continue;
        if(!w->trace && level.time<w->nextPulse)continue;
        int from=-1,to=-1;
        for(int j=0;j<w->graph.n;j++){
            workItem_t *it=&w->graph.item[j];
            if(source->s.number==it->id && source->Lmd.spawnData==it->identity) from=j;
            if(dest && dest->s.number==it->id && dest->Lmd.spawnData==it->identity) to=j;
        }
        if(w->trace){
            int a=source->s.number,b=dest?dest->s.number:-1;
            if(from<0 && to<0 && !(a>=0 && a<100000 && (w->connected[a/8]&(1<<(a%8)))) &&
               !(b>=0 && b<100000 && (w->connected[b/8]&(1<<(b%8)))))continue;
            if(w->pending>=64){w->dropped++;continue;}
            int *ev=w->events[w->pending++];
            ev[0]=a;ev[1]=b;ev[2]=reason;ev[3]=level.time;
            continue;
        }
        if(from<0 || to<0 || reason)continue;
        gentity_t *viewer=&g_entities[i];
        if(!viewer->inuse || !viewer->client || viewer->client->pers.Lmd.account!=w->owner ||
           !WorkCan(viewer,"SpawnString")) {w->watchUntil=0;continue;}
        if(level.time>=w->pulseTime){w->pulseTime=level.time+250;w->pulses=0;}
        if(++w->pulses>=4) w->nextPulse=w->pulseTime;
        trap_SendServerCommand(i,va("lmdpanel pulse %d %d %d",w->graphVersion,from,to));
    }
}

// Batch same-frame chains instead of dropping everything after four calls.
void Lmd_FlowFlush(gentity_t *p){
    if(level.time>=flowWatchDeadline || !p || (unsigned)p->s.number>=MAX_CLIENTS)return;
    workSpace_t *w=&workspaces[p->s.number];
    if(!w->trace || !w->pending || level.time>=w->watchUntil || level.time<w->nextPulse)return;
    if(!p->inuse || !p->client || p->client->pers.Lmd.account!=w->owner || !WorkCan(p,"SpawnString")){
        w->watchUntil=w->pending=0;return;
    }
    char msg[720];
    Com_sprintf(msg,sizeof(msg),"lmdpanel events %d %d",w->graphVersion,w->dropped);
    int n=min(12,w->pending);
    for(int i=0;i<n;i++){
        int *e=w->events[i];
        Q_strcat(msg,sizeof(msg),va(" %d %d %d %d",e[0],e[1],e[2],e[3]));
    }
    trap_SendServerCommand(p->s.number,msg);
    w->pending-=n;
    memmove(w->events,w->events+n,sizeof(w->events[0])*w->pending);
    w->nextPulse=level.time+125;
    w->dropped=0;
}
