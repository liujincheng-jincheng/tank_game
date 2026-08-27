// game.h
#ifndef GAME_H
#define GAME_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdio.h>

// SDL3 前向声明，避免整个项目被 SDL 头文件污染
struct SDL_Renderer;
typedef struct SDL_Renderer SDL_Renderer;
#include <stdlib.h>
#include <time.h>
#include <math.h>
#include <string.h>

// ============================================================================
// Constants
// ============================================================================

#define PI 3.141592653589793238
#define WIDTH 1280
#define HEIGHT 720
#define TANK_SIZE 16
#define BULLET_SIZE 5
#define MAX_ENEMIES 10
#define ELITE_SPAWN_SCORE 1000
#define SCOUT_SPAWN_SCORE 2000
#define NORMAL_SPAWN_INTERVAL 200
#define ELITE_SPAWN_INTERVAL 300
#define SCOUT_SPAWN_INTERVAL 200
#define SLOWER_SPAWN_INTERVAL 500
#define PERMANENT_OBSTACLE_COUNT 6
#define DESTROYABLE_OBSTACLE_COUNT 8
#define MAX_BULLETS 50
#define MAX_SLOW_ZONES 64

// === 掉落物系统常量 ===
#define MAX_DROP_ITEMS 32     // 地图上同时存在的掉落物上限
#define MAX_FLOAT_TEXTS 16    // 合金锭增量跳字上限
#define MAX_TEMP_BUFFS 8      // 临时增益（加速等）上限
#define PICKUP_RADIUS 80.0    // 玩家拾取判定半径（像素）

// === P1：背包 / 弹药系统常量 ===
#define MAX_BACKPACK_SLOTS 5   // 背包初始格数（养成系统未来升级）
#define MAX_AMMO_STACK 4       // 弹药最大堆叠 4 个
#define AMMO_EXPLOSION_RADIUS 80.0  // 爆炸弹 AOE 半径（像素）
#define AMMO_SLOW_FRAMES 300   // 我方减速弹命中后减速持续（帧=5秒）
#define AMMO_SLOW_FACTOR 0.4   // 我方减速弹命中后敌人速度系数
#define AMMO_MAX_PIERCE 3      // 穿透弹最多穿透 3 个敌人
// ============================================================================
// 平衡参数（调平衡时改这里，加 buff/debuff 时可作为基础值）
// ============================================================================

// 玩家坦克
#define PLAYER_BASE_SPEED       6
#define PLAYER_BASE_HEALTH      100
#define PLAYER_BASE_ATTACK      10

// 敌人坦克 - 速度
#define ENEMY_SPEED_NORMAL      2
#define ENEMY_SPEED_ELITE       2
#define ENEMY_SPEED_SCOUT       4
#define ENEMY_SPEED_SUICIDE     7
#define ENEMY_SPEED_SUICIDE_ARMED  3
#define ENEMY_SPEED_SLOWER      1     // 减速坦克自身移动很慢

// 敌人坦克 - 血量
#define ENEMY_HEALTH_NORMAL     30
#define ENEMY_HEALTH_ELITE      80
#define ENEMY_HEALTH_SCOUT      20
#define ENEMY_HEALTH_SUICIDE    25
#define ENEMY_HEALTH_SLOWER     60    // 中等血量，作为辅助单位需保护

// 敌人坦克 - 攻击力
#define ENEMY_ATK_NORMAL        10
#define ENEMY_ATK_ELITE         25
#define ENEMY_ATK_SCOUT         10
#define ENEMY_ATK_SUICIDE       60
#define ENEMY_ATK_SLOWER        5      // 直接命中伤害低

// 敌人坦克 - 射击冷却（帧）
#define ENEMY_COOLDOWN_NORMAL   180
#define ENEMY_COOLDOWN_ELITE    150
#define ENEMY_COOLDOWN_SCOUT    40
#define ENEMY_COOLDOWN_JITTER_NORMAL  60   // + rand() % 60
#define ENEMY_COOLDOWN_JITTER_ELITE   60   // + rand() % 60
#define ENEMY_COOLDOWN_JITTER_SCOUT   30   // + rand() % 30
#define ENEMY_COOLDOWN_SLOWER   240   // 4秒一发减速弹
#define ENEMY_COOLDOWN_JITTER_SLOWER  60

// 子弹速度
#define BULLET_SPEED_PLAYER     12
#define BULLET_SPEED_NORMAL     7
#define BULLET_SPEED_ELITE      6
#define BULLET_SPEED_SCOUT      9
#define BULLET_SPEED_SLOWER     4     // 减速弹飞行慢，便于规避但有威慑
#define BULLET_SPEED_DEFAULT    7

// AI 行为参数
#define ENEMY_SAFE_DISTANCE     300
#define ENEMY_RETREAT_MARGIN    20    // 进入 safeDistance - 20 内开始后退
#define PLAYER_SPAWN_CLEAR_RADIUS 140  // 障碍物生成时避开玩家半径

// 自爆坦克参数
#define SUICIDE_TRIGGER_DIST    50
#define SUICIDE_FUSE_FRAMES     40
#define SUICIDE_EXPLOSION_RADIUS 90
#define SUICIDE_SPAWN_SCORE     3000
#define SUICIDE_SPAWN_INTERVAL  400
#define MAX_SUICIDE_ON_FIELD    1

