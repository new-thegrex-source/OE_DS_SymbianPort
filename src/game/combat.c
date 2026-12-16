/*
 * Combat rules: weapon and monster stat tables, CombatEntity stats, the
 * hit / damage / armour formulas, entity definitions (entities.bin) and the
 * small direction helpers that live next to them in the original.
 *
 */

#include "game.h"
#include "ds_local.h"

#include <stdio.h>

/* ---- .mod data tables ---- */
#define MOD_ARMOR_TABLE          0x2c788u /* 4 x {u16 deflect, u16 durability} */
#define MOD_TILE_DIST_TABLE      0x2ca70u /* 15 x s32 squared world distance thresholds */
#define MOD_ADJACENT_DIRS        0x2ccbcu /* 4 x {s32 dx, s32 dy} */

/* ---- .mod strings ---- */
#define MOD_STR_BAD_ANGLE        0x30528u
#define MOD_STR_BAD_DIRECTION    0x30514u
#define MOD_STR_DEFLECT          0x2d060u
#define MOD_STR_DURABILITY       0x2d04cu
#define MOD_STR_ARMOR_HELP       0x2d070u
#define MOD_STR_DAMAGE_NA        0x2ce60u
#define MOD_STR_BASE_DAMAGE      0x2ce70u
#define MOD_STR_BASE_ACCURACY    0x2ce84u
#define MOD_STR_RANGE_ONE        0x2ceb4u
#define MOD_STR_RANGE_SPAN       0x2ce9cu
#define MOD_STR_SPECIAL_FIRE     0x2cec8u /* weapon 2 */
#define MOD_STR_SPECIAL_EXPLODE  0x2cee8u /* weapon 7 */
#define MOD_STR_SPECIAL_AREA     0x2cf30u /* weapon 9 */
#define MOD_STR_SPECIAL_MAGIC    0x2cf64u /* weapons 0 and 3 */
#define MOD_STR_SPECIAL_PETRIFY  0x2cf88u /* weapon 8 */
#define MOD_STR_SPECIAL_SPIN     0x2cfacu /* weapon 10 */
#define MOD_STR_SPECIAL_KNOCK    0x2d014u /* weapon 6 */
#define MOD_STR_EMPTY            0x30510u /* (EntityDef with no name) */

/* DS Combat_startup (ARM9 0x0201be94, YOEE) uses 57 weapon slots. The
 * values below are the Weapon_init and CombatEntity_init arguments in
 * the supplied DS source, indexed by the original object offsets. */
static const uint16_t dsWeapons[57][11] = {
	/* min/max damage, min/max range, accuracy, ammo, cost, damage scale, effect, shots, delay */
	[ 1] = { 13, 13, 0, 1, 217, 0, 0, 0, 2, 1, 20 },
	[ 2] = { 24, 24, 0, 1, 217, 0, 0, 0, 3, 1, 20 },
	[ 3] = { 44, 44, 0, 1, 204, 0, 0, 0, 4, 1, 20 },
	[ 4] = { 11, 11, 0, 3, 217, 2, 1, 0, 5, 1, 30 },
	[ 5] = { 19, 19, 0, 3, 217, 2, 1, 0, 6, 1, 30 },
	[ 6] = { 30, 30, 0, 3, 217, 2, 1, 0, 7, 1, 30 },
	[ 7] = { 16, 16, 0, 2, 217, 3, 1, 0, 8, 1, 40 },
	[ 8] = { 6, 6, 0, 1, 102, 0, 0, 0, 11, 1, 50 },
	[ 9] = { 30, 30, 0, 2, 230, 4, 1, 0, 12, 1, 40 },
	[10] = { 55, 55, 0, 1, 256, 1, 15, 0, 13, 1, 40 },
	[11] = { 6, 6, 1, 1, 204, 0, 0, 256, 14, 1, 15 },
	[12] = { 5, 5, 2, 3, 192, 0, 0, 256, 15, 1, 15 },
	[13] = { 5, 5, 1, 1, 186, 0, 0, 256, 16, 1, 20 },
	[14] = { 8, 8, 2, 3, 186, 0, 0, 256, 17, 1, 15 },
	[15] = { 7, 7, 1, 1, 204, 0, 0, 179, 17, 1, 15 },
	[16] = { 9, 9, 1, 1, 204, 0, 0, 256, 19, 1, 40 },
	[17] = { 4, 4, 2, 3, 204, 0, 0, 256, 21, 1, 40 },
	[18] = { 8, 8, 1, 1, 204, 0, 0, 256, 18, 1, 25 },
	[19] = { 0, 0, 0, 0, 256, 0, 0, 256, 0, 1, 20 },
	[20] = { 11, 11, 1, 3, 192, 0, 0, 256, 20, 1, 25 },
	[21] = { 0, 0, 1, 3, 192, 0, 0, 256, 0, 1, 25 },
	[22] = { 8, 8, 1, 1, 204, 0, 0, 256, 17, 2, 25 },
	[23] = { 12, 12, 1, 1, 204, 0, 0, 256, 18, 1, 25 },
	[25] = { 20, 20, 1, 2, 256, 0, 0, 256, 22, 1, 40 },
	[26] = { 9, 9, 1, 3, 204, 0, 0, 256, 20, 1, 25 },
	[27] = { 9, 9, 1, 1, 204, 0, 0, 256, 16, 1, 25 },
	[28] = { 9, 9, 1, 1, 204, 0, 0, 256, 16, 1, 25 },
	[29] = { 10, 10, 1, 1, 204, 0, 0, 256, 20, 1, 25 },
	[30] = { 3, 3, 1, 1, 256, 0, 0, 256, 23, 1, 25 },
	[31] = { 8, 8, 1, 1, 230, 0, 0, 256, 17, 1, 20 },
	[32] = { 2, 2, 1, 1, 230, 0, 0, 256, 26, 1, 20 },
	[33] = { 4, 4, 1, 1, 230, 0, 0, 256, 27, 2, 20 },
	[34] = { 4, 4, 1, 1, 230, 0, 0, 256, 27, 2, 20 },
	[35] = { 8, 8, 1, 1, 204, 0, 0, 256, 24, 1, 25 },
	[36] = { 10, 10, 2, 2, 204, 0, 0, 256, 25, 1, 40 },
	[37] = { 10, 10, 1, 1, 204, 0, 0, 256, 16, 2, 25 },
	[38] = { 40, 40, 1, 1, 204, 0, 0, 256, 14, 1, 25 },
	[39] = { 30, 30, 2, 4, 204, 0, 0, 256, 15, 1, 25 },
	[40] = { 12, 12, 1, 1, 204, 0, 0, 256, 19, 1, 40 },
	[41] = { 5, 5, 1, 3, 204, 0, 0, 0, 21, 1, 40 },
	[42] = { 35, 35, 1, 2, 256, 0, 0, 256, 22, 1, 20 },
	[43] = { 0, 0, 0, 0, 256, 0, 0, 256, 0, 1, 50 },
	[44] = { 0, 0, 0, 0, 256, 0, 0, 256, 0, 1, 50 },
	[45] = { 5, 5, 0, 2, 256, 1, 1, 0, 1, 1, 30 },
	[46] = { 8, 8, 0, 2, 256, 1, 1, 0, 1, 1, 30 },
	[47] = { 11, 11, 0, 2, 256, 1, 1, 0, 1, 1, 30 },
	[48] = { 11, 11, 0, 2, 256, 1, 1, 0, 1, 1, 30 },
	[49] = { 11, 11, 0, 2, 256, 1, 1, 0, 1, 1, 30 },
	[50] = { 13, 13, 0, 2, 256, 1, 1, 0, 1, 1, 30 },
	[51] = { 22, 22, 0, 2, 256, 1, 1, 0, 1, 1, 30 },
	[52] = { 26, 26, 0, 2, 256, 1, 1, 0, 1, 1, 30 },
	[53] = { 30, 30, 0, 2, 256, 1, 1, 0, 1, 1, 30 },
	[54] = { 35, 35, 0, 2, 256, 1, 1, 0, 1, 1, 30 },
	[55] = { 40, 40, 0, 2, 256, 1, 1, 0, 1, 1, 30 },
	[56] = { 45, 45, 0, 2, 256, 1, 1, 0, 1, 1, 30 },
};

