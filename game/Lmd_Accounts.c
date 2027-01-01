
#include "g_local.h"

#include "Lmd_Accounts_Core.h"
#include "Lmd_Accounts_Stats.h"
#include "Lmd_Commands_Auths.h"
#include "Lmd_Professions.h"
int Professions_StartingLevel(void);
#include "Lmd_Checksum.h"
#include "Lmd_Time.h"
#include "Lmd_IPs.h"
#include "Lmd_Commands_Core.h"
#include "Lmd_Console.h"
#include "Lmd_SpecialSkills.h"

Account_t *Accounts_New(char *username, char *name, char *password);
void Accounts_Save(Account_t *acc);

#define LEVEL_SCORE 11
#define MAX_LEVEL  40

void RenamePlayer( gentity_t *ent, char *Name) {
	char userinfo[MAX_INFO_STRING];
	int clientNum;
	if(!ent->client)
		return;
	if(!Name)
		return;
	if(strlen(Name) > MAX_NETNAME)
		return;
	clientNum = ent->s.number;
	trap_GetUserinfo(clientNum, userinfo, sizeof(userinfo));
	Info_SetValueForKey(userinfo, "name", Name);
	trap_SetUserinfo(clientNum, userinfo);	
	ent->client->pers.netnameTime = 0;//
	ClientUserinfoChanged( clientNum );
}

void checkLevelUp(gentity_t *ent){
	int myLevel = PlayerAcc_Prof_GetLevel(ent);
	int myTime = PlayerAcc_GetTime(ent);
	int levelUp = 0;
	if(myLevel && PlayerAcc_Prof_GetProfession(ent) != PROF_ADMIN){
		qboolean lvlup = qfalse;
		while(myLevel * LEVEL_SCORE <= PlayerAcc_GetScore(ent) && myLevel * myLevel * 3600 * 2 <= myTime && myLevel < MAX_LEVEL){
			levelUp++;
			myLevel++;
		}
		if(levelUp > 0){
			int flags = PlayerAcc_GetFlags(ent);
			if(flags & ACCFLAGS_NOPROFCRLOSS){
				PlayerAcc_AddFlags(ent, -ACCFLAGS_NOPROFCRLOSS);
				Disp(ent, "^3Your free profession change has been canceled.");
			}
			Disp(ent, va("You have gained %i level%s, you are now level %i.", levelUp, (levelUp>1)?"s":"", myLevel));
			PlayerAcc_Prof_SetLevel(ent, myLevel);
			WP_InitForcePowers(ent);
		}
	}
}

void creditsByTime(gentity_t *ent, int playtime);
void updatePlayer(gentity_t *ent){
	if(ent->client->pers.Lmd.account) {
		int prof = PlayerAcc_Prof_GetProfession(ent);
		if(prof == PROF_NONE || prof == PROF_BOT){
			checkLevelUp(ent);
		}
	}

	//Ufo: admins often perform their tasks while spectating
	if (Auths_PlayerHasAdmin(ent) || (ent->client->sess.sessionTeam != TEAM_SPECTATOR && !(ent->client->pers.Lmd.jailTime > level.time))){
		int playtime = (int)((level.time - ent->client->pers.Lmd.playTime) / 1000);
		// Add money by time
		if ((g_cmdDisable.integer & 256) && !Auths_PlayerHasAdmin(ent)){
			creditsByTime(ent, playtime);
		}
		PlayerAcc_SetTime(ent, PlayerAcc_GetTime(ent) + playtime);
	}

	ent->client->pers.Lmd.playTime = level.time;
}


void Lmd_Accounts_LogAction(gentity_t *player, Account_t *acc, char* action) {
	char* username = Accounts_GetUsername(acc);
	G_LogPrintf("Player \"%s\" (%s) has %s.\n", player->client->pers.netname, username, action);
	Auths_DispAdmins(va(CT_B"Player \'"CT_N"%s"CT_B"\' ("CT_B_V"%s"CT_B") has %s.", player->client->pers.netname, username, action));
}


typedef struct hiscore_s{
	Account_t *acc;
	int val;
	//struct hiscore_s *next;
}hiscore_t;

void HiScore (gentity_t *ent, int field){
	hiscore_t list[10];
	memset(list, 0, sizeof(list));
	int num_accounts = Accounts_Count();
	int i, i2;
	int valNew;
	int shiftIndex;
	Account_t *acc;
	for(i = 0;i<10;i++){
		list[i].val = -Q3_INFINITE;
	}
	for(i = 0; i < num_accounts; i++){
		acc = Accounts_Get(i);
		if(Accounts_Prof_GetProfession(acc) == PROF_ADMIN)
			continue;
		switch(field){
			case 1:
				valNew = Accounts_GetTime(acc);
				break;
			case 2:
				valNew = Accounts_GetCredits(acc);
				break;
			case 3:
				valNew = Accounts_Prof_GetLevel(acc);
				break;
			case 4:
				valNew = Accounts_Stats_GetKills(acc);
				break;
			case 5:
				valNew = Accounts_Stats_GetStashes(acc);
				break;
			default:
				valNew = Accounts_GetScore(acc);
				break;
		}
		shiftIndex = -1;
		for(i2 = 0;i2 < 10;i2++){
			if(list[i2].val < valNew){
				shiftIndex = i2;
				break;
			}
		}
		if(shiftIndex < 0)
			continue;
		if(shiftIndex < 9){
			//shift list array members from shiftIndex to 9 down.
			memcpy((list + shiftIndex + 1), list + shiftIndex, ((10 - shiftIndex) - 1) * sizeof(list[0]));
		}
		list[shiftIndex].acc = acc;
		list[shiftIndex].val = valNew;
	}

	char dstr[MAX_STRING_CHARS];
	char name[MAX_NAME_LENGTH];
	char *ptr;

	for(i = 0;i<10;i++){
		if(!list[i].acc)
			break;
		ptr = Accounts_GetName(list[i].acc);
		if(!ptr)
			Q_strncpyz(name, "^3<^1ERROR^3>", sizeof(name));
		else
			Q_strncpyz(name, ptr, sizeof(name));
		Q_CleanStrC(name); //needed so credit amount lines up
		Q_strncpyz(dstr, va("^3%-32s", name), sizeof(dstr));
		switch(field){
			case 1:
				Q_strcat(dstr, sizeof(dstr), va(" ^2%6i^3:^2%02i", 
					Accounts_GetTime(list[i].acc)/3600 ,(list[i].val/60)%60));
				break;
			default:
				Q_strcat(dstr, sizeof(dstr), va("  ^2%8i", list[i].val));
				break;
		}
		Disp(ent, dstr);
	}

}

typedef struct hiratio_s {
	Account_t* acc;
	int numerator;
	int denominator;
	float ratio;
} hiratio_t;

