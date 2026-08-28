#include "game.h"
#include "config.h"
#include "profile.h"
#include "inventory.h"
#include "enemy_behavior.h"
#include <SDL3/SDL.h>

// 坦克与圆形障碍物碰撞使用的等效半径
// 车身 28x22，半宽 14/半高 11，取略小的值让碰撞贴合视觉
#define TANK_CIRCLE_RADIUS 12

// ============================================================================
// 全局游戏上下文定义
// ============================================================================

GameContext g_game;

// ============================================================================
// 游戏状态管理模块实现
// ============================================================================

// 初始化游戏状态
void GameState_Init(void) {
    memset(&g_game, 0, sizeof(GameContext));
    
    // 设置默认状态
    g_game.state = GAME_STATE_MENU;
    g_game.mode = GAME_MODE_ENDLESS;
    g_game.paused = 0;
    g_game.gameOver = 0;
    g_game.score = 0;
    g_game.highScore = 0;
    
    // 初始化解锁状态
    g_game.unlockMessageTimer = 0;
    g_game.showUnlockMessage = 0;
    g_game.eliteUnlocked = 0;
    g_game.scoutUnlocked = 0;
    g_game.suicideUnlocked = 0;
    g_game.slowerUnlocked = 0;
    g_game.barrierUnlocked = 0;
    g_game.newlyUnlockedType = TANK_TYPE_COUNT;
    strcpy(g_game.unlockMessage, "");

    // 初始化关卡系统
    g_game.totalLevels = 0;
    g_game.currentLevelIndex = 0;
    g_game.levelsCompleted = 0;
    g_game.levelsUnlocked = 1;
    
    g_game.gameSpeed = 0.75f;
    g_game.showDebugInfo = 0;
    
    // 初始化每个关卡的解锁状态
    for (int i = 0; i < 20; i++) {
        g_game.levels[i].completed = 0;    // 所有关卡初始未完成
        g_game.levels[i].unlocked = (i == 0) ? 1 : 0;  // 只有第一关默认解锁
    }
    
    // 初始化敌人状态数组
    for (int i = 0; i < MAX_ENEMIES; i++) {
        g_game.scoutDodgeState[i] = 0;
        g_game.scoutDodgeTimer[i] = 0;
        g_game.scoutDodgeCooldown[i] = 0;
    }
}

/* 返回主菜单时把玩家属性重置回 g_config 配置值 */
void ResetPlayerToConfig(void) {
    g_game.player.speed = g_config.playerSpeed;
    g_game.player.maxHealth = g_config.playerHealth;
    g_game.player.health = g_config.playerHealth;
    g_game.player.attackPower = g_config.playerAttack;
    g_game.player.cooldown = 0;
    // 重量系统默认值（空车）。实际值由模式初始化覆盖。
    g_game.player.engineLevel = 0;
    g_game.player.totalWeight = 2.5;
    g_game.player.effectiveSpeed = 6.0;
    // P0 2.2：引擎槽恢复出厂标准引擎（100 kW），禁止空槽
    g_game.equippedEngine = ENGINE_STANDARD;
    UpdatePlayerEnginePower();
}

/* ========================================================================
   引擎功率（kW）：HUD 显示用
   = 主引擎槽 value + 副引擎槽 value 之和（引擎类 ItemConfig.value 已统一为 kW）
   出厂标准引擎常驻主槽 → 默认显示 100 kW；换装/卸装后按实际装备重算。
   ======================================================================== */
void UpdatePlayerEnginePower(void) {
    double p = 0;
    if (g_game.equippedEngine != ITEM_NONE) {
        p += g_itemConfigs[g_game.equippedEngine].value;
    }
    if (g_game.equippedSecondaryEngine != ITEM_NONE) {
        p += g_itemConfigs[g_game.equippedSecondaryEngine].value;
    }
    g_game.player.enginePower = p;
}

/* ========================================================================
   重量系统：玩家有效速度计算
   公式（锁定，不可修改）：
     功率 = 100 + 引擎等级 × 10
     有效速度 = 基础速度 × (1 + (功率 - 100) / 200) - (总重量 - 2.5) × 0.12
     有效速度 = clamp(有效速度, 1.5, 10.0)
   无尽模式优先级高于公式：直接返回 6.0，引擎等级/总重量只读锁定。
   ======================================================================== */
void UpdatePlayerEffectiveSpeed(void) {
    // 每帧刷新引擎功率（HUD 用，装备装卸后立即生效）
    UpdatePlayerEnginePower();

    if (g_game.mode == GAME_MODE_ENDLESS) {
        // 无尽模式：基础值锁定 6.0，但仍叠加装备加成（引擎/重量）
        // engineLevel 不锁定为 0，允许装备槽引擎影响速度
        double base = 6.0;
        double v = base - (g_game.player.totalWeight - 2.5) * 0.12;
        v += GetEngineSpeedBonus();
        if (v < 1.5) v = 1.5;
        if (v > 10.0) v = 10.0;
        g_game.player.effectiveSpeed = v;
        return;
    }
    // 关卡模式：按公式计算
    // base 用 g_game.player.speed（调试面板"玩家速度"滑块的值），而非 g_config.playerSpeed
    // 这样调试面板调整滑块会实时影响 effectiveSpeed 的基础值
    double power = 100.0 + (double)g_game.player.engineLevel * 10.0;
    double base = (double)g_game.player.speed;  // 调试面板"玩家速度"滑块值
    double v = base * (1.0 + (power - 100.0) / 200.0)
             - (g_game.player.totalWeight - 2.5) * 0.12;
    // P2：引擎装备速度加成
    v += GetEngineSpeedBonus();
    if (v < 1.5) v = 1.5;
    if (v > 10.0) v = 10.0;
    g_game.player.effectiveSpeed = v;
}

// 重置游戏状态并初始化游戏
void GameState_Reset(void) {
    int oldHighScore = g_game.highScore;
    int oldTotalLevels = g_game.totalLevels;
    int oldCurrentLevelIndex = g_game.currentLevelIndex;
    int oldLevelsCompleted = g_game.levelsCompleted;
    int oldLevelsUnlocked = g_game.levelsUnlocked;
    int oldShowDebugInfo = g_game.showDebugInfo;

    GameContext oldGame = g_game;

    // 销毁所有敌人的 C++ 行为组件（memset 会清零 behavior 指针导致泄漏）
    EnemyBehavior_DestroyAll();

    memset(&g_game, 0, sizeof(GameContext));

    g_game.highScore = oldHighScore;
    g_game.totalLevels = oldTotalLevels;
    g_game.currentLevelIndex = oldCurrentLevelIndex;
    g_game.levelsCompleted = oldLevelsCompleted;
    g_game.levelsUnlocked = oldLevelsUnlocked;
    g_game.showDebugInfo = oldShowDebugInfo;
    g_game.gameSpeed = oldGame.gameSpeed;
    g_game.state = GAME_STATE_MENU;
    g_game.mode = GAME_MODE_ENDLESS;
    g_game.paused = 0;
    g_game.gameOver = 0;
    g_game.score = 0;
    g_game.unlockMessageTimer = 0;
    g_game.showUnlockMessage = 0;
    g_game.eliteUnlocked = 0;
    g_game.scoutUnlocked = 0;
    g_game.suicideUnlocked = 0;
    g_game.slowerUnlocked = 0;
    g_game.barrierUnlocked = 0;
    g_game.newlyUnlockedType = TANK_TYPE_COUNT;
    strcpy(g_game.unlockMessage, "");

    for (int i = 0; i < oldTotalLevels && i < 20; i++) {
        g_game.levels[i] = oldGame.levels[i];
    }

    g_game.player.x = WIDTH / 2;
    g_game.player.y = HEIGHT - 100;
    g_game.player.angle = -90 * PI / 180;
    g_game.player.turretAngle = -90 * PI / 180;
    g_game.player.speed = g_config.playerSpeed;
    g_game.player.maxHealth = g_config.playerHealth;
    g_game.player.health = g_config.playerHealth;
    g_game.player.cooldown = 0;
    // 重量系统默认值（空车），模式初始化会覆盖
    g_game.player.engineLevel = 0;
    g_game.player.totalWeight = 2.5;
    g_game.player.effectiveSpeed = 6.0;
    g_game.player.tankType = TANK_TYPE_NORMAL;
    g_game.player.attackPower = g_config.playerAttack;
    
    // 重置敌人
    g_game.enemyCount = 0;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        g_game.enemies[i].health = 0;
    }
    
    // 重置子弹
    for (int i = 0; i < MAX_BULLETS; i++) {
        g_game.bullets[i].active = 0;
    }
    
    // 重置生成计时
    g_game.normalSpawnTimer = 0;
    g_game.eliteSpawnTimer = 0;
    g_game.scoutSpawnTimer = 0;

    // P2：装备槽初始化（引擎槽出厂默认标准引擎；其余清零）
    g_game.equippedEngine = ENGINE_STANDARD;
    g_game.equippedWeapon = ITEM_NONE;
    g_game.equippedTactical = ITEM_NONE;
    // P3：副装备槽初始化 + 从 profile 同步解锁状态
    g_game.equippedSecondaryEngine = ITEM_NONE;
    g_game.equippedSecondaryWeapon = ITEM_NONE;
    g_game.equippedSecondaryTactical = ITEM_NONE;
    for (int i = 0; i < 3; i++) {
        g_game.subBarUnlocked[i] = g_profile.subBarUnlocked[i] ? 1 : 0;
    }
    // P2：战术装备运行时状态
    g_game.playerBarrierCooldown = 0;
    g_game.playerBarrierCount = 0;
    g_game.playerHasShield = 0;
    g_game.tacticalCharges = 0;
    g_game.savedTacticalCharges = 0;
    g_game.player.hasShield = 0;
    g_game.player.shieldHp = 0;
    g_game.player.shieldAngle = 0;
    g_game.player.shieldRegenTimer = 0;

    // P0 2.1：引擎功率按当前装备重算（默认标准引擎 100 kW）
    UpdatePlayerEnginePower();
}

// 获取游戏状态名称
const char* GameState_GetStateName(GameState state) {
    switch (state) {
        case GAME_STATE_MENU: return "主菜单";
        case GAME_STATE_PLAYING: return "游戏中";
        case GAME_STATE_PAUSED: return "已暂停";
        case GAME_STATE_OVER: return "游戏结束";
        case GAME_STATE_LEVEL_SELECT: return "关卡选择";
        case GAME_STATE_LEVEL_COMPLETE: return "关卡完成";
        case GAME_STATE_MENU_3D: return "3D 展示";
        default: return "未知状态";
    }
}

// 获取游戏模式名称
const char* GameState_GetModeName(GameMode mode) {
    switch (mode) {
        case GAME_MODE_ENDLESS: return "无尽模式";
        case GAME_MODE_LEVEL: return "关卡模式";
        default: return "未知模式";
    }
}

// ============================================================================
// 游戏初始化函数
// ============================================================================

// 初始化游戏
void InitGame() {
    // 使用新的状态容器
    GameState_Reset();
    
    // 初始化障碍物
    InitPermanentObstacles();
    InitDestroyableObstacles();
    InitBarriers();
    InitTacticalEquipment();
    
    // 初始化前2辆普通坦克
    for (int i = 0; i < 2; i++) {
        SpawnNormalTank();
    }
}

// 无尽模式初始化
void InitEndlessGame() {
    SDL_Log("InitEndlessGame: start");
    GameState_Reset();
    SDL_Log("InitEndlessGame: state reset done");

    g_game.mode = GAME_MODE_ENDLESS;
    g_game.state = GAME_STATE_PLAYING;
    g_game.equippedEngine=ENGINE_STANDARD;
    // 无尽模式：基础空车状态，装备槽引擎/装备可影响 totalWeight 和 effectiveSpeed
    // UpdatePlayerEffectiveSpeed 每帧计算（基础 6.0 + 装备加成 - 重量惩罚）
    g_game.player.engineLevel = 0;
    g_game.player.totalWeight = 2.5;
    g_game.player.effectiveSpeed = 6.0;

    // 无尽模式：合金锭继承全局余额（拾取时即时累加到 inventory.json）
    // g_game.currency 既是 HUD 显示值，也与 g_inventory.currency 同步
    g_game.currency = g_inventory.currency;

    SDL_Log("InitEndlessGame: spawning obstacles");
    InitPermanentObstacles();
    InitDestroyableObstacles();
    InitBarriers();
    InitTacticalEquipment();
    SDL_Log("InitEndlessGame: obstacles done");

    SDL_Log("InitEndlessGame: spawning tanks");
    for (int i = 0; i < 2; i++) {
        SpawnNormalTank();
    }
    /* 立即构建导航网格，避免 A* 可视化延迟出现 */
    EnsureNavGridBuilt();
    SDL_Log("InitEndlessGame: done, enemies=%d", g_game.enemyCount);
}

// 关卡模式初始化
void InitLevelGame(int levelIndex) {
    SDL_Log("InitLevelGame: start level=%d", levelIndex);
    if (levelIndex >= 0 && levelIndex < g_game.totalLevels) {
        g_game.currentLevelIndex = levelIndex;
        
        // 初始化游戏
        GameState_Reset();
        
        g_game.mode = GAME_MODE_LEVEL;
        g_game.state = GAME_STATE_PLAYING;
        g_game.equippedEngine=ENGINE_STANDARD;
        g_game.currentLevel = g_game.levels[levelIndex];
        
        // 初始化障碍物
        InitPermanentObstacles();
        InitDestroyableObstacles();
        InitTacticalEquipment();
        
        // 设置玩家
        g_game.player.x = WIDTH / 2;
        g_game.player.y = HEIGHT - 200;
        g_game.player.angle = -90 * PI / 180;
        g_game.player.turretAngle = -90 * PI / 180;
        g_game.player.speed = g_config.playerSpeed;
        g_game.player.maxHealth = g_config.playerHealth;
        g_game.player.health = g_config.playerHealth;
        g_game.player.cooldown = 0;
        g_game.player.tankType = TANK_TYPE_NORMAL;
        g_game.player.attackPower = g_config.playerAttack;
        // 关卡模式：从 profile.json 继承养成数据（引擎等级/总重量）
        // effectiveSpeed 由 UpdatePlayerEffectiveSpeed 首帧计算填入
        g_game.player.engineLevel = g_profile.engineLevel;
        g_game.player.totalWeight = g_profile.totalWeight;
        g_game.player.effectiveSpeed = 6.0; // 占位，首帧 UpdateGameLogic 会重算

        // 关卡模式：合金锭直接继承存档值（实时同步存档）
        g_game.currency = g_inventory.currency;
        
        // 初始化波次系统
        SetupWavesForLevel(&g_game.levels[levelIndex]);
        
        printf("关卡 %d [%s] 开始运行\n",
               g_game.levels[levelIndex].levelNumber,
               g_game.levels[levelIndex].name);

        /* 立即构建导航网格 */
        EnsureNavGridBuilt();
    }
}

// 处理命令行参数，控制启动模式与状态（launcher 调用）
void GameState_ApplyCommandLineArgs(int argc, char* argv[]) {
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--endless") == 0 || strcmp(argv[i], "endless") == 0) {
            InitEndlessGame();
        } else if (strcmp(argv[i], "--level") == 0 || strcmp(argv[i], "level") == 0) {
            if (g_game.totalLevels == 0) InitLevels();
            g_game.mode = GAME_MODE_LEVEL;
            g_game.state = GAME_STATE_LEVEL_SELECT;
        } else if (strcmp(argv[i], "--dev") == 0 || strcmp(argv[i], "dev") == 0) {
            g_game.state = GAME_STATE_DEV_OPTIONS;
        }
    }
}

// ============================================================================
// 关卡管理系统
// ============================================================================

