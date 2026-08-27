// enemy_behavior.h — 敌人 AI 行为组件接口（C++ 多态组件组合架构）
//
// 设计目标：
//   1. 将 enemy_ai.c 中 7 种硬编码 UpdateTank_* 重构为"移动+攻击+特殊"三大类
//      可复用组件，新增敌人类型只需在 C++ 侧组合已有组件（未来可由 config.json
//      的 moveBehaviorId/attackBehaviorId/specialBehaviorId 驱动）。
//   2. C 侧通过 opaque void* 持有 C++ 行为对象，避免 C 直接感知 C++ 对象布局。
//   3. update 严格按"移动 → 攻击 → 特殊"固定顺序调用，保证 rand() 调用序列
//      与原版 g_tankUpdateFns 完全一致，行为肉眼无差异。
//
// 生命周期：
//   - SpawnSpecificTank  → EnemyBehavior_Create
//   - UpdateEnemies      → EnemyBehavior_Update
//   - 敌人死亡/游戏重置  → EnemyBehavior_Destroy / EnemyBehavior_DestroyAll
#ifndef ENEMY_BEHAVIOR_H
#define ENEMY_BEHAVIOR_H

#include "game.h"  /* TankType, EnemyUpdateCtx */

#ifdef __cplusplus
extern "C" {
#endif

/* 创建指定坦克类型的行为组件组合（移动+攻击+特殊），返回 opaque 指针。
   失败返回 NULL（非法类型）。调用方负责在敌人死亡时 EnemyBehavior_Destroy。 */
void* EnemyBehavior_Create(TankType tankType);

/* 更新一帧：按"移动 → 攻击 → 特殊"固定顺序调用各组件。
   behavior=NULL 时直接返回（防御旧存档槽位）。 */
void EnemyBehavior_Update(void* behavior, int enemyIndex, const EnemyUpdateCtx* ctx);

/* 销毁单个行为对象（敌人死亡分支调用），NULL 安全。销毁后调用方应置指针为 NULL。 */
void EnemyBehavior_Destroy(void* behavior);

/* 销毁所有场上敌人的行为对象（GameState_Reset 的 memset 之前调用），
   遍历 g_game.enemies[] 并销毁非 NULL 的 behavior，防止内存泄漏。 */
void EnemyBehavior_DestroyAll(void);

#ifdef __cplusplus
}
#endif

#endif /* ENEMY_BEHAVIOR_H */
