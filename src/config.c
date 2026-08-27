// config.c — JSON 配置加载/保存实现
// 设计原则：
//   1. 文件缺失 → 自动创建默认配置
//   2. 字段缺失/类型错误 → 用默认值兜底
//   3. 无论配置文件如何损坏，游戏绝不允许崩溃
#include "config.h"
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// 全局配置实例
GameConfig g_config;

// 坦克类型名称映射（JSON 中的键名）
static const char *tankTypeNames[TANK_TYPE_COUNT] = {
    "normal", "elite", "scout", "suicide", "slower", "barrier", "shield"
};

// 各模块内部的 Apply 函数（game.c / enemy_ai.c 中定义）
extern void ApplyConfigToTankConfigs(void);
extern void ApplyConfigToRuntimeStats(void);

// 统一步骤：把 g_config 的配置同步到各模块内部表
void ApplyConfigToGameTables(void) {
    ApplyConfigToTankConfigs();
    ApplyConfigToRuntimeStats();
}

// ============================================================================
// 内部 helper：安全读取 cJSON 字段（缺失时返回默认值）
// ============================================================================
static int GetInt(cJSON *obj, const char *key, int def) {
    cJSON *item = cJSON_GetObjectItem(obj, key);
    if (cJSON_IsNumber(item)) return (int)item->valuedouble;
    return def;
}

static double GetDouble(cJSON *obj, const char *key, double def) {
    cJSON *item = cJSON_GetObjectItem(obj, key);
    if (cJSON_IsNumber(item)) return item->valuedouble;
    return def;
}

static int GetBool(cJSON *obj, const char *key, int def) {
    cJSON *item = cJSON_GetObjectItem(obj, key);
    if (cJSON_IsTrue(item))  return 1;
    if (cJSON_IsFalse(item)) return 0;
    if (cJSON_IsNumber(item)) return item->valuedouble != 0;
    return def;
}

// ============================================================================
// 文件读写 helper
// ============================================================================
static char *ReadFile(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len < 0) { fclose(f); return NULL; }
    char *buf = (char *)malloc((size_t)len + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t rd = fread(buf, 1, (size_t)len, f);
    buf[rd] = 0;
    fclose(f);
    return buf;
}

static int WriteFile(const char *path, const char *content) {
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    fputs(content, f);
    fclose(f);
    return 1;
}