// 初始化关卡系统
void InitLevels() {
    g_game.totalLevels = 0;

    AddLevel(1, "Suicide Test", 0, 0, 0, 1, 100, WIN_CONDITION_KILL_ALL, 100, "Test suicide tank");
    AddLevel(2, "Scout Arena", 0, 0, 2, 0, 100, WIN_CONDITION_SCORE, 300, "A scout tank test");
    AddLevel(3, "Mixed Assault", 1, 1, 1, 0, 100, WIN_CONDITION_SCORE, 500, "Mixed enemy test");

    for (int i = 0; i < g_game.totalLevels; i++) {
        g_game.levels[i].unlocked = 1;
    }
    g_game.levelsUnlocked = g_game.totalLevels;
}

// 添加关卡的接口函数
void AddLevel(int levelNum, const char* name, int normal, int elite, int scout, int suicide,
              int interval, WinCondition winCondition, int targetScore, const char* desc) {
    if (g_game.totalLevels < 20) {
        g_game.levels[g_game.totalLevels].levelNumber = levelNum;
        strcpy(g_game.levels[g_game.totalLevels].name, name);
        g_game.levels[g_game.totalLevels].normalTanks = normal;
        g_game.levels[g_game.totalLevels].eliteTanks = elite;
        g_game.levels[g_game.totalLevels].scoutTanks = scout;
        g_game.levels[g_game.totalLevels].suicideTanks = suicide;
        g_game.levels[g_game.totalLevels].spawnInterval = interval;
        g_game.levels[g_game.totalLevels].winCondition = winCondition;
        g_game.levels[g_game.totalLevels].targetScore = targetScore;
        g_game.levels[g_game.totalLevels].hasBoss = 0;
        g_game.levels[g_game.totalLevels].bossType = 0;
        strcpy(g_game.levels[g_game.totalLevels].description, desc);
        g_game.totalLevels++;
    }
}

// 开始指定关卡
void StartLevel(int levelIndex) {
    if (levelIndex >= 0 && levelIndex < g_game.totalLevels) {
        g_game.currentLevelIndex = levelIndex;
        g_game.currentLevel = g_game.levels[levelIndex];
        InitGame();
        g_game.state = GAME_STATE_PLAYING;
    }
}

// ============================================================================
// 胜利条件系统
// ============================================================================

// 无尽模式胜利条件
void CheckEndlessWinCondition() {
    if (g_game.player.health <= 0) {
        g_game.state = GAME_STATE_OVER;

        // 无尽模式结算：合金锭已在拾取时即时入账，此处仅清零局内计数器
        if (g_game.currency > 0) {
            g_game.currency = 0;
        }

        // 更新最高分
        if (g_game.score > g_game.highScore) {
            g_game.highScore = g_game.score;
        }
    }
}

// 关卡模式胜利条件
// 关卡模式胜利条件（修改版本）
// 修改版本
void CheckLevelWinCondition() {
    // 玩家死亡则游戏结束
    if (g_game.player.health <= 0) {
        g_game.state = GAME_STATE_OVER;
        // 关卡模式死亡：合金锭已在拾取时即时入账，此处仅清零局内计数器
        if (g_game.currency > 0) {
            g_game.currency = 0;
        }
        return;
    }

    // 只在游戏进行中才检测
    if (g_game.state != GAME_STATE_PLAYING) return;

    // 获取当前关卡的数据
    Level* level = &g_game.levels[g_game.currentLevelIndex];
    
    // 需要在游戏运行一段时间才开始判断
    // 设定最小游戏时间（防止误触发）
    static int minPlayTime = 0;
    if (minPlayTime < 60) {  // 至少1秒才检测胜利
        minPlayTime++;
        return;
    }

    // 统计存活敌人（在 switch 外部计算）
    int aliveEnemies = 0;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        if (g_game.enemies[i].health > 0) {
            aliveEnemies++;
        }
    }

    int levelComplete = 0;
    
    switch (level->winCondition) {
        case WIN_CONDITION_SCORE: // 积分胜利
            if (g_game.score >= level->targetScore && level->targetScore > 0) {
                // 确保至少获得一个积分
                if (g_game.score > 0) {
                    levelComplete = 1;
                }
            }
            break;

        case WIN_CONDITION_KILL_ALL: // 击杀所有敌人
            // 击杀所有敌人，并且生成过敌人
            if (aliveEnemies == 0 && g_game.enemyCount > 0) {
                levelComplete = 1;
            }
            break;

        case WIN_CONDITION_DEFEAT_BOSS: // 击败 Boss
            // 后续需要 BOSS 特定的检测逻辑
            if (g_game.score >= level->targetScore && level->targetScore > 0) {
                levelComplete = 1;
            }
            break;
    }
    
    // 只在满足条件时才标记完成
    if (levelComplete) {
        minPlayTime = 0;  // 重置计时器
        g_game.state = GAME_STATE_LEVEL_COMPLETE;

        // 关卡模式胜利：合金锭已在拾取时即时入账，此处仅清零局内计数器
        if (g_game.currency > 0) {
            g_game.currency = 0;
        }

        // 标记当前关卡为已完成
        if (!g_game.levels[g_game.currentLevelIndex].completed) {
            g_game.levels[g_game.currentLevelIndex].completed = 1;
            g_game.levelsCompleted++;
            
            // 解锁下一关
            int nextLevel = g_game.currentLevelIndex + 1;
            if (nextLevel < g_game.totalLevels && !g_game.levels[nextLevel].unlocked) {
                g_game.levels[nextLevel].unlocked = 1;
                g_game.levelsUnlocked++;
            }
        }
    }
}

// ============================================================================
// 坦克配置表（数据驱动，新增类型只需在此表加一行）
// ============================================================================

/* 注意：此表在 LoadConfig 之后通过 ApplyConfigToTankConfigs 从 g_config 同步填充。
   保留非 const 便于运行时热更新。 */
TankConfig g_tankConfigs[TANK_TYPE_COUNT] = {0};

/* 从 g_config 同步值到 g_tankConfigs（每次 LoadConfig 调用一次） */
void ApplyConfigToTankConfigs(void) {
    for (int t = 0; t < TANK_TYPE_COUNT; t++) {
        g_tankConfigs[t].pressure      = g_config.tanks[t].pressure;
        g_tankConfigs[t].maxOnField    = g_config.tanks[t].maxOnField;
        g_tankConfigs[t].spawnScore    = g_config.tanks[t].spawnScore;
        g_tankConfigs[t].spawnInterval = g_config.tanks[t].spawnInterval;
    }
}

const TankConfig* GetTankConfig(TankType type) {
    if (type < 0 || type >= TANK_TYPE_COUNT) return NULL;
    return &g_tankConfigs[type];
}

// ============================================================================
// 压力值系统
// ============================================================================

double GetTankPressure(TankType type) {
    const TankConfig* c = GetTankConfig(type);
    if (!c) return 1.0;
    // 屏障坦克在场时，自爆坦克压力值降为 1.5（让位给控场单位）
    if (type == TANK_TYPE_SUICIDE && CountTankType(TANK_TYPE_BARRIER) > 0) {
        return 1.5;
    }
    return (double)c->pressure;
}

double GetCurrentPressure(void) {
    double total = 0.0;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        if (g_game.enemies[i].health > 0) {
            total += GetTankPressure(g_game.enemies[i].tankType);
        }
    }
    return total;
}

double CountTypePressure(TankType type) {
    double total = 0.0;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        if (g_game.enemies[i].health > 0 && g_game.enemies[i].tankType == type) {
            total += GetTankPressure(type);
        }
    }
    return total;
}

// 单类型压力上限（无尽模式）：曲线配额 × pressure
//   曲线配额 = -1（不限制）→ 返回总压力上限（只受总压力约束）
//   曲线配额 ≥ 0 → 返回 配额 × pressure
static double GetTypeDynamicCap(TankType type) {
    const TankConfig* c = GetTankConfig(type);
    if (!c) return 0.0;

    int score = g_game.score;
    if (score < c->spawnScore) return 0.0;

    double pr = GetTankPressure(type);

    /* 无尽模式：曲线配额为唯一数量上限 */
    int curveCap = GetCurveTankCountCapForScore(score, type);
    if (curveCap < 0) {
        /* 不限制：单类型压力上限 = 总压力上限（只受总压力约束） */
        return (double)GetPressureLimit();
    }
    return curveCap * pr;
}

double GetTypePressureCap(TankType type) {
    // 关卡模式：直接用 maxOnField × pressure
    if (g_game.mode != GAME_MODE_ENDLESS) {
        const TankConfig* c = GetTankConfig(type);
        return c ? c->maxOnField * GetTankPressure(type) : 0.0;
    }
    return GetTypeDynamicCap(type);
}

// 压力曲线查询：返回某 score 对应的总压力上限
//   curvePointCount < 2 → 回退到原硬编码 if-else（保证迁移期行为不变）
//   阶梯模式（默认）：取左侧点的 pressureLimit
//   线性模式：相邻点线性插值，向下取整
int GetPressureLimitForScore(int score) {
    int n = g_config.curvePointCount;

    // 曲线无效：回退到原硬编码默认值（与迁移前完全一致）
    if (n < 2) {
        if      (score < 500)   return 5;
        else if (score < 1000)  return 6;
        else if (score < 1500)  return 7;
        else if (score < 2000)  return 8;
        else if (score < 2500)  return 9;
        else if (score < 3000)  return 10;
        else if (score < 3500)  return 11;
        else if (score < 5000)  return 12;
        else if (score < 7000)  return 13;
        else                    return 14 + (score - 7000) / 1500;
    }

    PressureCurvePoint *pts = g_config.curvePoints;

    // 边界：低于第一点用第一点的值（防止曲线从 0 之前开始时无定义）
    if (score < pts[0].score) return pts[0].pressureLimit;
    // 边界：≥ 最后一点用最后一点的值
    if (score >= pts[n-1].score) return pts[n-1].pressureLimit;

    // 找到右侧点 i（score 落在 [pts[i-1].score, pts[i].score) 区间内）
    for (int i = 1; i < n; i++) {
        if (score < pts[i].score) {
            // 阶梯模式：返回左侧点的值（与硬编码 if-else 行为一致）
            if (g_config.curveInterpMode == 0) {
                return pts[i-1].pressureLimit;
            }
            // 线性模式：在 pts[i-1] 和 pts[i] 之间线性插值
            int s0 = pts[i-1].score, s1 = pts[i].score;
            int p0 = pts[i-1].pressureLimit, p1 = pts[i].pressureLimit;
            int delta = s1 - s0;
            if (delta <= 0) return p0;  // 防御性：两点同分
            int interp = p0 + (int)((double)(p1 - p0) * (double)(score - s0) / (double)delta);
            return interp;
        }
    }
    return pts[n-1].pressureLimit;  // 理论不可达，保险
}

// 压力曲线查询：返回某类型在指定 score 下的场上软上限（count 单位）
//   返回 -1 = 不限制（沿用现有 maxOnField + 解锁系统）
//   tankCounts 始终按阶梯取左侧点（离散值不参与线性插值）
int GetCurveTankCountCapForScore(int score, TankType type) {
    if (type < 0 || type >= TANK_TYPE_COUNT) return -1;
    int n = g_config.curvePointCount;
    if (n < 2) return -1;

    PressureCurvePoint *pts = g_config.curvePoints;
    int idx = 0;  // 默认取第一点

    if (score < pts[0].score) {
        idx = 0;
    } else if (score >= pts[n-1].score) {
        idx = n - 1;
    } else {
        for (int i = 1; i < n; i++) {
            if (score < pts[i].score) {
                idx = i - 1;  // 阶梯取左侧
                break;
            }
        }
    }
    return pts[idx].tankCounts[type];
}

int GetPressureLimit(void) {
    if (g_game.mode != GAME_MODE_ENDLESS) return g_config.pressureLimitLevel;

    int limit = GetPressureLimitForScore(g_game.score);
    if (limit < g_config.pressureLimitMin) limit = g_config.pressureLimitMin;
    return limit;
}

double GetSpawnSpeedFactor(void) {
    if (g_game.mode != GAME_MODE_ENDLESS) return 1.0;

    int score = g_game.score;
    if (score < 1000) {
        return 0.5 + 0.2 * (score / 1000.0);
    } else if (score < 3000) {
        return 0.7 + 0.15 * ((score - 1000) / 2000.0);
    } else if (score < 10000) {
        // 3000分 1.0 → 10000分 1.5，缓慢增长
        return 1.0 + 0.5 * ((score - 3000) / 7000.0);
    }
    return g_config.spawnSpeedFactorMax;
}

int GetSpawnInterval(TankType type) {
    const TankConfig* c = GetTankConfig(type);
    int base = c ? c->spawnInterval : 200;

    double factor = GetSpawnSpeedFactor();
    int result = (int)(base * factor);
    if (result < 20) result = 20;
    return result;
}

int CanSpawnTank(TankType type) {
    if (g_game.enemyCount >= MAX_ENEMIES) return 0;

    const TankConfig* c = GetTankConfig(type);
    if (!c) return 0;

    /* 无尽模式：曲线配额为唯一数量上限
       -1 = 不限制（只受总压力和 MAX_ENEMIES 约束）
        0 = 该类型在此分数段不生成
       ≥1 = 场上数量上限 */
    if (g_game.mode == GAME_MODE_ENDLESS) {
        int curveCap = GetCurveTankCountCapForScore(g_game.score, type);
        if (curveCap >= 0 && CountTankType(type) >= curveCap) return 0;
    } else {
        /* 关卡模式：沿用 maxOnField */
        if (CountTankType(type) >= c->maxOnField) return 0;
    }

    double newPressure = GetCurrentPressure() + GetTankPressure(type);
    if (newPressure > GetPressureLimit()) return 0;

    if (CountTypePressure(type) >= GetTypePressureCap(type)) return 0;

    return 1;
}

// ============================================================================
// 爆炸系统
// ============================================================================

