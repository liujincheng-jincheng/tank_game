#include "game.h"
#include "config.h"

// 初始化永久障碍物
void InitPermanentObstacles() {
    srand((unsigned)time(NULL));

    for (int i = 0; i < PERMANENT_OBSTACLE_COUNT; i++) {
        int attempts = 0;
        int placed = 0;

        while (!placed && attempts < 80) {
            attempts++;
            int width = 50 + rand() % 40;
            int height = 30 + rand() % 30;
            int type = (rand() % 3 == 0) ? 1 : 0;

            int minX = 80 + width / 2;
            int maxX = WIDTH - 80 - width / 2;
            int minY = 80 + height / 2;
            int maxY = HEIGHT - 80 - height / 2;

            int x = minX + rand() % (maxX - minX + 1);
            int y = minY + rand() % (maxY - minY + 1);

            if (fabs(x - g_game.player.x) < g_config.aiSpawnClearRadius && fabs(y - g_game.player.y) < g_config.aiSpawnClearRadius) {
                continue;
            }

            int overlap = 0;
            for (int j = 0; j < i; j++) {
                int dx = x - g_game.permanentObstacles[j].x;
                int dy = y - g_game.permanentObstacles[j].y;
                int minDistance = (width + g_game.permanentObstacles[j].width) / 2 + 30;
                if (dx * dx + dy * dy < minDistance * minDistance) {
                    overlap = 1;
                    break;
                }
            }

            if (!overlap) {
                g_game.permanentObstacles[i].x = x;
                g_game.permanentObstacles[i].y = y;
                g_game.permanentObstacles[i].width = width;
                g_game.permanentObstacles[i].height = height;
                g_game.permanentObstacles[i].type = type;
                placed = 1;
            }
        }

        if (!placed) {
            g_game.permanentObstacles[i].x = 200 + i * 70;
            g_game.permanentObstacles[i].y = 120 + (i % 3) * 80;
            g_game.permanentObstacles[i].width = 60;
            g_game.permanentObstacles[i].height = 40;
            g_game.permanentObstacles[i].type = 0;
        }
    }
}

// 初始化可破坏障碍物
void InitDestroyableObstacles() {
    srand((unsigned)time(NULL));

    for (int i = 0; i < DESTROYABLE_OBSTACLE_COUNT; i++) {
        int attempts = 0;
        int validPosition = 0;

        while (!validPosition && attempts < 50) {
            attempts++;
            validPosition = 1;

            g_game.destroyableObstacles[i].width = 40 + rand() % 40;
            g_game.destroyableObstacles[i].height = 20 + rand() % 40;
            g_game.destroyableObstacles[i].type = rand() % 2;
            g_game.destroyableObstacles[i].health = 30 + rand() % 40;
            g_game.destroyableObstacles[i].maxHealth = g_game.destroyableObstacles[i].health;
            g_game.destroyableObstacles[i].crackCount = 0;
            g_game.destroyableObstacles[i].cracksGenerated = 0;

            int minX = 70 + g_game.destroyableObstacles[i].width / 2;
            int maxX = WIDTH - 70 - g_game.destroyableObstacles[i].width / 2;
            int minY = 70 + g_game.destroyableObstacles[i].height / 2;
            int maxY = HEIGHT - 70 - g_game.destroyableObstacles[i].height / 2;

            g_game.destroyableObstacles[i].x = minX + rand() % (maxX - minX + 1);
            g_game.destroyableObstacles[i].y = minY + rand() % (maxY - minY + 1);

            if (fabs(g_game.destroyableObstacles[i].x - g_game.player.x) < g_config.aiSpawnClearRadius &&
                fabs(g_game.destroyableObstacles[i].y - g_game.player.y) < g_config.aiSpawnClearRadius) {
                validPosition = 0;
                continue;
            }

            // 检查是否与永久障碍物重叠
            for (int j = 0; j < PERMANENT_OBSTACLE_COUNT; j++) {
                int dx = g_game.destroyableObstacles[i].x - g_game.permanentObstacles[j].x;
                int dy = g_game.destroyableObstacles[i].y - g_game.permanentObstacles[j].y;
                int minDistance = (g_game.destroyableObstacles[i].width + g_game.permanentObstacles[j].width) / 2 + 50;

                if (dx * dx + dy * dy < minDistance * minDistance) {
                    validPosition = 0;
                    break;
                }
            }

            // 检查是否与其他可破坏障碍物重叠
            if (validPosition) {
                for (int j = 0; j < i; j++) {
                    int dx = g_game.destroyableObstacles[i].x - g_game.destroyableObstacles[j].x;
                    int dy = g_game.destroyableObstacles[i].y - g_game.destroyableObstacles[j].y;
                    int minDistance = (g_game.destroyableObstacles[i].width + g_game.destroyableObstacles[j].width) / 2 + 40;

                    if (dx * dx + dy * dy < minDistance * minDistance) {
                        validPosition = 0;
                        break;
                    }
                }
            }
        }

        // 兜底：50 次都失败时，用硬编码的合法位置，避免字段残留或重叠
        if (!validPosition) {
            g_game.destroyableObstacles[i].x = 150 + i * 90;
            g_game.destroyableObstacles[i].y = 200 + (i % 3) * 100;
            g_game.destroyableObstacles[i].width = 50;
            g_game.destroyableObstacles[i].height = 30;
            g_game.destroyableObstacles[i].type = 0;
            g_game.destroyableObstacles[i].health = 40;
            g_game.destroyableObstacles[i].maxHealth = 40;
            g_game.destroyableObstacles[i].crackCount = 0;
            g_game.destroyableObstacles[i].cracksGenerated = 0;
        }
    }
}
