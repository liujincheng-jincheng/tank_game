// inventory.c — 合金锭等跨局持久化实现（同 profile.c 模式）
#include "inventory.h"
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

InventoryData g_inventory;

void InitDefaultInventory(void) {
    g_inventory.currency = 0;
    g_inventory.version = 1;
}

static int GetInt(cJSON *obj, const char *key, int def) {
    cJSON *item = cJSON_GetObjectItem(obj, key);
    if (cJSON_IsNumber(item)) return (int)item->valuedouble;
    return def;
}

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

int LoadInventory(const char *filepath) {
    InitDefaultInventory();
    char *buf = ReadFile(filepath);
    if (!buf) { SaveInventory(filepath); return 1; }
    cJSON *root = cJSON_Parse(buf);
    free(buf);
    if (!root) { SaveInventory(filepath); return 1; }
    g_inventory.currency = GetInt(root, "currency", g_inventory.currency);
    g_inventory.version  = GetInt(root, "version",  g_inventory.version);
    if (g_inventory.currency < 0) g_inventory.currency = 0;
    cJSON_Delete(root);
    return 1;
}

int SaveInventory(const char *filepath) {
    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "currency", g_inventory.currency);
    cJSON_AddNumberToObject(root, "version", g_inventory.version);
    char *str = cJSON_Print(root);
    cJSON_Delete(root);
    if (!str) return 0;
    int ok = WriteFile(filepath, str);
    free(str);
    return ok;
}