// 发射子弹
void FireBullet(Tank* tank, int isPlayer) {
    for (int i = 0; i < MAX_BULLETS; i++) {
        if (!g_game.bullets[i].active) {
            g_game.bullets[i].x = tank->x;
            g_game.bullets[i].y = tank->y;
            g_game.bullets[i].angle = tank->turretAngle;
            g_game.bullets[i].isPlayer = isPlayer;
            g_game.bullets[i].bulletType = tank->tankType;
            g_game.bullets[i].shooterIndex = -1;  // 默认值
            g_game.bullets[i].isSlow = 0;  // 默认非减速弹（敌方减速区域弹）
            g_game.bullets[i].hasTarget = 0;  // 默认无锁定目标
            // P1：我方特殊弹药属性默认清零
            g_game.bullets[i].isAmmoExplosive = 0;
            g_game.bullets[i].isAmmoSlow = 0;
            g_game.bullets[i].isAmmoPierce = 0;
            g_game.bullets[i].pierceRemaining = 0;

            if (isPlayer) {
                g_game.bullets[i].speed = g_config.bulletSpeedPlayer;

                // P1：根据装备槽的特殊弹药设置子弹属性；发射 1 发后自动卸装（下一发回到普通弹）
                ItemType ammo = g_game.equippedAmmo;
                if (ammo != ITEM_NONE) {
                    ItemConfig* cfg = &g_itemConfigs[ammo];
                    if (cfg->cls == ITEM_CLASS_AMMO) {
                        if (ammo == AMMO_EXPLOSIVE)      g_game.bullets[i].isAmmoExplosive = 1;
                        else if (ammo == AMMO_SLOW)      g_game.bullets[i].isAmmoSlow = 1;
                        else if (ammo == AMMO_PIERCE)  { g_game.bullets[i].isAmmoPierce = 1; g_game.bullets[i].pierceRemaining = AMMO_MAX_PIERCE; }
                    }
                    // 装备槽弹药只打 1 发；打完后卸装（回到普通弹）
                    // 弹药已消耗（飞出）→ 扣除其重量
                    g_game.player.totalWeight -= cfg->weight;
                    if (g_game.player.totalWeight < 0) g_game.player.totalWeight = 0;
                    g_game.equippedAmmo = ITEM_NONE;
                }
            } else {
                switch (tank->tankType) {
                    case TANK_TYPE_NORMAL:
                        g_game.bullets[i].speed = g_config.bulletSpeedNormal;
                        break;
                    case TANK_TYPE_ELITE:
                        g_game.bullets[i].speed = g_config.bulletSpeedElite;
                        break;
                    case TANK_TYPE_SCOUT:
                        g_game.bullets[i].speed = g_config.bulletSpeedScout;
                        break;
                    case TANK_TYPE_SLOWER:
                        g_game.bullets[i].speed = g_config.bulletSpeedSlower;
                        g_game.bullets[i].isSlow = 1;  // 减速弹（敌方减速区域弹，与我方 isAmmoSlow 区分）
                        // 索敌：锁定玩家当前位置作为引爆点
                        g_game.bullets[i].targetX = g_game.player.x;
                        g_game.bullets[i].targetY = g_game.player.y;
                        g_game.bullets[i].hasTarget = 1;
                        break;
                    case TANK_TYPE_SHIELD:
                        g_game.bullets[i].speed = g_config.bulletSpeedNormal;
                        break;
                    default:
                        g_game.bullets[i].speed = g_config.bulletSpeedDefault;
                        break;
                }

                // 记录敌人发射者的索引
                for (int j = 0; j < MAX_ENEMIES; j++) {
                    if (&g_game.enemies[j] == tank) {
                        g_game.bullets[i].shooterIndex = j;
                        break;
                    }
                }
            }

            g_game.bullets[i].active = 1;
            break;
        }
    }
}

// 更新子弹位置
void UpdateBullets() {
    for (int i = 0; i < MAX_BULLETS; i++) {
        if (g_game.bullets[i].active) {
            g_game.bullets[i].x += g_game.bullets[i].speed * cos(g_game.bullets[i].angle);
            g_game.bullets[i].y += g_game.bullets[i].speed * sin(g_game.bullets[i].angle);

            // 减速弹索敌引爆：到达锁定目标位置附近即爆炸生成减速区域
            if (g_game.bullets[i].isSlow && g_game.bullets[i].hasTarget) {
                double dx = g_game.bullets[i].x - g_game.bullets[i].targetX;
                double dy = g_game.bullets[i].y - g_game.bullets[i].targetY;
                if (dx * dx + dy * dy < g_config.tanks[TANK_TYPE_SLOWER].slowerBulletDetonateDist * g_config.tanks[TANK_TYPE_SLOWER].slowerBulletDetonateDist) {
                    CreateSlowZone(g_game.bullets[i].targetX, g_game.bullets[i].targetY);
                    g_game.bullets[i].active = 0;
                    continue;
                }
            }

            if (g_game.bullets[i].x < 0 || g_game.bullets[i].x > WIDTH ||
                    g_game.bullets[i].y < 0 || g_game.bullets[i].y > HEIGHT) {
                g_game.bullets[i].active = 0;
            }
        }
    }
}

// 更新解锁信息计时
void UpdateUnlockMessage() {
    if (g_game.unlockMessageTimer > 0) {
        g_game.unlockMessageTimer--;
        if (g_game.unlockMessageTimer <= 0) {
            g_game.showUnlockMessage = 0;
        }
    }
}

// ============================================================================
// 碰撞检测系统
// ============================================================================

// 爆炸范围伤害
// isPlayer=1 表示是玩家放的爆炸（打敌人），isPlayer=0 表示敌人放的（打玩家）
void ApplyExplosionDamage(double x, double y, double radius, int damage, int isPlayer) {
    if (isPlayer) {
        // 玩家爆炸伤害敌人（爆炸弹等玩家AOE）
        // 只扣血，不做死亡处理（分数/掉落/销毁/enemyCount等统一交给 CheckCollisions 后的「血量<=0 处理循环」，
        // 避免与普通击杀的分数/掉落/护盾/屏障逻辑不一致。
        for (int i = 0; i < MAX_ENEMIES; i++) {
            if (g_game.enemies[i].health <= 0) continue;
            double dx = g_game.enemies[i].x - x;
            double dy = g_game.enemies[i].y - y;
            double dist = sqrt(dx*dx + dy*dy);
            if (dist < radius) {
                double falloff = 1.0 - dist / radius;
                int actualDamage = (int)(damage * (0.5 + 0.5 * falloff));
                g_game.enemies[i].health -= actualDamage;
            }
        }
    } else {
        // 敌人爆炸伤害玩家
        double dx = g_game.player.x - x;
        double dy = g_game.player.y - y;
        double dist = sqrt(dx*dx + dy*dy);
        if (dist < radius) {
            double falloff = 1.0 - dist / radius;
            int actualDamage = (int)(damage * (0.5 + 0.5 * falloff));
            g_game.player.health -= actualDamage;
        }

        // 也伤害其他敌人（友军伤害）—— 保持自杀坦克原处理逻辑
        for (int i = 0; i < MAX_ENEMIES; i++) {
            if (g_game.enemies[i].health <= 0) continue;
            double dx2 = g_game.enemies[i].x - x;
            double dy2 = g_game.enemies[i].y - y;
            double dist2 = sqrt(dx2*dx2 + dy2*dy2);
            if (dist2 < radius && dist2 > 1) {
                double falloff = 1.0 - dist2 / radius;
                int actualDamage = (int)(damage * 0.5 * falloff);
                g_game.enemies[i].health -= actualDamage;
                if (g_game.enemies[i].health <= 0) {
                    EnemyBehavior_Destroy(g_game.enemies[i].behavior);
                    g_game.enemies[i].behavior = NULL;
                    g_game.enemyCount--;
                    if (g_game.enemies[i].tankType == TANK_TYPE_ELITE) {
                        g_game.score += 20;
                    } else if (g_game.enemies[i].tankType == TANK_TYPE_SCOUT) {
                        g_game.score += 15;
                    } else {
                        g_game.score += 10;
                    }
                }
            }
        }
    }
}

// ============================================================================
// P1：弹药爆炸池（爆炸弹 AOE 动画 + 伤害统一入口）
// ============================================================================
void TriggerAmmoExplosion(double x, double y, double radius, int damage) {
    // 1. 立刻造成伤害（玩家爆炸 → 打敌人，带距离衰减）
    ApplyExplosionDamage(x, y, radius, damage, /*isPlayer=*/1);

    // 2. 启动视觉爆炸（在弹药爆炸池中找空槽）
    for (int i = 0; i < MAX_AMMO_EXPLOSIONS; i++) {
        if (g_game.ammoExplosions[i].timer <= 0) {
            g_game.ammoExplosions[i].x = x;
            g_game.ammoExplosions[i].y = y;
            g_game.ammoExplosions[i].radius = radius;
            g_game.ammoExplosions[i].attackPower = damage;
            g_game.ammoExplosions[i].timer = 30;   // 与自爆爆炸动画帧总数一致
            break;
        }
    }
}

// 每帧推进爆炸动画计时器（自减；到 0 自动回收槽）
void UpdateAmmoExplosions(void) {
    for (int i = 0; i < MAX_AMMO_EXPLOSIONS; i++) {
        if (g_game.ammoExplosions[i].timer > 0) {
            g_game.ammoExplosions[i].timer--;
        }
    }
}

// ============================================================================
// 减速区域系统
// ============================================================================

// 更新减速区域计时
void UpdateSlowZones(void) {
    for (int i = 0; i < MAX_SLOW_ZONES; i++) {
        if (g_game.slowZones[i].active) {
            g_game.slowZones[i].timer--;
            if (g_game.slowZones[i].timer <= 0) {
                g_game.slowZones[i].active = 0;
            }
        }
    }
}

// 在指定位置创建减速区域
void CreateSlowZone(double x, double y) {
    for (int i = 0; i < MAX_SLOW_ZONES; i++) {
        if (!g_game.slowZones[i].active) {
            g_game.slowZones[i].x = x;
            g_game.slowZones[i].y = y;
            g_game.slowZones[i].radius = g_config.tanks[TANK_TYPE_SLOWER].slowerZoneRadius;
            g_game.slowZones[i].timer = g_config.tanks[TANK_TYPE_SLOWER].slowerZoneDuration;
            g_game.slowZones[i].active = 1;
            return;
        }
    }
}

// 判断点是否在任意活跃减速区域内
int IsInSlowZone(double x, double y) {
    for (int i = 0; i < MAX_SLOW_ZONES; i++) {
        if (g_game.slowZones[i].active) {
            double dx = x - g_game.slowZones[i].x;
            double dy = y - g_game.slowZones[i].y;
            double dist2 = dx * dx + dy * dy;
            double r = g_game.slowZones[i].radius;
            if (dist2 < r * r) return 1;
        }
    }
    return 0;
}

// 玩家在减速区域内时的速度系数（不在则返回1.0）
// 仅对玩家生效，敌人免疫减速区域
double GetPlayerSpeedInSlowZone(void) {
    if (IsInSlowZone(g_game.player.x, g_game.player.y)) {
        return g_config.tanks[TANK_TYPE_SLOWER].slowerSlowFactor;
    }
    return 1.0;
}

// ============================================================================
// 屏障系统
// ============================================================================

void InitBarriers(void) {
    for (int i = 0; i < MAX_BARRIERS; i++) {
        g_game.barriers[i].active = 0;
    }
    for (int i = 0; i < MAX_ENEMIES; i++) {
        g_game.barrierDeployCooldown[i] = 0;
    }
    g_game.barrierSpawnCooldown = g_config.tanks[TANK_TYPE_BARRIER].spawnInterval;
}

void UpdateBarriers(void) {
    for (int i = 0; i < MAX_BARRIERS; i++) {
        if (g_game.barriers[i].active) {
            g_game.barriers[i].timer--;
            if (g_game.barriers[i].timer <= 0) {
                g_game.barriers[i].active = 0;
            }
        }
    }
}

int CountActiveBarriersOfOwner(int ownerIndex) {
    int count = 0;
    for (int i = 0; i < MAX_BARRIERS; i++) {
        if (g_game.barriers[i].active && g_game.barriers[i].ownerIndex == ownerIndex) {
            count++;
        }
    }
    return count;
}

int CountAllActiveBarriers(void) {
    int count = 0;
    for (int i = 0; i < MAX_BARRIERS; i++) {
        if (g_game.barriers[i].active) count++;
    }
    return count;
}

static int FindOldestBarrierOfOwner(int ownerIndex) {
    int oldestIdx = -1;
    int minTimer = INT_MAX;
    for (int i = 0; i < MAX_BARRIERS; i++) {
        if (g_game.barriers[i].active && g_game.barriers[i].ownerIndex == ownerIndex) {
            if (g_game.barriers[i].timer < minTimer) {
                minTimer = g_game.barriers[i].timer;
                oldestIdx = i;
            }
        }
    }
    return oldestIdx;
}

void DeployBarrier(int ownerIndex) {
    if (ownerIndex < 0 || ownerIndex >= MAX_ENEMIES) return;
    if (g_game.enemies[ownerIndex].health <= 0) return;
    if (g_game.enemies[ownerIndex].tankType != TANK_TYPE_BARRIER) return;

    int count = CountActiveBarriersOfOwner(ownerIndex);
    int slotIdx = -1;

    if (count >= MAX_BARRIERS_PER_TANK) {
        slotIdx = FindOldestBarrierOfOwner(ownerIndex);
    } else {
        for (int i = 0; i < MAX_BARRIERS; i++) {
            if (!g_game.barriers[i].active) {
                slotIdx = i;
                break;
            }
        }
    }

    if (slotIdx < 0) return;

    double px = g_game.player.x;
    double py = g_game.player.y;
    double angle = g_game.player.angle;
    double bx = px + cos(angle) * g_config.tanks[TANK_TYPE_BARRIER].barrierDeployRadius;
    double by = py + sin(angle) * g_config.tanks[TANK_TYPE_BARRIER].barrierDeployRadius;

    if (bx < g_config.tanks[TANK_TYPE_BARRIER].barrierSize / 2.0) bx = g_config.tanks[TANK_TYPE_BARRIER].barrierSize / 2.0;
    if (bx > WIDTH - g_config.tanks[TANK_TYPE_BARRIER].barrierSize / 2.0) bx = WIDTH - g_config.tanks[TANK_TYPE_BARRIER].barrierSize / 2.0;
    if (by < g_config.tanks[TANK_TYPE_BARRIER].barrierSize / 2.0) by = g_config.tanks[TANK_TYPE_BARRIER].barrierSize / 2.0;
    if (by > HEIGHT - g_config.tanks[TANK_TYPE_BARRIER].barrierSize / 2.0) by = HEIGHT - g_config.tanks[TANK_TYPE_BARRIER].barrierSize / 2.0;

    // 重合检测：与障碍物/敌人/其他屏障重合时，尝试周围 8 个方向偏移
    double offsets[9][2] = {
        {0, 0},
        {g_config.tanks[TANK_TYPE_BARRIER].barrierSize, 0}, {-g_config.tanks[TANK_TYPE_BARRIER].barrierSize, 0},
        {0, g_config.tanks[TANK_TYPE_BARRIER].barrierSize}, {0, -g_config.tanks[TANK_TYPE_BARRIER].barrierSize},
        {g_config.tanks[TANK_TYPE_BARRIER].barrierSize, g_config.tanks[TANK_TYPE_BARRIER].barrierSize}, {-g_config.tanks[TANK_TYPE_BARRIER].barrierSize, g_config.tanks[TANK_TYPE_BARRIER].barrierSize},
        {g_config.tanks[TANK_TYPE_BARRIER].barrierSize, -g_config.tanks[TANK_TYPE_BARRIER].barrierSize}, {-g_config.tanks[TANK_TYPE_BARRIER].barrierSize, -g_config.tanks[TANK_TYPE_BARRIER].barrierSize}
    };
    int found = 0;
    for (int o = 0; o < 9; o++) {
        double tx = bx + offsets[o][0];
        double ty = by + offsets[o][1];
        if (tx < g_config.tanks[TANK_TYPE_BARRIER].barrierSize / 2.0 || tx > WIDTH - g_config.tanks[TANK_TYPE_BARRIER].barrierSize / 2.0) continue;
        if (ty < g_config.tanks[TANK_TYPE_BARRIER].barrierSize / 2.0 || ty > HEIGHT - g_config.tanks[TANK_TYPE_BARRIER].barrierSize / 2.0) continue;

        // 检查与永久障碍物
        int blocked = 0;
        for (int i = 0; i < PERMANENT_OBSTACLE_COUNT && !blocked; i++) {
            PermanentObstacle* po = &g_game.permanentObstacles[i];
            if (tx + g_config.tanks[TANK_TYPE_BARRIER].barrierSize/2.0 > po->x - po->width/2.0 &&
                tx - g_config.tanks[TANK_TYPE_BARRIER].barrierSize/2.0 < po->x + po->width/2.0 &&
                ty + g_config.tanks[TANK_TYPE_BARRIER].barrierSize/2.0 > po->y - po->height/2.0 &&
                ty - g_config.tanks[TANK_TYPE_BARRIER].barrierSize/2.0 < po->y + po->height/2.0) {
                blocked = 1;
            }
        }
        // 检查与可破坏障碍物
        for (int i = 0; i < DESTROYABLE_OBSTACLE_COUNT && !blocked; i++) {
            if (g_game.destroyableObstacles[i].health <= 0) continue;
            Obstacle* obs = &g_game.destroyableObstacles[i];
            if (tx + g_config.tanks[TANK_TYPE_BARRIER].barrierSize/2.0 > obs->x - obs->width/2.0 &&
                tx - g_config.tanks[TANK_TYPE_BARRIER].barrierSize/2.0 < obs->x + obs->width/2.0 &&
                ty + g_config.tanks[TANK_TYPE_BARRIER].barrierSize/2.0 > obs->y - obs->height/2.0 &&
                ty - g_config.tanks[TANK_TYPE_BARRIER].barrierSize/2.0 < obs->y + obs->height/2.0) {
                blocked = 1;
            }
        }
        // 检查与其他屏障
        for (int i = 0; i < MAX_BARRIERS && !blocked; i++) {
            if (!g_game.barriers[i].active || i == slotIdx) continue;
            Barrier* ob = &g_game.barriers[i];
            if (fabs(tx - ob->x) < g_config.tanks[TANK_TYPE_BARRIER].barrierSize && fabs(ty - ob->y) < g_config.tanks[TANK_TYPE_BARRIER].barrierSize) {
                blocked = 1;
            }
        }
        // 检查与敌人
        for (int i = 0; i < MAX_ENEMIES && !blocked; i++) {
            if (g_game.enemies[i].health <= 0) continue;
            if (fabs(tx - g_game.enemies[i].x) < g_config.tanks[TANK_TYPE_BARRIER].barrierSize/2.0 + TANK_SIZE &&
                fabs(ty - g_game.enemies[i].y) < g_config.tanks[TANK_TYPE_BARRIER].barrierSize/2.0 + TANK_SIZE) {
                blocked = 1;
            }
        }
        // 检查与玩家
        if (!blocked) {
            if (fabs(tx - g_game.player.x) < g_config.tanks[TANK_TYPE_BARRIER].barrierSize/2.0 + TANK_SIZE &&
                fabs(ty - g_game.player.y) < g_config.tanks[TANK_TYPE_BARRIER].barrierSize/2.0 + TANK_SIZE) {
                blocked = 1;
            }
        }

        if (!blocked) {
            bx = tx;
            by = ty;
            found = 1;
            break;
        }
    }

    if (!found) return;  // 找不到空位，取消本次投放

    g_game.barriers[slotIdx].x = bx;
    g_game.barriers[slotIdx].y = by;
    g_game.barriers[slotIdx].size = g_config.tanks[TANK_TYPE_BARRIER].barrierSize;
    g_game.barriers[slotIdx].health = g_config.tanks[TANK_TYPE_BARRIER].barrierHealth;
    g_game.barriers[slotIdx].maxHealth = g_config.tanks[TANK_TYPE_BARRIER].barrierHealth;
    g_game.barriers[slotIdx].timer = g_config.tanks[TANK_TYPE_BARRIER].barrierDuration;
    g_game.barriers[slotIdx].active = 1;
    g_game.barriers[slotIdx].ownerIndex = ownerIndex;
}

