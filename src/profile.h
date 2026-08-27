// profile.h — 玩家养成数据（引擎等级 / 总重量）持久化
//   与 config.json 分离：config.json 存静态平衡参数，profile.json 存玩家进度
//   无尽模式不读取本文件（强制锁定为初始空车状态）
#ifndef PROFILE_H
#define PROFILE_H

#include "game.h"  // 需要 GameMode 枚举用于判断（实际只在此处声明类型可见）

#ifdef __cplusplus
extern "C" {
#endif

// 玩家养成数据（关卡模式继承，无尽模式忽略）
typedef struct {
    int    engineLevel;  // 引擎等级 0~6
    double totalWeight;  // 总重量（吨，空车 2.5）
    // P3：副装备栏养成解锁状态（关卡模式持久化）
    //   subBarUnlocked[0]=副引擎 [1]=副武器 [2]=副战术；1=已解锁 0=锁定
    int    subBarUnlocked[3];
} PlayerProfile;

// 全局实例（main 启动时 LoadProfile 填充，关卡模式初始化时拷贝到 g_game.player）
extern PlayerProfile g_profile;

// 用默认值填充 g_profile（engineLevel=0, totalWeight=2.5）
void InitDefaultProfile(void);

// 加载 profile.json。文件不存在或损坏时自动创建默认。
// 返回 1=成功（含自动重建），0=严重错误
int LoadProfile(const char *filepath);

// 保存当前 g_profile 到 JSON 文件。返回 1=成功，0=失败
int SaveProfile(const char *filepath);

#ifdef __cplusplus
}
#endif

#endif // PROFILE_H