static const uint16_t dsMonsters[66][5] = {
	/* class, health, defense, strength, accuracy */
	[ 0] = { 0, 30, 20, 20, 20 },
	[ 1] = { 0, 70, 25, 25, 25 },
	[ 2] = { 0, 120, 32, 32, 32 },
	[ 3] = { 1, 20, 17, 5, 25 },
	[ 4] = { 1, 30, 22, 6, 31 },
	[ 5] = { 1, 40, 27, 8, 40 },
	[ 6] = { 2, 80, 12, 20, 18 },
	[ 7] = { 2, 110, 15, 24, 23 },
	[ 8] = { 2, 140, 19, 30, 29 },
	[ 9] = { 3, 25, 20, 20, 25 },
	[10] = { 3, 40, 25, 25, 31 },
	[11] = { 3, 55, 32, 32, 40 },
	[12] = { 4, 60, 25, 20, 25 },
	[13] = { 4, 75, 31, 25, 31 },
	[14] = { 4, 110, 40, 32, 40 },
	[15] = { 5, 80, 27, 20, 35 },
	[16] = { 5, 100, 34, 25, 44 },
	[17] = { 5, 120, 43, 32, 56 },
	[18] = { 6, 50, 26, 25, 30 },
	[19] = { 6, 70, 33, 31, 38 },
	[20] = { 6, 90, 42, 40, 48 },
	[21] = { 7, 100, 20, 30, 26 },
	[22] = { 7, 130, 25, 38, 33 },
	[23] = { 7, 160, 32, 48, 42 },
	[24] = { 8, 50, 32, 20, 30 },
	[25] = { 8, 90, 40, 25, 38 },
	[26] = { 8, 120, 51, 32, 48 },
	[27] = { 9, 80, 30, 20, 30 },
	[28] = { 9, 115, 38, 25, 38 },
	[29] = { 9, 150, 48, 32, 48 },
	[30] = { 10, 70, 10, 30, 40 },
	[31] = { 10, 90, 13, 38, 50 },
	[32] = { 10, 110, 16, 48, 64 },
	[33] = { 11, 90, 30, 30, 20 },
	[34] = { 11, 105, 38, 38, 25 },
	[35] = { 11, 120, 48, 48, 32 },
	[36] = { 12, 70, 30, 30, 30 },
	[37] = { 12, 90, 30, 30, 30 },
	[38] = { 12, 50, 25, 25, 25 },
	[39] = { 13, 90, 36, 27, 36 },
	[42] = { 14, 45, 36, 27, 36 },
	[48] = { 16, 150, 30, 20, 30 },
	[51] = { 17, 400, 20, 20, 20 },
	[54] = { 18, 200, 25, 30, 30 },
	[57] = { 19, 800, 20, 20, 20 },
	[60] = { 20, 110, 40, 25, 38 },
	[63] = { 21, 200, 35, 35, 35 },
};