int CheckTankBarrierCollision(Tank tank) {
    for (int i = 0; i < MAX_BARRIERS; i++) {
        if (!g_game.barriers[i].active) continue;
        Barrier* b = &g_game.barriers[i];
        if (tank.x + TANK_SIZE > b->x - b->size / 2.0 &&
            tank.x - TANK_SIZE < b->x + b->size / 2.0 &&
            tank.y + TANK_SIZE > b->y - b->size / 2.0 &&
            tank.y - TANK_SIZE < b->y + b->size / 2.0) {
            return 1;
        }
    }
    return 0;
}

int CheckRectBarrierCollision(Tank tank) {
    for (int i = 0; i < MAX_BARRIERS; i++) {
        if (!g_game.barriers[i].active) continue;
        Barrier* b = &g_game.barriers[i];
        if (tank.x + TANK_SIZE > b->x - b->size / 2.0 &&
            tank.x - TANK_SIZE < b->x + b->size / 2.0 &&
            tank.y + TANK_SIZE > b->y - b->size / 2.0 &&
            tank.y - TANK_SIZE < b->y + b->size / 2.0) {
            return 1;
        }
    }
    return 0;
}

int GetCircleBarrierCollisionNormal(Tank* tank, double* nx, double* ny) {
    (void)tank; (void)nx; (void)ny;
    return 0;
}

void ResolveCircleBarrierPenetration(Tank* tank) {
    (void)tank;
}

// ============================================================================
// 护盾系统
// ============================================================================

void InitShields(void) {
    for (int i = 0; i < MAX_SHIELDS_POOL; i++) {
        g_game.shields[i].active = 0;
    }
    for (int i = 0; i < MAX_ENEMIES; i++) {
        g_game.shieldAssignCooldown[i] = 0;
    }
    g_game.shieldSpawnCooldown = g_config.tanks[TANK_TYPE_SHIELD].spawnInterval;
}

void UpdateShields(void) {
    for (int i = 0; i < MAX_SHIELDS_POOL; i++) {
        if (!g_game.shields[i].active) continue;
        Shield* s = &g_game.shields[i];
        if (s->regenTimer > 0) {
            s->regenTimer--;
            if (s->regenTimer <= 0) {
                s->health = s->maxHealth;
            }
            continue;
        }
        // 目标坦克死亡则移除
        if (s->targetIndex >= 0 && s->targetIndex < MAX_ENEMIES) {
            if (g_game.enemies[s->targetIndex].health <= 0) {
                s->active = 0;
                continue;
            }
        }
        // 所属护盾坦克死亡则移除
        if (s->ownerIndex >= 0 && s->ownerIndex < MAX_ENEMIES) {
            if (g_game.enemies[s->ownerIndex].health <= 0 ||
                g_game.enemies[s->ownerIndex].tankType != TANK_TYPE_SHIELD) {
                s->active = 0;
                continue;
            }
        }
        // 更新位置（跟随目标坦克）
        double tx, ty;
        if (s->targetIndex >= 0 && s->targetIndex < MAX_ENEMIES) {
            tx = g_game.enemies[s->targetIndex].x;
            ty = g_game.enemies[s->targetIndex].y;
        } else {
            s->active = 0;
            continue;
        }
        s->x = tx;
        s->y = ty;

        // 朝向更新（定期朝向玩家）
        s->updateTimer--;
        if (s->updateTimer <= 0) {
            double dx = g_game.player.x - tx;
            double dy = g_game.player.y - ty;
            double ang = atan2(dy, dx);
            s->angle = (int)(ang * 180.0 / PI);
            s->updateTimer = g_config.tanks[TANK_TYPE_SHIELD].shieldUpdateInterval;
        }
    }
}

int AssignShield(int ownerIndex, int targetIndex) {
    if (ownerIndex < 0 || ownerIndex >= MAX_ENEMIES) return 0;
    if (targetIndex < 0 || targetIndex >= MAX_ENEMIES) return 0;
    if (g_game.enemies[ownerIndex].health <= 0) return 0;
    if (g_game.enemies[ownerIndex].tankType != TANK_TYPE_SHIELD) return 0;
    if (g_game.enemies[targetIndex].health <= 0) return 0;
    // 检查所属护盾坦克已维持的护盾数
    if (CountActiveShieldsOfOwner(ownerIndex) >= MAX_SHIELDS_PER_TANK) return 0;
    // 检查目标是否已有护盾
    if (CountActiveShieldsOnTarget(targetIndex) >= 1) return 0;

    for (int i = 0; i < MAX_SHIELDS_POOL; i++) {
        if (!g_game.shields[i].active) {
            Shield* s = &g_game.shields[i];
            s->x = g_game.enemies[targetIndex].x;
            s->y = g_game.enemies[targetIndex].y;
            s->maxHealth = g_config.tanks[TANK_TYPE_SHIELD].shieldHp;
            s->health = g_config.tanks[TANK_TYPE_SHIELD].shieldHp;
            s->angle = 0;
            s->updateTimer = 0;
            s->regenTimer = 0;
            s->targetIndex = targetIndex;
            s->ownerIndex = ownerIndex;
            s->active = 1;
            return 1;
        }
    }
    return 0;
}

void RemoveShieldByTarget(int targetIndex) {
    for (int i = 0; i < MAX_SHIELDS_POOL; i++) {
        if (g_game.shields[i].active && g_game.shields[i].targetIndex == targetIndex) {
            g_game.shields[i].active = 0;
        }
    }
}

void RemoveShieldsOfOwner(int ownerIndex) {
    for (int i = 0; i < MAX_SHIELDS_POOL; i++) {
        if (g_game.shields[i].active && g_game.shields[i].ownerIndex == ownerIndex) {
            g_game.shields[i].active = 0;
        }
    }
}

int CountActiveShieldsOfOwner(int ownerIndex) {
    int count = 0;
    for (int i = 0; i < MAX_SHIELDS_POOL; i++) {
        if (g_game.shields[i].active && g_game.shields[i].ownerIndex == ownerIndex) {
            count++;
        }
    }
    return count;
}

int CountActiveShieldsOnTarget(int targetIndex) {
    int count = 0;
    for (int i = 0; i < MAX_SHIELDS_POOL; i++) {
        if (g_game.shields[i].active && g_game.shields[i].targetIndex == targetIndex) {
            count++;
        }
    }
    return count;
}

// 判断子弹是否命中指定坦克的护盾弧形（返回护盾伤害，0 表示未命中）
int GetShieldHit(double bx, double by, int targetIndex, int dmg) {
    if (targetIndex < 0 || targetIndex >= MAX_ENEMIES) return 0;
    for (int i = 0; i < MAX_SHIELDS_POOL; i++) {
        if (!g_game.shields[i].active) continue;
        Shield* s = &g_game.shields[i];
        if (s->targetIndex != targetIndex) continue;
        if (s->regenTimer > 0) continue;

        double dx = bx - s->x;
        double dy = by - s->y;
        double dist = sqrt(dx*dx + dy*dy);
        if (dist > g_config.tanks[TANK_TYPE_SHIELD].shieldRadius + BULLET_SIZE || dist < g_config.tanks[TANK_TYPE_SHIELD].shieldRadius - BULLET_SIZE) continue;

        double bulletAng = atan2(dy, dx) * 180.0 / PI;
        double shieldAng = (double)s->angle;
        double diff = bulletAng - shieldAng;
        while (diff > 180.0) diff -= 360.0;
        while (diff < -180.0) diff += 360.0;
        if (fabs(diff) > g_config.tanks[TANK_TYPE_SHIELD].shieldArcAngle / 2.0) continue;

        s->health -= dmg;
        if (s->health <= 0) {
            s->regenTimer = g_config.tanks[TANK_TYPE_SHIELD].shieldRegenFrames;
            s->health = 0;
        }
        return dmg;
    }
    return 0;
}

