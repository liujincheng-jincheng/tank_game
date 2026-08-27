// config.h — JSON 配置系统：所有可调参数从 config.json 加载，替代 game.h 宏定义
#ifndef CONFIG_H
#define CONFIG_H

#include "game.h"  // 需要 TankType 枚举和 TANK_TYPE_COUNT

#ifdef __cplusplus
extern "C" {
#endif

// ============================================================================
// 解锁阶段配置（对应 game.c 的 CapStage / TankGradualUnlock）
// ============================================================================
typedef struct {
    int score;     // 分数门槛
    int mode;      // 0=fullCap(跨过此分后满配), 1=override(覆盖 maxOnField)
    int maxCount;  // mode=1 时使用的覆盖值
} UnlockStageConfig;

// ============================================================================
// 掉落物表（P3：概率从 game.c 硬编码搬到 config.json，调试面板可持久化）
//   每种坦克类型一张表，最多 8 条目 + ITEM_NONE 哨兵；prob 是权重非绝对概率
// ============================================================================
#define MAX_LOOT_ENTRIES_PER_TANK 8

typedef struct {
    int type;   // ItemType 枚举值（ITEM_NONE=哨兵，结束符）
    int prob;   // 权重（非绝对概率）；同表总权重 ≤ 100，超出截断
} LootEntryConfig;

// ============================================================================
// 压力曲线控制点（无尽模式：分数 → 总压力上限 + 各类型配额软上限）
//   curveInterpMode=0 时按阶梯取左侧点的值；=1 时按线性插值 pressureLimit
//   tankCounts 始终按阶梯取左侧点（离散值不插值）
// ============================================================================
#define PRESSURE_CURVE_MAX_POINTS 16

typedef struct {
    int score;              // 分数阈值（X 轴，单调递增，按升序存储）
    int pressureLimit;      // 该分数下的总压力上限（Y 轴，整数）
    int tankCounts[7];      // 各类型坦克场上软上限（按 TankType 索引，-1=不限制）
} PressureCurvePoint;

// ============================================================================
// 单种坦克类型的完整配置
//   通用字段（speed/health/attack/cooldown/cooldownJitter/pressure/maxOnField/spawnScore/spawnInterval）
//   对所有类型生效；特殊字段仅对应类型读取，其余类型忽略。
// ============================================================================
typedef struct {
    // 通用属性（原 TankRuntimeStats 数值部分）
    int speed;
    int health;
    int attack;
    int cooldown;          // 射击冷却基础值（帧）
    int cooldownJitter;    // 冷却随机抖动范围

    // 平衡属性（原 TankConfig）
    int pressure;          // 压力值权重
    int maxOnField;        // 场上同时存在硬上限
    int spawnScore;        // 无尽模式解锁分数（0=一开始就解锁）
    int spawnInterval;     // 生成间隔基准（帧）

    // 自爆坦克专属
    int suicideSpeedArmed;       // 引信激活后速度
    int suicideTriggerDist;      // 引爆触发距离
    int suicideFuseFrames;       // 引信时长（帧）
    int suicideExplosionRadius;  // 爆炸半径

    // 减速坦克专属
    int    slowerZoneRadius;        // 减速区域半径
    int    slowerZoneDuration;      // 减速区域持续时间（帧）
    double slowerSlowFactor;        // 玩家在减速区域内速度系数
    int    slowerBulletDetonateDist;// 减速弹引爆距离阈值

    // 屏障坦克专属
    int barrierDeployRadius;   // 屏障投放半径
    int barrierDeployCooldown; // 投放间隔（帧）
    int barrierHealth;         // 屏障血量
    int barrierSize;           // 屏障尺寸
    int barrierDuration;       // 屏障持续时间（帧）

    // 护盾坦克专属
    int shieldHp;              // 护盾血量
    int shieldArcAngle;        // 护盾弧形角度（度）
    int shieldRadius;          // 护盾半径（像素）
    int shieldUpdateInterval;  // 护盾朝向更新间隔（帧）
    int shieldRegenFrames;     // 护盾再生时间（帧）
} TankTypeConfig;

// ============================================================================
// 全局游戏配置（运行时可变，替代 game.h 中约 77 个平衡数值宏）
// ============================================================================
typedef struct {
    // 玩家属性
    int playerSpeed;
    int playerHealth;
    int playerAttack;

    // 子弹速度
    int bulletSpeedPlayer;
    int bulletSpeedNormal;
    int bulletSpeedElite;
    int bulletSpeedScout;
    int bulletSpeedSlower;
    int bulletSpeedDefault;

    // AI 行为参数
    int aiSafeDistance;
    int aiRetreatMargin;
    int aiSpawnClearRadius;

    // 压力系统
    int    pressureLimitLevel;   // 关卡模式固定值
    int    pressureLimitMin;     // 无尽模式最低
    int    pressureLimitMax;     // 无尽模式最高
    double spawnSpeedFactorMin;  // 生成速度因子下限
    double spawnSpeedFactorMax;  // 生成速度因子上限

    // 坦克类型配置（按 TankType 索引）
    TankTypeConfig tanks[TANK_TYPE_COUNT];

    // 解锁阶段配置（按 TankType 索引，最多 4 段）
    UnlockStageConfig unlockStages[TANK_TYPE_COUNT][4];
    int               unlockStageCount[TANK_TYPE_COUNT];
    int               normalDecayMode;  // 普通坦克是否随分数递减（1=是）

    // 压力曲线（无尽模式：score → pressureLimit + tankCounts 软上限）
    //   curvePointCount < 2 时所有读取回退到 game.c 硬编码默认值
    int                curvePointCount;                // 有效控制点数量（≤ 16）
    PressureCurvePoint curvePoints[PRESSURE_CURVE_MAX_POINTS]; // 按 score 升序
    int                curveInterpMode;                // 0=阶梯（默认），1=线性

    // P3：掉落物权重表（按 TankType 索引，每张表以 ITEM_NONE 哨兵结束）
    //   lootEntryCount[t] 记录有效条目数（不含哨兵），≤ MAX_LOOT_ENTRIES_PER_TANK
    LootEntryConfig lootTables[TANK_TYPE_COUNT][MAX_LOOT_ENTRIES_PER_TANK + 1];
    int             lootEntryCount[TANK_TYPE_COUNT];
} GameConfig;

// 曲线查询 API（game.c 中实现，供其他模块调用）
//   返回当前 score 对应的总压力上限；曲线无效时回退硬编码
int  GetPressureLimitForScore(int score);
//   返回某类型在当前 score 下的场上软上限（count 单位）；-1=不限制
int  GetCurveTankCountCapForScore(int score, TankType type);

// 全局配置实例（所有模块通过 g_config.xxx 读取配置值）
extern GameConfig g_config;

// 用内置默认值填充 g_config（值与当前 game.h 宏定义一致）
void InitDefaultConfig(void);

// 加载配置文件。文件不存在或损坏时自动创建默认配置。
// 返回 1=成功（含自动重建），0=严重错误
int LoadConfig(const char *filepath);

// 保存当前 g_config 到 JSON 文件。返回 1=成功，0=失败
int SaveConfig(const char *filepath);

// 把 g_config 的配置值同步到各个模块内部静态表（g_tankConfigs / g_tankRuntime 等）
// 在 LoadConfig 之后调用一次，也可作为 ImGui 热更新后"应用更改"按钮的回调
void ApplyConfigToGameTables(void);

#ifdef __cplusplus
}
#endif

#endif // CONFIG_H