/* Combat_getMonsterAttackField (ARM9 0x0201be6c), three tiers per class. */
static const uint8_t dsAttacks[22][9] = {
#include "../../build/dsAttacks.inc"
};

/* CombatEntity.type of the player */
#define CE_TYPE_PLAYER (-1)

/* Combat result flags (res[0]) */
enum {
	HIT_HIT = 0x1,
	HIT_CRIT = 0x2,
	HIT_AVERAGE = 0x4,       /* in: damage = middle of the range */
	HIT_IGNORE_RANGE = 0x8,  /* in */
	HIT_NO_STR_BONUS = 0x10, /* in (petrify) */
	HIT_STRICT_RANGE = 0x20, /* in */
	HIT_PLAYER_BONUS = 0x40, /* in: accuracy relative to the base stat */
	HIT_SUMMONED = 0x100,    /* in: treat the defender as class 5 */
	HIT_BACKSTAB = 0x200,    /* in */
	HIT_OUT_OF_RANGE = 0x400,
	HIT_SHIELD = 0x800,      /* in */
};

static int armorDeflect(int armorType) { return ModData_u16(&g_mod, MOD_ARMOR_TABLE + armorType * 4); }
static int armorDurability(int armorType) { return ModData_u16(&g_mod, MOD_ARMOR_TABLE + armorType * 4 + 2); }

/* 1 << n as the ARM core computes it (0 for n >= 32). */
static uint32_t bit32(int n) { return (n >= 0 && n < 32) ? (1u << n) : 0u; }

static char *modStr(uint32_t off) { return (char *)ModData_str(&g_mod, off); }

/* ------------------------------------------------------------------ directions */

/* 0x00000fe4: angle (multiple of 0x80) -> direction code */
int Dir_fromAngle(int angle)
{
	if ((angle & 0x7f) == 0) {
		switch (angle >> 7) {
		case 0: return 1;
		case 1: return 4;
		case 2: return 2;
		case 3: return 5;
		case 4: return 0;
		case 5: return 7;
		case 6: return 3;
		case 7: return 6;
		default: break;
		}
	}
	/* DS: logged, not fatal (Dir_fromAngle 0x02012f0c sets EFAILED, code 0) */
	Oe_warn("AngleToDir: bad angle %d\n", angle);
	(void)MOD_STR_BAD_ANGLE;
	return 0;
}

/* 0x00001474: direction code -> angle */
int Dir_toAngle(int dir)
{
	switch (dir) {
	case 0: return 0x200;
	case 1: return 0;
	case 2: return 0x100;
	case 3: return 0x300;
	case 4: return 0x80;
	case 5: return 0x180;
	case 6: return 0x380;
	case 7: return 0x280;
	default:
		/* DS: logged, not fatal (Util_DirToAngle 0x02012e18 sets EFAILED, code 0) */
		Oe_warn("DirToAngle: bad direction %d\n", dir);
		(void)MOD_STR_BAD_DIRECTION;
		return 0;
	}
}

/* 0x00005ed4: side of a viewer at (ax, ay) facing `angle` on which (bx, by)
 * lies: 0 front (or same tile), 1 and 3 the sides, 2 behind. The first
 * argument is unused (it was the object pointer in the original). */
int Dir_relativeQuadrant(int x, int ax, int ay, int angle, int bx, int by)
{
	switch (angle & 0x3ff) {
	case 0:
		if (ay < by)
			return 1;
		if (by < ay)
			return 3;
		if (bx < ax)
			return 2;
		break;
	case 0x100:
		if (ay < by)
			return 2;
		if (ay == by) {
			if (bx < ax)
				return 3;
			if (ax < bx)
				return 1;
		}
		break;
	case 0x200:
		if (ay < by)
			return 3;
		if (by < ay)
			return 1;
		if (ax < bx)
			return 2;
		break;
	case 0x300:
		if (by <= ay) {
			if (by < ay)
				return 2;
			if (bx < ax)
				return 1;
			if (ax < bx)
				return 3;
		}
		break;
	}
	return 0;
}

/* ------------------------------------------------------------------ distances */

/* 0x00002a60: squared world distance -> tile distance (0..15) */
int Combat_worldDistToTileDist(int distSq)
{
	for (int k = 0; k < 15; k++) {
		if (distSq < ModData_s32(&g_mod, MOD_TILE_DIST_TABLE + k * 4))
			return k;
	}
	return 15;
}

/* 0x00006a50 */
void Combat_calcTargetDist(Combat *combat)
{
	combat->targetDistSq = Entity_distSqFrom(combat->target, combat->canvas->viewX, combat->canvas->viewY);
	combat->targetTileDist = Combat_worldDistToTileDist(combat->targetDistSq);
}

/* 0x0000662c: can the player's current weapon reach this (live) entity? */
int Combat_targetInWeaponRange(Combat *combat, void *target)
{
	Entity *ent = target;
	Player *player = combat->player;
	Weapon *w = &combat->weapons[player->ce.weapon];

	/* The original measured the distance before testing for NULL; the port
	 * checks first so that Entity_distSqFrom is never handed a null entity. */
	if (ent == NULL)
		return 0;
	int dist = Combat_worldDistToTileDist(Entity_distSqFrom(ent, player->ce.x, player->ce.y));
	if (dist < w->rangeMin || dist > w->rangeMax)
		return 0;
	if (!(ent->info & 0x40000))
		return 0;
	if (ent->def->eType == 10 && !((uint32_t)ent->def->parm & bit32(combat->player->ce.weapon)))
		return 0;
	return 1;
}