// 检查碰撞
void CheckCollisions() {
    for (int i = 0; i < MAX_BULLETS; i++) {
        if (g_game.bullets[i].active) {
            // 1. 检测永久障碍物
            for (int j = 0; j < PERMANENT_OBSTACLE_COUNT; j++) {
                int hitPermanent = 0;
                if (g_game.permanentObstacles[j].destroyed) continue;  // 已摧毁则跳过
                if (g_game.permanentObstacles[j].type == 0) {
                    // 矩形碰撞
                    if (g_game.bullets[i].x > g_game.permanentObstacles[j].x - g_game.permanentObstacles[j].width / 2 &&
                            g_game.bullets[i].x < g_game.permanentObstacles[j].x + g_game.permanentObstacles[j].width / 2 &&
                            g_game.bullets[i].y > g_game.permanentObstacles[j].y - g_game.permanentObstacles[j].height / 2 &&
                            g_game.bullets[i].y < g_game.permanentObstacles[j].y + g_game.permanentObstacles[j].height / 2) {
                        hitPermanent = 1;
                    }
                } else {
                    double dx = g_game.bullets[i].x - g_game.permanentObstacles[j].x;
                    double dy = g_game.bullets[i].y - g_game.permanentObstacles[j].y;
                    double distance = dx * dx + dy * dy;
                    double radiusSum = BULLET_SIZE + (g_game.permanentObstacles[j].width / 2.0);
                    if (distance < radiusSum * radiusSum) {
                        hitPermanent = 1;
                    }
                }
                if (hitPermanent) {
                    if (g_game.bullets[i].isSlow) {
                        CreateSlowZone(g_game.bullets[i].x, g_game.bullets[i].y);
                    }
                    // 穿透弹也无法穿透永久障碍物（钢墙），直接销毁
                    g_game.bullets[i].active = 0;
                    break;
                }
            }

            // 2. 检测可破坏障碍物
            if (g_game.bullets[i].active) {
                for (int j = 0; j < DESTROYABLE_OBSTACLE_COUNT; j++) {
                    if (g_game.destroyableObstacles[j].health > 0) {
                        int hit = 0;
                        if (g_game.destroyableObstacles[j].type == 0) {
                            // 矩形碰撞
                            if (g_game.bullets[i].x > g_game.destroyableObstacles[j].x - g_game.destroyableObstacles[j].width / 2 &&
                                    g_game.bullets[i].x < g_game.destroyableObstacles[j].x + g_game.destroyableObstacles[j].width / 2 &&
                                    g_game.bullets[i].y > g_game.destroyableObstacles[j].y - g_game.destroyableObstacles[j].height / 2 &&
                                    g_game.bullets[i].y < g_game.destroyableObstacles[j].y + g_game.destroyableObstacles[j].height / 2) {
                                hit = 1;
                            }
                        } else {
                            double dx = g_game.bullets[i].x - g_game.destroyableObstacles[j].x;
                            double dy = g_game.bullets[i].y - g_game.destroyableObstacles[j].y;
                            double distance = dx * dx + dy * dy;
                            double radiusSum = BULLET_SIZE + (g_game.destroyableObstacles[j].width / 2.0);
                            if (distance < radiusSum * radiusSum) {
                                hit = 1;
                            }
                        }
                        if (hit) {
                            if (g_game.bullets[i].isSlow) {
                                CreateSlowZone(g_game.bullets[i].x, g_game.bullets[i].y);
                            }
                            g_game.destroyableObstacles[j].health -= 5;
                            // P1：穿透弹 → 消耗 pierceRemaining（可破坏障得物被击穿一个洞），不立即销毁子弹
                            if (g_game.bullets[i].isPlayer && g_game.bullets[i].isAmmoPierce) {
                                g_game.bullets[i].pierceRemaining--;
                                if (g_game.bullets[i].pierceRemaining <= 0) {
                                    g_game.bullets[i].active = 0;
                                }
                                // 继续扫描其他障碍物或敌人
                            } else {
                                g_game.bullets[i].active = 0;
                            }
                            break;
                        }
                    }
                }
            }

            // 3. 屏障碰撞（敌人投放 + 玩家投放）
            if (g_game.bullets[i].active) {
                for (int j = 0; j < MAX_BARRIERS; j++) {
                    // 敌人屏障
                    if (g_game.barriers[j].active) {
                        Barrier* b = &g_game.barriers[j];
                        if (g_game.bullets[i].x > b->x - b->size / 2.0 &&
                            g_game.bullets[i].x < b->x + b->size / 2.0 &&
                            g_game.bullets[i].y > b->y - b->size / 2.0 &&
                            g_game.bullets[i].y < b->y + b->size / 2.0) {
                            if (g_game.bullets[i].isSlow) {
                                CreateSlowZone(g_game.bullets[i].x, g_game.bullets[i].y);
                            }
                            int dmg = g_game.bullets[i].isPlayer ? GetPlayerEffectiveAttack() : 5;
                            b->health -= dmg;
                            if (b->health <= 0) {
                                b->active = 0;
                            }
                            if (g_game.bullets[i].isPlayer && g_game.bullets[i].isAmmoPierce) {
                                g_game.bullets[i].pierceRemaining--;
                                if (g_game.bullets[i].pierceRemaining <= 0) {
                                    g_game.bullets[i].active = 0;
                                }
                            } else {
                                g_game.bullets[i].active = 0;
                            }
                            break;
                        }
                    }
                }
            }
            // 3b. 玩家屏障碰撞（只拦敌方子弹，不拦截玩家自己的子弹）
            if (g_game.bullets[i].active && !g_game.bullets[i].isPlayer) {
                for (int j = 0; j < MAX_BARRIERS; j++) {
                    if (!g_game.playerBarriers[j].active) continue;
                    Barrier* b = &g_game.playerBarriers[j];
                    if (g_game.bullets[i].x > b->x - b->size / 2.0 &&
                        g_game.bullets[i].x < b->x + b->size / 2.0 &&
                        g_game.bullets[i].y > b->y - b->size / 2.0 &&
                        g_game.bullets[i].y < b->y + b->size / 2.0) {
                        b->health -= 5;
                        if (b->health <= 0) {
                            b->active = 0;
                        }
                        g_game.bullets[i].active = 0;
                        break;
                    }
                }
            }

            if (g_game.bullets[i].active && !g_game.bullets[i].isPlayer) {
                double dx = g_game.bullets[i].x - g_game.player.x;
                double dy = g_game.bullets[i].y - g_game.player.y;
                double hitDist = TANK_SIZE + BULLET_SIZE;
                if (dx * dx + dy * dy < hitDist * hitDist) {
                    int damage = 10;

                    if (g_game.bullets[i].shooterIndex >= 0 && g_game.bullets[i].shooterIndex < MAX_ENEMIES) {
                        damage = g_game.enemies[g_game.bullets[i].shooterIndex].attackPower;
                    }

                    if (g_game.bullets[i].isSlow) {
                        CreateSlowZone(g_game.bullets[i].x, g_game.bullets[i].y);
                    }
                    // 一击护盾优先吸收伤害
                    if (g_game.playerHasShield && g_game.player.shieldHp > 0) {
                        // 护盾吸收全部伤害后破碎
                        g_game.player.shieldHp = 0;
                        g_game.playerHasShield = 0;
                        g_game.player.hasShield = 0;
                        // 仅 SHIELD_GENERATOR 有再生冷却
                        if (g_game.equippedTactical == SHIELD_GENERATOR) {
                            g_game.player.shieldRegenTimer = SHIELD_REGEN_FRAMES;
                        }
                    } else {
                        g_game.player.health -= damage;
                    }
                    g_game.bullets[i].active = 0;
                    if (g_game.player.health <= 0) {
                        g_game.state = GAME_STATE_OVER;
                        // 被敌弹直接击杀：合金锭已在拾取时即时入账，此处仅清零局内计数器
                        if (g_game.currency > 0) {
                            g_game.currency = 0;
                        }
                    }
                }
            }

            // 4. 玩家子弹命中敌人（P1：爆炸AOE / 减速debuff / 穿透弹）
            if (g_game.bullets[i].active && g_game.bullets[i].isPlayer) {
                Bullet* bul = &g_game.bullets[i];
                int hitAny = 0;  // 本次子弹是否命中过至少 1 个敌人（穿透弹用）

                for (int j = 0; j < MAX_ENEMIES; j++) {
                    if (g_game.enemies[j].health <= 0) continue;

                    // 护盾拦截：穿透/爆炸/减速弹仍会被护盾挡下（简化模型）
                    int shieldDmg = GetShieldHit(bul->x, bul->y, j, GetPlayerEffectiveAttack());
                    if (shieldDmg > 0) {
                        if (!bul->isAmmoPierce) {
                            bul->active = 0;
                            break;
                        } else {
                            // 穿透弹被护盾挡住也算一次穿透消耗
                            bul->pierceRemaining--;
                            if (bul->pierceRemaining <= 0) { bul->active = 0; break; }
                            continue;
                        }
                    }

                    double dx = bul->x - g_game.enemies[j].x;
                    double dy = bul->y - g_game.enemies[j].y;
                    // P1 穿透容错：如果已经命中至少 1 个敌人，扩大判定范围并沿飞行方向前推
                    //   防止因敌人前后堆叠较密 + 子弹速度 8-10 px/帧 导致一帧漏判后续目标
                    double hitDist = TANK_SIZE + BULLET_SIZE;
                    double ex = bul->x, ey = bul->y;
                    if (bul->isAmmoPierce && hitAny) {
                        hitDist *= 1.6;
                        double step = (double)g_config.bulletSpeedPlayer * 0.6;
                        ex += step * cos(bul->angle);
                        ey += step * sin(bul->angle);
                        dx = ex - g_game.enemies[j].x;
                        dy = ey - g_game.enemies[j].y;
                    }
                    if (dx * dx + dy * dy >= hitDist * hitDist) continue;

                    // ===== 命中 =====
                    hitAny = 1;

                    // 减速弹：对被命中的敌人施加减速 debuff（与伤害同时）
                    if (bul->isAmmoSlow) {
                        g_game.enemySlowDebuffTimer[j] = AMMO_SLOW_FRAMES;
                        g_game.enemySlowDebuffFactor[j] = AMMO_SLOW_FACTOR;
                    }

                    if (bul->isAmmoExplosive) {
                        // P1 爆炸弹修复：
                        //   不单独对主目标 j 扣血，统一走 TriggerAmmoExplosion → ApplyExplosionDamage
                        //   对 j 位置（距离0）造成完整伤害 = attackPower × (0.5 + 0.5 × 1.0)
                        //   对半径内其他敌人按距离衰减 0.5~1.0 倍；同时启动 30 帧爆炸动画
                        TriggerAmmoExplosion(bul->x, bul->y, AMMO_EXPLOSION_RADIUS, GetPlayerEffectiveAttack());
                        bul->active = 0;
                    } else {
                        // 造成基础伤害（普通 / 减速 / 穿透弹）
                        g_game.enemies[j].health -= GetPlayerEffectiveAttack();

                        if (bul->isAmmoPierce) {
                            // 穿透弹：每命中 1 个敌人 pierceRemaining-1，归零才消失
                            bul->pierceRemaining--;
                            if (bul->pierceRemaining <= 0) bul->active = 0;
                        } else {
                            // 普通弹 / 减速弹：命中即消失
                            bul->active = 0;
                        }
                    }

                    // ===== 统一处理所有"血量可能 <= 0"的敌人（AOE可能一次杀多个，所以遍历全部）=====
                    for (int k = 0; k < MAX_ENEMIES; k++) {
                        if (g_game.enemies[k].health <= 0 && g_game.enemies[k].behavior != NULL) {
                            // 销毁该敌人的 C++ 行为组件（子弹击杀路径）
                            EnemyBehavior_Destroy(g_game.enemies[k].behavior);
                            g_game.enemies[k].behavior = NULL;
                            // 清理该敌人的护盾
                            RemoveShieldByTarget(k);
                            RemoveShieldsOfOwner(k);

                            if (g_game.enemies[k].tankType == TANK_TYPE_ELITE) {
                                g_game.score += 300;
                            } else if (g_game.enemies[k].tankType == TANK_TYPE_SCOUT) {
                                g_game.score += 150;
                            } else if (g_game.enemies[k].tankType == TANK_TYPE_SLOWER) {
                                g_game.score += 250;
                            } else if (g_game.enemies[k].tankType == TANK_TYPE_SUICIDE) {
                                g_game.score += 200;
                            } else if (g_game.enemies[k].tankType == TANK_TYPE_BARRIER) {
                                g_game.score += 300;
                            } else if (g_game.enemies[k].tankType == TANK_TYPE_SHIELD) {
                                g_game.score += 400;
                            } else {
                                g_game.score += 100;
                            }
                            g_game.enemyCount--;
                            // 玩家子弹击杀 → 按权重生成掉落
                            GenerateEnemyDrop(g_game.enemies[k].tankType, g_game.enemies[k].x, g_game.enemies[k].y);

                            // 清理该敌人投放的屏障
                            if (g_game.enemies[k].tankType == TANK_TYPE_BARRIER) {
                                for (int bi = 0; bi < MAX_BARRIERS; bi++) {
                                    if (g_game.barriers[bi].active && g_game.barriers[bi].ownerIndex == k) {
                                        g_game.barriers[bi].active = 0;
                                    }
                                }
                            }

                            // 检测解锁
                            if (g_game.mode == GAME_MODE_ENDLESS) {
                                TankType unlocked = TANK_TYPE_COUNT;
                                const char* msg = NULL;
                                if (g_game.score >= g_config.tanks[TANK_TYPE_ELITE].spawnScore && !g_game.eliteUnlocked) {
                                    g_game.eliteUnlocked = 1;
                                    unlocked = TANK_TYPE_ELITE;
                                    msg = "Elite tanks unlocked";
                                }
                                else if (g_game.score >= g_config.tanks[TANK_TYPE_SCOUT].spawnScore && !g_game.scoutUnlocked) {
                                    g_game.scoutUnlocked = 1;
                                    unlocked = TANK_TYPE_SCOUT;
                                    msg = "Scout tanks unlocked";
                                }
                                else if (g_game.score >= g_config.tanks[TANK_TYPE_SUICIDE].spawnScore && !g_game.suicideUnlocked) {
                                    g_game.suicideUnlocked = 1;
                                    unlocked = TANK_TYPE_SUICIDE;
                                    msg = "Suicide tanks unlocked";
                                }
                                else if (g_game.score >= g_config.tanks[TANK_TYPE_SLOWER].spawnScore && !g_game.slowerUnlocked) {
                                    g_game.slowerUnlocked = 1;
                                    unlocked = TANK_TYPE_SLOWER;
                                    msg = "Slower tanks unlocked";
                                }
                                else if (g_game.score >= g_config.tanks[TANK_TYPE_BARRIER].spawnScore && !g_game.barrierUnlocked) {
                                    g_game.barrierUnlocked = 1;
                                    unlocked = TANK_TYPE_BARRIER;
                                    msg = "Barrier tanks unlocked";
                                }
                                else if (g_game.score >= g_config.tanks[TANK_TYPE_SHIELD].spawnScore && !g_game.shieldUnlocked) {
                                    g_game.shieldUnlocked = 1;
                                    unlocked = TANK_TYPE_SHIELD;
                                    msg = "Shield tanks unlocked";
                                }
                                if (unlocked != TANK_TYPE_COUNT) {
                                    g_game.newlyUnlockedType = unlocked;
                                    if (msg && g_game.unlockMessageTimer == 0) {
                                        strcpy(g_game.unlockMessage, msg);
                                        g_game.unlockMessageTimer = 120;
                                        g_game.showUnlockMessage = 1;
                                    }
                                }
                            }
                        }
                    }

                    if (!bul->active) break;
                }
            }
        }
    }
}

// 检测坦克与障碍物碰撞
int CheckTankObstacleCollision(Tank tank) {
    // 检测永久障碍物
    for (int i = 0; i < PERMANENT_OBSTACLE_COUNT; i++) {
        if (g_game.permanentObstacles[i].destroyed) continue;
        if (g_game.permanentObstacles[i].type == 0) {
            if (tank.x + TANK_SIZE > g_game.permanentObstacles[i].x - g_game.permanentObstacles[i].width / 2 &&
                    tank.x - TANK_SIZE < g_game.permanentObstacles[i].x + g_game.permanentObstacles[i].width / 2 &&
                    tank.y + TANK_SIZE > g_game.permanentObstacles[i].y - g_game.permanentObstacles[i].height / 2 &&
                    tank.y - TANK_SIZE < g_game.permanentObstacles[i].y + g_game.permanentObstacles[i].height / 2) {
                return 1;
            }
        } else {
            double dx = tank.x - g_game.permanentObstacles[i].x;
            double dy = tank.y - g_game.permanentObstacles[i].y;
            double distance = dx * dx + dy * dy;
            double radiusSum = TANK_CIRCLE_RADIUS + (g_game.permanentObstacles[i].width / 2.0);
            if (distance < radiusSum * radiusSum) {
                return 1;
            }
        }
    }

    // 检查可破坏障碍物
    for (int i = 0; i < DESTROYABLE_OBSTACLE_COUNT; i++) {
        if (g_game.destroyableObstacles[i].health > 0) {
            if (g_game.destroyableObstacles[i].type == 0) {
                if (tank.x + TANK_SIZE > g_game.destroyableObstacles[i].x - g_game.destroyableObstacles[i].width / 2 &&
                        tank.x - TANK_SIZE < g_game.destroyableObstacles[i].x + g_game.destroyableObstacles[i].width / 2 &&
                        tank.y + TANK_SIZE > g_game.destroyableObstacles[i].y - g_game.destroyableObstacles[i].height / 2 &&
                        tank.y - TANK_SIZE < g_game.destroyableObstacles[i].y + g_game.destroyableObstacles[i].height / 2) {
                    return 1;
                }
            } else {
                double dx = tank.x - g_game.destroyableObstacles[i].x;
                double dy = tank.y - g_game.destroyableObstacles[i].y;
                double distance = dx * dx + dy * dy;
                double radiusSum = TANK_CIRCLE_RADIUS + (g_game.destroyableObstacles[i].width / 2.0);
                if (distance < radiusSum * radiusSum) {
                    return 1;
                }
            }
        }
    }

    // 检查屏障
    if (CheckTankBarrierCollision(tank)) return 1;

    return 0;
}

// 只检测矩形障碍物碰撞（用于分轴移动，圆形单独处理切线滑动）
int CheckRectObstacleCollision(Tank tank) {
    for (int i = 0; i < PERMANENT_OBSTACLE_COUNT; i++) {
        if (g_game.permanentObstacles[i].destroyed) continue;
        if (g_game.permanentObstacles[i].type != 0) continue;
        if (tank.x + TANK_SIZE > g_game.permanentObstacles[i].x - g_game.permanentObstacles[i].width / 2 &&
                tank.x - TANK_SIZE < g_game.permanentObstacles[i].x + g_game.permanentObstacles[i].width / 2 &&
                tank.y + TANK_SIZE > g_game.permanentObstacles[i].y - g_game.permanentObstacles[i].height / 2 &&
                tank.y - TANK_SIZE < g_game.permanentObstacles[i].y + g_game.permanentObstacles[i].height / 2) {
            return 1;
        }
    }
    for (int i = 0; i < DESTROYABLE_OBSTACLE_COUNT; i++) {
        if (g_game.destroyableObstacles[i].health <= 0) continue;
        if (g_game.destroyableObstacles[i].type != 0) continue;
        if (tank.x + TANK_SIZE > g_game.destroyableObstacles[i].x - g_game.destroyableObstacles[i].width / 2 &&
                tank.x - TANK_SIZE < g_game.destroyableObstacles[i].x + g_game.destroyableObstacles[i].width / 2 &&
                tank.y + TANK_SIZE > g_game.destroyableObstacles[i].y - g_game.destroyableObstacles[i].height / 2 &&
                tank.y - TANK_SIZE < g_game.destroyableObstacles[i].y + g_game.destroyableObstacles[i].height / 2) {
            return 1;
        }
    }
    // 屏障（都是矩形）
    if (CheckRectBarrierCollision(tank)) return 1;
    return 0;
}

// ============================================================================
// 掉落物系统：物品配置表 + 权重表
//   参照坦克类型表驱动模式：新增物品只需 (1) 枚举加值 (2) g_itemConfigs 填一行
//   每条目的 prob 字段是"权重"（非绝对概率），累积抽取，总权重 ≤100，超出截断。
// ============================================================================