void HiRatio(gentity_t* ent, int field) {
	hiratio_t list[10];
	memset(list, 0, sizeof(list));
	int num_accounts = Accounts_Count();
	int numerator, denominator;
	float ratio;
	int shiftIndex;
	Account_t* acc;
	for (int i = 0; i < 10; i++) {
		list[i].ratio = -INFINITY;
	}
	for (int i = 0; i < num_accounts; i++) {
		acc = Accounts_Get(i);
		if (Accounts_Prof_GetProfession(acc) == PROF_ADMIN)
			continue;
		switch (field) {
		case RATIO_DUEL_WIN_LOSS:
			if (Accounts_Prof_GetProfession(acc) == PROF_MERC) {
				continue; // Mercenaries cannot duel
			}
			numerator = Accounts_Stats_GetDuelsWon(acc);
			denominator = Accounts_Stats_GetDuels(acc) - numerator;
			ratio = (float)numerator / max(denominator, 1); // Do not divide by 0
			break;
		case RATIO_HIT_MISS:
			if (Accounts_Prof_GetProfession(acc) == PROF_JEDI) {
				// Force users cannot use weapons, so they can't get shots,
				// but they can get hits without shots (by deflecting projectiles with their lightsaber),
				// so they're excluded from the accuracy ratio (hit/miss)
				continue;
			}
			numerator = Accounts_Stats_GetHits(acc);
			denominator = Accounts_Stats_GetShots(acc) - numerator;
			ratio = (float)numerator / max(denominator, 1); // Do not divide by 0
			break;
		default: // RATIO_KILL_DEATH
			numerator = Accounts_Stats_GetKills(acc);
			denominator = Accounts_Stats_GetDeaths(acc);
			ratio = (float)numerator / max(denominator, 1); // Do not divide by 0
			break;
		}
		shiftIndex = -1;
		for (int j = 0; j < 10; j++) {
			if (list[j].ratio < ratio) {
				shiftIndex = j;
				break;
			}
		}
		if (shiftIndex < 0)
			continue;
		if (shiftIndex < 9) {
			//shift list array members from shiftIndex to 9 down.
			memcpy((list + shiftIndex + 1), list + shiftIndex, ((10 - shiftIndex) - 1) * sizeof(list[0]));
		}
		list[shiftIndex].acc = acc;
		list[shiftIndex].numerator = numerator;
		list[shiftIndex].denominator = denominator;
		list[shiftIndex].ratio = ratio;
	}

	char dstr[MAX_STRING_CHARS];
	char name[MAX_NAME_LENGTH];
	char* ptr;

	for (int i = 0; i < 10; i++) {
		if (!list[i].acc)
			break;
		ptr = Accounts_GetName(list[i].acc);
		if (!ptr)
			Q_strncpyz(name, "^3<^1ERROR^3>", sizeof(name));
		else
			Q_strncpyz(name, ptr, sizeof(name));
		Q_CleanStrC(name); //needed for amount to line up
		Q_strncpyz(dstr, va("^3%-32s", name), sizeof(dstr));
		switch (field) {
		case RATIO_DUEL_WIN_LOSS:
			if (list[i].denominator == 0) {
				Q_strcat(
					dstr,
					sizeof(dstr),
					va(" ^2 -   ^3(^2%i ^3Wins, ^2%i ^3Losses)", list[i].numerator, list[i].denominator)
				);
			} else { // list[i].denominator != 0
				Q_strcat(
					dstr,
					sizeof(dstr),
					va(" ^2%.2f ^3(^2%i ^3Wins, ^2%i ^3Losses)", list[i].ratio, list[i].numerator, list[i].denominator)
				);
			}
			break;
		case RATIO_HIT_MISS:
			if (list[i].denominator == 0) {
				Q_strcat(
					dstr,
					sizeof(dstr),
					va(" ^2 -   ^3(^2%i ^3Hits, ^2%i ^3Misses)", list[i].numerator, list[i].denominator)
				);
			} else { // list[i].denominator != 0
				Q_strcat(
					dstr,
					sizeof(dstr),
					va(" ^2%.2f ^3(^2%i ^3Hits, ^2%i ^3Misses)", list[i].ratio, list[i].numerator, list[i].denominator)
				);
			}
			break;
		default: // RATIO_KILL_DEATH
			if (list[i].denominator == 0) {
				Q_strcat(
					dstr,
					sizeof(dstr),
					va(" ^2 -   ^3(^2%i ^3Kills, ^2%i ^3Deaths)", list[i].numerator, list[i].denominator)
				);
			} else { // list[i].denominator != 0
				Q_strcat(
					dstr,
					sizeof(dstr),
					va(" ^2%.2f ^3(^2%i ^3Kills, ^2%i ^3Deaths)", list[i].ratio, list[i].numerator, list[i].denominator)
				);
			}
			break;
		}
		Disp(ent, dstr);
	}
}

int Jedi_GetAccSide(Account_t *acc);
void GetStats(gentity_t *ent, Account_t *acc){
	int prof, time, lvl, authrank;
	char *c;
	char *authlist;
	char lastLogin[MAX_STRING_CHARS];

	char *secCode;

	if(!acc)
		return;

	prof = Accounts_Prof_GetProfession(acc);
	time = Accounts_GetTime(acc);
	lvl = Accounts_Prof_GetLevel(acc);
	authlist = Auths_QuickAuthList(acc);
	authrank = Auths_GetRank(acc);
	Time_ToHumanString(Accounts_GetLastLogin(acc), lastLogin, sizeof(lastLogin));

	secCode = Accounts_GetSeccode(acc);

	Disp(ent, va(
		"^3Id:            ^2%i\n"
		"^3Name:          ^7%s\n"
		"^3Username:      ^2%s\n"
		"^3Security code: ^2%s\n"
		"^3Credits:       ^2%i\n"
		"^3Time:          ^2%i^3:^2%02i\n"
		"^3Level:         ^2%i\n"
		"^3Score:         ^2%i",
		Accounts_GetId(acc),
		Accounts_GetName(acc),
		Accounts_GetUsername(acc),
		(secCode != NULL) ? secCode : "^1<none>",
		Accounts_GetCredits(acc), 
		time/3600, (time/60)%60, 
		lvl, Accounts_GetScore(acc)));
	if(prof == PROF_NONE)
		c = "^2None";
	else if(prof == PROF_ADMIN)
		c = "^6God";
	else if(prof == PROF_BOT)
		c = "^1Bot";
	else if(prof == PROF_JEDI)
	{
		switch(Jedi_GetAccSide(acc))
		{
		case 0:
		default:
			//Ufo:
			c = "^5Force user";
			break;
		case 1:
			c = "^4Jedi";
			break;
		case 2:
			c = "^1Sith";
			break;
		}
	}
	else if(prof == PROF_MERC)
		c = "^3Merc";
	if(prof == PROF_NONE)
		Disp(ent, va("^3Next level up: ^2%i^3 points and ^2%i^3 hours", (lvl * LEVEL_SCORE), (lvl * lvl * 2)));
	Disp(ent, va(
		"^3Logins:        ^2%i\n"
		"^3Last login:    ^2%s\n"
		"^3Kills:         ^2%i\n"
		"^3Deaths:        ^2%i\n"
		"^3Stashes:       ^2%i\n"
		"^3Total duels    ^2%i\n"
		"^3Duels won:     ^2%i\n"
		"^3Total shots:   ^2%i\n"
		"^3Shots hit:     ^2%i\n"
		"^3Profession:    ^2%s",
		Accounts_GetLogins(acc),
		lastLogin,
		Accounts_Stats_GetKills(acc),
		Accounts_Stats_GetDeaths(acc),
		Accounts_Stats_GetStashes(acc), Accounts_Stats_GetDuels(acc), Accounts_Stats_GetDuelsWon(acc),
		Accounts_Stats_GetShots(acc), Accounts_Stats_GetHits(acc), c));

	if(authlist[0])
		Disp(ent, va("^3Authfile(s):   ^2%s", authlist));
	if(authrank)
		Disp(ent, va("^3Authrank:      ^2%i", authrank));
	if(!ent) {
		IP_t ip;
		Accounts_GetLastIp(acc, ip);
		Disp(ent, va("^3Last IP:       ^2%s", Lmd_IPs_IPToString(ip)));
	}
}