/* 0x00006ecc: the spinning weapon (10) hits everything around the player;
 * flag the attack when two or more monsters stand on the 4 adjacent tiles. */
void Combat_checkSurrounded(Combat *combat)
{
	uint8_t surrounded = 0;

	if (combat->player->ce.weapon == 10 && combat->weapons[10].ammoUsage <= combat->player->ammo[1]) {
		int tx = combat->canvas->destX >> 6;
		int ty = combat->canvas->destY >> 6;
		int count = 0;
		for (int i = 0; i < 4; i++) {
			int dx = ModData_s32(&g_mod, MOD_ADJACENT_DIRS + i * 8);
			int dy = ModData_s32(&g_mod, MOD_ADJACENT_DIRS + i * 8 + 4);
			if (Game_findEntityAt(combat->game, (dx + tx) * 64, (dy + ty) * 64, 4) != NULL)
				count++;
		}
		if (count > 1)
			surrounded = 1;
	}
	combat->surrounded = surrounded;
}

/* ------------------------------------------------------------------ CombatEntity stats */

/* 0x00012994 */
int CombatEntity_getAccuracy(CombatEntity *ce) { return ce->accuracy; }
/* 0x00012a04 */
int CombatEntity_getDefense(CombatEntity *ce) { return ce->defense; }
/* 0x00012a08 */
int CombatEntity_getArmorPoints(CombatEntity *ce) { return (uint16_t)ce->armor; }
/* 0x00012a44 */
int CombatEntity_getHealth(CombatEntity *ce) { return (uint16_t)ce->health; }
/* 0x00012af8 */
int CombatEntity_getMaxHealth(CombatEntity *ce) { return (uint16_t)ce->maxHealth; }
/* 0x00012e70 */
int CombatEntity_getStrength(CombatEntity *ce) { return ce->strength; }

/* 0x00012ae4: durability of a fresh piece of the worn armour type */
int CombatEntity_getMaxArmorPoints(CombatEntity *ce)
{
	return armorDurability(ce->armorType);
}

static int clampByte(int v)
{
	if (v < 0)
		return 0;
	if (v > 0xff)
		return 0xff;
	return v;
}

/* 0x0002581c */
void CombatEntity_setAccuracy(CombatEntity *ce, int v) { ce->accuracy = (uint8_t)clampByte(v); }
/* 0x0002589c */
void CombatEntity_setDefense(CombatEntity *ce, int v) { ce->defense = (uint8_t)clampByte(v); }
/* 0x00026444 */
void CombatEntity_setStrength(CombatEntity *ce, int v) { ce->strength = (uint8_t)clampByte(v); }

/* 0x00025864: new armour starts at full durability */
void CombatEntity_setArmor(CombatEntity *ce, int type)
{
	ce->armorType = (int8_t)type;
	ce->armor = (int16_t)armorDurability(type);
}

/* 0x000258b0 */
void CombatEntity_setHealth(CombatEntity *ce, int v)
{
	if (v < 0)
		v = 0;
	else if (v > (uint16_t)ce->maxHealth)
		v = (uint16_t)ce->maxHealth;
	ce->health = (int16_t)v;
}

/* 0x00025a80 */
void CombatEntity_setMaxHealth(CombatEntity *ce, int v)
{
	if (v < 0)
		v = 0;
	else if (v > 999)
		v = 999;
	ce->maxHealth = (int16_t)v;
}

/* 0x00003070: armour durability +/- amount, clamped to the armour type's
 * maximum; also feeds the armour lost / gained statistics. */
void CombatEntity_addArmor(CombatEntity *ce, int amount)
{
	if (amount < 0)
		g_app->statArmorLost += amount;
	else
		g_app->statArmorGained += amount;

	int v = (uint16_t)ce->armor + amount;
	if (v < 0) {
		v = 0;
	} else if (v > armorDurability(ce->armorType)) {
		ce->armor = (int16_t)armorDurability(ce->armorType);
		return;
	}
	ce->armor = (int16_t)v;
}

/* 0x00017984: one monster stat block (also the player's base block) */
void CombatEntity_init(CombatEntity *ce, int type, int maxHealth, int defense, int strength, int accuracy)
{
	CombatEntity_setMaxHealth(ce, maxHealth);
	CombatEntity_setHealth(ce, maxHealth);
	CombatEntity_setDefense(ce, defense);
	CombatEntity_setStrength(ce, strength);
	CombatEntity_setAccuracy(ce, accuracy);
	ce->type = (int8_t)type;
	ce->level = 1;
}

/* 0x00006abc: experience for killing a monster with these stats */
int CombatEntity_calcXP(CombatEntity *ce)
{
	return ((ce->defense + ce->strength) * 5 + ce->accuracy * 6 + (uint16_t)ce->maxHealth * 5 + 49) / 50;
}

/* 0x000237d8: the player's block is saved in full; monsters save what their
 * class can change at run time, then health. */
