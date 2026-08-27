// enemy_behavior.cpp — 敌人 AI 行为组件的 C++ 实现
//
// 架构：
//   - 三大独立空基类：IMoveBehavior / IAttackBehavior / ISpecialBehavior（纯虚接口）
//   - 函数指针组件 CFnMove/CFnAttack/CFnSpecial：承载 enemy_ai.c 中拆分后的 C 函数
//   - 组合类 CEnemyBehavior：持有三类基类指针，update 按"移动 → 攻击 → 特殊"
//     固定顺序调用，保证 rand() 调用序列与原版 g_tankUpdateFns 完全一致
//
// 扩展性：
//   - 新增敌人类型只需在 EnemyBehavior_Create 的 switch 加一个 case，组合已有组件
//   - 未来可由 config.json 的 moveBehaviorId/attackBehaviorId/specialBehaviorId 驱动
//     组件查找（预留接口，当前用 tankType 硬映射）
//   - 未来 Boss/肉鸽可继承三大基类实现自定义组件，零侵入接入
#include "enemy_behavior.h"
#include "enemy_ai.h"
#include "game.h"  // g_game, MAX_ENEMIES, EnemyUpdateCtx
#include "config.h" // g_config

// ============================================================================
// 三大行为基类（独立空接口，纯虚 update）
// ============================================================================
class IMoveBehavior {
public:
    virtual ~IMoveBehavior() {}
    virtual void update(int i, const EnemyUpdateCtx* ctx) = 0;
};

class IAttackBehavior {
public:
    virtual ~IAttackBehavior() {}
    virtual void update(int i, const EnemyUpdateCtx* ctx) = 0;
};

class ISpecialBehavior {
public:
    virtual ~ISpecialBehavior() {}
    virtual void update(int i, const EnemyUpdateCtx* ctx) = 0;
};

// ============================================================================
// 函数指针组件：通用载体，承载 enemy_ai.c 的 C 函数
//   每个 C 函数签名：void(int, const EnemyUpdateCtx*)
// ============================================================================
typedef void (*BehaviorFn)(int, const EnemyUpdateCtx*);

class CFnMove : public IMoveBehavior {
    BehaviorFn m_fn;
public:
    explicit CFnMove(BehaviorFn fn) : m_fn(fn) {}
    void update(int i, const EnemyUpdateCtx* ctx) override { m_fn(i, ctx); }
};

class CFnAttack : public IAttackBehavior {
    BehaviorFn m_fn;
public:
    explicit CFnAttack(BehaviorFn fn) : m_fn(fn) {}
    void update(int i, const EnemyUpdateCtx* ctx) override { m_fn(i, ctx); }
};

class CFnSpecial : public ISpecialBehavior {
    BehaviorFn m_fn;
public:
    explicit CFnSpecial(BehaviorFn fn) : m_fn(fn) {}
    void update(int i, const EnemyUpdateCtx* ctx) override { m_fn(i, ctx); }
};

// ============================================================================
// 移动行为类（替代原 enemy_ai.c 的 4 个 EnemyAI_Move_* C 函数）
//   状态从 MAX_ENEMIES 全局数组迁移至成员变量，实现状态内聚；
//   逻辑与原 C 函数字面等价，rand() 调用顺序/条件完全一致。
//   自爆坦克不涉及状态封装，仍用 CFnMove 承载 EnemyAI_Move_Suicide。
// ============================================================================