void listAdmins(gentity_t *ent){
	int i, count = 0;
	int max = Accounts_Count();
	Account_t *acc;
	for(i = 0; i < max; i++) {
		acc = Accounts_Get(i);
		if(Auths_AccHasAdmin(acc)){
			Disp(ent, va("^3%-30s ^2%i %s", Accounts_GetUsername(acc), Auths_GetRank(acc), Auths_QuickAuthList(acc)));
			count++;
		}
	}
	Disp (ent, va(CT_V"%i"CT_B" nicks.", count));
}

void clearLevels(void){
	int i, max = Accounts_Count();
	Account_t *acc;
	for(i = 0; i < max; i++) {
		acc = Accounts_Get(i);
		if(Auths_AccHasAdmin(acc))
			continue;
		Accounts_Prof_SetLevel(acc, 0);
	}
}

void clearCash(void){
	int i, max = Accounts_Count();
	Account_t *acc;
	for(i = 0; i < max; i++) {
		acc = Accounts_Get(i);
		if(Auths_AccHasAdmin(acc))
			continue;
		Accounts_SetCredits(acc, 0);
	}
}

void clearScore(void){
	int i, max = Accounts_Count();
	Account_t *acc;
	for(i = 0; i < max; i++) {
		acc = Accounts_Get(i);
		if(Auths_AccHasAdmin(acc))
			continue;
		Accounts_SetScore(acc, 0);
	}
}

void clearTime(void){
	int i, max = Accounts_Count();
	Account_t *acc;
	for(i = 0; i < max; i++) {
		acc = Accounts_Get(i);
		if(Auths_AccHasAdmin(acc))
			continue;
		Accounts_SetTime(acc, 0);
	}
}

void clearAccounts(void){
	int i, max = Accounts_Count();
	Account_t *acc;
	for(i = max - 1; i >= 0; i--) {
		acc = Accounts_Get(i);
		if(Auths_AccHasAdmin(acc))
			continue;
		Accounts_Delete(acc);
	}
}

void clearSkills(void){
	int i, max = Accounts_Count();
	Account_t *acc;
	for(i = 0; i < max; i++) {
		acc = Accounts_Get(i);
		if(Auths_AccHasAdmin(acc))
			continue;
		Accounts_Prof_ClearData(acc);
	}
}

int recallDroppedCredits(gentity_t *ent);
void Lmd_Accounts_Player_DeselectCharacter(gentity_t *ent);
void Lmd_Accounts_Player_Logout(gentity_t *ent){
	Account_t *acc = ent->client->pers.Lmd.account;

	if(ent->client->pers.Lmd.jailTime > level.time)
		return;

	if(!acc){
		if(Auths_PlayerHasTempAdmin(ent)){
			Auths_RemoveTempAdmin(ent, NULL);
			Disp(ent, "^3You have logged out of admin.");
		}
		return;
	}

	if (ent->client->pers.Lmd.character) {
		recallDroppedCredits(ent);
		updatePlayer(ent);
		Lmd_Accounts_Player_DeselectCharacter(ent);
	}

	ent->client->pers.Lmd.account = 0;
	ent->client->sess.Lmd.id = 0;

	Lmd_Accounts_LogAction(ent, acc, "logged out");

	ent->client->ps.userInt3 &= ~(1 << 1);

	RenamePlayer(ent, "Padawan");

	SetTeam(ent, "s");
	Disp(ent, "^3You have logged out.");
}

extern vmCvar_t lmd_startingcr;
int accountLiveTime(int level);
void Lmd_IPs_AddName(IP_t ip, char *name);
void Lmd_IPs_AddAccount(IP_t ip, int id);
void Inventory_Player_Login(gentity_t *player);
void Inventory_Player_Logout(gentity_t *player);
void PlayerGuide_Player_Login(gentity_t *ent);

// Bind a character to a logged-in player. Pulls profession/inventory/skills onto the
// player session, sets the in-game name, and respawns if needed. Caller must already
// have set pers.Lmd.account.
qboolean Lmd_Accounts_Player_SelectCharacter(gentity_t *ent, Character_t *ch) {
	char uinfo[MAX_INFO_STRING];
	if (!ent || !ent->client || !ch)
		return qfalse;
	Account_t *acc = ent->client->pers.Lmd.account;
	if (!acc || Character_GetAccount(ch) != acc)
		return qfalse;

	Account_SetActiveCharacter(acc, ch);
	ent->client->pers.Lmd.character = ch;
	Character_StampLastPlayed(ch);

	if (!Accounts_Prof_GetLevel(acc)) {
		Accounts_Prof_SetProfession(acc, PROF_NONE);
		Accounts_Prof_SetLevel(acc, Professions_StartingLevel());
		Accounts_SetScore(acc, 10);
		if (lmd_startingcr.integer > 0) {
			Accounts_SetCredits(acc, lmd_startingcr.integer);
			Accounts_AddFlags(acc, ACCFLAGS_NOPROFCRLOSS);
		}
	}

	int prof = Accounts_Prof_GetProfession(acc);
	if ((prof == PROF_NONE || prof == PROF_JEDI || prof == PROF_MERC) &&
		Accounts_Prof_GetLevel(acc) < Professions_StartingLevel())
		Accounts_Prof_SetLevel(acc, Professions_StartingLevel());
	if (prof != PROF_BOT) {
		ent->flags &= ~FL_GODMODE;
		if (ent->client->sess.sessionTeam != TEAM_SPECTATOR) {
			ent->client->ps.stats[STAT_HEALTH] = ent->health = 0;
			ClientSpawn(ent);
		}
	}

	WP_InitForcePowers(ent);

	char *name = Character_GetName(ch);
	trap_GetUserinfo(ent->s.number, uinfo, sizeof(uinfo));
	Q_strncpyz(ent->client->pers.netname, name, sizeof(ent->client->pers.netname));
	Lmd_IPs_AddName(ent->client->sess.Lmd.ip, ent->client->pers.netname);
	Lmd_IPs_AddAccount(ent->client->sess.Lmd.ip, Accounts_GetId(acc));
	Info_SetValueForKey(uinfo, "name", name);
	trap_SetUserinfo(ent->s.number, uinfo);
	ClientUserinfoChanged(ent->s.number);

	Inventory_Player_Login(ent);
	PlayerGuide_Player_Login(ent);

	return qtrue;
}