void CombatEntity_saveState(CombatEntity *ce, void *os)
{
	switch (ce->type) {
	case CE_TYPE_PLAYER:
		OutStream_writeBool(os, (int8_t)ce->level);
		OutStream_writeBool(os, (int8_t)ce->strength);
		OutStream_writeBool(os, (int8_t)ce->accuracy);
		OutStream_writeBool(os, (int8_t)ce->defense);
		OutStream_writeBool(os, (int8_t)ce->weapon);
		OutStream_writeBool(os, ce->armorType);
		OutStream_writeShort(os, ce->armor);
		/* fall through: the player's maxHealth follows (0x2382a b 0x23830) */
	case 0x13:
		OutStream_writeShort(os, ce->maxHealth);
		break;
	case 0x11:
		OutStream_writeShort(os, ce->maxHealth);
		OutStream_writeBool(os, (int8_t)ce->strength);
		OutStream_writeBool(os, (int8_t)ce->accuracy);
		OutStream_writeBool(os, (int8_t)ce->defense);
		break;
	case 4:
		OutStream_writeShort(os, ce->maxHealth);
		OutStream_writeBool(os, (int8_t)ce->strength);
		break;
	default:
		break;
	}
	OutStream_writeShort(os, ce->health);
}

/* 0x0001a640: mirror of CombatEntity_saveState */
void CombatEntity_loadState(CombatEntity *ce, void *file)
{
	File *in = file;

	switch (ce->type) {
	case CE_TYPE_PLAYER:
		ce->level = (uint8_t)Stream_readByte(in);
		ce->strength = (uint8_t)Stream_readByte(in);
		ce->accuracy = (uint8_t)Stream_readByte(in);
		ce->defense = (uint8_t)Stream_readByte(in);
		ce->weapon = (uint8_t)Stream_readByte(in);
		ce->armorType = (int8_t)Stream_readByte(in);
		ce->armor = (int16_t)Stream_readShort(in);
		/* fall through: the player's maxHealth follows */
	case 0x13:
		ce->maxHealth = (int16_t)Stream_readShort(in);
		break;
	case 0x11:
		ce->maxHealth = (int16_t)Stream_readShort(in);
		ce->strength = (uint8_t)Stream_readByte(in);
		ce->accuracy = (uint8_t)Stream_readByte(in);
		ce->defense = (uint8_t)Stream_readByte(in);
		break;
	case 4:
		ce->maxHealth = (int16_t)Stream_readShort(in);
		ce->strength = (uint8_t)Stream_readByte(in);
		break;
	default:
		break;
	}
	ce->health = (int16_t)Stream_readShort(in);
}

/* ------------------------------------------------------------------ weapons */

/* 0x000179c4: fill one weapon record (+0 is never written) */
void Weapon_init(Weapon *w, int dmgMin, int dmgMax, int rangeMin, int rangeMax, int accuracy, int ammoType,
                 int ammoUsage, int damageScale, int effect, int numShots, int shotDelay)
{
	w->dmgMin = dmgMin;
	w->dmgMax = dmgMax;
	w->rangeMin = (uint8_t)rangeMin;
	w->rangeMax = (uint8_t)rangeMax;
	w->accuracy = accuracy;
	w->ammoType = ammoType;
	w->ammoUsage = ammoUsage;
	w->damageScale = damageScale;
	w->effect = (uint8_t)effect;
	w->numShots = (uint8_t)numShots;
	w->shotDelay = (uint8_t)shotDelay;
}

/* 0x00012b60: one of the 3 attack bytes of a monster definition (by class
 * and tier): 0 and 1 are weapon ids, 2 the chance of picking the second one */
int Combat_getMonsterAttackField(Combat *combat, void *defPtr, int field)
{
	EntityDef *def = defPtr;
	if (def->eSubType >= 22 || (unsigned)def->parm >= 3 || (unsigned)field >= 3)
		return 0;
	return dsAttacks[def->eSubType][def->parm * 3 + field];
}

/* 0x000129f4: {u16 deflect, u16 durability} of an armour type, inside the
 * module image (read-only; little-endian like the phone). */
void *Combat_getArmorStats(int armorType)
{
	return (void *)ModData_ptr(&g_mod, MOD_ARMOR_TABLE + armorType * 4, 4);
}

/* 0x00012998: armour description shown in the inventory (armorType -1 = only
 * the help pointer) */
void Combat_getArmorDescription(Combat *combat, int armorType, char *buf)
{
	if (armorType != -1) {
		buf += sprintf(buf, modStr(MOD_STR_DEFLECT), armorDeflect(armorType));
		buf += sprintf(buf, modStr(MOD_STR_DURABILITY), armorDurability(armorType));
	}
	sprintf(buf, "%s", modStr(MOD_STR_ARMOR_HELP));
}

/* 0x00012e74: weapon description shown in the inventory */
void Combat_getWeaponDescription(Combat *combat, int weapon, char *buf)
{
	Weapon *w = &combat->weapons[weapon];

	if (weapon == 8)
		buf += sprintf(buf, "%s", modStr(MOD_STR_DAMAGE_NA));
	else
		buf += sprintf(buf, modStr(MOD_STR_BASE_DAMAGE), w->dmgMin);
	buf += sprintf(buf, modStr(MOD_STR_BASE_ACCURACY), (w->accuracy * 100) >> 8);
	if (w->rangeMin == w->rangeMax)
		buf += sprintf(buf, modStr(MOD_STR_RANGE_ONE), w->rangeMin);
	else
		buf += sprintf(buf, modStr(MOD_STR_RANGE_SPAN), w->rangeMin, w->rangeMax);

	uint32_t special = 0;
	switch (weapon) {
	case 2: special = MOD_STR_SPECIAL_FIRE; break;
	case 7: special = MOD_STR_SPECIAL_EXPLODE; break;
	case 9: special = MOD_STR_SPECIAL_AREA; break;
	case 0:
	case 3: special = MOD_STR_SPECIAL_MAGIC; break;
	case 8: special = MOD_STR_SPECIAL_PETRIFY; break;
	case 10: special = MOD_STR_SPECIAL_SPIN; break;
	case 6: special = MOD_STR_SPECIAL_KNOCK; break;
	default: break;
	}
	if (special)
		sprintf(buf, "%s", modStr(special));
}