// 普通/精英/侦察：hysteresis [270,310] 前进/后退，侦察含闪避
//   原 EnemyAI_Move_Standard 不使用 5 个全局数组，仅按 tankType 内部分支，
//   故仅迁移 tankType 成员驱动侦察闪避分支。
class CMoveChase : public IMoveBehavior {
    TankType m_tankType;
public:
    explicit CMoveChase(TankType t) : m_tankType(t) {}
    void update(int i, const EnemyUpdateCtx* ctx) override {
        double distance = ctx->distance;
        double targetAngle = ctx->targetAngle;
        int safeDistance = ctx->safeDistance;
        double oldX = ctx->oldX;
        double oldY = ctx->oldY;

        /* 炮管始终朝向玩家（与车身移动方向解耦） */
        g_game.enemies[i].turretAngle = targetAngle;

        /* 距离决策用滞后（hysteresis）避免在安全距离附近反复前进/后退抖动：
           - > 310 才前进，< 270 才后退，中间保持不动
           原 [280,300] 区间容易在边界每帧切换 */
        const int ADVANCE_DIST = 310;
        const int RETREAT_DIST = 270;

        if (enemyUsePath[i]) {
            /* 先检查路径是否过期（玩家移动太多或路径太老） */
            if (!IsPathStillValid(i, 0)) {
                /* 路径已失效，下面会因 stuckTimer 触发重规划 */
            } else if (!MoveAlongPath(i, (double)g_game.enemies[i].speed / 2.0)) {
                enemyUsePath[i] = 0;
            }
        } else {
            if (m_tankType == TANK_TYPE_SCOUT) {
                int canDodge = (ShouldDodgeBullet(g_game.enemies[i]) && g_game.scoutDodgeCooldown[i] <= 0);
                if (canDodge || g_game.scoutDodgeTimer[i] > 0) {
                    if (g_game.scoutDodgeTimer[i] == 0) {
                        SetDodgeDirection(i);
                        g_game.scoutDodgeCooldown[i] = 60;
                    }
                    g_game.scoutDodgeTimer[i]--;
                    g_game.enemies[i].angle = g_game.scoutDodgeAngle[i];
                    if (!TryMove(i, g_game.enemies[i].angle, g_game.enemies[i].speed * 2.0)) {
                        g_game.scoutDodgeState[i] = (g_game.scoutDodgeState[i] == 1) ? 2 : 1;
                        g_game.scoutDodgeAngle[i] += PI;
                    }
                } else {
                    if (g_game.scoutDodgeCooldown[i] > 0) g_game.scoutDodgeCooldown[i]--;
                    g_game.scoutDodgeState[i] = 0;
                    if (distance > ADVANCE_DIST) {
                        MoveWithWallFollow(i, targetAngle, (double)g_game.enemies[i].speed / 2.0);
                    } else if (distance < RETREAT_DIST) {
                        MoveWithWallFollow(i, targetAngle + PI, (double)g_game.enemies[i].speed / 2.0);
                    } else {
                        g_game.enemies[i].angle = targetAngle;
                    }
                }
            } else {
                if (distance > ADVANCE_DIST) {
                    MoveWithWallFollow(i, targetAngle, (double)g_game.enemies[i].speed / 2.0);
                } else if (distance < RETREAT_DIST) {
                    MoveWithWallFollow(i, targetAngle + PI, (double)g_game.enemies[i].speed / 2.0);
                } else {
                    g_game.enemies[i].angle = targetAngle;
                }
            }
        }

        double moveDist = sqrt((g_game.enemies[i].x - oldX) * (g_game.enemies[i].x - oldX) +
                               (g_game.enemies[i].y - oldY) * (g_game.enemies[i].y - oldY));
        /* 关键：只有坦克"想移动但没动"才算卡住。
           在 [RETREAT_DIST, ADVANCE_DIST] 静止区间内坦克本就不想动，
           moveDist=0 是正常的，不应该累加 stuckTimer 触发 A*。
           只有在想要前进(distance>ADVANCE_DIST)或后退(distance<RETREAT_DIST)
           却没动时，才认为是卡住。 */
        int wantsToMove = (distance > ADVANCE_DIST || distance < RETREAT_DIST);
        if (wantsToMove && moveDist < 0.5) {
            enemyStuckTimer[i]++;
            if (enemyStuckTimer[i] > 60 && !enemyUsePath[i]) {
                /* 每次都重建网格，反映障碍物最新状态 */
                BuildNavGrid(0);
                int pathLen = FindPathForEnemy(i, (int)g_game.enemies[i].x, (int)g_game.enemies[i].y,
                                               (int)g_game.player.x, (int)g_game.player.y);
                if (pathLen > 0) {
                    enemyUsePath[i] = 1;
                    enemyStuckTimer[i] = 0;
                    wallFollowState[i] = 0;
                }
            }
        } else {
            enemyStuckTimer[i] = 0;
            /* 普通/精英/侦察：不在 safeDistance+50 立即关 A*，
               改为距离 < safeDistance-100（200，已进入后撤区间）
               或路径走到头再关，避免在 250-350 区间反复开关路径抖动 */
            if (enemyUsePath[i] && distance < safeDistance - g_config.aiRetreatMargin - 50) {
                enemyUsePath[i] = 0;
            }
        }

        EnemyAI_ClampBoundaries(i);
    }
};