// 减速坦克参数
#define SLOWER_SPAWN_SCORE      4500   // 高于自爆，后期辅助单位
#define MAX_SLOWER_ON_FIELD     2
#define SLOW_ZONE_RADIUS        70     // 减速区域半径
#define SLOW_ZONE_DURATION      360    // 减速区域持续时间（帧，6秒）
#define SLOW_FACTOR_PLAYER      0.35   // 玩家在减速区域内速度系数（仅对玩家生效，敌人免疫）
#define SLOW_BULLET_DETONATE_DIST 12   // 减速弹到达目标位置后的引爆距离阈值

// 屏障坦克参数
#define BARRIER_SPAWN_SCORE     6000
#define MAX_BARRIER_ON_FIELD    2
#define BARRIER_TANK_HEALTH     60
#define BARRIER_TANK_INTERVAL   600
#define BARRIER_TANK_PRESSURE   3
#define MAX_BARRIERS_PER_TANK   2       // 每台屏障坦克最多维持的屏障数
#define BARRIER_DEPLOY_RADIUS   100     // 屏障投放半径（玩家前方距离，接受突脸）
#define BARRIER_DEPLOY_COOLDOWN 300     // 投放间隔（帧，5秒）
#define BARRIER_HEALTH          30      // 屏障血量
#define BARRIER_SIZE            48      // 屏障尺寸
#define BARRIER_DURATION        600     // 屏障持续时间（帧，10秒）
#define MAX_BARRIERS            (MAX_ENEMIES * MAX_BARRIERS_PER_TANK)  // 屏障总上限

// 护盾坦克参数
#define SHIELD_SPAWN_SCORE      8000
#define MAX_SHIELD_TANK_ON_FIELD 2
#define SHIELD_TANK_HEALTH      80
#define SHIELD_TANK_SPEED       1       // 极慢漂移（速度0.5左右，使用时除以2）
#define SHIELD_TANK_INTERVAL    600
#define SHIELD_TANK_PRESSURE    3
#define SHIELD_HEALTH           30      // 护盾血量
#define SHIELD_ARC_ANGLE        120     // 护盾弧形角度（度）
#define SHIELD_RADIUS           22      // 护盾半径（像素）
#define SHIELD_UPDATE_INTERVAL  30      // 护盾朝向更新间隔（帧）
#define SHIELD_REGEN_FRAMES     300     // 护盾再生时间（帧，5秒）
#define MAX_SHIELDS_PER_TANK    3       // 每台护盾坦克最多维持的护盾数
#define SHIELD_COOLDOWN_NORMAL  120     // 护盾坦克普通射击冷却（帧，2秒）
#define SHIELD_COOLDOWN_JITTER  40

// ============================================================================
// 压力值系统
// ============================================================================

// 压力值权重
#define PRESSURE_NORMAL     1
#define PRESSURE_ELITE      2
#define PRESSURE_SCOUT      3
#define PRESSURE_SUICIDE    2
#define PRESSURE_SLOWER     3       // 中等偏高，作为辅助单位
#define PRESSURE_BARRIER    3       // 战术单位，战场控制
#define PRESSURE_SHIELD     3       // 战术单位，单体保护

// 单类型数量上限（防止单刷）
#define MAX_NORMAL_ON_FIELD    5
#define MAX_ELITE_ON_FIELD     3
#define MAX_SCOUT_ON_FIELD     3

// 总压力上限
#define PRESSURE_LIMIT_LEVEL    10   // 关卡模式固定值
#define PRESSURE_LIMIT_MIN      5    // 无尽模式最低
#define PRESSURE_LIMIT_MAX      14   // 无尽模式最高

// 生成速度因子范围
#define SPAWN_SPEED_FACTOR_MIN   0.5
#define SPAWN_SPEED_FACTOR_MAX   1.5

// ============================================================================
// Enumerations
// ============================================================================

// Game state
typedef enum {
	GAME_STATE_MENU = 0,
	GAME_STATE_PLAYING = 1,
	GAME_STATE_OVER = 2,
	GAME_STATE_LEVEL_SELECT = 3,
	GAME_STATE_LEVEL_COMPLETE = 4,
	GAME_STATE_PAUSED = 5,
	GAME_STATE_DEV_OPTIONS = 6,   // 开发者选项
	GAME_STATE_MENU_3D = 7,      // 3D 展示独立页面
	GAME_STATE_ENEMY_PEDIA = 8,  // 敌人图鉴
	GAME_STATE_PROFILE = 9       // 养成升级
} GameState;

// Game mode
typedef enum {
	GAME_MODE_ENDLESS = 0,
	GAME_MODE_LEVEL = 1
} GameMode;

// 坦克类型
typedef enum {
	TANK_TYPE_NORMAL = 0,
	TANK_TYPE_ELITE = 1,
	TANK_TYPE_SCOUT = 2,
	TANK_TYPE_SUICIDE = 3,
	TANK_TYPE_SLOWER = 4,
	TANK_TYPE_BARRIER = 5,
	TANK_TYPE_SHIELD = 6,
	TANK_TYPE_COUNT          // 哨兵，自动等于类型总数，用于遍历
} TankType;

