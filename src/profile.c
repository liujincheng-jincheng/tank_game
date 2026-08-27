// profile.c — 玩家养成数据 JSON 持久化实现
// 设计原则同 config.c：
//   1. 文件缺失 → 自动创建默认配置
//   2. 字段缺失/类型错误 → 用默认值兜底
//   3. 无论文件如何损坏，游戏绝不允许崩溃
#include "profile.h"
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// 全局实例
PlayerProfile g_profile;

// 用默认值填充（空车初始状态）
void InitDefaultProfile(void) {
    g_profile.engineLevel = 0;
    g_profile.totalWeight = 2.5;
    // P3：副装备栏初始全部锁定（需养成系统消耗合金锭解锁）
    for (int i = 0; i < 3; i++) g_profile.subBarUnlocked[i] = 0;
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
// LoadProfile — 文件缺失/损坏自动重建默认
// ============================================================================
int LoadProfile(const char *filepath) {
    // 1. 先填充默认值（兜底）
    InitDefaultProfile();

    // 2. 文件不存在 → 自动创建默认
    char *buf = ReadFile(filepath);
    if (!buf) {
        SaveProfile(filepath);
        return 1;
    }

    // 3. 解析 JSON
    cJSON *root = cJSON_Parse(buf);
    free(buf);
    if (!root) {
        // JSON 格式损坏 → 用默认值重建
        SaveProfile(filepath);
        return 1;
    }

    // 4. 逐字段覆盖（缺失时保留默认值）
    g_profile.engineLevel = GetInt(root, "engineLevel", g_profile.engineLevel);
    g_profile.totalWeight = GetDouble(root, "totalWeight", g_profile.totalWeight);

    // P3：副装备栏解锁状态（subBarUnlocked 数组，缺失时保持默认=全部锁定）
    cJSON *subArr = cJSON_GetObjectItem(root, "subBarUnlocked");
    if (cJSON_IsArray(subArr)) {
        int arrSize = cJSON_GetArraySize(subArr);
        for (int i = 0; i < 3 && i < arrSize; i++) {
            cJSON *it = cJSON_GetArrayItem(subArr, i);
            if (cJSON_IsNumber(it)) {
                int v = (int)it->valuedouble;
                g_profile.subBarUnlocked[i] = (v != 0) ? 1 : 0;
            }
        }
    }

    // 5. 范围兜底（防止外部手改 JSON 导致越界）
    if (g_profile.engineLevel < 0) g_profile.engineLevel = 0;
    if (g_profile.engineLevel > 6) g_profile.engineLevel = 6;
    if (g_profile.totalWeight < 2.5) g_profile.totalWeight = 2.5;

    cJSON_Delete(root);
    return 1;
}

// ============================================================================
// SaveProfile — 从 g_profile 构建 JSON 树 → 写文件
// ============================================================================
int SaveProfile(const char *filepath) {
    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "engineLevel", g_profile.engineLevel);
    cJSON_AddNumberToObject(root, "totalWeight", g_profile.totalWeight);

    // P3：副装备栏解锁状态数组
    cJSON *subArr = cJSON_CreateArray();
    for (int i = 0; i < 3; i++) {
        cJSON_AddItemToArray(subArr, cJSON_CreateNumber(g_profile.subBarUnlocked[i]));
    }
    cJSON_AddItemToObject(root, "subBarUnlocked", subArr);

    char *str = cJSON_Print(root);
    cJSON_Delete(root);
    if (!str) return 0;

    int ok = WriteFile(filepath, str);
    free(str);
    return ok;
}