// 减速坦克：中距离 [200,360] hysteresis 环绕，卡住启用 A*（含 strafe rand）
//   迁移：slowerStrafeDir → m_strafeDir；s_lastRegionSlower → m_lastRegion
class CMoveRoam : public IMoveBehavior {
    int m_strafeDir = 0;      /* 迁移自 slowerStrafeDir[MAX_ENEMIES] */
    int m_lastRegion = 0;     /* 迁移自 s_lastRegionSlower[MAX_ENEMIES]（0=甜点, 1=前进, 2=后退） */
public:
    void update(int i, const EnemyUpdateCtx* ctx) override {
        double distance = ctx->distance;
        double targetAngle = ctx->targetAngle;
        double oldX = ctx->oldX;
        double oldY = ctx->oldY;

        /* 炮管始终朝向玩家 */
        g_game.enemies[i].turretAngle = targetAngle;

        /* 期望距离区间 + hysteresis 避免在边界来回抖动：
           > 360 才前进（原 340），< 200 才后退（原 220）
           中间稳定区间 [200, 360] 内环绕玩家，不会因为 distance 在边界
           微动就在 前进/后退/环绕 三者之间跳动 */
        double desiredAdvance = 360.0;
        double desiredRetreat = 200.0;

        int region = (distance > desiredAdvance) ? 1 : (distance < desiredRetreat ? 2 : 0);
        double desiredAngle;

        if (region != m_lastRegion) {
            m_lastRegion = region;
            if (region == 1) {
                desiredAngle = targetAngle;            /* 太远，靠近 */
            } else if (region == 2) {
                desiredAngle = targetAngle + PI;       /* 太近，后退 */
            } else {
                /* 进入甜点区：初始化/保持环绕方向，以较低概率反转
                   （从 1/180 降到 1/480，约每 8 秒才可能反转） */
                if (m_strafeDir == 0) m_strafeDir = (rand() % 2) ? 1 : -1;
                if ((rand() % 480) == 0) m_strafeDir = -m_strafeDir;
                desiredAngle = targetAngle + m_strafeDir * (PI / 2);
            }
        } else {
            /* 同一区域内：前进/后退每帧跟随 targetAngle 更新，
               环绕时每帧也用 targetAngle + fixed offset 更新，
               保证跟随玩家移动时方向同步平滑 */
            if (region == 1) {
                desiredAngle = targetAngle;
            } else if (region == 2) {
                desiredAngle = targetAngle + PI;
            } else {
                /* 甜点区环绕：每 N 帧才随机反转（与区域切换共用同一个
                   m_strafeDir，防止双重反转源冲突） */
                if ((rand() % 480) == 0 && m_strafeDir != 0)
                    m_strafeDir = -m_strafeDir;
                desiredAngle = targetAngle + m_strafeDir * (PI / 2);
            }
        }

        /* 优先用 A* 路径（卡住时启用），否则用沿墙走 */
        if (enemyUsePath[i]) {
            if (!IsPathStillValid(i, 1)) {
                /* 路径过期，下帧重规划 */
            } else if (!MoveAlongPath(i, g_game.enemies[i].speed)) {
                enemyUsePath[i] = 0;
            }
        } else {
            MoveWithWallFollow(i, desiredAngle, g_game.enemies[i].speed);
        }

        /* 卡住检测：减速坦克速度 1，正常移动一帧 moveDist≈1，
           阈值降到 0.3，stuck 阈值升到 90 帧，避免沿墙/障碍擦身时
           误判为卡住触发 A* 抖动 */
        double moveDist = hypot(g_game.enemies[i].x - oldX, g_game.enemies[i].y - oldY);
        if (moveDist < 0.3) {
            enemyStuckTimer[i]++;
            if (enemyStuckTimer[i] > 90 && !enemyUsePath[i]) {
                BuildNavGrid(1);  /* 考虑可破坏障碍物，避免路径穿过它们 */
                int pathLen = FindPathForEnemy(i, (int)g_game.enemies[i].x, (int)g_game.enemies[i].y,
                                               (int)g_game.player.x, (int)g_game.player.y);
                if (pathLen > 0) {
                    enemyUsePath[i] = 1;
                    enemyStuckTimer[i] = 0;
                    wallFollowState[i] = 0;
                }
            }
        } else {
            enemyStuckTimer[i] = 0;
            /* 减速坦克：进入甜点区后不立即关 A*，
               让路径走完，避免 A* 规划只闪一下就结束。
               路径走不动时（MoveAlongPath 返回 0）自动关。 */
        }

        EnemyAI_ClampBoundaries(i);
    }
};