// 坦克基础属性配置（数据驱动，新增类型只需在 g_tankConfigs 加一行）
typedef struct {
	int pressure;        // 压力值权重
	int maxOnField;      // 场上同时存在硬上限
	int spawnScore;      // 无尽模式解锁分数（0=一开始就解锁）
	int spawnInterval;   // 生成间隔基准（帧）
} TankConfig;

// 全局坦克配置表，按 TankType 索引（非 const，可通过 LoadConfig/ApplyConfigToGameTables 热更新）
extern TankConfig g_tankConfigs[TANK_TYPE_COUNT];

// 按 TankType 查询配置，类型非法返回 NULL
const TankConfig* GetTankConfig(TankType type);

// Win condition
typedef enum {
	WIN_CONDITION_SCORE = 0,
	WIN_CONDITION_KILL_ALL = 1,
	WIN_CONDITION_DEFEAT_BOSS = 2
} WinCondition;

// ============================================================================
// Structure definitions
// ============================================================================

#define MAX_CRACKS_PER_OBSTACLE 8

typedef struct {
	int x, y;
	int width, height;
	int health;
	int maxHealth;
	int type;
	int crackSeed[MAX_CRACKS_PER_OBSTACLE][4];
	int crackCount;
	int cracksGenerated;
} Obstacle;

typedef struct {
	int x, y;
	int width, height;
	int type;
	int health;
	int maxHealth;
	int destroyed;  // 1=被破障装置摧毁，本帧不再阻挡
} PermanentObstacle;

typedef struct {
	double x, y;
	double angle;        // 车身/移动方向
	double turretAngle;  // 炮管方向（绘制与射击用）
	double enginePower;  // 引擎功率数值
	int speed;
	int health;
	int maxHealth;
	int cooldown;
	TankType tankType;
	int attackPower;

	// 护盾系统
	int hasShield;       // 是否有护盾
	int shieldHp;        // 护盾当前血量
	int shieldAngle;     // 护盾朝向（度，0=上，90=右，180=下，270=左）
	int shieldUpdateTimer; // 护盾朝向更新计时器
	int shieldRegenTimer;  // 护盾再生倒计时（>0表示再生中）
	int shieldOwnerIndex;  // 护盾归属的护盾坦克索引（-1=自身）

	// C++ 行为组件 opaque 指针（C 侧不感知对象布局，由 enemy_behavior.cpp 管理）
	// 由 SpawnSpecificTank 创建，由 CheckCollisions 死亡分支或 ResetGame 销毁
	void* behavior;

	// === 重量系统（仅玩家使用，敌人忽略）===
	// 每帧由 UpdatePlayerEffectiveSpeed 计算 effectiveSpeed；
	// 无尽模式强制锁定（engineLevel=0 / totalWeight=2.5 / effectiveSpeed=6.0）
	int    engineLevel;     // 引擎等级 0~6（关卡模式从 profile.json 继承）
	double totalWeight;     // 总重量（吨，空车 2.5；未来配件累加入口）
	double effectiveSpeed; // 有效速度（玩家移动实际用此值，敌人继续用 speed）
} Tank;

/* 敌人更新公共上下文（移动/攻击/特殊组件共享，避免重复计算）
   由 UpdateEnemies 打包，传入 EnemyBehavior_Update。
   从 enemy_ai.c 提升至 game.h，供 C/C++ 行为组件接口共享。 */
typedef struct {
    double distance;    /* hypot(dx, dy) 玩家距离 */
    double targetAngle; /* atan2(dy, dx) 朝向玩家角度 */
    int safeDistance;   /* g_config.aiSafeDistance */
    double oldX;        /* enemy.x 原值，用于卡住检测 */
    double oldY;        /* enemy.y 原值 */
} EnemyUpdateCtx;

typedef struct {
	double x, y;
	double angle;
	int speed;
	int active;
	int isPlayer;
	TankType bulletType;
	int shooterIndex;
	int isSlow;        // 1=减速弹，到达目标位置后引爆生成减速区域（敌方原字段，保留兼容）
	double targetX;    // 减速弹锁定目标位置（索敌）
	double targetY;
	int hasTarget;     // 是否已锁定目标

	// === P1：我方特殊弹药属性 ===
	int isAmmoExplosive;  // 1=我方爆炸弹（命中AOE）
	int isAmmoSlow;       // 1=我方减速弹（命中对敌人加减速debuff，与敌方isSlow区分）
	int isAmmoPierce;     // 1=我方穿透弹（穿透 AMMO_MAX_PIERCE 个敌人）
	int pierceRemaining;  // 穿透弹剩余可穿透敌人数
} Bullet;

// 减速区域（减速弹命中后产生）
typedef struct {
	double x, y;
	double radius;
	int timer;        // 剩余帧数
	int active;
} SlowZone;

// 屏障（屏障坦克投放的可破坏障碍物）
typedef struct {
	double x, y;
	int size;
	int health;
	int maxHealth;
	int timer;        // 剩余持续帧数
	int active;
	int ownerIndex;   // 所属屏障坦克的敌人索引
} Barrier;

// 友方护盾（由护盾坦克分配给友方坦克的弧形保护）
typedef struct {
	double x, y;
	int health;
	int maxHealth;
	int angle;        // 朝向角度（度）
	int updateTimer;  // 朝向更新倒计时
	int regenTimer;   // 再生倒计时
	int active;
	int targetIndex;  // 受保护的敌人索引（-1=自身）
	int ownerIndex;   // 所属护盾坦克的敌人索引
} Shield;