// Drop the currently-selected character without logging the player out of the account.
void Lmd_Accounts_Player_DeselectCharacter(gentity_t *ent) {
	if (!ent || !ent->client || !ent->client->pers.Lmd.character)
		return;
	Account_t *acc = ent->client->pers.Lmd.account;
	Inventory_Player_Logout(ent);
	SSkills_Reset(ent, qfalse);
	// Keep the last character available to offline administrative getters.
	ent->client->pers.Lmd.character = NULL;
}

qboolean Lmd_Accounts_Player_Login(gentity_t *ent, Account_t *acc){
	int i;

	for (i = 0; i < MAX_CLIENTS;i++){
		if (g_entities[i].inuse && i != ent->s.number && g_entities[i].client->pers.Lmd.account == acc) {
			return qfalse;
		}
	}

	Accounts_SetLogins(acc, Accounts_GetLogins(acc) + 1);

	ent->client->pers.Lmd.playTime = level.time;
	ent->client->pers.Lmd.account = acc;
	ent->client->pers.Lmd.character = NULL;
	ent->client->sess.Lmd.id = Accounts_GetId(acc);

	Accounts_SetLastIp(acc, ent->client->sess.Lmd.ip);
	Accounts_SetLastLogin(acc, Time_Now());

	//Ufo: we don't want admins without proper flag to start with admin chatmode
	if (Auths_AccHasAdmin(acc) && Auths_AccHasAuthFlag(acc, AUTH_ADMINCHAT)) {
		ent->client->pers.Lmd.chatMode[1] = SAY_ADMINS;
	}

	if (Auths_AccHasAuthFlag(acc, AUTH_NO_FLOODPROTECTION))
		ent->client->ps.userInt3 |= 1 << 1;
	
	Lmd_Accounts_LogAction(ent, acc, "logged in");

	// Auto-select the most recently played character. Falls back to characters[0]
	// when no character has ever been played (e.g. fresh registration / migration).
	Character_t *recent = Account_GetMostRecentCharacter(acc);
	if (recent) {
		Lmd_Accounts_Player_SelectCharacter(ent, recent);
		if (Account_GetNumCharacters(acc) > 1) {
			Disp(ent, va("^3Resumed ^7%s^3. Use ^2/charlist^3 and ^2/charselect <name|index>^3 to switch.",
				Character_GetName(recent)));
		}
	}

	return qtrue;
}

extern vmCvar_t lmd_loginsecurity;

void Lmd_Accounts_Player_CreateSecurityCode(gentity_t *ent, Account_t *acc) {
	char *code = Accounts_NewSeccode(acc);
	int flags = Accounts_GetFlags(acc);
	Disp(ent, va(
		"\n"
		"^3----IMPORTANT----\n"
		"^3Your new security code is:\n"
		"\n"
		"^2%s\n"
		"\n"
		"^3If you have security codes enabled, you will be asked for this code if you log in from a new ip.\n"
		"^3------------------\n"
		"\n",
		code));
	Disp(ent, va(
		"^3Your security code usage is currently %s^3.\n"
		"^3As Lugormod can not guarentee your password is safe, it is recommended you keep this on.\n"
		"^3You may enable or disable your security code by using the \'^2/seccode^3\' command.\n"
		"^3You may see your security code at any time by using the \'^2stats^3\' command.\n",
		(flags & ACCFLAGS_NOSECCODE) ? "^1disabled" : "^2enabled"));

	trap_SendServerCommand(ent->s.number, va("cp \""
		"^3Your security code is ^2%s^3\n"
		"^3This code is to ensure your account is not compromized if someone steals your password.\n"
		"^3More information has been written to the console."
		"\"", code));
}

qboolean Lmd_Accounts_Player_TryLogin(gentity_t *ent, char *username, char *pass, char *secCode){
	unsigned long int chk = Checksum(pass);
	
	int i;
	Account_t *acc;
	char *accSec;
	IP_t lastIP;
	int flags; 

	if (!ent || !ent->client || !pass || duelInProgress(&ent->client->ps)){
		Disp(ent, "^3You cannot login at this time.");
		return qfalse;
	}

	if(ent->client->pers.Lmd.account){
		Disp(ent, "^3You are currently logged in.");
		return qfalse;
	}

	acc = Accounts_GetByUsername(username);
	if (!acc) {
		Disp(ent, "^1Invalid username or password.");
		return qfalse;
	}

	if (Accounts_GetPassword(acc) != chk) {
		Disp(ent, "^1Invalid username or password.");
		return qfalse;
	}

	flags = Accounts_GetFlags(acc);

	accSec = Accounts_GetSeccode(acc);
	Accounts_GetLastIp(acc, lastIP);
	if (!(flags & ACCFLAGS_NOSECCODE)) {
		if (accSec && lastIP[0] && Lmd_IPs_CompareIP(ent->client->sess.Lmd.ip, lastIP) == qfalse) {
			if(!secCode[0]) {
				Disp(ent, "^3Your ip does no match the last logged ip.  You must enter your security code to login.");
				return qfalse;
			}
			else if(stricmp(accSec, secCode) != 0) {
				Disp(ent, "^3Invalid security code.");
				return qfalse;
			}
		}
	}

	for (i = 0; i < MAX_CLIENTS;i++){
		if (g_entities[i].inuse && i != ent->s.number && g_entities[i].client->pers.Lmd.account == acc){
			Disp(ent, "^1Someone is using that account.");
			trap_SendServerCommand(i, va("cp \"^1WARNING\n^3Client ^1%i^3 (name ^2\'%s\'^3) is trying\n^3to log on to your account.\"",
				ent->s.number, ent->client->pers.netname));
			Com_Printf("info: %s (%i) is trying to log on to %s's account.\n", ent->client->pers.netname, ent->s.number, g_entities[i].client->pers.netname);
			return qfalse;
		}
	}

	if(Lmd_Accounts_Player_Login(ent, acc)) {
		if (!Auths_AccHasAdmin(acc)){
			Disp(ent, va("^2Login successful.\n^3The account will expire in ^2%i^3 days if you do not login before that.", accountLiveTime(Accounts_Prof_GetLevel(acc))));
		}
		else{
			Disp(ent, va("^2Login successful. \n^3You are authenticated with ^2%s^3.", Auths_QuickAuthList(acc)));
		}
	}
	else {
		Disp(ent, "^1Could not log in.");
	}

	if (lmd_loginsecurity.integer == 1 || (lmd_loginsecurity.integer == 2 && Auths_GetRank(acc) > 0)) {
		if (flags & ACCFLAGS_NOSECCODE || accSec == NULL) {
			Disp(ent, "^3This server requires you to have a security code.  Your security code has been enabled.\n");
			Accounts_AddFlags(acc, -ACCFLAGS_NOSECCODE);
			if(!accSec) {
				Lmd_Accounts_Player_CreateSecurityCode(ent, acc);
			}
		}
	}

	
	return qtrue;
}