ItemConfig g_itemConfigs[ITEM_TYPE_COUNT] = {
    //                           name         class                 val  dur    R    G    B   rarity  wgt  stack
    [CONS_HEAL_S]     = { "维修套件",       ITEM_CLASS_CONSUMABLE, 10,  0,   220, 180, 60,  1,      0.0, 1 },
    [CONS_HEAL_M]     = { "标准维修套件",   ITEM_CLASS_CONSUMABLE, 15,  0,   255, 200, 80,  2,      0.0, 1 },
    [CONS_HEAL_L]     = { "高级维修套件",   ITEM_CLASS_CONSUMABLE, 20,  0,   255, 230, 120, 2,      0.0, 1 },
    [CONS_SHIELD]     = { "能量电池",       ITEM_CLASS_CONSUMABLE, 1,   0,   80,  220, 255, 1,      0.0, 1 },  /* 一击护盾, 普通 */
    [CONS_SPEED]      = { "高性能燃油",     ITEM_CLASS_CONSUMABLE, 0,   300, 255, 140, 40,  1,      0.0, 1 },
    [CURRENCY_SMALL]  = { "合金锭(少量)",   ITEM_CLASS_CURRENCY,   10,  0,   255, 225, 80,  0,      0.0, 1 },
    [CURRENCY_MEDIUM] = { "合金锭(中量)",   ITEM_CLASS_CURRENCY,   25,  0,   255, 215, 50,  1,      0.0, 1 },
    [CURRENCY_LARGE]  = { "合金锭(大量)",   ITEM_CLASS_CURRENCY,   50,  0,   255, 200, 30,  2,      0.0, 1 },
    // === P1：弹药类（占背包，可堆叠最大 4）===
    [AMMO_EXPLOSIVE]  = { "爆炸弹",         ITEM_CLASS_AMMO,       1,   0,   220,  60,  60, 2,      1.0, MAX_AMMO_STACK },  /* 1.0t 稀有 */
    [AMMO_SLOW]       = { "减速弹",         ITEM_CLASS_AMMO,       1,   0,   120,  80, 255, 1,      1.0, MAX_AMMO_STACK },  /* 1.0t 普通 */
    [AMMO_PIERCE]     = { "穿透弹",         ITEM_CLASS_AMMO,       1,   0,    80, 255, 120, 2,      0.5, MAX_AMMO_STACK },  /* 0.5t 稀有 */
    // === P2：装备类（不可堆叠，有重量）===
     [ENGINE_STANDARD] = { "标准引擎", ITEM_CLASS_EQUIPMENT, 100, 0, 150,170,200, 0, 1.0, 1 }, /* 功率+100kW, 1.0t, 默认 */
    [WEAPON_FIREPOWER]= { "火力增强器",     ITEM_CLASS_EQUIPMENT,   5,   0,   255, 100, 50, 2,      1.0, 1 },  /* 攻击力+5, 1.0t 稀有 */
    [HEAVY_ENGINE]    = { "重型引擎",       ITEM_CLASS_EQUIPMENT, 150,   0,   180, 180, 200, 2,   3.0, 1 },  /* 功率+150kW, 3.0t 稀有 */
    [ENGINE_BOOSTER]  = { "引擎助推器",     ITEM_CLASS_EQUIPMENT,  20,   0,   100, 255, 200, 2,   1.5, 1 },  /* 功率+20kW, 1.5t 稀有 */
    [RAPID_ENGINE]    = { "快速引擎",       ITEM_CLASS_EQUIPMENT, 170,   0,   255, 200, 100, 2,   1.0, 1 },  /* 功率+170kW, 1.0t 稀有 */
    [BARRIER_BROKEN]  = { "破损屏障部署器", ITEM_CLASS_EQUIPMENT,   3,   0,   180, 180, 180, 0,   6.0, 1 },  /* 3次充能无CD, 6.0t 普通 */
    [BARRIER_FIXED]   = { "完好屏障部署器", ITEM_CLASS_EQUIPMENT,   0,   0,   255, 215, 0,   2,   12.0, 1 },  /* 无限次有CD, 12.0t 传说 */
    [SHIELD_GENERATOR]= { "完好护盾防护器", ITEM_CLASS_EQUIPMENT,   0,   0,   100, 200, 255, 2,   12.0, 1 },  /* 间歇产生护盾有CD, 12.0t 传说 */
};

// 权重表（P3：已迁移到 g_config.lootTables，从 config.json 加载/保存）
//   原 s_loot* 静态数组已删除，GenerateEnemyDrop 和 DropLoot_* 直接读写 g_config
//   总权重允许小于 100，剩余 = 不掉落。累积分布抽取，超出 100 部分截断。

// ============================================================================
// 生成掉落物：敌人死亡调用
// ============================================================================
void GenerateEnemyDrop(TankType tankType, double x, double y) {
    if (tankType < 0 || tankType >= TANK_TYPE_COUNT) return;
    LootEntryConfig* table = g_config.lootTables[tankType];
    if (!table) return;

    // 累积分布：以 100 为基数，总权重 < 100 的部分 = 不掉落
    // 例：普通坦克 CURRENCY_SMALL(权重40)+CONS_HEAL_S(权重25)=65 → 65%几率掉落，35%不掉
    int total = 0;
    for (int k = 0; table[k].type != (int)ITEM_NONE; k++) total += table[k].prob;
    if (total <= 0) return;                       // 所有条目都 0 → 不掉落
    if (total > 100) total = 100;                 // 防护：上限 100
    int roll = rand() % 100;                      // roll ∈ [0, 99]
    if (roll >= total) return;                    // 落在未分配区间 → 不掉落

    ItemType chosen = ITEM_NONE;
    int acc = 0;
    for (int k = 0; table[k].type != (int)ITEM_NONE; k++) {
        acc += table[k].prob;
        if (roll < acc) { chosen = (ItemType)table[k].type; break; }
    }
    if (chosen == ITEM_NONE) return;

    // 找空掉落物槽位
    for (int i = 0; i < MAX_DROP_ITEMS; i++) {
        if (!g_game.drops[i].active) {
            g_game.drops[i].active = 1;
            g_game.drops[i].type = chosen;
            g_game.drops[i].x = x;
            g_game.drops[i].y = y;
            g_game.drops[i].lifeFrames = 60 * 10;  // 10 秒后消失
            return;
        }
    }
}

// ============================================================================
// UpdateDrops：每帧自然倒计时，lifeFrames==0 时消失
// ============================================================================
void UpdateDrops(void) {
    for (int i = 0; i < MAX_DROP_ITEMS; i++) {
        if (g_game.drops[i].active) {
            g_game.drops[i].lifeFrames--;
            if (g_game.drops[i].lifeFrames <= 0) {
                g_game.drops[i].active = 0;
            }
        }
    }
    // 合金锭跳字（向上漂浮，60 帧消散）
    for (int i = 0; i < MAX_FLOAT_TEXTS; i++) {
        if (g_game.currencyFloats[i].active) {
            g_game.currencyFloats[i].lifeFrames--;
            g_game.currencyFloats[i].y -= 0.5;
            if (g_game.currencyFloats[i].lifeFrames <= 0)
                g_game.currencyFloats[i].active = 0;
        }
    }
    // 全局帧计数（BUFF 到期判断）
    g_game.elapsedFrames++;
}

// ============================================================================
// UpdateBuffs：移除已过期 BUFF
// ============================================================================
void UpdateBuffs(void) {
    for (int i = 0; i < MAX_TEMP_BUFFS; i++) {
        if (g_game.buffs[i].active && g_game.elapsedFrames >= g_game.buffs[i].endFrame) {
            g_game.buffs[i].active = 0;
        }
    }
}

double GetPlayerBuffSpeedMultiplier(void) {
    double mul = 1.0;
    for (int i = 0; i < MAX_TEMP_BUFFS; i++) {
        if (g_game.buffs[i].active && g_game.buffs[i].type == BUFF_SPEED_MUL_15) {
            if (g_game.buffs[i].value > mul) mul = g_game.buffs[i].value;
        }
    }
    return mul;
}

// ============================================================================
// 辅助：新增合金锭跳字
// ============================================================================
static void AddCurrencyFloat(int amount, double screenX, double screenY) {
    for (int i = 0; i < MAX_FLOAT_TEXTS; i++) {
        if (!g_game.currencyFloats[i].active) {
            g_game.currencyFloats[i].active = 1;
            g_game.currencyFloats[i].amount = amount;
            g_game.currencyFloats[i].x = screenX;
            g_game.currencyFloats[i].y = screenY;
            g_game.currencyFloats[i].lifeFrames = 60;
            return;
        }
    }
}

// ============================================================================
// 辅助：加一个临时 BUFF（找空槽）
// ============================================================================
static void AddTempBuff(BuffType t, int duration, double val) {
    for (int i = 0; i < MAX_TEMP_BUFFS; i++) {
        if (!g_game.buffs[i].active) {
            g_game.buffs[i].active = 1;
            g_game.buffs[i].type = t;
            g_game.buffs[i].endFrame = g_game.elapsedFrames + duration;
            g_game.buffs[i].value = val;
            return;
        }
    }
}

// ============================================================================
// TryPickUpDrop：玩家周边范围 + 鼠标点击确定具体掉落物
//   返回 1=成功拾取，0=未拾取。pickedIdx_out 可为 NULL。
//   逻辑：遍历所有 active 的掉落物，挑出与玩家距离 < PICKUP_RADIUS 的候选，
//         再从候选中找离鼠标最近（< 18px）的那一个拾取。
// ============================================================================
int TryPickUpDrop(double playerX, double playerY, double mouseX, double mouseY, int *pickedIdx_out) {
    // 筛选候选（在玩家拾取半径内），同时找离鼠标最近的
    int bestIdx = -1;
    double bestMouseDist2 = 18.0 * 18.0;  // 点击容差平方
    for (int i = 0; i < MAX_DROP_ITEMS; i++) {
        if (!g_game.drops[i].active) continue;
        double dx = g_game.drops[i].x - playerX;
        double dy = g_game.drops[i].y - playerY;
        if (dx*dx + dy*dy > PICKUP_RADIUS * PICKUP_RADIUS) continue;  // 不在玩家半径
        double mx = g_game.drops[i].x - mouseX;
        double my = g_game.drops[i].y - mouseY;
        double md2 = mx*mx + my*my;
        if (md2 < bestMouseDist2) { bestMouseDist2 = md2; bestIdx = i; }
    }
    if (bestIdx < 0) return 0;

    ItemType type = g_game.drops[bestIdx].type;
    ItemConfig* cfg = &g_itemConfigs[type];

    // 拾取分派（按 ItemClass）
    switch (cfg->cls) {
        case ITEM_CLASS_CONSUMABLE:
            if (type == CONS_HEAL_S || type == CONS_HEAL_M || type == CONS_HEAL_L) {
                int hp = g_game.player.health + cfg->value;
                if (hp > g_game.player.maxHealth) hp = g_game.player.maxHealth;
                g_game.player.health = hp;
            } else if (type == CONS_SHIELD) {
                // 能量电池：激活一击护盾（无再生）
                ActivatePlayerShield();
            } else if (type == CONS_SPEED) {
                // 高性能燃油：移速×1.5，持续 300 帧（5 秒）
                AddTempBuff(BUFF_SPEED_MUL_15, cfg->durationFrames, 1.5);
            }
            break;
        case ITEM_CLASS_CURRENCY: {
            g_game.currency += cfg->value;
            // P1 修复：所有模式（无尽/关卡）拾取合金锭即时入账 → 累加到 inventory.json 并存档
            // 不再依赖结算时统一累加，避免中途退出/崩溃导致丢失
            g_inventory.currency += cfg->value;
            SaveInventory("inventory.json");
            // 合金锭跳字（屏幕坐标：玩家 HUD 合金锭数字正上方）
            // HUD 合金锭文字起始 goldX=260, goldY=10，数字中心约在 x=310 附近
            AddCurrencyFloat(cfg->value, 310.0, 10.0);
            break;
        }
        case ITEM_CLASS_AMMO: {
            // P1：弹药类 → 放入背包（堆叠或空槽）；背包满则拾取失败（不消耗掉落物）
            int added = BackPack_AddItem(type);
            if (added <= 0) return 0;  // 背包满，不拾取
            break;
        }
        case ITEM_CLASS_EQUIPMENT: {
            // P2：装备类 → 放入背包（不堆叠，每槽1件）；背包满则拾取失败
            int added = BackPack_AddItem(type);
            if (added <= 0) return 0;  // 背包满，不拾取
            break;
        }
        default:
            break;
    }

    g_game.drops[bestIdx].active = 0;
    if (pickedIdx_out) *pickedIdx_out = bestIdx;
    return 1;
}

// 获取与圆形障碍物的碰撞法线（从圆心指向坦克），返回是否碰撞
int GetCircleCollisionNormal(Tank* tank, double* nx, double* ny) {
    double bestDist = 1e18;
    double bestNx = 0, bestNy = 0;
    int hit = 0;

    for (int i = 0; i < PERMANENT_OBSTACLE_COUNT; i++) {
        if (g_game.permanentObstacles[i].destroyed) continue;
        if (g_game.permanentObstacles[i].type != 1) continue;
        double dx = tank->x - g_game.permanentObstacles[i].x;
        double dy = tank->y - g_game.permanentObstacles[i].y;
        double dist = sqrt(dx*dx + dy*dy);
        double radiusSum = TANK_CIRCLE_RADIUS + g_game.permanentObstacles[i].width / 2.0;
        if (dist < radiusSum && dist < bestDist && dist > 1e-6) {
            bestDist = dist;
            bestNx = dx / dist;
            bestNy = dy / dist;
            hit = 1;
        }
    }
    for (int i = 0; i < DESTROYABLE_OBSTACLE_COUNT; i++) {
        if (g_game.destroyableObstacles[i].health <= 0) continue;
        if (g_game.destroyableObstacles[i].type != 1) continue;
        double dx = tank->x - g_game.destroyableObstacles[i].x;
        double dy = tank->y - g_game.destroyableObstacles[i].y;
        double dist = sqrt(dx*dx + dy*dy);
        double radiusSum = TANK_CIRCLE_RADIUS + g_game.destroyableObstacles[i].width / 2.0;
        if (dist < radiusSum && dist < bestDist && dist > 1e-6) {
            bestDist = dist;
            bestNx = dx / dist;
            bestNy = dy / dist;
            hit = 1;
        }
    }

    if (hit) {
        *nx = bestNx;
        *ny = bestNy;
    }
    return hit;
}

// 把坦克推出所有相交的圆形障碍物
// 用于切线滑动后，因圆弧弯曲而切入圆内的修正
void ResolveCirclePenetration(Tank* tank) {
    for (int iter = 0; iter < 5; iter++) {
        double nx, ny;
        if (!GetCircleCollisionNormal(tank, &nx, &ny)) break;

        // 找到最近圆的穿透深度
        double minPen = 1e18;
        for (int i = 0; i < PERMANENT_OBSTACLE_COUNT; i++) {
            if (g_game.permanentObstacles[i].destroyed) continue;
            if (g_game.permanentObstacles[i].type != 1) continue;
            double dx = tank->x - g_game.permanentObstacles[i].x;
            double dy = tank->y - g_game.permanentObstacles[i].y;
            double dist = sqrt(dx*dx + dy*dy);
            double radiusSum = TANK_CIRCLE_RADIUS + g_game.permanentObstacles[i].width / 2.0;
            double pen = radiusSum - dist;
            if (pen > 0 && pen < minPen) minPen = pen;
        }
        for (int i = 0; i < DESTROYABLE_OBSTACLE_COUNT; i++) {
            if (g_game.destroyableObstacles[i].health <= 0) continue;
            if (g_game.destroyableObstacles[i].type != 1) continue;
            double dx = tank->x - g_game.destroyableObstacles[i].x;
            double dy = tank->y - g_game.destroyableObstacles[i].y;
            double dist = sqrt(dx*dx + dy*dy);
            double radiusSum = TANK_CIRCLE_RADIUS + g_game.destroyableObstacles[i].width / 2.0;
            double pen = radiusSum - dist;
            if (pen > 0 && pen < minPen) minPen = pen;
        }

        if (minPen >= 1e18) break;
        // 沿法线方向推出穿透深度
        tank->x += nx * minPen;
        tank->y += ny * minPen;
    }
}