// 护盾池上限（每台护盾坦克最多 MAX_SHIELDS_PER_TANK 个）
#define MAX_SHIELDS_POOL (MAX_ENEMIES * MAX_SHIELDS_PER_TANK)

// 关卡数据结构
typedef struct {
	int levelNumber;
	char name[50];
	int normalTanks;
	int eliteTanks;
	int scoutTanks;
	int suicideTanks;
	int slowerTanks;
	int hasBoss;
	int bossType;
	int spawnInterval;
	WinCondition winCondition;
	int targetScore;
	char description[100];

	// 额外字段
	int completed;      // 是否已完成
	int unlocked;       // 是否已解锁
	int difficulty;     // 难度等级 1-5
	int recommendedLevel; // 推荐等级

} Level;

// ============================================================================
// 波次系统结构
// ============================================================================

#define MAX_WAVES 5

typedef struct {
	int waveNumber;          // 波次编号
	int normalTanks;         // 该波普通坦克数
	int eliteTanks;          // 该波精英坦克数
	int scoutTanks;          // 该波侦察坦克数
	int suicideTanks;        // 自爆坦克数量
	int slowerTanks;         // 减速坦克数量
	int totalTanks;          // 总的数量
	int spawnedTanks;        // 已生成的敌人数量
	int waveCompleted;       // 波次是否完成
} Wave;

// ============================================================================
// 掉落物系统：枚举 + 结构体
// ============================================================================

typedef enum {
    ITEM_NONE = 0,
    CONS_HEAL_S,        // 维修套件 10HP
    CONS_HEAL_M,        // 标准维修套件 15HP
    CONS_HEAL_L,        // 高级维修套件 20HP
    CONS_SHIELD,        // 能量电池 +1 层护盾
    CONS_SPEED,         // 高性能燃油 5秒移速×1.5
    CURRENCY_SMALL,     // 合金锭 +10
    CURRENCY_MEDIUM,    // 合金锭 +25
    CURRENCY_LARGE,     // 合金锭 +50
    // === P1：弹药类 ===
    AMMO_EXPLOSIVE,     // 爆炸弹（1发 AOE）
    AMMO_SLOW,          // 减速弹（1发 敌人减速）
    AMMO_PIERCE,        // 穿透弹（1发 穿透3敌）
    // === P2：装备类 ===
	ENGINE_STANDARD,    // 标准引擎（初始化载重1t）
    WEAPON_FIREPOWER,   // 火力增强器（攻击力+5）
    HEAVY_ENGINE,       // 重型引擎（载重+5t，速度-0.5）
    ENGINE_BOOSTER,     // 引擎助推器（速度+2.0）
    RAPID_ENGINE,       // 快速引擎（速度+1.0，射速+30%）
    BARRIER_BROKEN,     // 破障装置（P2战术：可破坏障碍物）
    BARRIER_FIXED,       // 固定屏障（P2战术：展开屏障）
    SHIELD_GENERATOR,   // 护盾发生器（P2战术：开局自带1层护盾）
    ITEM_TYPE_COUNT     // 哨兵：后续加物品插到 ITEM_TYPE_COUNT 前
} ItemType;

typedef enum {
    ITEM_CLASS_CONSUMABLE = 0,   // 拾取即用（即时）
    ITEM_CLASS_CURRENCY,         // 直接入账（合金锭）
    ITEM_CLASS_AMMO,             // P1：弹药类（占背包、可堆叠）
    ITEM_CLASS_EQUIPMENT,        // P2：装备类（引擎/武器/战术）
} ItemClass;

// 单件掉落物（地图上的实例）
typedef struct {
    int active;
    ItemType type;
    double x, y;
    int lifeFrames;   // 剩余生存帧（0=永久，默认 10 秒 = 600 帧）
} DropItem;

// 合金锭增量跳字（+N 绿色跳字）
typedef struct {
    int active;
    int amount;
    double x, y;        // 屏幕坐标（不是世界坐标）
    int lifeFrames;
} CurrencyFloatText;

// 临时增益（BUFF）
typedef enum {
    BUFF_NONE = 0,
    BUFF_SPEED_MUL_15,  // 高性能燃油 移速×1.5
} BuffType;

typedef struct {
    int active;
    BuffType type;
    int endFrame;       // 到期帧（g_game.elapsedFrames >= endFrame 失效）
    double value;       // 数值（如 1.5）
} TempBuff;

// 物品静态配置表（g_itemConfigs[ITEM_TYPE_COUNT]，game.c 定义，graphics.c 要读取颜色所以声明）
typedef struct {
    const char* name;   // UI 名
    ItemClass cls;
    int value;          // 数值（HP 量 / 合金锭数 / BUFF 存 0，持续时间在 durationFrames）
    int durationFrames; // 持续时间（0=即时）
    unsigned char r, g, b; // 掉落物方块颜色
    int rarity;         // 0 常见 1 普通 2 稀有 3 传说
    double weight;      // P1：重量（吨，弹药/装备类累加到玩家 totalWeight；消耗品/货币=0）
    int stackMax;       // P1：最大堆叠数（1=不可堆叠，4=弹药类）
} ItemConfig;