extern qboolean IsValidPlayerName(char *name, gentity_t *ent, qboolean isRegister, char **reason);

qboolean IsValidUsername(char *username, char **reason) {
	int i = 0, c = 0;
	char stripped[MAX_NETNAME];

	*reason = NULL;

	Q_strncpyz(stripped, username, sizeof(stripped));
	Q_CleanStr2(username);
	if (Q_stricmp(username, stripped) != 0 || strchr(username, ' ')){
		*reason = "^3Username must only contain numbers and letters.";
		return qfalse;
	}
	while (username[i]){
		if ((username[i] >= 'A' && username[i] <= 'Z') || (username[i] >= 'a' && username[i] <= 'z'))
			c++;
		i++;
	}
	if (c < 2){
		*reason = "^3Your username must have at least one non-number character.";
		return qfalse;
	}
	else if (Accounts_GetByUsername(username)){
		*reason = "^3That username is already taken.";
		return qfalse;
	}


	return qtrue;
}

qboolean Lmd_Accounts_Player_Register(gentity_t *ent, char *username, char *passwd){
	char stripped[MAX_NETNAME];
	char *failReason;
	int i = 0, c = 0;

	Account_t *account;

	if(ent->client->pers.Lmd.account){
		Disp(ent, "^3You are already registered.");
		return qfalse;
	}

	if(!IsValidPlayerName(ent->client->pers.netname, ent, qtrue, &failReason)){
		Disp(ent, va("^1You cannot register using your current name.\n^3%s", failReason));
		return qfalse;
	}

	if (!IsValidUsername(username, &failReason)) {
		Disp(ent, va("^1You cannot register this username.\n^3%s", failReason));
		return qfalse;
	}

	
	if(Accounts_GetByName(ent->client->pers.netname)){
		Disp(ent, "^1You cannot register using your current name.\n^3That name is already taken.");
		return qfalse;
	}

	account = Accounts_New(username, ent->client->pers.netname, passwd);
	if(!account){
		Disp(ent, "^1Could not create a new account.  There may be a problem with the server.");
		return qfalse;
	}

	Disp(ent, va(
		"%s^2 is now registered. ^3Username: ^2%s\n"
		"^3From now on, type '^2\\login %s [password]^3' to use your account.\n"
		"^1Be sure to remember your username and password, or you will not be able to log back in and use the name you have registered.", 
		ent->client->pers.netname, username, username));

	ClientUserinfoChanged(ent->s.number);

	Lmd_Accounts_LogAction(ent, account, "registered");


	if (lmd_loginsecurity.integer == 0) {
		Accounts_AddFlags(account, ACCFLAGS_NOSECCODE);
	}
	else if (lmd_loginsecurity.integer == 1) {
		// Required for all.
		Lmd_Accounts_Player_CreateSecurityCode(ent, account);
	}

	Lmd_Accounts_Player_Login(ent, account);

	return qtrue;
}

qboolean Lmd_Accounts_Bot_Login(gentity_t *ent){
	int i;
	Account_t *acc = Accounts_GetByName(ent->client->pers.netname);

	//Check for a bot using a regular player's name
	if(acc && Accounts_Prof_GetProfession(acc) != PROF_BOT)
		return qfalse; //return false, we cannot create an account.

	for (i = 0; i < MAX_CLIENTS;i++){
		if(i == ent->s.number || !g_entities[i].inuse || !g_entities[i].client)
			continue;
		//no login if sharing an account.
		if(acc && g_entities[i].client->pers.Lmd.account == acc)
			return qfalse;
		//no login if sharing a name.
		if(!Q_stricmpname(g_entities[i].client->pers.netname, ent->client->pers.netname))
			return qfalse;
	}

	if(!acc) {
		char newstr[MAX_STRING_CHARS];
		Q_strncpyz(newstr, ent->client->pers.netname, sizeof(newstr));
		Q_CleanStr2(newstr);
		acc = Accounts_New(newstr, ent->client->pers.netname, NULL);
		if(!acc)
			return qfalse;
	}

	if (Accounts_GetScore(acc) < 10) //Bots always start with at least 10
		Accounts_SetScore(acc, 10);

	return Lmd_Accounts_Player_Login(ent, acc);
}

qboolean IsValidName(char *name) {
	char cmpName[MAX_NETNAME];
	int c = 0;
	int i = 0;

	if(!name || !name[0])
		return qfalse;

	if(strlen(name) >= MAX_NETNAME)
		return qfalse;

	if(strchr(name, '\n') != NULL || strchr(name, '\r') != NULL)
		return qfalse;

	Q_strncpyz(cmpName, name, sizeof(cmpName));
	Q_CleanStr2(cmpName);

	while (cmpName[i] && i < MAX_NAME_LENGTH){
		if (Q_isprint(cmpName[i]) == qfalse) {
			return qfalse;
		}

		if ((cmpName[i] >= 'a' && cmpName[i] <= 'z') || (cmpName[i] >= 'A' && cmpName[i] <= 'Z')){
			c++;
		}

		// Must be a valid infostring
		if (cmpName[i] == '\"' || cmpName[i] == ';' || cmpName[i] == '\\') {
			return qfalse;
		}

		i++;
	}

	if(c < 3){
		return qfalse;
	}

	return qtrue;
}

// "reason" is an output argument. If you're not interested in knowing the reason, you can pass NULL.
qboolean IsValidPlayerName(char *name, gentity_t *ent, qboolean isRegister, char** reason) {
	char cmpName[MAX_NETNAME];

	if (reason != NULL) {
		*reason = NULL;
	}

	if (ent && ent->r.svFlags & SVF_BOT) {
		return qtrue;
	}

	if (IsValidName(name) == qfalse) {
		return qfalse;
	}

	if (Q_stricmpname(name, "Padawan") == 0){
		if (isRegister || (ent && ent->client->pers.Lmd.account)) {
			if (reason != NULL) {
				*reason = "Registered accounts cannot use the name \'Padawan\'";
			}
			return qfalse;
		}

		return qtrue; //just deal with it
	}

	Q_strncpyz(cmpName, name, sizeof(cmpName));
	Q_CleanStr2(cmpName);

	if (!((g_cmdDisable.integer * 2) & (1 << 1))) {
		Account_t *acc = Accounts_GetByName(cmpName);
		if (acc || G_GetBotInfoByName(cmpName)){
			if (!ent || ent->client->pers.Lmd.account != acc) {
				if (reason != NULL) {
					*reason = "This name is already in use";
				}
				return qfalse;
			}
		}
	}

	return qtrue;
}

