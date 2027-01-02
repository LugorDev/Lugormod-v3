// Explicit read-only page. Never send private journal rows or account identifiers.
#define INSPECT_PAGE 9
static void InspectPage(gentity_t *p,int slot,int page,int serial) {
    if(slot<0 || slot>=level.maxclients || slot>=MAX_CLIENTS || page<0 ||
       page>(MAX_ACH-1)/INSPECT_PAGE || serial<=0) return;
    gentity_t *target=&g_entities[slot];
    Account_t *account=target->inuse?Player(target):NULL;
    if(!account || !Player(p)) {
        trap_SendServerCommand(p->s.number,va("lmdpanel inspect %d %d -1",serial,slot));
        return;
    }
    journal_t *journal=Journal(account);
    int order[MAX_ACH],count=0,ap=0,stats[4]={0};
    for(int i=0;i<total;i++) {
        if(defs[i].secret)continue;
        row_t *row=Row(journal,defs[i].id,qfalse);
        if(!row || !row->unlocked)continue;
        int j=count++;
        while(j>0 && defs[order[j-1]].rarity<defs[i].rarity) {
            order[j]=order[j-1];
            j--;
        }
        order[j]=i;
        ap+=defs[i].points;
    }
    Ach_ImportStats(account,stats);
    if(page*INSPECT_PAGE>=count)page=0;
    trap_SendServerCommand(p->s.number,va("lmdpanel inspect %d %d %d %d %d %d %d %d %d",
        serial,slot,count,page,ap,stats[0],stats[1],stats[2],stats[3]));
    // Three rows fit comfortably under the reliable command limit, even with custom titles.
    for(int first=0;first<INSPECT_PAGE && page*INSPECT_PAGE+first<count;first+=3) {
        char line[900];
        Com_sprintf(line,sizeof(line),"lmdpanel medals %d %d %d",serial,slot,first);
        for(int k=0;k<3 && page*INSPECT_PAGE+first+k<count;k++) {
            definition_t *d=&defs[order[page*INSPECT_PAGE+first+k]];
            char item[260];
            Com_sprintf(item,sizeof(item)," %d %d %d %s \"%s\" \"%s\" \"%s\"",
                d->rarity,d->points,d->goal,d->icon,d->category,d->title,d->text);
            Q_strcat(line,sizeof(line),item);
        }
        trap_SendServerCommand(p->s.number,line);
    }
}