// ============================================================================
// P1：背包 + 弹药装备槽 + 敌人减速 debuff 结构
// ============================================================================

// 背包单格（可堆叠）
typedef struct {
    ItemType type;    // ITEM_NONE = 空格
    int count;        // 堆叠数量（0=空）
} BackpackSlot;

extern ItemConfig g_itemConfigs[ITEM_TYPE_COUNT];

// ============================================================================
// P1：弹药爆炸池（爆炸弹命中 AOE 动画 + 伤害）
// ============================================================================
#define MAX_AMMO_EXPLOSIONS 16
typedef struct AmmoExplosion {
	double x, y;
	double radius;        // AOE 半径（绘制缩放参考，可忽略）
	int    timer;         // 剩余帧数（0=未激活），总 30 帧
	int    attackPower;   // 冗余，供调试
} AmmoExplosion;

// ============================================================================
// Global game state structure
// ============================================================================

typedef struct {
	// Core game state
	GameState state;
	GameMode mode;
	int paused;
	int gameOver;
	int score;
	int highScore;

	// Player and enemies
	Tank player;
	Tank enemies[MAX_ENEMIES];
	int enemyCount;

	// Bullet system
	Bullet bullets[MAX_BULLETS];

	// Mouse input
	int mouseX, mouseY;

	// Spawn timers
	int normalSpawnTimer;
	int eliteSpawnTimer;
	int scoutSpawnTimer;

	// 敌人AI状态
	int scoutDodgeState[MAX_ENEMIES];
	int scoutDodgeTimer[MAX_ENEMIES];
	double scoutDodgeAngle[MAX_ENEMIES];
	int scoutDodgeCooldown[MAX_ENEMIES];

	// 自爆坦克状态
	int suicideFuse[MAX_ENEMIES];
	int suicideArmed[MAX_ENEMIES];
	int suicideExplosionTimer[MAX_ENEMIES];
	double explosionX[MAX_ENEMIES];
	double explosionY[MAX_ENEMIES];
	int explosionActive[MAX_ENEMIES];
	int suicideSpawnTimer;

	// P1：弹药爆炸视觉池（爆炸弹命中 AOE 动画，独立于自爆坦克爆炸槽）
	AmmoExplosion ammoExplosions[MAX_AMMO_EXPLOSIONS];

	// 减速坦克状态
	SlowZone slowZones[MAX_SLOW_ZONES];    // 减速区域池
	int slowerSpawnCooldown;                // 减速坦克生成冷却

	// 屏障系统
	Barrier barriers[MAX_BARRIERS];         // 屏障池
	int barrierDeployCooldown[MAX_ENEMIES]; // 每台敌人屏障投放冷却
	int barrierSpawnCooldown;               // 屏障坦克生成冷却

	// 护盾系统
	Shield shields[MAX_SHIELDS_POOL];       // 友方护盾池
	int shieldAssignCooldown[MAX_ENEMIES];  // 每台护盾坦克分配冷却
	int shieldSpawnCooldown;                // 护盾坦克生成冷却
	int shieldUnlocked;

	// Obstacle system
	PermanentObstacle permanentObstacles[PERMANENT_OBSTACLE_COUNT];
	Obstacle destroyableObstacles[DESTROYABLE_OBSTACLE_COUNT];

	// Level system
	Level levels[20];
	int totalLevels;
	int currentLevelIndex;
	Level currentLevel;

	// Unlock system
	int unlockMessageTimer;
	char unlockMessage[100];
	int showUnlockMessage;
	int eliteUnlocked;
	int scoutUnlocked;
	int suicideUnlocked;
	int slowerUnlocked;
	int barrierUnlocked;
	int newlyUnlockedType;  // 刚解锁的坦克类型，TANK_TYPE_COUNT=无待生成
	int showDebugInfo;      // 开发者选项：显示调试信息（分数/压力值等）
	float gameSpeed;        // 游戏速度倍率（0.5f ~ 2.0f）

	// Level progress tracking
	int levelsCompleted;
	int levelsUnlocked;

	// Wave system state data
	Wave waves[MAX_WAVES];
	int currentWave;
	int totalWaves;
	int waveSpawnTimer;
	int waveCooldownTimer;
	int allWavesCompleted;

	// === 掉落物系统（P0 MVP：消耗品+货币）===
	DropItem drops[MAX_DROP_ITEMS];           // 地图掉落物实例
	CurrencyFloatText currencyFloats[MAX_FLOAT_TEXTS]; // 合金锭跳字
	int currency;                             // 合金锭（无尽模式=本局独立；关卡模式=存档副本）
	TempBuff buffs[MAX_TEMP_BUFFS];          // 临时 BUFF 数组
	int elapsedFrames;                        // 全局经过帧计数（BUFF 到期 / 物品倒计时）

	// === P1：背包 / 弹药装备槽 / 敌人减速 debuff ===
	BackpackSlot backpack[MAX_BACKPACK_SLOTS];   // 背包（5 格，可堆叠）
	ItemType equippedAmmo;                       // 玩家当前装备的特殊弹药（ITEM_NONE=普通弹）
	int enemySlowDebuffTimer[MAX_ENEMIES];       // 每个敌人被我方减速弹命中后的减速剩余帧
	double enemySlowDebuffFactor[MAX_ENEMIES];   // 每个敌人对应的减速系数（命中后=AMMO_SLOW_FACTOR）

	// === P2：装备槽（引擎/武器/战术）===
	ItemType equippedEngine;                     // 引擎槽（HEAVY_ENGINE/ENGINE_BOOSTER/RAPID_ENGINE）
	ItemType equippedWeapon;                     // 武器槽（WEAPON_FIREPOWER）
	ItemType equippedTactical;                   // 战术槽（BARRIER_BROKEN/BARRIER_FIXED/SHIELD_GENERATOR）

	// === P3：副装备栏养成解锁接口预留 ===
	//   设计：主装备栏初始全解锁；副装备栏通过养成系统消耗合金锭解锁
	//   解锁状态存 profile.json（subBarUnlocked[3]），运行时镜像到 g_game
	//   subBarUnlocked[i]：0=副引擎槽 1=副武器槽 2=副战术槽；1=已解锁 0=锁定
	//   副槽运行时效果暂不生效（仅预留数据结构 + 装卸流程），后期接入属性叠加
	ItemType equippedSecondaryEngine;             // 副引擎槽（养成解锁后可装第二引擎）
	ItemType equippedSecondaryWeapon;             // 副武器槽
	ItemType equippedSecondaryTactical;           // 副战术槽
	int      subBarUnlocked[3];                   // 副栏解锁状态 [引擎/武器/战术]，1=已解锁

	// === P2：玩家战术装备运行时状态 ===
	Barrier playerBarriers[MAX_BARRIERS];       // 玩家投放的屏障
	int playerBarrierCooldown;                   // 玩家屏障投放冷却（BARRIER_FIXED）
	int playerBarrierCount;                     // 当前有效屏障数
	int playerHasShield;                        // 玩家是否有护盾（CONS_SHIELD / SHIELD_GENERATOR）
	int tacticalCharges;                         // 战术装备充能数（BARRIER_BROKEN 用 3 次）
	int savedTacticalCharges;                    // 卸下时保存的充能数（防重装刷新）
} GameContext;