void Cmd_ChPasswd_f (gentity_t *ent, int iArg){
	if (trap_Argc() < 2) {
		Disp (ent, "^3Usage: chpasswd ^2<password>");
		return;
	}
	char *passwd = ConcatArgs(1);
	PlayerAcc_SetPassword(ent, passwd);
	Disp(ent,"Password changed.");
}

void GetStats (gentity_t *ent, Account_t *acc);
void Cmd_GetStats_f (gentity_t *ent, int iArg) {
	GetStats(ent, ent->client->pers.Lmd.account);
}

qboolean DropCredits(gentity_t *ent, int amount);
gentity_t* AimAnyTarget (gentity_t *ent, int length);
void Cmd_Credits_f (gentity_t *ent, int iArg){
	int ownCreds = PlayerAcc_GetCredits(ent), numCreds;
	char sArg[MAX_TOKEN_CHARS];

	if(!ent->client->pers.Lmd.account) {
		Disp(ent, "^3You must be logged in to use this.");
		return;
	}

	if(iArg == 0){
		Disp(ent, va("^3You have ^2CR %i^3.", ownCreds));
		return;
	}

	if(trap_Argc() < 2){
		//RoboPhred
		Disp(ent, "^3Not enough arguments.");
		return;
	}

	//RoboPhred
	if(ent->client->sess.spectatorState != SPECTATOR_NOT){
		Disp(ent, "^3You cannot do this while spectating.");
		return;
	}

	if(ent->health <= 0) {
		Disp(ent, "^3You must be alive to use this command.");
		return;
	}

	trap_Argv(1, sArg, sizeof(sArg));
	numCreds = atoi(sArg);
	if(numCreds < 1){
		Disp(ent, "^3Invalid value, credits must be >= 0");
		return;
	}

	if (numCreds > ownCreds){
		Disp(ent, va("^3You cannot afford ^1CR %i^3.",numCreds));
		return;
	}
	if(iArg == 1){
		gentity_t *payEnt = AimAnyTarget(ent, 64);
		if(!payEnt){
			Disp(ent, "^3Nothing targeted");
			return;
		}
		if(!payEnt->client){
			if (!(payEnt->flags&FL_PAY) && !payEnt->pay){
				Disp(ent, "^3This is not a payable entity");
				return;
			}
			else if(payEnt->flags & FL_INACTIVE || !payEnt->use){
				Disp(ent, "^3This entity is inactive");
				return;
			}
		}

		if(payEnt->client){
			if(!payEnt->client->pers.Lmd.account) {
				Disp(ent, "^3This player is not logged in.");
				return;
			}
			PlayerAcc_SetCredits(ent, ownCreds - numCreds);

			Disp(ent, va("^3You paid ^2CR %i^3 to ^7%s.", numCreds, payEnt->client->pers.netname));

			GiveCredits(payEnt, numCreds, va("from ^7%s", ent->client->pers.netname));
		}
		else{
			if(payEnt->pay)
			{
				if(payEnt->pay(payEnt, numCreds, ent) == qtrue)
					PlayerAcc_SetCredits(ent, ownCreds - numCreds);
			}
			else
			{
				payEnt->genericValue5 = numCreds;
				payEnt->use(payEnt, ent, ent);
				// Reset ownCreds, as the entity might manipulate credits
				ownCreds = PlayerAcc_GetCredits(ent);
				PlayerAcc_SetCredits(ent, ownCreds - numCreds);
			}
		}
	}
	else if(iArg == 3){
		if (ent->s.m_iVehicleNum || ent->client->sess.sessionTeam == TEAM_SPECTATOR || 
			ent->client->pers.Lmd.jailTime > level.time){
				return;
		}
		DropCredits(ent, numCreds);
	}
}

qboolean Lmd_Accounts_Player_Register(gentity_t *ent, char *username, char *passwd);
void Cmd_Register_f (gentity_t *ent, int iArg){
	char username[MAX_STRING_CHARS]; //size checked in registerAccount()
	char *passwd;
	if (trap_Argc() < 3) {
		Disp(ent, "^3You have to choose a username and password.\n\\^2register <username> <password>");
		return;
	}
	trap_Argv(1, username, sizeof(username));
	passwd = ConcatArgs(2);
	Lmd_Accounts_Player_Register(ent, username, passwd);
}

void Cmd_Seccode_f(gentity_t *ent, int iArg) {
	int argc = trap_Argc();

	if(!ent->client->pers.Lmd.account) {
		Disp(ent, "^3You must be logged in to use this.");
		return;
	}

	qboolean codeEnabled = (PlayerAcc_GetFlags(ent) & ACCFLAGS_NOSECCODE) == 0;

	if (argc < 2) {
		char *code = Accounts_GetSeccode(ent->client->pers.Lmd.account);
		Disp(ent, va(	"^3Your security code is ^2%s^3\n"
						"^3Your security code is %s^3.\n"
						"^3Use \'^2/seccode new^3\' to create a new security code, or \'^2/seccode toggle^3\' to %s it.",
						code,
						codeEnabled ? "^2Enabled" : "^1Disabled",
						codeEnabled ? "disable" : "enable"));
		return;
	}

	char cmd[MAX_STRING_CHARS];
	trap_Argv(1, cmd, sizeof(cmd));

	if (Q_stricmp(cmd, "new") == 0) {
		Lmd_Accounts_Player_CreateSecurityCode(ent, ent->client->pers.Lmd.account);
		return;
	}
	else if (Q_stricmp(cmd, "toggle") == 0) {
		if (codeEnabled) {
			if (lmd_loginsecurity.integer == 1) {
				Disp(ent, "^3You cannot disable your security code.  This server requires security codes for all users.");
				return;
			}
			else if (Auths_GetRank(ent->client->pers.Lmd.account) > 0 && lmd_loginsecurity.integer >= 2) {
				Disp(ent, "^3You cannot disable your security code.  This server requires security codes for all admins.");
				return;
			}

			Disp(ent, "^3Your security code is now ^1disabled^3.");
			PlayerAcc_AddFlags(ent, ACCFLAGS_NOSECCODE);
		}
		else {
			Disp(ent, "^3Your security code is now ^2enabled^3.");
			PlayerAcc_AddFlags(ent, -ACCFLAGS_NOSECCODE);
		}
	}
	else {
		Disp(ent, va("^3Unknown argument ^2%s", cmd));
	}
}