// ============================================================================
// InitDefaultConfig — 用 game.h 宏的值填充 g_config
//   值与当前硬编码宏完全一致，确保迁移前后行为不变
// ============================================================================
void InitDefaultConfig(void) {
    /* --- 玩家 --- */
    g_config.playerSpeed  = PLAYER_BASE_SPEED;
    g_config.playerHealth = PLAYER_BASE_HEALTH;
    g_config.playerAttack = PLAYER_BASE_ATTACK;

    /* --- 子弹速度 --- */
    g_config.bulletSpeedPlayer  = BULLET_SPEED_PLAYER;
    g_config.bulletSpeedNormal  = BULLET_SPEED_NORMAL;
    g_config.bulletSpeedElite   = BULLET_SPEED_ELITE;
    g_config.bulletSpeedScout   = BULLET_SPEED_SCOUT;
    g_config.bulletSpeedSlower  = BULLET_SPEED_SLOWER;
    g_config.bulletSpeedDefault = BULLET_SPEED_DEFAULT;

    /* --- AI 行为 --- */
    g_config.aiSafeDistance    = ENEMY_SAFE_DISTANCE;
    g_config.aiRetreatMargin   = ENEMY_RETREAT_MARGIN;
    g_config.aiSpawnClearRadius = PLAYER_SPAWN_CLEAR_RADIUS;

    /* --- 压力系统 --- */
    g_config.pressureLimitLevel  = PRESSURE_LIMIT_LEVEL;
    g_config.pressureLimitMin    = PRESSURE_LIMIT_MIN;
    g_config.pressureLimitMax    = PRESSURE_LIMIT_MAX;
    g_config.spawnSpeedFactorMin = SPAWN_SPEED_FACTOR_MIN;
    g_config.spawnSpeedFactorMax = SPAWN_SPEED_FACTOR_MAX;

    /* --- 坦克类型配置 --- */
    g_config.tanks[TANK_TYPE_NORMAL] = (TankTypeConfig){
        .speed=ENEMY_SPEED_NORMAL, .health=ENEMY_HEALTH_NORMAL, .attack=ENEMY_ATK_NORMAL,
        .cooldown=ENEMY_COOLDOWN_NORMAL, .cooldownJitter=ENEMY_COOLDOWN_JITTER_NORMAL,
        .pressure=PRESSURE_NORMAL, .maxOnField=MAX_NORMAL_ON_FIELD,
        .spawnScore=0, .spawnInterval=NORMAL_SPAWN_INTERVAL,
    };
    g_config.tanks[TANK_TYPE_ELITE] = (TankTypeConfig){
        .speed=ENEMY_SPEED_ELITE, .health=ENEMY_HEALTH_ELITE, .attack=ENEMY_ATK_ELITE,
        .cooldown=ENEMY_COOLDOWN_ELITE, .cooldownJitter=ENEMY_COOLDOWN_JITTER_ELITE,
        .pressure=PRESSURE_ELITE, .maxOnField=MAX_ELITE_ON_FIELD,
        .spawnScore=ELITE_SPAWN_SCORE, .spawnInterval=ELITE_SPAWN_INTERVAL,
    };
    g_config.tanks[TANK_TYPE_SCOUT] = (TankTypeConfig){
        .speed=ENEMY_SPEED_SCOUT, .health=ENEMY_HEALTH_SCOUT, .attack=ENEMY_ATK_SCOUT,
        .cooldown=ENEMY_COOLDOWN_SCOUT, .cooldownJitter=ENEMY_COOLDOWN_JITTER_SCOUT,
        .pressure=PRESSURE_SCOUT, .maxOnField=MAX_SCOUT_ON_FIELD,
        .spawnScore=SCOUT_SPAWN_SCORE, .spawnInterval=SCOUT_SPAWN_INTERVAL,
    };
    g_config.tanks[TANK_TYPE_SUICIDE] = (TankTypeConfig){
        .speed=ENEMY_SPEED_SUICIDE, .health=ENEMY_HEALTH_SUICIDE, .attack=ENEMY_ATK_SUICIDE,
        .pressure=PRESSURE_SUICIDE, .maxOnField=MAX_SUICIDE_ON_FIELD,
        .spawnScore=SUICIDE_SPAWN_SCORE, .spawnInterval=SUICIDE_SPAWN_INTERVAL,
        .suicideSpeedArmed=ENEMY_SPEED_SUICIDE_ARMED,
        .suicideTriggerDist=SUICIDE_TRIGGER_DIST,
        .suicideFuseFrames=SUICIDE_FUSE_FRAMES,
        .suicideExplosionRadius=SUICIDE_EXPLOSION_RADIUS,
    };
    g_config.tanks[TANK_TYPE_SLOWER] = (TankTypeConfig){
        .speed=ENEMY_SPEED_SLOWER, .health=ENEMY_HEALTH_SLOWER, .attack=ENEMY_ATK_SLOWER,
        .cooldown=ENEMY_COOLDOWN_SLOWER, .cooldownJitter=ENEMY_COOLDOWN_JITTER_SLOWER,
        .pressure=PRESSURE_SLOWER, .maxOnField=MAX_SLOWER_ON_FIELD,
        .spawnScore=SLOWER_SPAWN_SCORE, .spawnInterval=SLOWER_SPAWN_INTERVAL,
        .slowerZoneRadius=SLOW_ZONE_RADIUS,
        .slowerZoneDuration=SLOW_ZONE_DURATION,
        .slowerSlowFactor=SLOW_FACTOR_PLAYER,
        .slowerBulletDetonateDist=SLOW_BULLET_DETONATE_DIST,
    };
    g_config.tanks[TANK_TYPE_BARRIER] = (TankTypeConfig){
        .speed=0, .health=BARRIER_TANK_HEALTH, .attack=0,
        .pressure=PRESSURE_BARRIER, .maxOnField=MAX_BARRIER_ON_FIELD,
        .spawnScore=BARRIER_SPAWN_SCORE, .spawnInterval=BARRIER_TANK_INTERVAL,
        .barrierDeployRadius=BARRIER_DEPLOY_RADIUS,
        .barrierDeployCooldown=BARRIER_DEPLOY_COOLDOWN,
        .barrierHealth=BARRIER_HEALTH,
        .barrierSize=BARRIER_SIZE,
        .barrierDuration=BARRIER_DURATION,
    };
    g_config.tanks[TANK_TYPE_SHIELD] = (TankTypeConfig){
        .speed=SHIELD_TANK_SPEED, .health=SHIELD_TANK_HEALTH, .attack=ENEMY_ATK_NORMAL,
        .cooldown=SHIELD_COOLDOWN_NORMAL, .cooldownJitter=SHIELD_COOLDOWN_JITTER,
        .pressure=PRESSURE_SHIELD, .maxOnField=MAX_SHIELD_TANK_ON_FIELD,
        .spawnScore=SHIELD_SPAWN_SCORE, .spawnInterval=SHIELD_TANK_INTERVAL,
        .shieldHp=SHIELD_HEALTH,
        .shieldArcAngle=SHIELD_ARC_ANGLE,
        .shieldRadius=SHIELD_RADIUS,
        .shieldUpdateInterval=SHIELD_UPDATE_INTERVAL,
        .shieldRegenFrames=SHIELD_REGEN_FRAMES,
    };

    /* --- 解锁阶段 --- */
    for (int t = 0; t < TANK_TYPE_COUNT; t++)
        g_config.unlockStageCount[t] = 0;
    g_config.normalDecayMode = 1;

    // ELITE: 1500 满配, 5000 覆盖为 2
    g_config.unlockStages[TANK_TYPE_ELITE][0] = (UnlockStageConfig){.score=1500, .mode=0, .maxCount=0};
    g_config.unlockStages[TANK_TYPE_ELITE][1] = (UnlockStageConfig){.score=5000, .mode=1, .maxCount=2};
    g_config.unlockStageCount[TANK_TYPE_ELITE] = 2;

    // SCOUT: 2500 满配
    g_config.unlockStages[TANK_TYPE_SCOUT][0] = (UnlockStageConfig){.score=2500, .mode=0, .maxCount=0};
    g_config.unlockStageCount[TANK_TYPE_SCOUT] = 1;

    // BARRIER: 7000 满配
    g_config.unlockStages[TANK_TYPE_BARRIER][0] = (UnlockStageConfig){.score=7000, .mode=0, .maxCount=0};
    g_config.unlockStageCount[TANK_TYPE_BARRIER] = 1;

    // SHIELD: 9000 满配
    g_config.unlockStages[TANK_TYPE_SHIELD][0] = (UnlockStageConfig){.score=9000, .mode=0, .maxCount=0};
    g_config.unlockStageCount[TANK_TYPE_SHIELD] = 1;

    /* --- 压力曲线（8 个控制点，覆盖原 hardcode 所有关键节点）
       tankCounts 数组顺序：[普通, 精英, 侦察, 自爆, 减速, 屏障, 护盾]
       推导依据：
         · 普通: normalDecayMode 递减(5→4→3→2) + MAX=5
         · 精英: spawnScore=1000, stages(1500→满配/5000→覆盖2), MAX=3
         · 侦察: spawnScore=2000, stage(2500→满配), MAX=3
         · 自爆: spawnScore=3000, MAX=1
         · 减速: spawnScore=4500, MAX=2
         · 屏障: spawnScore=6000, stage(7000→满配), MAX=2
         · 护盾: spawnScore=8000, stage(9000→满配), MAX=2
    */
    g_config.curveInterpMode = 0;  // 阶梯模式（默认）
    g_config.curvePointCount = 8;
    g_config.curvePoints[0] = (PressureCurvePoint){
        .score=0, .pressureLimit=5,
        .tankCounts={5, 0, 0, 0, 0, 0, 0}};
    g_config.curvePoints[1] = (PressureCurvePoint){
        .score=1000, .pressureLimit=7,
        .tankCounts={4, 1, 0, 0, 0, 0, 0}};
    g_config.curvePoints[2] = (PressureCurvePoint){
        .score=1500, .pressureLimit=8,
        .tankCounts={4, 3, 0, 0, 0, 0, 0}};
    g_config.curvePoints[3] = (PressureCurvePoint){
        .score=2000, .pressureLimit=9,
        .tankCounts={3, 3, 1, 0, 0, 0, 0}};
    g_config.curvePoints[4] = (PressureCurvePoint){
        .score=3000, .pressureLimit=10,
        .tankCounts={3, 3, 3, 1, 0, 0, 0}};
    g_config.curvePoints[5] = (PressureCurvePoint){
        .score=4500, .pressureLimit=12,
        .tankCounts={3, 3, 3, 1, 2, 0, 0}};
    g_config.curvePoints[6] = (PressureCurvePoint){
        .score=6000, .pressureLimit=13,
        .tankCounts={2, 3, 3, 1, 2, 1, 0}};
    g_config.curvePoints[7] = (PressureCurvePoint){
        .score=9000, .pressureLimit=14,
        .tankCounts={2, 2, 3, 1, 2, 2, 2}};

    /* --- P3：掉落物权重表（从 game.c 原 s_loot* 静态数组迁移）
       每张表以 ITEM_NONE 哨兵结尾；lootEntryCount 记录有效条目数（不含哨兵）。
       注意：ItemType 枚举值必须与 game.h 一致，配置文件里直接存数字。 --- */
    for (int t = 0; t < TANK_TYPE_COUNT; t++) {
        for (int i = 0; i <= MAX_LOOT_ENTRIES_PER_TANK; i++) {
            g_config.lootTables[t][i].type = (int)ITEM_NONE;
            g_config.lootTables[t][i].prob = 0;
        }
        g_config.lootEntryCount[t] = 0;
    }
    // 普通: 合金锭(少)40 / 维修套件25 / 不掉35%
    g_config.lootTables[TANK_TYPE_NORMAL][0] = (LootEntryConfig){CURRENCY_SMALL, 40};
    g_config.lootTables[TANK_TYPE_NORMAL][1] = (LootEntryConfig){CONS_HEAL_S,   25};
    g_config.lootEntryCount[TANK_TYPE_NORMAL] = 2;
    // 精英: 合金锭(大)25 / 高级维修10 / 穿透弹5 / 火力5 / 重型引擎3
    g_config.lootTables[TANK_TYPE_ELITE][0] = (LootEntryConfig){CURRENCY_LARGE,  25};
    g_config.lootTables[TANK_TYPE_ELITE][1] = (LootEntryConfig){CONS_HEAL_L,     10};
    g_config.lootTables[TANK_TYPE_ELITE][2] = (LootEntryConfig){AMMO_PIERCE,      5};
    g_config.lootTables[TANK_TYPE_ELITE][3] = (LootEntryConfig){WEAPON_FIREPOWER, 5};
    g_config.lootTables[TANK_TYPE_ELITE][4] = (LootEntryConfig){HEAVY_ENGINE,     3};
    g_config.lootEntryCount[TANK_TYPE_ELITE] = 5;
    // 侦察: 合金锭(大)25 / 高性能燃油25 / 引擎助推器8
    g_config.lootTables[TANK_TYPE_SCOUT][0] = (LootEntryConfig){CURRENCY_LARGE,  25};
    g_config.lootTables[TANK_TYPE_SCOUT][1] = (LootEntryConfig){CONS_SPEED,      25};
    g_config.lootTables[TANK_TYPE_SCOUT][2] = (LootEntryConfig){ENGINE_BOOSTER,   8};
    g_config.lootEntryCount[TANK_TYPE_SCOUT] = 3;
    // 自爆: 合金锭(中)30 / 爆炸弹18 / 快速引擎3
    g_config.lootTables[TANK_TYPE_SUICIDE][0] = (LootEntryConfig){CURRENCY_MEDIUM, 30};
    g_config.lootTables[TANK_TYPE_SUICIDE][1] = (LootEntryConfig){AMMO_EXPLOSIVE, 18};
    g_config.lootTables[TANK_TYPE_SUICIDE][2] = (LootEntryConfig){RAPID_ENGINE,    3};
    g_config.lootEntryCount[TANK_TYPE_SUICIDE] = 3;
    // 减速: 合金锭(大)20 / 标准维修15 / 减速弹15
    g_config.lootTables[TANK_TYPE_SLOWER][0] = (LootEntryConfig){CURRENCY_LARGE, 20};
    g_config.lootTables[TANK_TYPE_SLOWER][1] = (LootEntryConfig){CONS_HEAL_M,   15};
    g_config.lootTables[TANK_TYPE_SLOWER][2] = (LootEntryConfig){AMMO_SLOW,      15};
    g_config.lootEntryCount[TANK_TYPE_SLOWER] = 3;
    // 屏障: 合金锭(中)30 / 能量电池25 / 破损部署器5 / 完好部署器3
    g_config.lootTables[TANK_TYPE_BARRIER][0] = (LootEntryConfig){CURRENCY_MEDIUM, 30};
    g_config.lootTables[TANK_TYPE_BARRIER][1] = (LootEntryConfig){CONS_SHIELD,     25};
    g_config.lootTables[TANK_TYPE_BARRIER][2] = (LootEntryConfig){BARRIER_BROKEN,   5};
    g_config.lootTables[TANK_TYPE_BARRIER][3] = (LootEntryConfig){BARRIER_FIXED,    3};
    g_config.lootEntryCount[TANK_TYPE_BARRIER] = 4;
    // 护盾: 能量电池30 / 高级维修20 / 合金锭(大)20 / 完好防护器5
    g_config.lootTables[TANK_TYPE_SHIELD][0] = (LootEntryConfig){CONS_SHIELD,       30};
    g_config.lootTables[TANK_TYPE_SHIELD][1] = (LootEntryConfig){CONS_HEAL_L,       20};
    g_config.lootTables[TANK_TYPE_SHIELD][2] = (LootEntryConfig){CURRENCY_LARGE,     20};
    g_config.lootTables[TANK_TYPE_SHIELD][3] = (LootEntryConfig){SHIELD_GENERATOR,   5};
    g_config.lootEntryCount[TANK_TYPE_SHIELD] = 4;
}

