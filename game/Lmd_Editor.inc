// Called only through the existing authenticated SpawnString command.
#define EDIT_HISTORY 16
typedef struct { char key[40],before[192],after[192]; qboolean existed; } change_t;
typedef struct {
    int id,revision,at,count;
    Account_t *owner;
    SpawnData_t *data;
    char snapshot[4096];
    change_t history[EDIT_HISTORY];
} editor_t;
static editor_t editors[MAX_CLIENTS];
static int editorRevision;
static void WorkClear(int slot);
void Editor_Disconnect(int slot) {
    if (slot>=0 && slot<MAX_CLIENTS) { memset(&editors[slot],0,sizeof(editor_t)); WorkClear(slot); }
}
static qboolean EditorSafe(const char *s) {
    for (;*s;s++) if ((unsigned char)*s<32 || strchr("\";\\,%",*s)) return qfalse;
    return qtrue;
}
static void EditorCenter(gentity_t *e,vec3_t out) {
    if (e->r.bmodel && e->r.linked) {
        VectorAdd(e->r.absmin,e->r.absmax,out);
        VectorScale(out,.5f,out);
    } else VectorCopy(e->r.currentOrigin,out);
}
static void EditorReport(gentity_t *p,editor_t *ed,gentity_t *e);
#include "Lmd_Workspace.inc"
static void EditorReport(gentity_t *p,editor_t *ed,gentity_t *e) {
    vec3_t pos;
    EditorCenter(e,pos);
    if (++editorRevision>99999999) editorRevision=1;
    ed->revision=editorRevision;
    trap_SendServerCommand(p->s.number,va("lmdpanel entity %d %d %d %d %.3f %.3f %.3f %.3f %.3f %.3f",
        ed->id,ed->revision,ed->at,ed->count,pos[0],pos[1],pos[2],e->r.currentOrigin[0],e->r.currentOrigin[1],e->r.currentOrigin[2]));
    // Small chunks keep the reliable command queue bounded even with large spawnstrings.
    char fields[sizeof(ed->snapshot)];
    Lmd_EditorFields(ed->data,fields,sizeof(fields));
    for (int i=0;fields[i];) {
        char chunk[680];
        Q_strncpyz(chunk,fields+i,sizeof(chunk));
        i+=(int)strlen(chunk);
        for (char *c=chunk;*c;c++) if (*c=='"' || *c=='\\' || *c==';' || (unsigned char)*c<32) *c='_';
        trap_SendServerCommand(p->s.number,va("lmdpanel fields \"%s\"",chunk));
    }
    WorkReport(p,e);
    int sent=0;
    for (int side=0;side<2;side++) {
        char *name=side?e->targetname:e->target;
        if (!name || !*name) continue;
        gentity_t *t=NULL;
        while (sent<12 && (t=G_Find(t,side?FOFS(target):FOFS(targetname),name))) {
            if (t==e || !t->inuse || t->client) continue;
            EditorCenter(t,pos);
            trap_SendServerCommand(p->s.number,va("lmdpanel link %d %d %.2f %.2f %.2f",side,t->s.number,pos[0],pos[1],pos[2]));
            sent++;
        }
    }
}
static void EditorCommand(gentity_t *p) {
    if (!Lmd_HasPanel(p)) return;
    editor_t *ed=&editors[p->s.number];
    char op[20],arg[32],current[4096];
    trap_Argv(2,op,sizeof(op));
    trap_Argv(3,arg,sizeof(arg));
    if (!strcmp(op,"markers")) { WorkMarkers(p,!strcmp(arg,"1")); return; }
    if (!strcmp(op,"near") || !strcmp(op,"check")) {WorkBrowse(p,NULL,op,max(0,min(99999,atoi(arg))));return;}
    qboolean select=!strcmp(op,"select");
    gentity_t *e=NULL;
    if (select && !*arg) e=AimAnyTarget(p,8192);
    else {
        int n=ed->id;
        if (select) {
            if (strlen(arg)>5 || strspn(arg,"0123456789")!=strlen(arg)) return;
            n=atoi(arg);
        }
        if (n>=MAX_CLIENTS && n<ENTITYNUM_WORLD) e=&g_entities[n];
        else if (n>=MAX_GENTITIES) e=Lmd_logic_entity(n-MAX_GENTITIES);
    }
    if (!e || !e->inuse || e->client || !e->Lmd.spawnData || e->s.number<MAX_CLIENTS ||
        (e->s.number>=ENTITYNUM_WORLD && !e->Lmd.logical) || Lmd_Entites_GetSpawnstringLen(e->Lmd.spawnData)>=sizeof(current)) {
        Disp(p,"Aim at a custom entity or enter its number."); return;
    }
    Lmd_Entities_getSpawnstring(e->Lmd.spawnData,current,sizeof(current));
    if (select) {
        if (ed->data!=e->Lmd.spawnData || ed->id!=e->s.number || ed->owner!=p->client->pers.Lmd.account ||
            strcmp(ed->snapshot,current)) memset(ed,0,sizeof(*ed));
        ed->owner=p->client->pers.Lmd.account;
        ed->id=e->s.number;
        ed->data=e->Lmd.spawnData;
        Q_strncpyz(ed->snapshot,current,sizeof(ed->snapshot));
        EditorReport(p,ed,e);
        return;
    }
    if (!ed->revision || ed->revision!=atoi(arg) || ed->owner!=p->client->pers.Lmd.account ||
        ed->data!=e->Lmd.spawnData || strcmp(ed->snapshot,current)) {
        WorkFeedback(p,"Selection changed. Reload the entity and review your changes.");
        Disp(p,"Selection changed. Select the entity again."); return;
    }
    if (!strcmp(op,"work")) { WorkCommand(p,ed,e); return; }
    change_t c={0};
    qboolean undo=!strcmp(op,"undo"),redo=!strcmp(op,"redo");
    if (undo || redo) {
        int k=undo?ed->at-1:ed->at;
        if (k<0 || k>=ed->count) { Disp(p,"No more history."); return; }
        c=ed->history[k];
    } else if (!strcmp(op,"set") && trap_Argc()==6) {
        char key[MAX_STRING_CHARS],val[MAX_STRING_CHARS],old[MAX_STRING_CHARS]={0};
        trap_Argv(4,key,sizeof(key));
        trap_Argv(5,val,sizeof(val));
        c.existed=Lmd_Entities_getSpawnstringKey(ed->data,key,old,sizeof(old));
        if (!*key || !*val || !EditorSafe(key) || !EditorSafe(val) || !Q_stricmp(key,"classname") ||
            strlen(key)>=sizeof(c.key) || strlen(val)>=sizeof(c.after) || strlen(old)>=sizeof(c.before) ||
            strlen(current)+strlen(key)+strlen(val)+4>=sizeof(current)) {
            Disp(p,"Invalid or oversized edit."); return;
        }
        Q_strncpyz(c.key,key,sizeof(c.key));
        Q_strncpyz(c.before,old,sizeof(c.before));
        Q_strncpyz(c.after,val,sizeof(c.after));
    } else return;
    SpawnData_t *backup=cloneSpawnstring(ed->data);
    if (!backup) return;
    if (undo && !c.existed) Lmd_Entities_deleteSpawnstringKey(ed->data,c.key);
    else Lmd_Entities_setSpawnstringKey(ed->data,c.key,undo?c.before:c.after);
    qboolean bounds=e->Lmd.displayBounds;
    if (!spawnEntity(e,ed->data)) {
        qboolean restored=spawnEntity(e,backup)!=NULL;
        Editor_Disconnect(p->s.number);
        Disp(p,restored?"Edit rejected. Original restored.":"Edit failed and restore failed.");
        return;
    }
    removeSpawnstring(backup);
    if (bounds) { e->Lmd.displayBounds=qtrue; e->think=Lmd_Bounds_Think; e->nextthink=level.time; }
    if (undo) ed->at--;
    else if (redo) ed->at++;
    else {
        if (ed->at==EDIT_HISTORY) {
            memmove(ed->history,ed->history+1,sizeof(change_t)*(EDIT_HISTORY-1));
            ed->at--;
        }
        ed->history[ed->at++]=c;
        ed->count=ed->at;
    }
    ed->data=e->Lmd.spawnData;
    if (!ed->data || Lmd_Entites_GetSpawnstringLen(ed->data)>=sizeof(ed->snapshot)) {
        Editor_Disconnect(p->s.number); return;
    }
    Lmd_Entities_getSpawnstring(ed->data,ed->snapshot,sizeof(ed->snapshot));
    workSpace_t *w=&workspaces[p->s.number];
    for(int i=0;i<w->selection.n;i++) if(w->selection.item[i].id==ed->id && w->selection.item[i].identity) {
        workItem_t updated;
        if(WorkCapture(&updated,e) && WorkText(ed->data,updated.text)) w->selection.item[i]=updated;
    }
    Q_strncpyz(w->last,undo?"Undo":redo?"Redo":c.key,sizeof(w->last));
    EditorReport(p,ed,e);
}