/* ------------------------------------------------------------------ hit and damage */

/* 0x00005f4c: damage multiplier (/256) of a weapon against a defender class.
 * Weapons 4..6 and 1..3 form two groups the classes treat alike. */
int Combat_weaponVsTypeMod(void *weaponPtr, void *defender, short *res)
{
	Weapon *weapon = weaponPtr;
	int w = (int)(weapon - g_app->combat->weapons);
	uint32_t bit = bit32(w & 0xff);
	int group456 = ((bit & 0x7f) >> 4) != 0;
	int group123 = ((bit & 0xf) >> 1) != 0;
	int type = ((CombatEntity *)defender)->type;

	if (res[0] & HIT_SUMMONED)
		type = 5;

	switch (type) {
	case 0:
		return group456 ? 0x180 : 0x100;
	case 2:
		if (w == 9)
			return 0x200;
		if (w == 2 || w == 7)
			return 0x180;
		return (w != 0 && !group456) ? 0x100 : 0xc0;
	case 4:
		if (w == 0 || w == 3 || w == 9)
			return 0x180;
		if (w == 7)
			return 0x140;
		if (w == 1)
			return 0x80;
		return group456 ? 0x80 : 0x100;
	case 5:
		if (w == 0 || w == 3)
			return 0x180;
		if (w == 8)
			return 0;
		if (w == 10)
			return 0x100;
		return 0x80;
	case 6:
		return group123 ? 0x140 : 0x100;
	case 7:
		if (w == 9)
			return 0x180;
		if (w == 0 || w == 1 || w == 3)
			return 0x80;
		return group456 ? 0x80 : 0x100;
	case 8:
		return (w == 0 || w == 3) ? 0x180 : 0x100;
	case 9:
		if (w == 2)
			return 0xc0;
		if (w == 7 || w == 9)
			return 0x80;
		if (w == 8)
			return 0x180;
		return 0x100;
	case 10:
		if (group123)
			return 0x180;
		return (w != 0 && !group456) ? 0x100 : 0xc0;
	case 0xb:
		if (w == 9 || w == 2 || w == 7)
			return 0x140;
		return (w == 0 || w == 3) ? 0x40 : 0x100;
	/* DS CombatEntity_weaponVsTypeMod, fixed-point scale 256 = 100%. */
	case 0xc:
		return w == 0 ? 0xcc : group456 ? 0x180 : 0x100;
	case 0xd:
		if (w == 0 || w == 3)
			return 0x119;
		if (w == 1)
			return 0x80;
		if (group456)
			return 0x4c;
		return (bit & 0x284) ? 0xc : 0x100;
	case 0xe:
		if (group123 || w == 7)
			return 0x300;
		return w == 0 ? 0x1c0 : w == 8 ? 0 : 0x100;
	case 0x14:
		return w == 0 || w == 3 ? 0x180 : 0x100;
	case 0x15:
		return (bit & 0x284) ? 0x40 : 0x100;
	case 0x11:
		if (!(res[0] & HIT_SHIELD))
			return 0x100;
		if (w == 10)
			return 0x200;
		if (w == 0 || w == 8)
			return 0x100;
		return 0x4c;
	case 0x13:
		return w == 10 ? 0x240 : 0;
	default:
		return 0x100;
	}
}

/* 0x00006480: range check, then the hit and crit rolls.
 * res[0] holds the input flags and receives HIT_HIT / HIT_CRIT /
 * HIT_OUT_OF_RANGE. The original also left the tile distance and the two
 * chances in the bytes after res[2] (Combat+0x42/+0x44/+0x48); nothing reads
 * them back, so the port keeps them local and never writes past res[2]. */
int CombatEntity_calcHit(CombatEntity *atk, void *defPtr, short *res)
{
	CombatEntity *def = defPtr;
	Combat *combat = g_app->combat;
	Weapon *w = &combat->weapons[atk->weapon];
	int flags = res[0];
	int outOfRange = 0;

	int dx = atk->x - def->x;
	int dy = atk->y - def->y;
	int dist = Combat_worldDistToTileDist(dx * dx + dy * dy);
	if (dist < w->rangeMin)
		outOfRange = w->rangeMin - dist;
	else if (dist > w->rangeMax)
		outOfRange = dist - w->rangeMax;

	if (flags & HIT_IGNORE_RANGE) {
		outOfRange = 0;
	} else if (atk->weapon != 8 && (w->rangeMin == w->rangeMax || (flags & HIT_STRICT_RANGE)) && outOfRange > 0) {
		res[0] = (short)(flags | HIT_OUT_OF_RANGE);
		return res[0];
	}

	int hitChance;
	if (atk->type == CE_TYPE_PLAYER && (flags & HIT_PLAYER_BONUS))
		hitChance = (atk->accuracy - g_app->player->baseCe.accuracy) * 6 + w->accuracy;
	else
		hitChance = atk->accuracy * 6 + w->accuracy - 60;
	hitChance -= def->defense * 4 - 48;
	if (atk->weapon == 8 && dist == 1)
		hitChance += g_app->player->missStreak * 32;
	else
		hitChance -= outOfRange * 64;
	if (hitChance < 1)
		hitChance = 1;

	int critChance;
	if (atk->type == CE_TYPE_PLAYER) {
		critChance = atk->accuracy * 6 - 120;
		critChance -= def->defense * 3 - 30;
		if (critChance < 1)
			critChance = 1;
	} else {
		critChance = 0;
	}

	if (Random_nextByte(&g_app->random) > hitChance) {
		if (dist == 1)
			g_app->player->missStreak++;
		return res[0];
	}
	int result = (Random_nextByte(&g_app->random) < critChance ? HIT_CRIT : HIT_HIT) | res[0];
	res[0] = (short)result;
	return (short)result;
}