// 将坦克推出矩形障碍物内部（从嵌入最浅的一侧推出）
// 处理永久矩形障碍物和可破坏矩形障碍物
void ResolveRectPenetration(Tank* tank) {
    double halfSize = TANK_SIZE;  // 与 CheckTankObstacleCollision 保持一致（TANK_SIZE=16 是半边长）
    for (int iter = 0; iter < 3; iter++) {  // 最多迭代3次，处理多障碍物叠加
        int resolved = 0;

        for (int i = 0; i < PERMANENT_OBSTACLE_COUNT; i++) {
            if (g_game.permanentObstacles[i].destroyed) continue;
            if (g_game.permanentObstacles[i].type != 0) continue;
            PermanentObstacle o = g_game.permanentObstacles[i];
            double oLeft = o.x - o.width / 2.0;
            double oRight = o.x + o.width / 2.0;
            double oTop = o.y - o.height / 2.0;
            double oBottom = o.y + o.height / 2.0;

            double tLeft = tank->x - halfSize;
            double tRight = tank->x + halfSize;
            double tTop = tank->y - halfSize;
            double tBottom = tank->y + halfSize;

            // 检测是否重叠
            if (tRight <= oLeft || tLeft >= oRight || tBottom <= oTop || tTop >= oBottom)
                continue;

            // 计算四个方向的重叠深度，选最小的推出
            double penLeft = tRight - oLeft;      // 从左边推出
            double penRight = oRight - tLeft;     // 从右边推出
            double penTop = tBottom - oTop;       // 从上边推出
            double penBottom = oBottom - tTop;    // 从下边推出

            double minPen = penLeft;
            int pushDir = 0;  // 0=左,1=右,2=上,3=下
            if (penRight < minPen) { minPen = penRight; pushDir = 1; }
            if (penTop < minPen) { minPen = penTop; pushDir = 2; }
            if (penBottom < minPen) { minPen = penBottom; pushDir = 3; }

            switch (pushDir) {
                case 0: tank->x = oLeft - halfSize - 0.1; break;
                case 1: tank->x = oRight + halfSize + 0.1; break;
                case 2: tank->y = oTop - halfSize - 0.1; break;
                case 3: tank->y = oBottom + halfSize + 0.1; break;
            }
            resolved = 1;
        }

        for (int i = 0; i < DESTROYABLE_OBSTACLE_COUNT; i++) {
            if (g_game.destroyableObstacles[i].health <= 0) continue;
            if (g_game.destroyableObstacles[i].type != 0) continue;
            Obstacle o = g_game.destroyableObstacles[i];
            double oLeft = o.x - o.width / 2.0;
            double oRight = o.x + o.width / 2.0;
            double oTop = o.y - o.height / 2.0;
            double oBottom = o.y + o.height / 2.0;

            double tLeft = tank->x - halfSize;
            double tRight = tank->x + halfSize;
            double tTop = tank->y - halfSize;
            double tBottom = tank->y + halfSize;

            if (tRight <= oLeft || tLeft >= oRight || tBottom <= oTop || tTop >= oBottom)
                continue;

            double penLeft = tRight - oLeft;
            double penRight = oRight - tLeft;
            double penTop = tBottom - oTop;
            double penBottom = oBottom - tTop;

            double minPen = penLeft;
            int pushDir = 0;
            if (penRight < minPen) { minPen = penRight; pushDir = 1; }
            if (penTop < minPen) { minPen = penTop; pushDir = 2; }
            if (penBottom < minPen) { minPen = penBottom; pushDir = 3; }

            switch (pushDir) {
                case 0: tank->x = oLeft - halfSize - 0.1; break;
                case 1: tank->x = oRight + halfSize + 0.1; break;
                case 2: tank->y = oTop - halfSize - 0.1; break;
                case 3: tank->y = oBottom + halfSize + 0.1; break;
            }
            resolved = 1;
        }

        if (!resolved) break;
    }
}

// ============================================================================
// P1：背包系统 + 弹药装备槽 + 敌人减速 debuff
// ============================================================================

// 向背包添加 1 件物品：优先找同类型未满的槽，其次找空槽；返回 1=成功 0=失败
int BackPack_AddItem(ItemType type) {
    if (type <= ITEM_NONE || type >= ITEM_TYPE_COUNT) return 0;
    ItemConfig* cfg = &g_itemConfigs[type];
    if (cfg->stackMax < 1) return 0;

    // 1. 找同类型未满的槽 → 堆叠
    for (int i = 0; i < MAX_BACKPACK_SLOTS; i++) {
        if (g_game.backpack[i].type == type && g_game.backpack[i].count > 0
            && g_game.backpack[i].count < cfg->stackMax) {
            g_game.backpack[i].count++;
            // 累加装备后玩家总重量（弹药有重量）
            g_game.player.totalWeight += cfg->weight;
            return 1;
        }
    }
    // 2. 找空槽 → 新入
    for (int i = 0; i < MAX_BACKPACK_SLOTS; i++) {
        if (g_game.backpack[i].type == ITEM_NONE || g_game.backpack[i].count <= 0) {
            g_game.backpack[i].type = type;
            g_game.backpack[i].count = 1;
            g_game.player.totalWeight += cfg->weight;
            return 1;
        }
    }
    return 0;  // 背包满
}

// 从指定槽位移除 count 个；返回实际移除量
int BackPack_RemoveAt(int slotIdx, int count) {
    if (slotIdx < 0 || slotIdx >= MAX_BACKPACK_SLOTS) return 0;
    BackpackSlot* slot = &g_game.backpack[slotIdx];
    if (slot->count <= 0 || slot->type == ITEM_NONE) return 0;
    if (count > slot->count) count = slot->count;

    ItemConfig* cfg = &g_itemConfigs[slot->type];
    slot->count -= count;
    g_game.player.totalWeight -= cfg->weight * count;
    if (g_game.player.totalWeight < 0) g_game.player.totalWeight = 0;
    if (slot->count <= 0) {
        slot->type = ITEM_NONE;
        slot->count = 0;
    }
    return count;
}

// 将 slotIdx 的 1 发弹药装入装备槽；装备槽原本有弹则先卸回背包（无空间失败）；返回 1=成功
int BackPack_EquipAmmoFromSlot(int slotIdx) {
    if (slotIdx < 0 || slotIdx >= MAX_BACKPACK_SLOTS) return 0;
    BackpackSlot* slot = &g_game.backpack[slotIdx];
    if (slot->count <= 0 || slot->type == ITEM_NONE) return 0;
    if (g_itemConfigs[slot->type].cls != ITEM_CLASS_AMMO) return 0;

    // 原装备槽有弹 → 先尝试卸回背包
    if (g_game.equippedAmmo != ITEM_NONE) {
        int ok = BackPack_UnequipAmmoToBag();
        if (!ok) return 0;   // 卸不回，背包满，拒绝换弹
    }

    // 从该槽取 1 发 → 装备
    // 保存类型（RemoveAt 可能在 count→0 时清空 slot->type）
    ItemType ammoType = slot->type;
    g_game.equippedAmmo = ammoType;
    BackPack_RemoveAt(slotIdx, 1);  // RemoveAt 会从 totalWeight 扣除弹药重量
    // 弹药从背包移到装备槽，仍在坦克上 → 重量不变，补回 RemoveAt 扣掉的部分
    g_game.player.totalWeight += g_itemConfigs[ammoType].weight;
    return 1;
}

// 把装备槽弹药卸回背包（找不到空间则丢弃）；返回 1=回包成功 0=丢弃
int BackPack_UnequipAmmoToBag(void) {
    if (g_game.equippedAmmo == ITEM_NONE) return 1;
    ItemType t = g_game.equippedAmmo;

    // 弹药从装备槽移回背包 → 先扣装备槽重量（AddItem 会补回背包重量，净变化为 0）
    g_game.player.totalWeight -= g_itemConfigs[t].weight;
    if (g_game.player.totalWeight < 0) g_game.player.totalWeight = 0;

    int added = BackPack_AddItem(t);  // AddItem 会 totalWeight += weight
    g_game.equippedAmmo = ITEM_NONE;
    if (added) return 1;

    // 放不下 → 直接丢弃（重量已在上面扣过了）
    return 0;
}

// F 键快速装弹：从背包找第一个 ITEM_CLASS_AMMO 类型格，装 1 发；返回 1=成功
int BackPack_QuickEquipFirstAmmo(void) {
    if (g_game.equippedAmmo != ITEM_NONE) {
        // 已装备 → 不覆盖，直接失败（用户应先右键卸掉再 F）
        return 0;
    }
    for (int i = 0; i < MAX_BACKPACK_SLOTS; i++) {
        if (g_game.backpack[i].count <= 0 || g_game.backpack[i].type == ITEM_NONE) continue;
        if (g_itemConfigs[g_game.backpack[i].type].cls != ITEM_CLASS_AMMO) continue;
        return BackPack_EquipAmmoFromSlot(i);
    }
    return 0;
}

// ============================================================================
// P2：装备系统（引擎/武器/战术）
// ============================================================================

// 游戏内短提示（复用解锁消息通道）：顶部居中显示约 2 秒
static void ShowGameMessage(const char* msg) {
    if (!msg) return;
    strncpy(g_game.unlockMessage, msg, sizeof(g_game.unlockMessage) - 1);
    g_game.unlockMessage[sizeof(g_game.unlockMessage) - 1] = '\0';
    g_game.unlockMessageTimer = 120;
    g_game.showUnlockMessage = 1;
}

// 判断物品类型属于哪个装备槽（0=引擎 1=武器 2=战术 -1=非装备）
int GetEquipmentSlot(ItemType type) {
    if (type <= ITEM_NONE || type >= ITEM_TYPE_COUNT) return -1;
    if (g_itemConfigs[type].cls != ITEM_CLASS_EQUIPMENT) return -1;
    switch (type) {
        case ENGINE_STANDARD:
        case HEAVY_ENGINE:
        case ENGINE_BOOSTER:
        case RAPID_ENGINE:
            return 0;  // 引擎槽
        case WEAPON_FIREPOWER:
            return 1;  // 武器槽
        case BARRIER_BROKEN:
        case BARRIER_FIXED:
        case SHIELD_GENERATOR:
            return 2;  // 战术槽
        default:
            return -1;
    }
}

// 内部卸装实现：allowFactory=1 时允许卸下出厂标准引擎（换装流程用）
static int BackPack_UnequipItemToBagImpl(int equipSlot, int allowFactory);

// 将背包指定槽位的装备装入对应装备槽；原槽有装备则先卸回背包；返回 1=成功
int BackPack_EquipItemFromSlot(int slotIdx) {
    if (slotIdx < 0 || slotIdx >= MAX_BACKPACK_SLOTS) return 0;
    BackpackSlot* slot = &g_game.backpack[slotIdx];
    if (slot->count <= 0 || slot->type == ITEM_NONE) return 0;
    if (g_itemConfigs[slot->type].cls != ITEM_CLASS_EQUIPMENT) return 0;

    int equipSlot = GetEquipmentSlot(slot->type);
    if (equipSlot < 0) return 0;

    // B 方案：引擎助推器是"加成件"（+20 kW），不允许顶掉主引擎槽的标准引擎。
    // 自动改道副引擎槽：副槽为空直接装，副槽已占用则拒绝并提示。
    // （P3 副槽解锁系统尚未上线，此处不做解锁校验）
    if (slot->type == ENGINE_BOOSTER) {
        if (g_game.equippedSecondaryEngine != ITEM_NONE) {
            ShowGameMessage("副引擎槽已占用，无法装备引擎助推器");
            return 0;
        }
        // 装备仍在坦克上：槽位转移，总重量不变（与主槽逻辑一致）
        ItemType itemType = slot->type;
        g_game.equippedSecondaryEngine = itemType;
        slot->count--;
        if (slot->count <= 0) {
            slot->type = ITEM_NONE;
            slot->count = 0;
        }
        UpdatePlayerEnginePower();
        return 1;
    }

    // 确定目标槽指针
    ItemType* targetSlot = NULL;
    switch (equipSlot) {
        case 0: targetSlot = &g_game.equippedEngine;   break;
        case 1: targetSlot = &g_game.equippedWeapon;   break;
        case 2: targetSlot = &g_game.equippedTactical; break;
        default: return 0;
    }

    // 原槽有装备 → 先卸回背包（allowFactory=1：换装允许卸下出厂标准引擎）
    if (*targetSlot != ITEM_NONE) {
        int ok = BackPack_UnequipItemToBagImpl(equipSlot, 1);
        if (!ok) return 0;  // 背包满
    }

    // 从背包取 1 件 → 装备（装备仍在坦克上：槽位转移，总重量不变。
    //   直接操作槽位而不走 RemoveAt 扣重再补回，避免补回前被下限 0 钳制造成重量丢失）
    ItemType itemType = slot->type;
    *targetSlot = itemType;
    slot->count--;
    if (slot->count <= 0) {
        slot->type = ITEM_NONE;
        slot->count = 0;
    }
    // P2：BARRIER_BROKEN 装备时恢复保存的充能数（防重装刷新）
    if (itemType == BARRIER_BROKEN) {
        g_game.tacticalCharges = (g_game.savedTacticalCharges > 0)
                               ? g_game.savedTacticalCharges : 3;
        g_game.savedTacticalCharges = 0;
    }
    // P2：SHIELD_GENERATOR 装备时立即激活护盾
    if (itemType == SHIELD_GENERATOR) {
        ActivatePlayerShield();
    }
    UpdatePlayerEnginePower();
    return 1;
}

// 内部卸装实现：allowFactory=1 时允许卸下出厂标准引擎（换装流程用）
// 返回 1=回包成功 0=失败（出厂件被拦截 / 背包满丢弃）
static int BackPack_UnequipItemToBagImpl(int equipSlot, int allowFactory) {
    ItemType* srcSlot = NULL;
    switch (equipSlot) {
        case 0: srcSlot = &g_game.equippedEngine;   break;
        case 1: srcSlot = &g_game.equippedWeapon;   break;
        case 2: srcSlot = &g_game.equippedTactical; break;
        default: return 0;
    }
    if (*srcSlot == ITEM_NONE) return 1;
    ItemType t = *srcSlot;

    // P0 2.2：出厂标准引擎不可手动卸下（右键拦截）；换装时 allowFactory=1 放行
    if (!allowFactory && t == ENGINE_STANDARD) return 0;

    // 装备从槽移回背包 → 先扣装备槽重量（AddItem 会补回背包重量，净变化为 0）
    g_game.player.totalWeight -= g_itemConfigs[t].weight;
    if (g_game.player.totalWeight < 0) g_game.player.totalWeight = 0;

    int added = BackPack_AddItem(t);
    *srcSlot = ITEM_NONE;
    // P2：BARRIER_BROKEN 卸下时保存剩余充能数（防重装刷新）
    if (t == BARRIER_BROKEN) {
        g_game.savedTacticalCharges = g_game.tacticalCharges;
        g_game.tacticalCharges = 0;
    }
    UpdatePlayerEnginePower();
    if (added) return 1;

    // 背包满：普通装备丢弃；出厂标准引擎不允许被丢弃 → 回滚重量与槽位
    if (t == ENGINE_STANDARD) {
        g_game.player.totalWeight += g_itemConfigs[t].weight;
        *srcSlot = t;
    }
    return 0;  // 背包满 → 丢弃（重量已在上面扣过）
}