// 屏障坦克：仅炮管朝向玩家（不移动，不调用边界限制）
//   原 EnemyAI_Move_BarrierAim 无状态，迁移后仍无成员。
class CMoveStationary : public IMoveBehavior {
public:
    void update(int i, const EnemyUpdateCtx* ctx) override {
        g_game.enemies[i].turretAngle = ctx->targetAngle;
    }
};

// 护盾坦克：极慢漂移 [120,280] hysteresis，含 strafe rand，卡住启用 A*
//   迁移：shieldStrafeDir → m_strafeDir；s_lastRegion → m_lastRegion；s_desiredAngleCache → m_desiredAngleCache
class CMoveShield : public IMoveBehavior {
    int    m_strafeDir = 0;           /* 迁移自 shieldStrafeDir[MAX_ENEMIES] */
    int    m_lastRegion = 0;          /* 迁移自 s_lastRegion[MAX_ENEMIES] */
    double m_desiredAngleCache = 0.0; /* 迁移自 s_desiredAngleCache[MAX_ENEMIES] */
public:
    void update(int i, const EnemyUpdateCtx* ctx) override {
        double distance = ctx->distance;
        double targetAngle = ctx->targetAngle;
        double oldX = ctx->oldX;
        double oldY = ctx->oldY;

        g_game.enemies[i].turretAngle = targetAngle;

        /* 极慢漂移：在 120~280 像素范围内游荡（扩大甜点区减少进出抖动） */
        double desiredMin = 120.0;
        double desiredMax = 280.0;

        int region = (distance > desiredMax) ? 1 : (distance < desiredMin ? 2 : 0);
        double desiredAngle;

        if (region != m_lastRegion) {
            m_lastRegion = region;
            if (region == 1) {
                desiredAngle = targetAngle;  /* 太远：朝玩家 */
            } else if (region == 2) {
                desiredAngle = targetAngle + PI;  /* 太近：后退 */
            } else {
                /* 进入甜点区：随机选择漂移方向，每 240 帧 1/240 概率反转 */
                if (m_strafeDir == 0) m_strafeDir = (rand() % 2) ? 1 : -1;
                if ((rand() % 240) == 0) m_strafeDir = -m_strafeDir;
                /* 固定 desiredAngle 偏移，不每帧跟随 targetAngle 微变，
                   防止沿墙状态机因 desiredAngle 微小抖动反复重置 */
                m_desiredAngleCache = targetAngle + m_strafeDir * (PI / 2);
                desiredAngle = m_desiredAngleCache;
            }
        } else {
            /* 同一区域：重用缓存角度（甜点区方向不变，
               进出/后退方向则每帧更新跟随 targetAngle 移动） */
            if (region == 0) {
                /* 甜点区：缓慢漂移方向每帧以 targetAngle 为基准 + 固定偏移，
                   但漂移方向（左/右）在 strafeDir 变化前保持，
                   所以 angle 跟随玩家转向有一定平滑性，不导致沿墙状态机重置 */
                desiredAngle = targetAngle + m_strafeDir * (PI / 2);
            } else {
                desiredAngle = (region == 1) ? targetAngle : (targetAngle + PI);
            }
        }

        /* 使用一半速度漂移 */
        if (enemyUsePath[i]) {
            if (!IsPathStillValid(i, 1)) {
                /* 路径过期，下帧重规划 */
            } else if (!MoveAlongPath(i, g_game.enemies[i].speed / 2.0)) {
                enemyUsePath[i] = 0;
            }
        } else {
            MoveWithWallFollow(i, desiredAngle, g_game.enemies[i].speed / 2.0);
        }

        /* 卡住检测：护盾坦克移动速度只有 0.5 像素/帧，
           正常情况下 moveDist 很容易 < 0.5。
           降低 moveDist 阈值到 0.15，增加 stuck 帧数到 180 帧
           （3 秒没移动才触发 A*），避免在甜点区频繁触发 A* */
        double moveDist = hypot(g_game.enemies[i].x - oldX, g_game.enemies[i].y - oldY);
        if (moveDist < 0.15) {
            enemyStuckTimer[i]++;
            if (enemyStuckTimer[i] > 180 && !enemyUsePath[i]) {
                BuildNavGrid(1);
                int pathLen = FindPathForEnemy(i, (int)g_game.enemies[i].x, (int)g_game.enemies[i].y,
                                               (int)g_game.player.x, (int)g_game.player.y);
                if (pathLen > 0) {
                    enemyUsePath[i] = 1;
                    enemyStuckTimer[i] = 0;
                    wallFollowState[i] = 0;
                }
            }
        } else {
            enemyStuckTimer[i] = 0;
        }

        EnemyAI_ClampBoundaries(i);
    }
};

