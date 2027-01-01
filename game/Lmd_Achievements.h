#pragma once
qboolean Lmd_HasPanel(gentity_t *p);
qboolean Lmd_HasDialogue(gentity_t *p);
qboolean Lmd_TerminalFrame(gentity_t *p);
void Lmd_TerminalResponse(gentity_t *p);
void Lmd_TerminalDisconnect(int slot);
void Ach_Register(void);
void Ach_Init(void);
void Ach_Frame(void);
void Ach_Disconnect(int slot);
void Ach_Event(gentity_t *player, const char *event);
void Ach_Kill(gentity_t *attacker, gentity_t *victim, int mod);
void Ach_Duel(gentity_t *winner, gentity_t *loser);
void Cmd_Journal(gentity_t *p,int unused);
void Cmd_Achievements(gentity_t *ent, int admin);
void SP_lmd_achievement(gentity_t *ent);