// 将指定装备槽的装备卸回背包（无空间则丢弃）；返回 1=回包成功 0=丢弃
int BackPack_UnequipItemToBag(int equipSlot) {
    return BackPack_UnequipItemToBagImpl(equipSlot, 0);
}

// 获取引擎速度加成（effectiveSpeed 计算用）
// B 方案：主槽与副槽加成叠加（副槽目前只会装引擎助推器 +2.0）
double GetEngineSpeedBonus(void) {
    double bonus = 0.0;
    switch (g_game.equippedEngine) {
        case ENGINE_STANDARD: bonus += 0.0;  break;
        case HEAVY_ENGINE:    bonus += -0.5; break;  // 重型引擎：速度-0.5
        case ENGINE_BOOSTER:  bonus += 2.0;  break;  // 引擎助推器：速度+2.0（主槽兼容旧路径）
        case RAPID_ENGINE:    bonus += 1.0;  break;  // 快速引擎：速度+1.0
        default:              break;
    }
    // 副引擎槽：助推器与主槽引擎叠加
    if (g_game.equippedSecondaryEngine == ENGINE_BOOSTER) bonus += 2.0;
    return bonus;
}

// 获取引擎射速加成倍率（1.0=无加成，1.3=+30%）
double GetEngineFireRateMultiplier(void) {
    if (g_game.equippedEngine == RAPID_ENGINE) return 1.3;
    if (g_game.equippedEngine==ENGINE_STANDARD) return 1.0;
    return 1.0;
}

// 获取武器攻击力加成（基础+装备加成）
int GetPlayerEffectiveAttack(void) {
    int atk = g_game.player.attackPower;
    if (g_game.equippedWeapon == WEAPON_FIREPOWER) atk += 5;
    return atk;
}

// ============================================================================
// P3：副装备栏养成解锁接口实现（预留）
//   副槽索引：0=副引擎 1=副武器 2=副战术
//   当前仅打通数据流：装卸流程可正常调用，但副槽运行时效果暂不叠加到
//   GetEngineSpeedBonus / GetEngineFireRateMultiplier / GetPlayerEffectiveAttack
//   后期接入时只需在上述三个 getter 末尾追加副槽读取即可。
// ============================================================================

// 查询某副槽是否已解锁（1=已解锁 0=锁定）
int IsSubBarUnlocked(int slotIdx) {
    if (slotIdx < 0 || slotIdx >= 3) return 0;
    return g_game.subBarUnlocked[slotIdx] ? 1 : 0;
}

// 解锁副槽：扣 cost 合金锭；返回 1=成功 0=已解锁/索引非法/合金锭不足
//   成功后立即写盘 profile.json，保证养成进度不丢
int UnlockSubBar(int slotIdx, int cost) {
    if (slotIdx < 0 || slotIdx >= 3) return 0;
    if (g_game.subBarUnlocked[slotIdx]) return 0;          // 已解锁
    if (g_inventory.currency < cost) return 0;              // 合金锭不足
    g_inventory.currency -= cost;
    g_game.subBarUnlocked[slotIdx] = 1;
    g_profile.subBarUnlocked[slotIdx] = 1;
    SaveProfile("profile.json");
    SaveInventory("inventory.json");
    return 1;
}

// 将背包指定槽位的装备装入对应副装备槽
//   副槽需已解锁且为空；原副槽有装备则先卸回背包；返回 1=成功
int BackPack_EquipItemToSecondaryFromSlot(int slotIdx) {
    if (slotIdx < 0 || slotIdx >= MAX_BACKPACK_SLOTS) return 0;
    BackpackSlot* slot = &g_game.backpack[slotIdx];
    if (slot->count <= 0 || slot->type == ITEM_NONE) return 0;
    if (g_itemConfigs[slot->type].cls != ITEM_CLASS_EQUIPMENT) return 0;

    int equipSlot = GetEquipmentSlot(slot->type);
    if (equipSlot < 0) return 0;
    if (!IsSubBarUnlocked(equipSlot)) return 0;  // 副槽未解锁

    // 确定目标副槽指针
    ItemType* targetSlot = NULL;
    switch (equipSlot) {
        case 0: targetSlot = &g_game.equippedSecondaryEngine;   break;
        case 1: targetSlot = &g_game.equippedSecondaryWeapon;  break;
        case 2: targetSlot = &g_game.equippedSecondaryTactical; break;
        default: return 0;
    }

    // 原副槽有装备 → 先卸回背包
    if (*targetSlot != ITEM_NONE) {
        int ok = BackPack_UnequipSecondaryItemToBag(equipSlot);
        if (!ok) return 0;  // 背包满
    }

    // 从背包取 1 件 → 装备到副槽（装备仍在坦克上：槽位转移，总重量不变，
    //   直接操作槽位而不走 RemoveAt 扣重再补回，避免补回前被下限 0 钳制）
    ItemType itemType = slot->type;
    *targetSlot = itemType;
    slot->count--;
    if (slot->count <= 0) {
        slot->type = ITEM_NONE;
        slot->count = 0;
    }
    UpdatePlayerEnginePower();
    return 1;
}

// 将指定副装备槽的装备卸回背包（无空间则丢弃）；返回 1=回包成功 0=丢弃
int BackPack_UnequipSecondaryItemToBag(int secondarySlotIdx) {
    ItemType* srcSlot = NULL;
    switch (secondarySlotIdx) {
        case 0: srcSlot = &g_game.equippedSecondaryEngine;   break;
        case 1: srcSlot = &g_game.equippedSecondaryWeapon;   break;
        case 2: srcSlot = &g_game.equippedSecondaryTactical; break;
        default: return 0;
    }
    if (*srcSlot == ITEM_NONE) return 1;
    ItemType t = *srcSlot;

    // 副槽装备从槽移回背包 → 先扣装备槽重量（AddItem 会补回背包重量，净变化为 0）
    g_game.player.totalWeight -= g_itemConfigs[t].weight;
    if (g_game.player.totalWeight < 0) g_game.player.totalWeight = 0;

    int added = BackPack_AddItem(t);
    *srcSlot = ITEM_NONE;
    UpdatePlayerEnginePower();
    if (added) return 1;
    return 0;  // 背包满 → 丢弃（重量已在上面扣过）
}

// ============================================================================
// P2：战术装备（BARRIER_BROKEN / BARRIER_FIXED / SHIELD_GENERATOR）
//   BARRIER_BROKEN  — 破损屏障部署器：3 次充能、无 CD、用后留在装备槽
//   BARRIER_FIXED   — 完好屏障部署器：无限次、有 CD（3 秒）
//   SHIELD_GENERATOR — 完好护盾防护器：间歇产生一击护盾，破后 5 秒 CD 再生
//   CONS_SHIELD     — 能量电池：拾取即获一击护盾（无再生）
// ============================================================================

// 玩家屏障参数
#define PLAYER_BARRIER_SIZE    48
#define PLAYER_BARRIER_HEALTH  20
#define PLAYER_BARRIER_DURATION 600   // 10 秒
#define PLAYER_BARRIER_COOLDOWN 180  // 3 秒（仅 BARRIER_FIXED）
#define PLAYER_MAX_BARRIERS    2      // 同时存在的屏障上限

// 初始化战术装备状态（关卡开始时调用）
void InitTacticalEquipment(void) {
    // 重置玩家屏障
    memset(g_game.playerBarriers, 0, sizeof(g_game.playerBarriers));
    g_game.playerBarrierCooldown = 0;
    g_game.playerBarrierCount = 0;

    // BARRIER_BROKEN → 初始化 3 次充能
    if (g_game.equippedTactical == BARRIER_BROKEN) {
        g_game.tacticalCharges = 3;
    } else {
        g_game.tacticalCharges = 0;
    }

    // SHIELD_GENERATOR → 关卡开局即产生护盾
    if (g_game.equippedTactical == SHIELD_GENERATOR) {
        ActivatePlayerShield();
    } else {
        g_game.playerHasShield = 0;
        g_game.player.hasShield = 0;
        g_game.player.shieldHp = 0;
        g_game.player.shieldAngle = 0;
        g_game.player.shieldRegenTimer = 0;
    }
}

// 每帧推进战术装备
void UpdateTacticalEquipment(void) {
    // 屏障冷却（仅 BARRIER_FIXED 使用）
    if (g_game.playerBarrierCooldown > 0) g_game.playerBarrierCooldown--;

    // 屏障计时
    g_game.playerBarrierCount = 0;
    for (int i = 0; i < MAX_BARRIERS; i++) {
        if (g_game.playerBarriers[i].active) {
            g_game.playerBarriers[i].timer--;
            if (g_game.playerBarriers[i].timer <= 0) {
                g_game.playerBarriers[i].active = 0;
            } else {
                g_game.playerBarrierCount++;
            }
        }
    }

    // SHIELD_GENERATOR：护盾再生（间歇产生）
    if (g_game.equippedTactical == SHIELD_GENERATOR) {
        if (g_game.player.shieldRegenTimer > 0) {
            g_game.player.shieldRegenTimer--;
            if (g_game.player.shieldRegenTimer <= 0) {
                // 冷却结束 → 重新产生护盾
                ActivatePlayerShield();
            }
        }
    }
    // 护盾朝向跟随炮管
    if (g_game.playerHasShield) {
        g_game.player.shieldAngle = (int)(g_game.player.turretAngle * 180.0 / PI);
    }
}

// BARRIER_FIXED / BARRIER_BROKEN：在鼠标指向位置投放屏障（玩家范围内）
int DeployPlayerBarrier(double targetX, double targetY) {
    ItemType tact = g_game.equippedTactical;

    if (tact == BARRIER_FIXED) {
        if (g_game.playerBarrierCooldown > 0) return 0;
    } else if (tact == BARRIER_BROKEN) {
        if (g_game.tacticalCharges <= 0) return 0;
    } else {
        return 0;  // 无战术屏障装备
    }

    if (g_game.playerBarrierCount >= PLAYER_MAX_BARRIERS) return 0;

    // 鼠标指向位置 → 计算与玩家的距离，限制在最大投放范围内
    double dx = targetX - g_game.player.x;
    double dy = targetY - g_game.player.y;
    double dist = sqrt(dx * dx + dy * dy);
    double maxRange = 200.0;  // 最大投放距离 200 像素
    double minRange = 40.0;   // 最小投放距离（不能贴脸放）

    if (dist < 1.0) dist = 1.0;
    // 距离钳制：太近则推到 minRange，太远则截到 maxRange
    double actualDist;
    if (dist < minRange) {
        actualDist = minRange;
    } else if (dist > maxRange) {
        actualDist = maxRange;
    } else {
        actualDist = dist;
    }
    double bx = g_game.player.x + (dx / dist) * actualDist;
    double by = g_game.player.y + (dy / dist) * actualDist;

    for (int i = 0; i < MAX_BARRIERS; i++) {
        if (!g_game.playerBarriers[i].active) {
            Barrier* b = &g_game.playerBarriers[i];
            b->x = bx;
            b->y = by;
            b->size = PLAYER_BARRIER_SIZE;
            b->health = PLAYER_BARRIER_HEALTH;
            b->maxHealth = PLAYER_BARRIER_HEALTH;
            b->timer = PLAYER_BARRIER_DURATION;
            b->active = 1;
            b->ownerIndex = -2;

            if (tact == BARRIER_FIXED) {
                g_game.playerBarrierCooldown = PLAYER_BARRIER_COOLDOWN;
            } else if (tact == BARRIER_BROKEN) {
                g_game.tacticalCharges--;
            }
            return 1;
        }
    }
    return 0;
}

// SHIELD_GENERATOR / CONS_SHIELD：给玩家施加一击护盾
void ActivatePlayerShield(void) {
    g_game.playerHasShield = 1;
    g_game.player.hasShield = 1;
    g_game.player.shieldHp = 1;  // 一击护盾：1=有护盾，0=无
    g_game.player.shieldRegenTimer = 0;
    g_game.player.shieldAngle = (int)(g_game.player.turretAngle * 180.0 / PI);
}

// 每帧推进敌人减速 debuff 计时：在 UpdateEnemies 之前调用，到期恢复原速
void UpdateEnemySlowDebuffs(void) {
    for (int j = 0; j < MAX_ENEMIES; j++) {
        if (g_game.enemySlowDebuffTimer[j] > 0) {
            g_game.enemySlowDebuffTimer[j]--;
            if (g_game.enemySlowDebuffTimer[j] <= 0) {
                g_game.enemySlowDebuffFactor[j] = 1.0;  // 恢复（敌人 UpdateEnemies 时若 factor=1 则不减速）
            }
        } else {
            g_game.enemySlowDebuffFactor[j] = 1.0;
        }
    }
}

// ============================================================================
// P3 掉落率调试接口（main.cpp ImGui 调试面板调用）
//   P1 时仅内存生效；P3 起直接读写 g_config.lootTables，
//   配合"保存到 config.json"按钮可持久化到硬盘。
// ============================================================================
const char* DropLoot_GetTankTypeName(int tankType) {
    switch (tankType) {
        case TANK_TYPE_NORMAL:  return u8"普通坦克";
        case TANK_TYPE_ELITE:   return u8"精英坦克";
        case TANK_TYPE_SCOUT:   return u8"侦察坦克";
        case TANK_TYPE_SUICIDE: return u8"自爆坦克";
        case TANK_TYPE_SLOWER:  return u8"减速坦克";
        case TANK_TYPE_BARRIER: return u8"壁垒坦克";
        case TANK_TYPE_SHIELD:  return u8"护盾坦克";
        default: break;
    }
    return u8"未知类型";
}

static LootEntryConfig* DropLoot_GetTable(int tankType) {
    if (tankType < 0 || tankType >= TANK_TYPE_COUNT) return NULL;
    return g_config.lootTables[tankType];
}

int DropLoot_GetEntryCount(int tankType) {
    if (tankType < 0 || tankType >= TANK_TYPE_COUNT) return 0;
    return g_config.lootEntryCount[tankType];
}

int DropLoot_GetEntry(int tankType, int idx, int* outType, int* outProb) {
    LootEntryConfig* t = DropLoot_GetTable(tankType);
    if (!t) return 0;
    int n = DropLoot_GetEntryCount(tankType);
    if (idx < 0 || idx >= n) return 0;
    if (outType) *outType = t[idx].type;
    if (outProb) *outProb = t[idx].prob;
    return 1;
}

void DropLoot_SetProb(int tankType, int idx, int prob) {
    LootEntryConfig* t = DropLoot_GetTable(tankType);
    if (!t) return;
    int n = DropLoot_GetEntryCount(tankType);
    if (idx < 0 || idx >= n) return;
    if (prob < 0) prob = 0;
    // 计算其他条目权重之和，确保总权重不超过 100
    int otherWeight = 0;
    for (int k = 0; k < n; k++) {
        if (k == idx) continue;
        otherWeight += t[k].prob;
    }
    int maxAllowed = 100 - otherWeight;
    if (maxAllowed < 0) maxAllowed = 0;
    if (prob > maxAllowed) prob = maxAllowed;
    t[idx].prob = prob;
}

int DropLoot_GetTotal(int tankType) {
    LootEntryConfig* t = DropLoot_GetTable(tankType);
    if (!t) return 0;
    int total = 0;
    for (int k = 0; t[k].type != (int)ITEM_NONE; k++) total += t[k].prob;
    if (total > 100) total = 100;
    return total;
}
