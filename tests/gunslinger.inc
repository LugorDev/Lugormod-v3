// Opt-in local FFA fixture. No edits to professions, accounts or saved skill trees.
void Gunslinger_Force(gclient_t *cl) {
	playerState_t *ps = &cl->ps;
	int i, rank = cl->testRole == TEST_FORCE ? 3 : 2;
	int powers = (1 << FP_LEVITATION) | (1 << FP_PUSH) | (1 << FP_PULL);
	if (cl->testRole == TEST_FORCE)
		powers |= (1 << FP_SPEED) | (1 << FP_SABER_OFFENSE) | (1 << FP_SABER_DEFENSE);
	if (cl->testRole == TEST_MERC) powers = 0;
	ps->fd.forcePower = ps->fd.forcePowerMax = 100;
	ps->fd.forcePowersKnown = powers;
	ps->fd.forcePowerSelected = powers ? FP_PUSH : -1;
	for (i = 0; i < NUM_FORCE_POWERS; ++i)
		ps->fd.forcePowerBaseLevel[i] = ps->fd.forcePowerLevel[i] = (powers & (1 << i)) ? rank : 0;
}

static void Gunslinger_Loadout(gentity_t *ent) {
	gclient_t *cl = ent->client;
	playerState_t *ps = &cl->ps;
	if (g_gametype.integer != GT_FFA || trap_Cvar_VariableIntegerValue("dedicated")) return;
	if (ent->r.svFlags & SVF_BOT)
		cl->testRole = trap_Cvar_VariableIntegerValue("lmd_testMerc") ? TEST_MERC : TEST_FORCE;
	else if (ent->s.number == 0)
		cl->testRole = TEST_GUNSLINGER;
	else return;

	memset(&cl->jetTrooper, 0, sizeof(cl->jetTrooper));
	ps->stats[STAT_HOLDABLE_ITEMS] = ps->stats[STAT_HOLDABLE_ITEM] = 0;
	ps->stats[STAT_LMD_JET] = 0;
	ps->trueJedi = cl->testRole == TEST_FORCE;
	ps->trueNonJedi = cl->testRole == TEST_MERC;
	ps->stats[STAT_WEAPONS] = 1 << WP_MELEE;
	memset(ps->ammo, 0, sizeof(ps->ammo));
	switch (cl->testRole) {
	case TEST_GUNSLINGER:
		ps->stats[STAT_LMD_JET] = 0x6000;
		ps->weapon = WP_BRYAR_PISTOL;
		ps->stats[STAT_WEAPONS] |= (1 << WP_BRYAR_PISTOL) | (1 << WP_THERMAL);
		ps->ammo[AMMO_THERMAL] = 2;
		break;
	case TEST_FORCE:
		ps->weapon = WP_SABER;
		ps->stats[STAT_WEAPONS] |= 1 << WP_SABER;
		break;
	case TEST_MERC:
		ps->weapon = WP_BLASTER;
		ps->stats[STAT_WEAPONS] |= (1 << WP_BLASTER) | (1 << WP_REPEATER) | (1 << WP_ROCKET_LAUNCHER);
		ps->ammo[AMMO_BLASTER] = 300;
		ps->ammo[AMMO_METAL_BOLTS] = 200;
		ps->ammo[AMMO_ROCKETS] = 5;
		ps->stats[STAT_ARMOR] = 50;
		break;
	default: return;
	}
	G_Printf("Loadout test: slot %d role %d weapon %d thermals %d\\n", ent->s.number, cl->testRole, ps->weapon, ps->ammo[AMMO_THERMAL]);
}