// ============================================================================
// Global game context declaration
// ============================================================================

extern GameContext g_game;

// ============================================================================
// Function declarations
// ============================================================================

// Game state management
void GameState_Init(void);
void GameState_Reset(void);
const char* GameState_GetStateName(GameState state);
const char* GameState_GetModeName(GameMode mode);

// Game logic
void InitGame(void);
void UpdateBullets(void);
void UpdateEnemies(void);
void CheckCollisions(void);
int CheckTankObstacleCollision(Tank tank);
int CheckRectObstacleCollision(Tank tank);
int GetCircleCollisionNormal(Tank* tank, double* nx, double* ny);
void ResolveCirclePenetration(Tank* tank);
void ResolveRectPenetration(Tank* tank);
void FireBullet(Tank* tank, int isPlayer);
void ApplyExplosionDamage(double x, double y, double radius, int damage, int isPlayer);
// P1：触发爆炸弹 AOE（造成伤害 + 启动爆炸动画）
void TriggerAmmoExplosion(double x, double y, double radius, int damage);
// P1：推进所有弹药爆炸动画计时器（每帧调用）
void UpdateAmmoExplosions(void);
void UpdateSlowZones(void);
void CreateSlowZone(double x, double y);
int IsInSlowZone(double x, double y);
double GetPlayerSpeedInSlowZone(void);

// 屏障系统
void UpdateBarriers(void);
void DeployBarrier(int ownerIndex);
void InitBarriers(void);
int CheckTankBarrierCollision(Tank tank);
int CheckRectBarrierCollision(Tank tank);
int GetCircleBarrierCollisionNormal(Tank* tank, double* nx, double* ny);
void ResolveCircleBarrierPenetration(Tank* tank);
int CountActiveBarriersOfOwner(int ownerIndex);
int CountAllActiveBarriers(void);

// 护盾系统
void InitShields(void);
void UpdateShields(void);
int AssignShield(int ownerIndex, int targetIndex);
void RemoveShieldByTarget(int targetIndex);
void RemoveShieldsOfOwner(int ownerIndex);
int CountActiveShieldsOfOwner(int ownerIndex);
int CountActiveShieldsOnTarget(int targetIndex);
int GetShieldHit(double bx, double by, int targetIndex, int dmg);

// 生成概率查询（调试用）
int CalcSpawnWeights(int* weights, int* total);
double GetSpawnProbability(TankType type);

// 敌人AI相关函数
void SpawnNormalTank(void);
void SpawnEliteTank(void);
void SpawnScoutTank(void);
void SpawnSuicideTank(void);
void SpawnSlowerTank(void);
void SpawnBarrierTank(void);
void SpawnShieldTank(void);
/* 上帝模式：无视分数/解锁/场上数量上限强制刷怪（调试用） */
void GodSpawnTank(TankType type);
/* AI 可视化 getter（调试用） */
int NavDebug_GetCellSize(void);
int NavDebug_GetCols(void);
int NavDebug_GetRows(void);
const unsigned char* NavDebug_GetGrid(void);
int NavDebug_GetEnemyPath(int enemyIdx, int* outLen, int* outPos,
                          const int** outX, const int** outY);