// ============================================================================
// 组合类：按固定顺序调度三大组件
// ============================================================================
class CEnemyBehavior {
    IMoveBehavior*    m_move;
    IAttackBehavior*  m_attack;
    ISpecialBehavior* m_special;
public:
    CEnemyBehavior(IMoveBehavior* m, IAttackBehavior* a, ISpecialBehavior* s)
        : m_move(m), m_attack(a), m_special(s) {}
    ~CEnemyBehavior() {
        delete m_move;
        delete m_attack;
        delete m_special;
    }
    void update(int i, const EnemyUpdateCtx* ctx) {
        // 固定顺序：移动 → 攻击 → 特殊，保证 rand() 调用序列与原版一致
        m_move->update(i, ctx);
        m_attack->update(i, ctx);
        m_special->update(i, ctx);
    }
};

// ============================================================================
// C 接口实现（extern "C"，供 enemy_ai.c / game.c 调用）
// ============================================================================
extern "C" {

void* EnemyBehavior_Create(TankType tankType) {
    IMoveBehavior*    m = nullptr;
    IAttackBehavior*  a = nullptr;
    ISpecialBehavior* s = nullptr;

    switch (tankType) {
        case TANK_TYPE_NORMAL:
        case TANK_TYPE_ELITE:
        case TANK_TYPE_SCOUT:
            // 共享逻辑：CMoveChase 内部按 m_tankType 分支处理 scout 闪避
            m = new CMoveChase(tankType);
            a = new CFnAttack(EnemyAI_Attack_Standard);
            s = new CFnSpecial(EnemyAI_Special_None);
            break;
        case TANK_TYPE_SUICIDE:
            m = new CFnMove(EnemyAI_Move_Suicide);
            a = new CFnAttack(EnemyAI_Attack_None);
            s = new CFnSpecial(EnemyAI_Special_SuicideExplode);
            break;
        case TANK_TYPE_SLOWER:
            m = new CMoveRoam();
            a = new CFnAttack(EnemyAI_Attack_Slower);
            s = new CFnSpecial(EnemyAI_Special_None);
            break;
        case TANK_TYPE_BARRIER:
            m = new CMoveStationary();
            a = new CFnAttack(EnemyAI_Attack_None);
            s = new CFnSpecial(EnemyAI_Special_BarrierDeploy);
            break;
        case TANK_TYPE_SHIELD:
            m = new CMoveShield();
            a = new CFnAttack(EnemyAI_Attack_Standard);  // 按 tankType 取 SHIELD cooldown
            s = new CFnSpecial(EnemyAI_Special_ShieldAssign);
            break;
        default:
            // 非法类型，返回 NULL，UpdateEnemies 中 EnemyBehavior_Update 自检 NULL
            return nullptr;
    }
    return new CEnemyBehavior(m, a, s);
}

void EnemyBehavior_Update(void* behavior, int enemyIndex, const EnemyUpdateCtx* ctx) {
    if (!behavior) return;  // 防御旧存档槽位或 Create 失败
    static_cast<CEnemyBehavior*>(behavior)->update(enemyIndex, ctx);
}

void EnemyBehavior_Destroy(void* behavior) {
    if (!behavior) return;  // NULL 安全
    delete static_cast<CEnemyBehavior*>(behavior);
}

void EnemyBehavior_DestroyAll(void) {
    // 遍历 g_game.enemies，销毁所有非 NULL 的 behavior（GameState_Reset memset 前调用）
    for (int i = 0; i < MAX_ENEMIES; i++) {
        if (g_game.enemies[i].behavior != nullptr) {
            delete static_cast<CEnemyBehavior*>(g_game.enemies[i].behavior);
            g_game.enemies[i].behavior = nullptr;
        }
    }
}

} // extern "C"
