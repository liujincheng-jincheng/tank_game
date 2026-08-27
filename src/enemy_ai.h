// enemy_ai.h — 敌人 AI 行为组件的 C 实现函数声明
//
// 本头文件是 enemy_ai.c 与 enemy_behavior.cpp（C++ 组件层）之间的桥梁。
// 原 enemy_ai.c 中 5 个整体 UpdateTank_* 已拆分为"移动/攻击/特殊"三段，
// 由 C++ 的 CEnemyBehavior 按固定顺序（移动 → 攻击 → 特殊）调度，保证
// rand() 调用序列与原版 g_tankUpdateFns 完全一致。
//
// 拆分原则：每段代码字面保持原版语义，仅按阶段切分；边界限制（不含 rand）
// 提取为公共 EnemyAI_ClampBoundaries。
#ifndef ENEMY_AI_H
#define ENEMY_AI_H

#include "game.h"  /* EnemyUpdateCtx, TankType */

#ifdef __cplusplus
extern "C" {
#endif

/* 公共：边界限制（原版各 UpdateTank_* 末尾的 4 行 if，字面一致，不含 rand）。
   Barrier 不移动不调用。 */
void EnemyAI_ClampBoundaries(int i);

/* ---- 移动组件（仅自爆保留 C 函数；Standard/Slower/BarrierAim/Shield 已迁移至 C++ 移动行为类） ---- */
void EnemyAI_Move_Suicide(int i, const EnemyUpdateCtx* ctx);

/* ---- 移动辅助函数（原 static，去 static 后暴露给 C++ 移动行为类调用，不重写实现） ---- */
void   BuildNavGrid(int considerDestroyable);
int    FindPathForEnemy(int eid, int sx, int sy, int tx, int ty);
int    IsPathStillValid(int i, int considerDestroyable);
double TryMove(int i, double angle, double speed);
double MoveWithWallFollow(int i, double desiredAngle, double speed);
int    MoveAlongPath(int i, double speed);

/* ---- 移动状态数组（原 static，暴露给 C++ 移动行为类直接读写，避免通过函数包装） ---- */
extern int wallFollowState[MAX_ENEMIES];  /* 0=正常直走, 1=沿墙走, 2=随机挣脱 */
extern int enemyStuckTimer[MAX_ENEMIES];  /* 卡住计时器 */
extern int enemyUsePath[MAX_ENEMIES];     /* 是否使用A*路径 */

/* ---- 攻击组件（射击 + cooldown，含 rand 抖动） ---- */
void EnemyAI_Attack_Standard(int i, const EnemyUpdateCtx* ctx); /* Normal/Elite/Scout/Shield，按 tankType 取 cooldown */
void EnemyAI_Attack_Slower(int i, const EnemyUpdateCtx* ctx);   /* 减速弹 */
void EnemyAI_Attack_None(int i, const EnemyUpdateCtx* ctx);     /* 空操作（自爆/屏障） */

/* ---- 特殊组件 ---- */
void EnemyAI_Special_None(int i, const EnemyUpdateCtx* ctx);            /* 空操作 */
void EnemyAI_Special_SuicideExplode(int i, const EnemyUpdateCtx* ctx);  /* 自爆引信 + 爆炸（设 health=0） */
void EnemyAI_Special_BarrierDeploy(int i, const EnemyUpdateCtx* ctx);  /* 屏障投放 */
void EnemyAI_Special_ShieldAssign(int i, const EnemyUpdateCtx* ctx);    /* 护盾分配 */

#ifdef __cplusplus
}
#endif

#endif /* ENEMY_AI_H */