int NavDebug_GetWallState(int enemyIdx);
void EnsureNavGridBuilt(void);
void SpawnLevelTanks(void);
int CountTankType(TankType tankType);
int ShouldDodgeBullet(Tank enemy);
void SetDodgeDirection(int enemyIndex);
void UpdateSuicideEnemies(void);

// 压力值系统
double GetTankPressure(TankType type);
double GetCurrentPressure(void);
int GetPressureLimit(void);
double GetTypePressureCap(TankType type);
double CountTypePressure(TankType type);
double GetSpawnSpeedFactor(void);
int GetSpawnInterval(TankType type);
int CanSpawnTank(TankType type);

// Level system
void InitLevels(void);
void AddLevel(int levelNum, const char* name, int normal, int elite, int scout, int suicide,
              int interval, WinCondition winCondition, int targetScore, const char* desc);
void InitEndlessGame(void);
void InitLevelGame(int levelIndex);
void ResetPlayerToConfig(void);

// === 重量系统 ===
// 每帧计算玩家有效速度。无尽模式直接锁定 6.0，关卡模式按公式计算。
// 在 UpdateGameLogic 开头、玩家移动逻辑之前调用。
void UpdatePlayerEffectiveSpeed(void);

// 计算当前引擎总功率（kW）= 主引擎槽 + 副引擎槽 value 之和，写入 player.enginePower
void UpdatePlayerEnginePower(void);

// HUD 显示玩家速度/引擎功率/总重量（graphics.c 实现）
void DrawPlayerSpeedStatus(SDL_Renderer* r);

// === 掉落物系统（P0 MVP）===
// 敌亡生成掉落（坦克类型 + 死亡坐标）
void GenerateEnemyDrop(TankType tankType, double x, double y);
// 玩家拾取判定（玩家坐标 + 屏幕鼠标坐标），返回是否点中了某物品
int TryPickUpDrop(double playerX, double playerY, double mouseLogicalX, double mouseLogicalY, int *pickedIdx_out);
// 物品生命倒计时 + 自然消失
void UpdateDrops(void);
// BUFF 计时 + 移除过期
void UpdateBuffs(void);
// 获取当前所有活跃 BUFF 的复合移速倍率
double GetPlayerBuffSpeedMultiplier(void);
// 渲染掉落物方块（拾取半径内画高亮青色环；鼠标悬停画 Tooltip，使用 g_game.mouseX/Y）
void DrawDrops(SDL_Renderer* r);
// 渲染合金锭跳字 + HUD 左上合金锭行（并入左上重排，由 DrawPlayerHealthBar 调用）
void DrawCurrencyHUD(SDL_Renderer* r);
// 渲染 BUFF 图标区（HUD 左上，由 DrawPlayerHealthBar 调用）
void DrawBuffIcons(SDL_Renderer* r);

// === P1：背包 / 装备槽系统 ===
// 拾取后尝试将物品放入背包（找同类型未满的槽，否则找空槽）；返回成功加入数量（0或1）
int BackPack_AddItem(ItemType type);
// 从指定槽位移除 count 个；返回实际移除量（丢弃传 1）
int BackPack_RemoveAt(int slotIdx, int count);
// 将 slotIdx 的 1 发弹药装入装备槽；装备槽原本有弹则先卸回背包（无空间失败）；返回 1=成功
int BackPack_EquipAmmoFromSlot(int slotIdx);
// 把装备槽弹药卸回背包（找不到空间则丢弃）；返回 1=回包成功 0=丢弃
int BackPack_UnequipAmmoToBag(void);
// F 键快速装弹：从背包找第一个 ITEM_CLASS_AMMO 类型格，装 1 发；返回 1=成功
int BackPack_QuickEquipFirstAmmo(void);

// === P2：装备系统 ===
// 判断物品类型属于哪个装备槽（0=引擎 1=武器 2=战术 -1=非装备）
int GetEquipmentSlot(ItemType type);
// 将背包指定槽位的装备装入对应装备槽；原槽有装备则先卸回背包；返回 1=成功
int BackPack_EquipItemFromSlot(int slotIdx);
// 将指定装备槽的装备卸回背包（无空间则丢弃）；返回 1=回包成功 0=丢弃
int BackPack_UnequipItemToBag(int equipSlot);  // 0=engine 1=weapon 2=tactical
// 获取引擎速度加成（effectiveSpeed 计算用）
double GetEngineSpeedBonus(void);
// 获取引擎射速加成倍率（1.0=无加成，1.3=+30%）
double GetEngineFireRateMultiplier(void);
// 获取武器攻击力加成（基础+装备加成）
int GetPlayerEffectiveAttack(void);

// === P3：副装备栏养成解锁接口（预留） ===
//   副槽索引：0=副引擎 1=副武器 2=副战术
//   解锁条件由 profile.json 的 subBarUnlocked[] 控制（养成系统消耗合金锭解锁）
//   UnlockSubBar：消耗合金锭解锁指定副槽；返回 1=成功 0=未解锁/合金锭不足
//   注意：当前仅预留数据结构与装卸流程，副槽运行时效果暂不叠加到属性
int  UnlockSubBar(int slotIdx, int cost);
// 将背包指定槽位的装备装入副装备槽；副槽需已解锁且为空；返回 1=成功
int  BackPack_EquipItemToSecondaryFromSlot(int slotIdx);
// 将指定副装备槽的装备卸回背包（无空间则丢弃）；返回 1=回包成功 0=丢弃
int  BackPack_UnequipSecondaryItemToBag(int secondarySlotIdx);  // 0=engine 1=weapon 2=tactical
// 查询某副槽是否已解锁（1=已解锁 0=锁定）
int  IsSubBarUnlocked(int slotIdx);