qboolean Lmd_Accounts_Player_TryLogin(gentity_t *ent, char *username, char *pass, char *secCode);
void Cmd_Login_f (gentity_t *ent, int iArg)
{
	char username[MAX_STRING_CHARS];
	char passwd[MAX_STRING_CHARS];
	char secCode[MAX_STRING_CHARS];
	if (trap_Argc() < 2) {
		Disp(ent, "^3Usage: login ^2<username> <password> [seccode]");
		return; 
	}
	trap_Argv(1, username, sizeof(username));
	trap_Argv(2, passwd, sizeof(passwd));
	trap_Argv(3, secCode, sizeof(secCode));

	Lmd_Accounts_Player_TryLogin(ent, username, passwd, secCode);
}

void Lmd_Accounts_Player_Logout(gentity_t *ent);
void Cmd_Logout_f(gentity_t *ent, int iArg){
	//Ufo: forbid logging out while dueling or frozen
	if (!ent || !ent->client || duelInProgress(&ent->client->ps) || ent->client->Lmd.flags & SNF_FREEZE){
		Disp(ent, "^3You cannot logout at this time.");
		return;
	}
	Lmd_Accounts_Player_Logout(ent);
}

void listWorthy(gentity_t *ent);
void Cmd_Worthy_f (gentity_t *ent, int iArg){
	listWorthy(ent);
}

static qboolean PanelAllowed(gentity_t *p, const char *name) {
    cmdEntry_t *cmd = Commands_GetEntry(name);
    return cmd && Auths_PlayerHasCommand(p,cmd) && Commands_PlayerCanUseCommand(p,cmd);
}

static void Cmd_LugormodPanel(gentity_t *p, int unused) {
    if (!Lmd_HasPanel(p)) {
        Disp(p,"Use /charlist, /skills, /inventory, /ach or /hiruns.");
        return;
    }
    Account_t *acc=p->client->pers.Lmd.account;
    int count=acc ? Account_GetNumCharacters(acc) : 0;
    int mask=0;
    const char *permissions[]={"mapents","measure","playerlist","listadmins","charselect","spawnstring","place","remap"};
    for (int i=0;i<ARRAY_LEN(permissions);i++)
        if (PanelAllowed(p,permissions[i])) mask|=1<<i;
    char line[768];
    if (mask&32) mask|=256|512|1024; // On-demand builder queries before selecting an entity.
    Com_sprintf(line,sizeof(line),"lmdpanel show %d %d",mask,count);
    for (int i=0;i<count && i<MAX_CHARS_PER_ACCOUNT;i++) {
        Character_t *ch=Account_GetCharacter(acc,i);
        Account_SetActiveCharacter(acc,ch);
        char name[64], prof[48];
        Q_strncpyz(name,Character_GetName(ch),sizeof(name));
        Q_strncpyz(prof,Professions_GetName(Accounts_Prof_GetProfession(acc)),sizeof(prof));
        for (char *c=name;*c;c++) if (*c=='"' || *c=='\\' || *c==';' || (unsigned char)*c<32) *c='_';
        Q_strcat(line,sizeof(line),va(" %d %d %d \"%s\" \"%s\"",ch==p->client->pers.Lmd.character,
            Accounts_Prof_GetLevel(acc),Accounts_GetCredits(acc),name,prof));
    }
    if (acc) Account_SetActiveCharacter(acc,p->client->pers.Lmd.character);
    if (acc && p->client->pers.Lmd.character)
        Q_strcat(line,sizeof(line),va(" %d %d %d %d %d %d %d %d %d",
            Accounts_GetScore(acc), Accounts_GetTime(acc), Accounts_Stats_GetKills(acc),
            Accounts_Stats_GetDeaths(acc), Accounts_Stats_GetDuelsWon(acc), Accounts_Stats_GetDuels(acc),
            Accounts_Stats_GetHits(acc), Accounts_Stats_GetShots(acc), Accounts_Stats_GetStashes(acc)));
    trap_SendServerCommand(p->s.number,line);
}

void Cmd_CharList_f(gentity_t *ent, int iArg) {
	Account_t *acc = ent->client->pers.Lmd.account;
	if (!acc) {
		Disp(ent, "^3You must be logged in to use this.");
		return;
	}
	int n = Account_GetNumCharacters(acc);
	if (n == 0) {
		Disp(ent, "^3You have no characters. Use ^2/charcreate <name>^3 to make one.");
		return;
	}
	Disp(ent, va("^3Characters on this account (^2%d^3/^2%d^3):", n, MAX_CHARS_PER_ACCOUNT));
	int i;
	for (i = 0; i < n; i++) {
		Character_t *ch = Account_GetCharacter(acc, i);
		Account_SetActiveCharacter(acc, ch); // temp, so per-char getters resolve
		int level = Accounts_Prof_GetLevel(acc);
		int prof = Accounts_Prof_GetProfession(acc);
		char *active = (ent->client->pers.Lmd.character == ch) ? " ^2(active)" : "";
		Disp(ent, va("^3%d) ^7%s ^3- ^2%s^3 lvl ^2%d^3%s",
			i + 1, Character_GetName(ch), Professions_GetName(prof), level, active));
	}
	// Restore active to whatever the player was actually using.
	Account_SetActiveCharacter(acc, ent->client->pers.Lmd.character);
}

void Cmd_CharSelect_f(gentity_t *ent, int iArg) {
	if (duelInProgress(&ent->client->ps) || (ent->client->Lmd.flags & SNF_FREEZE) ||
		ent->client->pers.Lmd.jailTime > level.time || ent->client->ps.m_iVehicleNum ||
		ent->client->sess.sessionTeam != TEAM_SPECTATOR) {
		Disp(ent, "^3Switch to spectator before changing characters. You cannot switch while jailed, frozen, dueling or in a vehicle.");
		return;
	}
	Account_t *acc = ent->client->pers.Lmd.account;
	if (!acc) {
		Disp(ent, "^3You must be logged in to use this.");
		return;
	}
	if (trap_Argc() < 2) {
		Disp(ent, "^3Usage: ^2/charselect <name>^3 or ^2/charselect <number>");
		return;
	}
	char arg[MAX_NETNAME];
	trap_Argv(1, arg, sizeof(arg));

	Character_t *ch = NULL;
	int n = Account_GetNumCharacters(acc);

	// Pure-numeric argument selects by 1-based index from /charlist.
	qboolean isNumeric = (arg[0] != 0);
	int k;
	for (k = 0; arg[k]; k++) {
		if (arg[k] < '0' || arg[k] > '9') { isNumeric = qfalse; break; }
	}
	if (isNumeric) {
		int idx = atoi(arg);
		if (idx < 1 || idx > n) {
			Disp(ent, va("^3Index out of range. You have ^2%d^3 character%s.", n, n == 1 ? "" : "s"));
			return;
		}
		ch = Account_GetCharacter(acc, idx - 1);
	}
	else {
		ch = Account_FindCharacterByName(acc, arg);
	}

	if (!ch) {
		Disp(ent, va("^3No character named ^2%s^3 on this account. Use ^2/charlist^3.", arg));
		return;
	}
	if (ent->client->pers.Lmd.character == ch) {
		Disp(ent, "^3That character is already active.");
		return;
	}
	if (ent->client->pers.Lmd.character) {
		recallDroppedCredits(ent);
		updatePlayer(ent);
		Lmd_Accounts_Player_DeselectCharacter(ent);
	}
	if (Lmd_Accounts_Player_SelectCharacter(ent, ch)) {
		Disp(ent, va("^2Now playing as ^7%s^2.", Character_GetName(ch)));
	}
	else {
		Disp(ent, "^1Failed to select character.");
	}
}

