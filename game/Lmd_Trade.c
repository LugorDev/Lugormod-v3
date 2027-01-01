#include "g_local.h"
#include "Lmd_Accounts_Core.h"
#include "Lmd_Commands_Core.h"
#include "Lmd_Commands_Auths.h"
#include "Lmd_Inventory.h"
#include "Lmd_Arrays.h"
#include "Lmd_Console.h"
#include <limits.h>

void Inventory_WriteObject(iObject_t *obj,char *data,unsigned int size);
iObjectDef_t *Inventory_GetObjectDef(char *name,iObjectCatagory_t **category);

typedef struct {
    int peer, revision, expires, credits, index;
    Character_t *character;
    Account_t *account;
    iObject_t *item;
    char data[MAX_STRING_CHARS], label[128];
    qboolean accepted;
} offer_t;
static offer_t offers[MAX_CLIENTS];
static int nextRevision;
static int inviteTime[MAX_CLIENTS];

static void Notice(int slot,const char *msg) {
    gentity_t *p=&g_entities[slot];
    if (!p->client || p->client->pers.connected!=CON_CONNECTED) return;
    if (Lmd_HasPanel(p)) trap_SendServerCommand(slot,va("lmdpanel tradeend \"%s\"",msg));
    Disp(p,"%s",msg);
}
static void End(int slot,const char *msg) {
    if (!offers[slot].revision) return;
    int peer=offers[slot].peer;
    memset(&offers[peer],0,sizeof(offers[peer]));
    memset(&offers[slot],0,sizeof(offers[slot]));
    Notice(slot,msg);
    Notice(peer,msg);
}
void Trade_Disconnect(int slot) {
    if (slot<0 || slot>=MAX_CLIENTS) return;
    End(slot,"Trade cancelled on disconnect.");
    inviteTime[slot]=0;
}
static qboolean Ready(int slot) {
    gentity_t *p=&g_entities[slot];
    if (!p->inuse || !p->client || p->client->pers.connected!=CON_CONNECTED ||
        !p->client->pers.Lmd.character || !p->client->pers.Lmd.account || p->health<=0 ||
        p->client->pers.Lmd.jailTime>level.time ||
        p->client->sess.sessionTeam==TEAM_SPECTATOR || p->client->ps.duelInProgress ||
        (p->r.svFlags&SVF_BOT) || (p->client->Lmd.flags&SNF_FREEZE)) return qfalse;
    offer_t *o=&offers[slot];
    return (!o->revision || (o->character==p->client->pers.Lmd.character && o->account==p->client->pers.Lmd.account))
        && Account_GetActiveCharacter(p->client->pers.Lmd.account)==p->client->pers.Lmd.character;
}
void Trade_Frame(void) {
    for (int i=0;i<level.maxclients;i++) {
        offer_t *o=&offers[i];
        if (o->revision && o->item && Ready(i)) {
            iObjectList_t *inv=Inventory_Player_GetInventory(&g_entities[i]);
            if (!inv || (unsigned)o->index>=inv->count || inv->objects[o->index]!=o->item) {
                End(i,"Offered item no longer available.");
                continue;
            }
        }
        if (o->revision && (level.time>=o->expires || !Ready(i)))
            End(i,"Trade expired or player unavailable.");
    }
}
static qboolean Number(int index,int *out) {
    char text[64],*tail;
    trap_Argv(index,text,sizeof(text));
    if (!text[0] || strlen(text)>9 || strspn(text,"0123456789")!=strlen(text)) return qfalse;
    *out=(int)strtol(text,&tail,10);
    return !*tail;
}
static qboolean CanUse(gentity_t *p,const char *name) {
    cmdEntry_t *cmd=Commands_GetEntry(name);
    return cmd && !cmd->locked && Auths_PlayerHasCommand(p,cmd) && Commands_PlayerCanUseCommand(p,cmd);
}
static qboolean Describe(int slot,offer_t *o,int index) {
    gentity_t *p=&g_entities[slot];
    iObjectList_t *inv=Inventory_Player_GetInventory(p);
    if (!inv || index<0 || index>=(int)inv->count || !CanUse(p,"inventory")) return qfalse;
    iObject_t *obj=inv->objects[index];
    // Items with ownership callbacks cannot be moved atomically.
    if (!obj || !obj->def || obj->holder!=p || obj->fields.noGive || obj->give ||
        obj->loose || obj->aquire || !obj->fields.name) return qfalse;
    iObjectCatagory_t *category=NULL;
    if (!Inventory_GetObjectDef(obj->def->name,&category) || !category || !Q_stricmp(category->name,"Quest")) return qfalse;
    o->item=obj;
    o->index=index;
    o->data[0]=0;
    Inventory_WriteObject(obj,o->data,sizeof(o->data));
    if (strlen(o->data)>=sizeof(o->data)-1) return qfalse;
    char desc[256]={0};
    if (obj->describe) obj->describe(obj,desc,sizeof(desc));
    Com_sprintf(o->label,sizeof(o->label),"%.30s [%.20s] %.66s",obj->fields.name,obj->def->name,desc);
    Q_CleanStr(o->label);
    for (char *c=o->label;*c;c++) if (*c=='"' || *c=='\\' || *c==';' || *c=='%') *c='_';
    return qtrue;
}
static void Review(int slot) {
    offer_t *a=&offers[slot],*b=&offers[a->peer];
    if (Lmd_HasPanel(&g_entities[slot]))
        trap_SendServerCommand(slot,va("lmdpanel trade %d %d %d %d %d %d \"%s\" \"%s\" %d",
            a->peer,a->revision,a->credits,b->credits,a->accepted,b->accepted,a->label,b->label,a->item?a->index:-1));
    Disp(&g_entities[slot],"Trade #%d with slot %d. Give %d CR %s. Receive %d CR %s. /trade accept %d or /trade cancel",
        a->revision,a->peer,a->credits,a->label,b->credits,b->label,a->revision);
}
static qboolean Valid(int slot) {
    offer_t *o=&offers[slot],check={0};
    gentity_t *p=&g_entities[slot];
    if (!Ready(slot) || level.time>=o->expires || !CanUse(p,"trade") || !CanUse(p,"pay")) return qfalse;
    int balance=PlayerAcc_GetCredits(p);
    if (balance<o->credits || offers[o->peer].credits>INT_MAX-(balance-o->credits)) return qfalse;
    if (offers[o->peer].item && (!CanUse(p,"inventory") || !Inventory_Player_GetInventory(p))) return qfalse;
    return !o->item || (Describe(slot,&check,o->index) && check.item==o->item &&
        !strcmp(check.data,o->data) && !strcmp(check.label,o->label));
}
static void Exchange(int slot) {
    offer_t *a=&offers[slot],*b=&offers[a->peer];
    if (!Valid(slot) || !Valid(a->peer)) { End(slot,"Trade cancelled. Offer changed or unavailable."); return; }
    // Both offers checked in the same game tick. Transfer intact stacks without
    // triggering combine/destruction callbacks or changing the item contents.
    if (a->item || b->item) {
        iObjectList_t *left=Inventory_Player_GetInventory(&g_entities[slot]);
        iObjectList_t *right=Inventory_Player_GetInventory(&g_entities[a->peer]);
        if (!left || !right || left==right) { End(slot,"Invalid inventory."); return; }
        if (a->item && b->item) {
            left->objects[a->index]=b->item;
            right->objects[b->index]=a->item;
        } else {
            iObjectList_t *src=a->item?left:right,*dst=a->item?right:left;
            offer_t *from=a->item?a:b;
            unsigned int n=Lmd_Arrays_AddArrayElement((void **)&dst->objects,sizeof(iObject_t *),&dst->count);
            dst->objects[n]=from->item;
            Lmd_Arrays_RemoveArrayElement((void **)&src->objects,from->index,sizeof(iObject_t *),&src->count);
        }
        if (a->item) a->item->holder=&g_entities[a->peer];
        if (b->item) b->item->holder=&g_entities[slot];
    }
    Accounts_SetCredits(a->account,Accounts_GetCredits(a->account)-a->credits+b->credits);
    Accounts_SetCredits(b->account,Accounts_GetCredits(b->account)-b->credits+a->credits);
    Lmd_Accounts_Modify(a->account);
    Lmd_Accounts_Modify(b->account);
    G_LogPrintf("Trade %d accounts %d and %d credits %d / %d items %d / %d\n",a->revision,
        Accounts_GetId(a->account),Accounts_GetId(b->account),a->credits,b->credits,!!a->item,!!b->item);
    End(slot,"Trade completed.");
}
void Cmd_Trade(gentity_t *p,int unused) {
    int slot=p->s.number,peer,amount,index,rev;
    char op[20];
    trap_Argv(1,op,sizeof(op));
    offer_t *a=&offers[slot];
    if (!Q_stricmp(op,"cancel")) { End(slot,"Trade cancelled."); return; }
    if (!Ready(slot) || !CanUse(p,"pay")) { Disp(p,"Trading is unavailable."); return; }
    if (!Q_stricmp(op,"accept")) {
        if (!Number(2,&rev) || !a->revision || rev!=a->revision) { Disp(p,"Check the latest offer."); return; }
        a->accepted=qtrue;
        if (offers[a->peer].accepted) Exchange(slot);
        else { Review(slot); Review(a->peer); }
        return;
    }
    if (Q_stricmp(op,"offer") || !Number(2,&peer) || peer>=level.maxclients || peer==slot ||
        !Number(3,&amount) || trap_Argc()>6) {
        if (a->revision) Review(slot);
        else Disp(p,"/trade offer <slot> <credits> [item index]");
        return;
    }
    offer_t *b=&offers[peer], proposed={0};
    if (!Ready(peer) || (a->revision && a->peer!=peer) || (b->revision && b->peer!=slot) ||
        p->client->pers.Lmd.account==g_entities[peer].client->pers.Lmd.account ||
        !CanUse(&g_entities[peer],"trade") || !CanUse(&g_entities[peer],"pay")) {
        Disp(p,"Player unavailable or already trading."); return;
    }
    if (inviteTime[slot]>level.time) { Disp(p,"Please wait before changing the offer."); return; }
    if (amount>PlayerAcc_GetCredits(p)) { Disp(p,"Insufficient credits."); return; }
    if (trap_Argc()>=5 && (!Number(4,&index) || !Describe(slot,&proposed,index))) {
        Disp(p,"Invalid or non-transferable item."); return;
    }
    // A selected inventory row can move between opening the picker and sending.
    // The fifth argument is optional so existing console clients still work.
    if (trap_Argc()==6) {
        int serial;
        if (!Number(5,&serial) || !serial || proposed.item->tradeSerial!=serial) {
            Disp(p,"Item changed. Choose it again from inventory."); return;
        }
    }
    if (!amount && !proposed.item && !b->item && !b->credits) { Disp(p,"Empty trade."); return; }
    inviteTime[slot]=level.time+2000;
    *a=proposed;
    a->credits=amount;
    a->peer=peer; b->peer=slot;
    a->character=p->client->pers.Lmd.character;
    a->account=p->client->pers.Lmd.account;
    b->character=g_entities[peer].client->pers.Lmd.character;
    b->account=g_entities[peer].client->pers.Lmd.account;
    if (++nextRevision>999999999) nextRevision=1;
    a->revision=b->revision=nextRevision;
    a->expires=b->expires=level.time+60000;
    a->accepted=b->accepted=qfalse;
    Review(slot); Review(peer);
}