/* 0x000060a0: damage of a hit (res[1]); res[2] = 1 when armour absorbed part */
int CombatEntity_calcDamage(CombatEntity *atk, void *defPtr, short *res)
{
	CombatEntity *def = defPtr;
	Combat *combat = g_app->combat;
	Weapon *w = &combat->weapons[atk->weapon];
	int dmgMin = w->dmgMin;
	int dmgMax = w->dmgMax;
	int base = dmgMin;

	if (res[0] & HIT_CRIT)
		base = dmgMax * 2;
	else if (res[0] & HIT_AVERAGE)
		base = (dmgMax - dmgMin) / 2 + dmgMin;
	else if (dmgMin != dmgMax)
		base = dmgMin + Random_nextByte(&g_app->random) % (dmgMax - dmgMin);

	if (!((uint16_t)res[0] & HIT_NO_STR_BONUS) && atk->strength > 20)
		base += (atk->strength - 20) / 2;

	int mod = Combat_weaponVsTypeMod(w, def, res);
	int flags = res[0];
	if (flags & HIT_BACKSTAB)
		mod = (mod * 0xc0) >> 8;
	if (mod == 0)
		return 0;

	if ((flags & HIT_CRIT) && atk->accuracy > 25)
		mod += (atk->accuracy * 12 - 300) / 5;

	int dmg = (mod * base * 256) >> 16;
	if (dmg >= 0) {
		if (dmg < 1)
			dmg = 1;
		int absorb = (def->defense - 20) / 4;
		if (absorb < 0)
			absorb = 0;
		short armorHit = 0;
		if (def->armor != 0) {
			int deflect = armorDeflect(def->armorType);
			int pierce = atk->weapon == 0x14 || atk->weapon == 0x1a || atk->weapon == 0x1d ||
			             atk->weapon == 0x1e || atk->weapon == 0x2a || ((flags & 0x3ff) >> 8) != 0;
			if (def->armorType == 3 && pierce)
				deflect >>= 1;
			absorb += deflect;
			armorHit = 1;
		}
		res[2] = armorHit;
		int scaled = (absorb * w->damageScale) >> 8;
		int taken = scaled < dmg ? scaled : dmg;
		dmg -= taken & 0xff; /* only the low byte is subtracted: the original does this too */
		if (dmg < 0)
			dmg = 0;
		if (dmg > 999)
			dmg = 999;
	}
	res[1] = (short)dmg;
	return (short)dmg;
}

/* 0x00005e90: hit roll then damage. The petrifying weapon (8) rolls its
 * damage without crit and strength bonus; the flags of the hit roll are
 * restored afterwards. */
void CombatEntity_calcCombat(CombatEntity *atk, void *def, short *res)
{
	res[1] = 0;
	int flags = CombatEntity_calcHit(atk, def, res);
	if (!(flags & (HIT_HIT | HIT_CRIT)))
		return;
	if (atk->weapon == 8)
		res[0] = (short)((res[0] & 0xfffd) | 0x11);
	int dmg = CombatEntity_calcDamage(atk, def, res);
	if (dmg != 0) {
		res[0] = (short)flags;
		res[1] = (short)dmg;
	}
}

/* 0x00005da8: particle scale for the hit (8.8 -> integer, at least 1) and,
 * on an overkill, the decision to gib the target. */
int Combat_calcGibScale(Combat *combat, int kill)
{
	if (combat->shotDamage == 0)
		return 0;

	int maxHp = CombatEntity_getMaxHealth(&combat->target->monster->ce);
	int ratio = (combat->shotDamage << 16) / (maxHp << 8);
	int scale = (ratio * 0x3000) >> 8;

	if (combat->targetHpAfter < 1) {
		scale = (scale << 9) >> 8;
		if (kill == 1) {
			Entity *ent = combat->target;
			int sub = combat->targetSubtype;
			int gib = 0;
			if (!(ent->monster->flags & 0x800)) {
				if (ent->monster->petrifyTurns != 0)
					gib = 1;
				else if (combat->crit && sub != 0xb && sub != 5 && sub != 4 && sub != 2 &&
				         !(ent->info & 0x11000000) && !Entity_isBoss(ent))
					gib = 1;
			}
			if (gib) {
				combat->f7c = 1;
				combat->target->info |= 0x20000;
				combat->app->statGibs++;
				Render_spriteAt(combat->render, (combat->target->info & 0xffff))->info |= 0x10000;
				Hud_randomBark(combat->app->hud, 4, 0);
			}
		}
	}

	int v = scale + 0x80;
	if (v < 0x100)
		v = 0x100;
	return v >> 8;
}