// ============================================================================
// LoadConfig — 读取 JSON → 覆盖 g_config（缺失字段保持默认值）
// ============================================================================
int LoadConfig(const char *filepath) {
    // 1. 先填充默认值（后续只覆盖 JSON 中存在的字段）
    InitDefaultConfig();

    // 2. 读取文件
    char *buf = ReadFile(filepath);
    if (!buf) {
        // 文件不存在 → 自动创建默认配置
        SaveConfig(filepath);
        return 1;
    }

    // 3. 解析 JSON
    cJSON *root = cJSON_Parse(buf);
    free(buf);
    if (!root) {
        // JSON 格式损坏 → 用默认值重建
        SaveConfig(filepath);
        return 1;
    }

    // 4. 逐字段覆盖（每个 GetInt/GetDouble 缺失时返回 g_config 中已有的默认值）

    // --- 玩家 ---
    cJSON *player = cJSON_GetObjectItem(root, "player");
    if (player) {
        g_config.playerSpeed  = GetInt(player, "speed",  g_config.playerSpeed);
        g_config.playerHealth = GetInt(player, "health", g_config.playerHealth);
        g_config.playerAttack = GetInt(player, "attack", g_config.playerAttack);
    }

    // --- 子弹速度 ---
    cJSON *bullets = cJSON_GetObjectItem(root, "bullets");
    if (bullets) {
        g_config.bulletSpeedPlayer  = GetInt(bullets, "speedPlayer",  g_config.bulletSpeedPlayer);
        g_config.bulletSpeedNormal  = GetInt(bullets, "speedNormal",  g_config.bulletSpeedNormal);
        g_config.bulletSpeedElite   = GetInt(bullets, "speedElite",   g_config.bulletSpeedElite);
        g_config.bulletSpeedScout   = GetInt(bullets, "speedScout",   g_config.bulletSpeedScout);
        g_config.bulletSpeedSlower  = GetInt(bullets, "speedSlower",  g_config.bulletSpeedSlower);
        g_config.bulletSpeedDefault = GetInt(bullets, "speedDefault", g_config.bulletSpeedDefault);
    }

    // --- AI 行为 ---
    cJSON *ai = cJSON_GetObjectItem(root, "ai");
    if (ai) {
        g_config.aiSafeDistance    = GetInt(ai, "safeDistance",    g_config.aiSafeDistance);
        g_config.aiRetreatMargin   = GetInt(ai, "retreatMargin",   g_config.aiRetreatMargin);
        g_config.aiSpawnClearRadius = GetInt(ai, "spawnClearRadius", g_config.aiSpawnClearRadius);
    }

    // --- 压力系统 ---
    cJSON *pressure = cJSON_GetObjectItem(root, "pressure");
    if (pressure) {
        g_config.pressureLimitLevel  = GetInt(pressure, "limitLevel",  g_config.pressureLimitLevel);
        g_config.pressureLimitMin    = GetInt(pressure, "limitMin",    g_config.pressureLimitMin);
        g_config.pressureLimitMax    = GetInt(pressure, "limitMax",    g_config.pressureLimitMax);
        g_config.spawnSpeedFactorMin = GetDouble(pressure, "spawnSpeedFactorMin", g_config.spawnSpeedFactorMin);
        g_config.spawnSpeedFactorMax = GetDouble(pressure, "spawnSpeedFactorMax", g_config.spawnSpeedFactorMax);
    }

    // --- 坦克类型配置 ---
    cJSON *tanks = cJSON_GetObjectItem(root, "tanks");
    if (tanks) {
        for (int t = 0; t < TANK_TYPE_COUNT; t++) {
            cJSON *tj = cJSON_GetObjectItem(tanks, tankTypeNames[t]);
            if (!tj) continue;
            TankTypeConfig *tc = &g_config.tanks[t];

            // 通用
            tc->speed         = GetInt(tj, "speed",         tc->speed);
            tc->health        = GetInt(tj, "health",        tc->health);
            tc->attack        = GetInt(tj, "attack",        tc->attack);
            tc->cooldown      = GetInt(tj, "cooldown",      tc->cooldown);
            tc->cooldownJitter= GetInt(tj, "cooldownJitter",tc->cooldownJitter);
            tc->pressure      = GetInt(tj, "pressure",      tc->pressure);
            tc->maxOnField    = GetInt(tj, "maxOnField",    tc->maxOnField);
            tc->spawnScore    = GetInt(tj, "spawnScore",    tc->spawnScore);
            tc->spawnInterval = GetInt(tj, "spawnInterval", tc->spawnInterval);

            // 自爆专属
            tc->suicideSpeedArmed      = GetInt(tj, "suicideSpeedArmed",      tc->suicideSpeedArmed);
            tc->suicideTriggerDist     = GetInt(tj, "suicideTriggerDist",     tc->suicideTriggerDist);
            tc->suicideFuseFrames      = GetInt(tj, "suicideFuseFrames",      tc->suicideFuseFrames);
            tc->suicideExplosionRadius = GetInt(tj, "suicideExplosionRadius", tc->suicideExplosionRadius);

            // 减速专属
            tc->slowerZoneRadius       = GetInt(tj, "slowerZoneRadius",       tc->slowerZoneRadius);
            tc->slowerZoneDuration     = GetInt(tj, "slowerZoneDuration",     tc->slowerZoneDuration);
            tc->slowerSlowFactor       = GetDouble(tj, "slowerSlowFactor",    tc->slowerSlowFactor);
            tc->slowerBulletDetonateDist = GetInt(tj, "slowerBulletDetonateDist", tc->slowerBulletDetonateDist);

            // 屏障专属
            tc->barrierDeployRadius  = GetInt(tj, "barrierDeployRadius",  tc->barrierDeployRadius);
            tc->barrierDeployCooldown= GetInt(tj, "barrierDeployCooldown",tc->barrierDeployCooldown);
            tc->barrierHealth        = GetInt(tj, "barrierHealth",        tc->barrierHealth);
            tc->barrierSize          = GetInt(tj, "barrierSize",          tc->barrierSize);
            tc->barrierDuration      = GetInt(tj, "barrierDuration",      tc->barrierDuration);

            // 护盾专属
            tc->shieldHp             = GetInt(tj, "shieldHp",             tc->shieldHp);
            tc->shieldArcAngle       = GetInt(tj, "shieldArcAngle",       tc->shieldArcAngle);
            tc->shieldRadius         = GetInt(tj, "shieldRadius",         tc->shieldRadius);
            tc->shieldUpdateInterval = GetInt(tj, "shieldUpdateInterval", tc->shieldUpdateInterval);
            tc->shieldRegenFrames    = GetInt(tj, "shieldRegenFrames",    tc->shieldRegenFrames);
        }
    }

    // --- 解锁阶段 ---
    cJSON *stagesRoot = cJSON_GetObjectItem(root, "unlockStages");
    if (stagesRoot) {
        for (int t = 0; t < TANK_TYPE_COUNT; t++) {
            cJSON *ts = cJSON_GetObjectItem(stagesRoot, tankTypeNames[t]);
            if (!ts) continue;

            if (t == TANK_TYPE_NORMAL) {
                g_config.normalDecayMode = GetBool(ts, "decayMode", g_config.normalDecayMode);
                continue;
            }

            if (!cJSON_IsArray(ts)) continue;
            int count = 0;
            int arrSize = cJSON_GetArraySize(ts);
            for (int s = 0; s < arrSize && s < 4; s++) {
                cJSON *stage = cJSON_GetArrayItem(ts, s);
                if (!stage) continue;
                g_config.unlockStages[t][count].score    = GetInt(stage, "score",    0);
                g_config.unlockStages[t][count].mode     = GetInt(stage, "mode",     0);
                g_config.unlockStages[t][count].maxCount = GetInt(stage, "maxCount", 0);
                count++;
            }
            g_config.unlockStageCount[t] = count;
        }
    }

    /* --- 压力曲线 --- */
    cJSON *pcRoot = cJSON_GetObjectItem(root, "pressureCurve");
    if (pcRoot) {
        g_config.curveInterpMode = GetInt(pcRoot, "interpMode", g_config.curveInterpMode);
        cJSON *ptsArr = cJSON_GetObjectItem(pcRoot, "points");
        if (cJSON_IsArray(ptsArr)) {
            int arrSize = cJSON_GetArraySize(ptsArr);
            int count = 0;
            for (int i = 0; i < arrSize && count < PRESSURE_CURVE_MAX_POINTS; i++) {
                cJSON *pj = cJSON_GetArrayItem(ptsArr, i);
                if (!pj) continue;
                g_config.curvePoints[count].score = GetInt(pj, "score", 0);
                g_config.curvePoints[count].pressureLimit = GetInt(pj, "pressureLimit", 5);
                /* tankCounts：缺失或-1=不限制 */
                for (int tt = 0; tt < TANK_TYPE_COUNT; tt++)
                    g_config.curvePoints[count].tankCounts[tt] = -1;
                cJSON *tcArr = cJSON_GetObjectItem(pj, "tankCounts");
                if (cJSON_IsArray(tcArr)) {
                    int tcSize = cJSON_GetArraySize(tcArr);
                    for (int tt = 0; tt < TANK_TYPE_COUNT && tt < tcSize; tt++) {
                        cJSON *tcItem = cJSON_GetArrayItem(tcArr, tt);
                        if (cJSON_IsNumber(tcItem))
                            g_config.curvePoints[count].tankCounts[tt] = (int)tcItem->valuedouble;
                    }
                }
                count++;
            }
            /* 防御性：少于 2 点视为曲线无效，保留默认 */
            if (count >= 2) {
                g_config.curvePointCount = count;
                /* 按 score 升序排序（防御性编程） */
                for (int i = 0; i < g_config.curvePointCount; i++) {
                    for (int j = i+1; j < g_config.curvePointCount; j++) {
                        if (g_config.curvePoints[j].score < g_config.curvePoints[i].score) {
                            PressureCurvePoint tmp = g_config.curvePoints[i];
                            g_config.curvePoints[i] = g_config.curvePoints[j];
                            g_config.curvePoints[j] = tmp;
                        }
                    }
                }
            }
        }
    }

    /* --- P3：掉落物权重表 ---
       JSON 结构：lootTables: { "normal": [{"type":1,"prob":40}, ...], ... }
       缺失字段保持默认；条目数超上限截断；type=0(ITEM_NONE) 视为结束哨兵 */
    cJSON *lootRoot = cJSON_GetObjectItem(root, "lootTables");
    if (lootRoot) {
        for (int t = 0; t < TANK_TYPE_COUNT; t++) {
            cJSON *lt = cJSON_GetObjectItem(lootRoot, tankTypeNames[t]);
            if (!cJSON_IsArray(lt)) continue;
            int arrSize = cJSON_GetArraySize(lt);
            int count = 0;
            for (int i = 0; i < arrSize && count < MAX_LOOT_ENTRIES_PER_TANK; i++) {
                cJSON *ej = cJSON_GetArrayItem(lt, i);
                if (!ej) continue;
                int ttype = GetInt(ej, "type", (int)ITEM_NONE);
                int tprob = GetInt(ej, "prob", 0);
                if (ttype <= (int)ITEM_NONE || ttype >= (int)ITEM_TYPE_COUNT) continue;  // 跳过无效类型
                g_config.lootTables[t][count].type = ttype;
                g_config.lootTables[t][count].prob = tprob;
                count++;
            }
            /* 末尾填哨兵 */
            for (int i = count; i <= MAX_LOOT_ENTRIES_PER_TANK; i++) {
                g_config.lootTables[t][i].type = (int)ITEM_NONE;
                g_config.lootTables[t][i].prob = 0;
            }
            g_config.lootEntryCount[t] = count;
        }
    }

    cJSON_Delete(root);
    return 1;
}

