// inventory.h — 玩家跨局持久化（合金锭/仓库），与 config/profile 分离
//   P0 仅合金锭。未来扩展：装备库、蓝图、背包扩容等级。
#ifndef INVENTORY_H
#define INVENTORY_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int currency;       // 合金锭余额（跨局，关卡模式直接继承；无尽模式本局独立，结算累加）
    int version;        // 存档版本号，未来升级字段时用
} InventoryData;

extern InventoryData g_inventory;

// 用默认值填充（P0：0 合金锭，版本 1）
void InitDefaultInventory(void);

// 加载 inventory.json。文件缺失/损坏自动创建默认。返回 1=成功
int LoadInventory(const char *filepath);

// 保存 g_inventory 到 JSON。返回 1=成功
int SaveInventory(const char *filepath);

#ifdef __cplusplus
}
#endif

#endif // INVENTORY_H