/* 0x0001db24: ARGB colour of a monster's blood / debris */
int Combat_getBloodColor(void *entPtr)
{
	Entity *ent = entPtr;

	if (ent->monster && ent->monster->petrifyTurns != 0)
		return (int)0xffaaaaaa;
	if (ent->info & 0x1000000)
		return (int)0xffdadada;
	switch (ent->def->eSubType) {
	case 5:
		return (int)0xffdadada;
	case 3:
	case 0x12:
		return (int)0xff00ff00;
	case 4:
		return ent->def->parm == 1 ? (int)0xff2536a5 : (int)0xff916a10;
	case 2:
		return (int)0xff867459;
	default:
		return (int)0xffbb0000;
	}
}

/* 0x00022778: one combat animation step; 1 while the attack is still running */
int Combat_runFrame(Combat *combat)
{
	int done = combat->attacker == NULL ? Combat_playerAttackFrame(combat) : Combat_monsterAttackFrame(combat);
	return done == 0;
}

/* ------------------------------------------------------------------ entity definitions */

/* 0x00011778: definition by type / subtype / parameter (parm -1 = any) */
void *EntityDefs_find(EntityDefManager *defs, int eType, int eSubType, int parm)
{
    /* DS ale is a type 11 pickup but occupies inventory slots 16..18. */
    if (eType == 6 && eSubType == 0 && parm >= 16 && parm < DS_ITEM_COUNT)
        eType = 11;
	for (int i = 0; i < defs->numDefs; i++) {
		EntityDef *def = &defs->defs[i];
		if (def->eType == eType && def->eSubType == eSubType && (parm == -1 || def->parm == parm))
			return def;
	}
	return NULL;
}

/* 0x0001bdc8: definition by map tile number */
void *EntityDef_lookup(EntityDefManager *defs, int tile)
{
	for (int i = 0; i < defs->numDefs; i++) {
		if (defs->defs[i].tileIndex == tile)
			return &defs->defs[i];
	}
	return NULL;
}

/* 0x00027b28: the cartridge's entities.bin (DS; BREW: resource 5001 with the
 * texts inline): u16 count, then per definition 16 bytes {u16 monster tile,
 * u16 item tile, u16 icon, u16 name, u16 long name, u16 description (strings
 * of strings/<language>/EntityStrings.bin), u8 eType, u8 eSubType, s16 parm}. */
int EntityDef_startup(EntityDefManager *edm)
{
	InputStream is;
	int ok = 0;

	edm->numDefs = 0;
	InputStream_ctor(&is, edm->app, 1);
	if (!DsFile_open(&is, "entities.bin") || InputStream_getSize(&is) < 2) {
		App_setErrorCode(g_app, 0x16);
		goto done;
	}

	uint8_t *buf = InputStream_getBuffer(&is);
	int pos = 0;
	int count = Resource_shiftShort(buf, &pos);
	if (count < 0 || count > (int)(sizeof edm->defs / sizeof edm->defs[0]) || 2 + count * 16 > InputStream_getSize(&is)) {
		App_setErrorCode(g_app, 2);
		goto done;
	}
	edm->numDefs = (int16_t)count;

	for (int i = 0; i < edm->numDefs; i++) {
		EntityDef *def = &edm->defs[i];
		int monsterTile = Resource_shiftShort(buf, &pos);
		(void)Resource_shiftShort(buf, &pos); /* inventory tile */
		int icon = Resource_shiftShort(buf, &pos), name = Resource_shiftShort(buf, &pos);
		int longName = Resource_shiftShort(buf, &pos), description = Resource_shiftShort(buf, &pos);
		/* DS EntityDef_lookup (ARM9 0x0202dc70) compares only the
         * first u16. The next fields do not supply a fallback map tile. */
        def->tileIndex = (int16_t)monsterTile;
		def->icon = (uint8_t)icon;
		def->dsText[0] = (uint16_t)name;
        def->dsText[1] = (uint16_t)(longName ? longName : name);
        def->dsText[2] = (uint16_t)description;
        def->name = DsStrings_copy("EntityStrings", def->dsText[0]);
        def->longName = DsStrings_copy("EntityStrings", def->dsText[1]);
        def->description = DsStrings_copy("EntityStrings", def->dsText[2]);
		def->eType = buf[pos];
		def->eSubType = buf[pos + 1];
		pos += 2;
		def->parm = (int16_t)Resource_shiftShort(buf, &pos);
		if (!def->name || !def->longName || !def->description ||
		    (def->eType == 2 && (def->eSubType >= 22 || (unsigned)def->parm >= 3))) {
			App_setErrorCode(g_app, 2);
			goto done;
		}
	}
	ok = 1;

done:
	InputStream_dtor(&is, 0);
	return ok;
}

/* 0x00026ba0 */
void EntityDefManager_shutdown(EntityDefManager *edm)
{
	int n = edm->numDefs < 256 ? edm->numDefs : 256;
	for (int i = 0; i < n; i++) {
		free(edm->defs[i].name);
		free(edm->defs[i].longName);
		free(edm->defs[i].description);
	}
}

int Combat_startup(Combat *combat)
{
	Applet *app = combat->app;
	combat->canvas = app->canvas;
	combat->game = app->game;
	combat->render = app->render;
	combat->player = app->player;
	for (int i = 1; i < 57; ++i) {
		const uint16_t *w = dsWeapons[i];
		Weapon_init(&combat->weapons[i], w[0], w[1], w[2], w[3], w[4], w[5],
		            w[6], w[7], w[8], w[9], w[10]);
	}
	for (int i = 0; i < 66; ++i) {
		const uint16_t *m = dsMonsters[i];
		CombatEntity_init(&combat->monsterStats[i], m[0], m[1], m[2], m[3], m[4]);
	}
	combat->weapons[0] = combat->weapons[45];
	return 1;
}