// ============================================================================
// SaveConfig — 从 g_config 构建 JSON 树 → 写文件
// ============================================================================
int SaveConfig(const char *filepath) {
    cJSON *root = cJSON_CreateObject();

    // --- 玩家 ---
    cJSON *player = cJSON_CreateObject();
    cJSON_AddNumberToObject(player, "speed",  g_config.playerSpeed);
    cJSON_AddNumberToObject(player, "health", g_config.playerHealth);
    cJSON_AddNumberToObject(player, "attack", g_config.playerAttack);
    cJSON_AddItemToObject(root, "player", player);

    // --- 子弹速度 ---
    cJSON *bullets = cJSON_CreateObject();
    cJSON_AddNumberToObject(bullets, "speedPlayer",  g_config.bulletSpeedPlayer);
    cJSON_AddNumberToObject(bullets, "speedNormal",  g_config.bulletSpeedNormal);
    cJSON_AddNumberToObject(bullets, "speedElite",   g_config.bulletSpeedElite);
    cJSON_AddNumberToObject(bullets, "speedScout",   g_config.bulletSpeedScout);
    cJSON_AddNumberToObject(bullets, "speedSlower",  g_config.bulletSpeedSlower);
    cJSON_AddNumberToObject(bullets, "speedDefault", g_config.bulletSpeedDefault);
    cJSON_AddItemToObject(root, "bullets", bullets);

    // --- AI ---
    cJSON *ai = cJSON_CreateObject();
    cJSON_AddNumberToObject(ai, "safeDistance",     g_config.aiSafeDistance);
    cJSON_AddNumberToObject(ai, "retreatMargin",    g_config.aiRetreatMargin);
    cJSON_AddNumberToObject(ai, "spawnClearRadius", g_config.aiSpawnClearRadius);
    cJSON_AddItemToObject(root, "ai", ai);

    // --- 压力系统 ---
    cJSON *pressure = cJSON_CreateObject();
    cJSON_AddNumberToObject(pressure, "limitLevel",          g_config.pressureLimitLevel);
    cJSON_AddNumberToObject(pressure, "limitMin",            g_config.pressureLimitMin);
    cJSON_AddNumberToObject(pressure, "limitMax",            g_config.pressureLimitMax);
    cJSON_AddNumberToObject(pressure, "spawnSpeedFactorMin", g_config.spawnSpeedFactorMin);
    cJSON_AddNumberToObject(pressure, "spawnSpeedFactorMax", g_config.spawnSpeedFactorMax);
    cJSON_AddItemToObject(root, "pressure", pressure);

    // --- 坦克类型配置 ---
    cJSON *tanks = cJSON_CreateObject();
    for (int t = 0; t < TANK_TYPE_COUNT; t++) {
        TankTypeConfig *tc = &g_config.tanks[t];
        cJSON *tk = cJSON_CreateObject();

        // 通用
        cJSON_AddNumberToObject(tk, "speed",          tc->speed);
        cJSON_AddNumberToObject(tk, "health",         tc->health);
        cJSON_AddNumberToObject(tk, "attack",         tc->attack);
        cJSON_AddNumberToObject(tk, "cooldown",       tc->cooldown);
        cJSON_AddNumberToObject(tk, "cooldownJitter", tc->cooldownJitter);
        cJSON_AddNumberToObject(tk, "pressure",       tc->pressure);
        cJSON_AddNumberToObject(tk, "maxOnField",     tc->maxOnField);
        cJSON_AddNumberToObject(tk, "spawnScore",     tc->spawnScore);
        cJSON_AddNumberToObject(tk, "spawnInterval",  tc->spawnInterval);

        // 自爆专属
        cJSON_AddNumberToObject(tk, "suicideSpeedArmed",      tc->suicideSpeedArmed);
        cJSON_AddNumberToObject(tk, "suicideTriggerDist",     tc->suicideTriggerDist);
        cJSON_AddNumberToObject(tk, "suicideFuseFrames",      tc->suicideFuseFrames);
        cJSON_AddNumberToObject(tk, "suicideExplosionRadius", tc->suicideExplosionRadius);

        // 减速专属
        cJSON_AddNumberToObject(tk, "slowerZoneRadius",        tc->slowerZoneRadius);
        cJSON_AddNumberToObject(tk, "slowerZoneDuration",      tc->slowerZoneDuration);
        cJSON_AddNumberToObject(tk, "slowerSlowFactor",        tc->slowerSlowFactor);
        cJSON_AddNumberToObject(tk, "slowerBulletDetonateDist",tc->slowerBulletDetonateDist);

        // 屏障专属
        cJSON_AddNumberToObject(tk, "barrierDeployRadius",   tc->barrierDeployRadius);
        cJSON_AddNumberToObject(tk, "barrierDeployCooldown", tc->barrierDeployCooldown);
        cJSON_AddNumberToObject(tk, "barrierHealth",         tc->barrierHealth);
        cJSON_AddNumberToObject(tk, "barrierSize",           tc->barrierSize);
        cJSON_AddNumberToObject(tk, "barrierDuration",       tc->barrierDuration);

        // 护盾专属
        cJSON_AddNumberToObject(tk, "shieldHp",             tc->shieldHp);
        cJSON_AddNumberToObject(tk, "shieldArcAngle",       tc->shieldArcAngle);
        cJSON_AddNumberToObject(tk, "shieldRadius",         tc->shieldRadius);
        cJSON_AddNumberToObject(tk, "shieldUpdateInterval", tc->shieldUpdateInterval);
        cJSON_AddNumberToObject(tk, "shieldRegenFrames",    tc->shieldRegenFrames);

        cJSON_AddItemToObject(tanks, tankTypeNames[t], tk);
    }
    cJSON_AddItemToObject(root, "tanks", tanks);

    // --- 解锁阶段 ---
    cJSON *stagesRoot = cJSON_CreateObject();
    for (int t = 0; t < TANK_TYPE_COUNT; t++) {
        if (t == TANK_TYPE_NORMAL) {
            cJSON *ns = cJSON_CreateObject();
            cJSON_AddBoolToObject(ns, "decayMode", g_config.normalDecayMode);
            cJSON_AddItemToObject(stagesRoot, "normal", ns);
            continue;
        }
        cJSON *arr = cJSON_CreateArray();
        for (int s = 0; s < g_config.unlockStageCount[t]; s++) {
            cJSON *stage = cJSON_CreateObject();
            cJSON_AddNumberToObject(stage, "score",    g_config.unlockStages[t][s].score);
            cJSON_AddNumberToObject(stage, "mode",     g_config.unlockStages[t][s].mode);
            if (g_config.unlockStages[t][s].mode == 1)
                cJSON_AddNumberToObject(stage, "maxCount", g_config.unlockStages[t][s].maxCount);
            cJSON_AddItemToArray(arr, stage);
        }
        cJSON_AddItemToObject(stagesRoot, tankTypeNames[t], arr);
    }
    cJSON_AddItemToObject(root, "unlockStages", stagesRoot);

    /* --- 压力曲线 --- */
    cJSON *pcRoot = cJSON_CreateObject();
    cJSON_AddNumberToObject(pcRoot, "interpMode", g_config.curveInterpMode);
    cJSON *ptsArr = cJSON_CreateArray();
    for (int i = 0; i < g_config.curvePointCount && i < PRESSURE_CURVE_MAX_POINTS; i++) {
        PressureCurvePoint *pt = &g_config.curvePoints[i];
        cJSON *pj = cJSON_CreateObject();
        cJSON_AddNumberToObject(pj, "score", pt->score);
        cJSON_AddNumberToObject(pj, "pressureLimit", pt->pressureLimit);
        cJSON *tcArr = cJSON_CreateArray();
        for (int tt = 0; tt < TANK_TYPE_COUNT; tt++)
            cJSON_AddItemToArray(tcArr, cJSON_CreateNumber(pt->tankCounts[tt]));
        cJSON_AddItemToObject(pj, "tankCounts", tcArr);
        cJSON_AddItemToArray(ptsArr, pj);
    }
    cJSON_AddItemToObject(pcRoot, "points", ptsArr);
    cJSON_AddItemToObject(root, "pressureCurve", pcRoot);

    /* --- P3：掉落物权重表 --- */
    cJSON *lootRoot = cJSON_CreateObject();
    for (int t = 0; t < TANK_TYPE_COUNT; t++) {
        cJSON *arr = cJSON_CreateArray();
        int n = g_config.lootEntryCount[t];
        if (n < 0) n = 0;
        if (n > MAX_LOOT_ENTRIES_PER_TANK) n = MAX_LOOT_ENTRIES_PER_TANK;
        for (int i = 0; i < n; i++) {
            cJSON *ej = cJSON_CreateObject();
            cJSON_AddNumberToObject(ej, "type", g_config.lootTables[t][i].type);
            cJSON_AddNumberToObject(ej, "prob", g_config.lootTables[t][i].prob);
            cJSON_AddItemToArray(arr, ej);
        }
        cJSON_AddItemToObject(lootRoot, tankTypeNames[t], arr);
    }
    cJSON_AddItemToObject(root, "lootTables", lootRoot);

    // --- 输出到文件 ---
    char *jsonStr = cJSON_Print(root);
    cJSON_Delete(root);
    if (!jsonStr) return 0;

    int ok = WriteFile(filepath, jsonStr);
    free(jsonStr);
    return ok;
}