// P1：右下 HUD 绘制装备弹药槽（graphics.c 实现）
void DrawEquippedAmmoHUD(SDL_Renderer* r);
// P2：右下 HUD 绘制装备槽（引擎/武器/战术）
void DrawEquipmentSlotsHUD(SDL_Renderer* r);
// P2：右下 HUD 绘制战术装备运行时状态（屏障数/护盾/冷却）
void DrawTacticalHUD(SDL_Renderer* r);

// === P2：战术装备运行时逻辑 ===
// 初始化战术装备状态（关卡开始时调用：屏障冷却、护盾初始化等）
void InitTacticalEquipment(void);
// 每帧推进战术装备（屏障计时、护盾再生等）
void UpdateTacticalEquipment(void);
// BARRIER_FIXED / BARRIER_BROKEN：在鼠标指向位置投放屏障（玩家范围内）；返回 1=成功
int DeployPlayerBarrier(double targetX, double targetY);
// SHIELD_GENERATOR：给玩家施加一击护盾
void ActivatePlayerShield(void);

// P1：通用彩色文字绘制（graphics.c 实现；fontIndex 0=常规 1=粗体）
void DrawTextColored(SDL_Renderer* r, float x, float y, float fontSize, int fontIndex,
                     unsigned char cr, unsigned char cg, unsigned char cb, const char* text);

// P1：每帧推进敌人减速 debuff 计时（game.c 实现，在 UpdateEnemies 之前调用）
void UpdateEnemySlowDebuffs(void);

// P1：掉落权重调试接口（game.c 实现，main.cpp ImGui 面板用）
//   返回该坦克类型中文显示名（静态字符串，不释放）
const char* DropLoot_GetTankTypeName(int tankType);
//   返回该坦克类型掉落条目数（不含 ITEM_NONE 结束符）
int DropLoot_GetEntryCount(int tankType);
//   读取第 idx 条：*outType 得物品类型，*outWeight 得权重值；return 0=失败 1=成功
int DropLoot_GetEntry(int tankType, int idx, int* outType, int* outWeight);
//   写回第 idx 条权重；weight 会 clamp 到 [0,100]
void DropLoot_SetProb(int tankType, int idx, int weight);
//   该坦克类型当前掉落总权重（≤100，超出截断，剩余为不掉落）
int DropLoot_GetTotal(int tankType);

// 敌人图鉴 / 养成界面：清屏 + 背景，实际 UI 由 ImGui 窗口绘制（同 DEV_OPTIONS 模式）
void DrawEnemyPedia(SDL_Renderer* r);
void DrawProfileScreen(SDL_Renderer* r);
void GameState_ApplyCommandLineArgs(int argc, char* argv[]);
void StartLevel(int levelIndex);
void CheckEndlessWinCondition(void);
void CheckLevelWinCondition(void);

// Obstacle system
void InitPermanentObstacles(void);
void InitDestroyableObstacles(void);

// Graphics system
void InitFonts(void);
void InitPlayerTankTexture(SDL_Renderer* renderer);
void CleanupPlayerTankTexture(void);
void DrawGame(SDL_Renderer* renderer);
void DrawTank(SDL_Renderer* renderer, Tank tank, int isPlayer, int enemyIndex);
void DrawBullet(SDL_Renderer* renderer, Bullet bullet);
void DrawExplosion(SDL_Renderer* renderer, double x, double y, int frame, int totalFrames);
void DrawObstacle(SDL_Renderer* renderer, Obstacle obs);
void DrawPermanentObstacle(SDL_Renderer* renderer, PermanentObstacle obs);
void DrawMainMenu(SDL_Renderer* renderer);
void DrawMenu3DOverlay(SDL_Renderer* renderer);
void MenuRippleTrigger(float x, float y);
/* 主菜单是否有正在扩散的涟漪（用于 needRedraw 判断，避免静态菜单冻结动画） */
int MenuHasActiveRipples(void);
void DrawGameOverScreen(SDL_Renderer* renderer);
void DrawGameUI(SDL_Renderer* renderer);
void DrawPauseScreen(SDL_Renderer* renderer);
void DrawLevelSelect(SDL_Renderer* renderer);
void DrawDevOptions(SDL_Renderer* renderer);
void DrawLevelUI(SDL_Renderer* renderer);
void DrawPlayerHealthBar(SDL_Renderer* renderer);
void DrawEndlessUI(SDL_Renderer* renderer);

// Helper functions
void UpdateUnlockMessage(void);

// Wave system
void InitWaveSystem(void);
void SetupWavesForLevel(Level* level);
void SpawnCurrentWave(void);
void UpdateWaveSystem(void);
void DrawWaveInfo(SDL_Renderer* renderer);
const char* GetWaveStatusText(void);

#ifdef __cplusplus
}
#endif

#endif // GAME_H