void Cmd_CharCreate_f(gentity_t *ent, int iArg) {
	Account_t *acc = ent->client->pers.Lmd.account;
	if (!acc) {
		Disp(ent, "^3You must be logged in to use this.");
		return;
	}
	if (trap_Argc() < 2) {
		Disp(ent, "^3Usage: ^2/charcreate <name>");
		return;
	}
	if (Account_GetNumCharacters(acc) >= MAX_CHARS_PER_ACCOUNT) {
		Disp(ent, va("^3You already have the maximum of ^2%d^3 characters.", MAX_CHARS_PER_ACCOUNT));
		return;
	}
	char name[MAX_NETNAME];
	trap_Argv(1, name, sizeof(name));
	char *failReason;
	if (!IsValidPlayerName(name, ent, qtrue, &failReason)) {
		Disp(ent, va("^1Invalid name. ^3%s", failReason ? failReason : ""));
		return;
	}
	if (Accounts_GetCharacterByName(name)) {
		Disp(ent, "^1That name is already in use.");
		return;
	}
	Character_t *ch = Account_NewCharacter(acc, name);
	if (!ch) {
		Disp(ent, "^1Could not create character.");
		return;
	}
	Accounts_Save(acc); // flush immediately so a crash before the periodic save won't drop the new char
	Disp(ent, va("^2Character ^7%s^2 created. Use ^2/charselect %s^2 to enter the game.", name, name));
}

void Cmd_CharDelete_f(gentity_t *ent, int iArg) {
	Account_t *acc = ent->client->pers.Lmd.account;
	if (!acc) {
		Disp(ent, "^3You must be logged in to use this.");
		return;
	}
	if (trap_Argc() < 2) {
		Disp(ent, "^3Usage: ^2/chardelete <name>");
		return;
	}
	char name[MAX_NETNAME];
	trap_Argv(1, name, sizeof(name));
	Character_t *ch = Account_FindCharacterByName(acc, name);
	if (!ch) {
		Disp(ent, "^3No such character.");
		return;
	}
	if (Account_GetNumCharacters(acc) <= 1) {
		Disp(ent, "^1You cannot delete your last character.");
		return;
	}
	qboolean wasActive = (ent->client->pers.Lmd.character == ch);
	if (wasActive) {
		Disp(ent, "^3Select a different character before deleting this one.");
		return;
	}
	if (Account_DeleteCharacter(acc, ch)) {
		Accounts_Save(acc);
		Disp(ent, va("^2Character ^7%s^2 deleted.", name));
		if (wasActive)
			Disp(ent, "^3Use ^2/charselect <name>^3 to select a different character.");
	}
	else {
		Disp(ent, "^1Failed to delete character.");
	}
}

void Cmd_Inventory_f(gentity_t *ent, int iArg);
void Cmd_Property_f(gentity_t *ent, int iArg);

cmdEntry_t accountCommandEntries[] = {
    {"ach","Achievements, stats, recent, track, untrack, player and top.",Cmd_Achievements,0,qfalse,0,1,0,0},
    {"achievements","View achievements.",Cmd_Achievements,0,qfalse,0,1,0,0},
    {"journal","View, start, pause or claim quests.",Cmd_Journal,0,qfalse,0,0,0,0},
    {"trade","Exchange credits and transferable inventory items.",Cmd_Trade,0,qfalse,1,128,~(1 << GT_FFA),0},
    {"lugormod","Open the LugormodJK dashboard.",Cmd_LugormodPanel,0,qfalse,0,0,0,0},
    {"achadmin","Manage achievements for online players.",Cmd_Achievements,1,qtrue,1,1,0,0},
	{"charcreate", "Create a new character on your account.", Cmd_CharCreate_f, 0, qfalse, 0, 0, 0, 0},
	{"chardelete", "Delete a character from your account.", Cmd_CharDelete_f, 0, qfalse, 0, 0, 0, 0},
	{"charlist", "List the characters on your account.", Cmd_CharList_f, 0, qfalse, 0, 0, 0, 0},
	{"chpasswd","Change the password for your account.", Cmd_ChPasswd_f, 0, qfalse, 1, 1, 0, 0},
	{"credits","Check your current wealth.", Cmd_Credits_f, 0, qfalse, 1, 128, ~(1 << GT_FFA), 0},
	{"dropcr", "Drop credits.", Cmd_Credits_f, 3, qfalse, 1, 128, ~(1 << GT_FFA), 0},
	{"inventory","View and use items in your inventory.", Cmd_Inventory_f, 0, qfalse, 1, 1, ~(1 << GT_FFA), 0},
	{"login"," Login to use the name you registered with \\register.\nIf you change name when you are logged in, the new name will become the registered name.", Cmd_Login_f, 0, qfalse, 0, 1, 0, 0, qtrue},
	{"logout", "Logs out of your account.  If you are not in an account but have admin, you will loose admin status.", Cmd_Logout_f, 0, qfalse, 1, 0, 0, 0},
	{"pay", "Give the player you are looking at CR <amount>.", Cmd_Credits_f, 1, qfalse, 1, 128, ~(1 << GT_FFA), 0},
	{"charselect", "Switch to one of the characters on your account. Pass name or 1-based index.", Cmd_CharSelect_f, 0, qfalse, 0, 0, 0, 0},
	{"property", "View your owned properties.  If you have the right rank, you can modify your property access here.", Cmd_Property_f, 0, qfalse, 1, 0, 0, 0},
	{"register", "Register your account.", Cmd_Register_f, 0, qfalse, 0, 1, 0, 0, qtrue},
	{"seccode", "Show, edit, regenerate, or enable/disable your security code.", Cmd_Seccode_f, 0, qfalse, 1, 1, 0, 0},
	{"stats","Shows some stats (you need to be registered)", Cmd_GetStats_f, 0, qfalse, 1, 1, 0, 0},
	{"worthy", "List players on the server from whom you can score points in a duel.", Cmd_Worthy_f, 0, qfalse, 1, 1, ~(1 << GT_FFA), 0},
	{NULL},
};
