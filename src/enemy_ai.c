#include "game.h"
#include "config.h"
#include "enemy_behavior.h"  /* C++ 行为组件接口：Create/Update/Destroy */
#include "enemy_ai.h"        /* 拆分后的 move/attack/special C 函数声明（供 C++ 调用） */
#include <stdio.h>
#include <limits.h>
#include <malloc.h>

// --- simple navigation grid for coarse A* pathfinding ---
// CELL_SIZE should be a divisor that produces a coarse navigation mesh
#define NAV_CELL_SIZE 20
#define NAV_MAX_PATH 128
#define NAV_IDX(r, c) ((r) * navCols + (c))  // 网格坐标→数组索引
static int navCols = 0;
static int navRows = 0;
static unsigned char *navBlocked = NULL; // size navCols*navRows
static int navBuilt = 0;

// per-enemy path storage
static int enemyPathLen[MAX_ENEMIES] = {0};
static int enemyPathPos[MAX_ENEMIES] = {0};
static int enemyPathX[MAX_ENEMIES][NAV_MAX_PATH];
static int enemyPathY[MAX_ENEMIES][NAV_MAX_PATH];

// 沿墙走状态：撞墙后不回退，而是沿墙切线方向走
int wallFollowState[MAX_ENEMIES] = {0};    // 0=正常直走, 1=沿墙走, 2=随机挣脱（暴露给 C++ 移动类）
static int wallFollowSide[MAX_ENEMIES] = {0};     // +1=左转沿墙, -1=右转沿墙
static int wallFollowTimer[MAX_ENEMIES] = {0};    // 沿墙计时器，超时强制退出
static double wallFollowAnchor[MAX_ENEMIES] = {0};// 进入沿墙时的参考方向（避免玩家乱走位导致方向抖动）
static double escapeAngle[MAX_ENEMIES] = {0};     // 随机挣脱方向
static int escapeTimer[MAX_ENEMIES] = {0};        // 挣脱剩余帧数

// 卡住检测与A*路径状态
int enemyStuckTimer[MAX_ENEMIES] = {0};    // 卡住计时器，超过阈值触发A*（暴露给 C++ 移动类）
int enemyUsePath[MAX_ENEMIES] = {0};       // 是否使用A*路径移动（暴露给 C++ 移动类）
static int enemyPathAge[MAX_ENEMIES] = {0};       // A*路径已存在帧数（用于过期重规划）
static double enemyPathTargetX[MAX_ENEMIES] = {0};// A*规划时玩家位置X（用于检测玩家移动）
static double enemyPathTargetY[MAX_ENEMIES] = {0};// A*规划时玩家位置Y

void BuildNavGrid(int considerDestroyable) {
    if (navBlocked) { free(navBlocked); navBlocked = NULL; }
    navCols = (WIDTH + NAV_CELL_SIZE - 1) / NAV_CELL_SIZE;
    navRows = (HEIGHT + NAV_CELL_SIZE - 1) / NAV_CELL_SIZE;
    int total = navCols * navRows;
    navBlocked = (unsigned char*)malloc(total);
    if (!navBlocked) return;
    for (int i = 0; i < total; i++) navBlocked[i] = 0;

    // 扩展范围基于坦克碰撞箱：障碍物边缘 + TANK_SIZE，坦克无法进入此区域
    // mark permanent obstacles
    for (int i = 0; i < PERMANENT_OBSTACLE_COUNT; i++) {
        PermanentObstacle o = g_game.permanentObstacles[i];
        if (o.destroyed) continue;  // P2：被摧毁的障碍物不再阻挡
        int left = (o.x - o.width/2 - TANK_SIZE) / NAV_CELL_SIZE;
        int right = (o.x + o.width/2 + TANK_SIZE) / NAV_CELL_SIZE;
        int top = (o.y - o.height/2 - TANK_SIZE) / NAV_CELL_SIZE;
        int bottom = (o.y + o.height/2 + TANK_SIZE) / NAV_CELL_SIZE;
        if (left < 0) left = 0;
        if (top < 0) top = 0;
        if (right >= navCols) right = navCols - 1;
        if (bottom >= navRows) bottom = navRows - 1;
        for (int r = top; r <= bottom; r++)
            for (int c = left; c <= right; c++)
                navBlocked[r * navCols + c] = 1;
    }

    if (considerDestroyable) {
        for (int i = 0; i < DESTROYABLE_OBSTACLE_COUNT; i++) {
            Obstacle o = g_game.destroyableObstacles[i];
            if (o.health <= 0) continue;
            int left = (o.x - o.width/2 - TANK_SIZE) / NAV_CELL_SIZE;
            int right = (o.x + o.width/2 + TANK_SIZE) / NAV_CELL_SIZE;
            int top = (o.y - o.height/2 - TANK_SIZE) / NAV_CELL_SIZE;
            int bottom = (o.y + o.height/2 + TANK_SIZE) / NAV_CELL_SIZE;
            if (left < 0) left = 0;
            if (top < 0) top = 0;
            if (right >= navCols) right = navCols - 1;
            if (bottom >= navRows) bottom = navRows - 1;
            for (int r = top; r <= bottom; r++)
                for (int c = left; c <= right; c++)
                    navBlocked[r * navCols + c] = 1;
        }
    }
    navBuilt = 1;
}

// Basic A* on 4-connected grid. Fills enemyPathX/Y for given enemy index.
// 起点若在阻挡格内（敌人嵌入障碍物），会向外扩散找到最近可行格并把敌人移过去
int FindPathForEnemy(int eid, int sx, int sy, int tx, int ty) {
    if (!navBlocked) return 0;
    int sc = sx / NAV_CELL_SIZE; int sr = sy / NAV_CELL_SIZE;
    int tc = tx / NAV_CELL_SIZE; int tr = ty / NAV_CELL_SIZE;
    if (sc < 0) sc = 0; if (sr < 0) sr = 0; if (tc < 0) tc = 0; if (tr < 0) tr = 0;
    if (sc >= navCols) sc = navCols-1; if (sr >= navRows) sr = navRows-1; if (tc >= navCols) tc = navCols-1; if (tr >= navRows) tr = navRows-1;

    // 起点被阻挡：向外扩散搜索最近的可行格，把敌人移过去（修复嵌入障碍物的情况）
    if (navBlocked[NAV_IDX(sr, sc)]) {
        int found = 0;
        int bestR = sr, bestC = sc;
        // BFS 最多搜索 10 圈
        for (int radius = 1; radius <= 10 && !found; radius++) {
            for (int dr = -radius; dr <= radius && !found; dr++) {
                for (int dc = -radius; dc <= radius && !found; dc++) {
                    if (abs(dr) != radius && abs(dc) != radius) continue;
                    int nr = sr + dr, nc = sc + dc;
                    if (nr < 0 || nr >= navRows || nc < 0 || nc >= navCols) continue;
                    if (!navBlocked[NAV_IDX(nr, nc)]) {
                        bestR = nr; bestC = nc; found = 1;
                    }
                }
            }
        }
        if (found) {
            // 将敌人移动到该可行格中心
            g_game.enemies[eid].x = bestC * NAV_CELL_SIZE + NAV_CELL_SIZE / 2.0;
            g_game.enemies[eid].y = bestR * NAV_CELL_SIZE + NAV_CELL_SIZE / 2.0;
            sc = bestC; sr = bestR;
        } else {
            return 0;  // 实在找不到可行格，放弃
        }
    }

    int total = navCols * navRows;
    int *open = (int*)malloc(total * sizeof(int)); int openCount = 0;
    unsigned char *closed = (unsigned char*)malloc(total); memset(closed,0,total);
    int *parent = (int*)malloc(total * sizeof(int));
    int *gscore = (int*)malloc(total * sizeof(int));
    if (!open || !closed || !parent || !gscore) {
        if (open) free(open); if (closed) free(closed); if (parent) free(parent); if (gscore) free(gscore);
        return 0;
    }
    for (int i=0;i<total;i++){ parent[i]=-1; gscore[i]=INT_MAX; }
    int start = NAV_IDX(sr,sc); int goal = NAV_IDX(tr,tc);
    if (navBlocked[goal]) { free(open); free(closed); free(parent); free(gscore); return 0; }

    open[openCount++] = start; gscore[start] = 0; parent[start] = -1;

    while (openCount > 0) {
        int bestI = 0; int bestF = INT_MAX;
        for (int i=0;i<openCount;i++) {
            int node = open[i];
            int nr = node / navCols; int nc = node % navCols;
            int h = abs(nr - tr) + abs(nc - tc);
            int f = gscore[node] + h;
            if (f < bestF) { bestF = f; bestI = i; }
        }
        int current = open[bestI];
        // remove
        for (int k=bestI;k<openCount-1;k++) open[k]=open[k+1]; openCount--;

        if (current == goal) break;
        closed[current] = 1;
        int cr = current / navCols; int cc = current % navCols;
        const int dr[4] = {-1,1,0,0}; const int dc[4] = {0,0,-1,1};
        for (int d=0; d<4; d++) {
            int nr = cr + dr[d]; int nc = cc + dc[d];
            if (nr < 0 || nr >= navRows || nc < 0 || nc >= navCols) continue;
            int ni = NAV_IDX(nr,nc);
            if (navBlocked[ni]) continue;
            if (closed[ni]) continue;
            int tentative = gscore[current] + 1;
            if (tentative < gscore[ni]) {
                gscore[ni] = tentative;
                parent[ni] = current;
                int found = 0; for (int z=0; z<openCount; z++) if (open[z]==ni) { found=1; break; }
                if (!found) open[openCount++] = ni;
            }
        }
    }

    // reconstruct path
    int cur = goal;
    if (parent[cur] == -1 && cur != start) {
        free(open); free(closed); free(parent); free(gscore); return 0;
    }
    int tmp[ NAV_MAX_PATH ]; int tlen = 0;
    while (cur != -1 && tlen < NAV_MAX_PATH) { tmp[tlen++] = cur; cur = parent[cur]; }
    // reverse into enemyPath arrays
    int p = 0;
    for (int k = tlen - 1; k >= 0 && p < NAV_MAX_PATH; k--) {
        int node = tmp[k]; int rr = node / navCols; int cc2 = node % navCols;
        enemyPathX[eid][p] = cc2 * NAV_CELL_SIZE + NAV_CELL_SIZE/2;
        enemyPathY[eid][p] = rr * NAV_CELL_SIZE + NAV_CELL_SIZE/2;
        p++;
    }
    enemyPathLen[eid] = p; enemyPathPos[eid] = 0;
    /* 记录规划时的玩家位置和重置年龄，用于检测玩家移动后路径过期 */
    enemyPathTargetX[eid] = (double)tx;
    enemyPathTargetY[eid] = (double)ty;
    enemyPathAge[eid] = 0;

    free(open); free(closed); free(parent); free(gscore);
    return p;
}

/* 检查 A* 路径是否过期（玩家移动太远或路径太老），过期则失效并触发重规划。
   在敌人使用 A* 路径移动前每帧调用。
   返回 1 表示路径仍有效，0 表示已失效（caller 应让 enemyUsePath=0）。 */
int IsPathStillValid(int i, int considerDestroyable) {
    if (!enemyUsePath[i]) return 0;
    enemyPathAge[i]++;
    /* 路径超过 90 帧（1.5秒）自动失效 */
    if (enemyPathAge[i] > 90) {
        enemyUsePath[i] = 0;
        enemyStuckTimer[i] = 70;  /* 略高于触发阈值，下帧立即重规划 */
        return 0;
    }
    /* 玩家移动超过 60 像素，路径失效 */
    double pdx = g_game.player.x - enemyPathTargetX[i];
    double pdy = g_game.player.y - enemyPathTargetY[i];
    if (pdx * pdx + pdy * pdy > 60.0 * 60.0) {
        enemyUsePath[i] = 0;
        enemyStuckTimer[i] = 70;
        return 0;
    }
    return 1;
}

// --- Local obstacle sensing helpers ---
static int IsLineBlocked(int x, int y, double angle, int lookahead) {
    // step along line and test collision against obstacles
    for (int s = 0; s <= lookahead; s += 8) {
        int tx = x + (int)(s * cos(angle));
        int ty = y + (int)(s * sin(angle));
        if (tx < TANK_SIZE || tx > WIDTH - TANK_SIZE || ty < TANK_SIZE || ty > HEIGHT - TANK_SIZE) return 1;
        // permanent obstacles
        for (int i = 0; i < PERMANENT_OBSTACLE_COUNT; i++) {
            PermanentObstacle o = g_game.permanentObstacles[i];
            int dx = tx - o.x; int dy = ty - o.y;
            int minDist = (o.width/2) + TANK_SIZE + 4;
            if (dx*dx + dy*dy < minDist * minDist) return 1;
        }
        // destroyable obstacles (only consider if alive)
        for (int i = 0; i < DESTROYABLE_OBSTACLE_COUNT; i++) {
            Obstacle o = g_game.destroyableObstacles[i];
            if (o.health <= 0) continue;
            int dx = tx - o.x; int dy = ty - o.y;
            int minDist = (o.width/2) + TANK_SIZE + 2;
            if (dx*dx + dy*dy < minDist * minDist) return 1;
        }
    }
    return 0;
}

static int MeasureClearance(int x, int y, double angle, int maxLook) {
    int s = 0;
    while (s <= maxLook) {
        int tx = x + (int)(s * cos(angle));
        int ty = y + (int)(s * sin(angle));
        if (tx < TANK_SIZE || tx > WIDTH - TANK_SIZE || ty < TANK_SIZE || ty > HEIGHT - TANK_SIZE) return s;
        int blocked = 0;
        for (int i = 0; i < PERMANENT_OBSTACLE_COUNT; i++) {
            PermanentObstacle o = g_game.permanentObstacles[i];
            int dx = tx - o.x; int dy = ty - o.y;
            int minDist = (o.width/2) + TANK_SIZE + 4;
            if (dx*dx + dy*dy < minDist * minDist) { blocked = 1; break; }
        }
        if (blocked) return s;
        for (int i = 0; i < DESTROYABLE_OBSTACLE_COUNT; i++) {
            Obstacle o = g_game.destroyableObstacles[i];
            if (o.health <= 0) continue;
            int dx = tx - o.x; int dy = ty - o.y;
            int minDist = (o.width/2) + TANK_SIZE + 2;
            if (dx*dx + dy*dy < minDist * minDist) { blocked = 1; break; }
        }
        if (blocked) return s;
        s += 8;
    }
    return maxLook;
}

// 尝试朝指定方向移动敌人（分轴滑动：X/Y 分别推进并回退，避免矩形转角卡死）
// 返回实际移动距离的平方：<0.25 视为卡住（speed=1 时几乎没动）
// 移动后调用推出函数，防止嵌入障碍物内部
double TryMove(int i, double angle, double speed) {
    double dx = speed * cos(angle);
    double dy = speed * sin(angle);
    double oldX = g_game.enemies[i].x;
    double oldY = g_game.enemies[i].y;

    // X 轴先移动
    g_game.enemies[i].x += dx;
    if (CheckTankObstacleCollision(g_game.enemies[i])) {
        g_game.enemies[i].x = oldX;  // X 撞墙，回退 X
    }

    // Y 轴再移动（基于 X 已更新的位置）
    g_game.enemies[i].y += dy;
    if (CheckTankObstacleCollision(g_game.enemies[i])) {
        g_game.enemies[i].y = oldY;  // Y 撞墙，回退 Y
    }

    // 后处理：推出矩形和圆形障碍物（防止嵌入内部）
    ResolveRectPenetration(&g_game.enemies[i]);
    ResolveCirclePenetration(&g_game.enemies[i]);

    double mx = g_game.enemies[i].x - oldX;
    double my = g_game.enemies[i].y - oldY;
    return mx * mx + my * my;
}

// 沿墙走的移动逻辑：撞墙后沿墙切线方向走
// 返回实际用于移动的角度
// 用移动距离阈值判断是否成功（避免分轴滑动下"任一轴动了就算成功"导致误判）
#define MOVE_SUCCESS_THRESHOLD 0.25  // 0.5 像素的平方
#define WALL_ANCHOR_UPDATE_THRESHOLD (PI / 6)  // 玩家方向变化超过30°才更新沿墙参考方向
double MoveWithWallFollow(int i, double desiredAngle, double speed) {
    // 状态 2：随机挣脱（死局时持续朝随机方向冲，摆脱卡在转角）
    if (wallFollowState[i] == 2) {
        escapeTimer[i]--;
        double moved = TryMove(i, escapeAngle[i], speed * 2.0);
        g_game.enemies[i].angle = escapeAngle[i];
        if (escapeTimer[i] <= 0 || moved >= MOVE_SUCCESS_THRESHOLD * 4) {
            // 挣脱结束或移动有效，恢复正常直走
            wallFollowState[i] = 0;
        }
        return escapeAngle[i];
    }

    // 状态 0：正常直走，撞墙则进入沿墙状态
    if (wallFollowState[i] == 0) {
        g_game.enemies[i].angle = desiredAngle;
        if (TryMove(i, desiredAngle, speed) >= MOVE_SUCCESS_THRESHOLD) {
            return desiredAngle;
        }
        // 撞墙了，进入沿墙状态，先试左转 90°
        wallFollowState[i] = 1;
        wallFollowTimer[i] = 90;  // 延长到 90 帧（约1.5秒）
        wallFollowAnchor[i] = desiredAngle;  // 记录参考方向
        // 先试左侧（逆时针 90°）
        double leftAng = desiredAngle - PI / 2;
        if (TryMove(i, leftAng, speed) >= MOVE_SUCCESS_THRESHOLD) {
            wallFollowSide[i] = -1;
            g_game.enemies[i].angle = leftAng;
            return leftAng;
        }
        // 左侧不行，试右侧（顺时针 90°）
        double rightAng = desiredAngle + PI / 2;
        if (TryMove(i, rightAng, speed) >= MOVE_SUCCESS_THRESHOLD) {
            wallFollowSide[i] = +1;
            g_game.enemies[i].angle = rightAng;
            return rightAng;
        }
        // 两侧都不行，直接进入随机挣脱
        wallFollowState[i] = 2;
        escapeAngle[i] = (double)rand() / RAND_MAX * PI * 2;
        escapeTimer[i] = 15;  // 持续挣脱 15 帧
        TryMove(i, escapeAngle[i], speed * 2.0);
        g_game.enemies[i].angle = escapeAngle[i];
        return escapeAngle[i];
    }

    // 状态 1：沿墙走
    wallFollowTimer[i]--;
    if (wallFollowTimer[i] <= 0) {
        // 超时，强制恢复正常状态
        wallFollowState[i] = 0;
        return desiredAngle;
    }

    // 玩家方向变化较大时更新参考方向（避免完全不更新也会导致越走越偏）
    double angleDiff = fabs(atan2(sin(desiredAngle - wallFollowAnchor[i]),
                             cos(desiredAngle - wallFollowAnchor[i])));
    if (angleDiff > WALL_ANCHOR_UPDATE_THRESHOLD) {
        wallFollowAnchor[i] = desiredAngle;
    }

    // 沿墙方向 = 参考方向 + side * 90°
    double wallAng = wallFollowAnchor[i] + wallFollowSide[i] * (PI / 2);
    if (TryMove(i, wallAng, speed) >= MOVE_SUCCESS_THRESHOLD) {
        g_game.enemies[i].angle = wallAng;
        // 检查是否可以恢复直走（前方畅通）
        if (MeasureClearance(g_game.enemies[i].x, g_game.enemies[i].y, desiredAngle, 80) > 60) {
            wallFollowState[i] = 0;  // 前方通了，恢复直走
        }
        return wallAng;
    }

    // 沿墙方向也撞了，换另一侧
    wallFollowSide[i] = -wallFollowSide[i];
    double otherAng = wallFollowAnchor[i] + wallFollowSide[i] * (PI / 2);
    if (TryMove(i, otherAng, speed) >= MOVE_SUCCESS_THRESHOLD) {
        g_game.enemies[i].angle = otherAng;
        return otherAng;
    }

    // 两侧都不行，死局：进入随机挣脱状态
    wallFollowState[i] = 2;
    escapeAngle[i] = (double)rand() / RAND_MAX * PI * 2;
    escapeTimer[i] = 20;  // 持续挣脱 20 帧
    TryMove(i, escapeAngle[i], speed * 2.0);
    g_game.enemies[i].angle = escapeAngle[i];
    return escapeAngle[i];
}

// 沿A*路径移动，返回是否还在使用路径
// 撞墙时小角度试探绕行，不依赖MoveWithWallFollow避免摆动
int MoveAlongPath(int i, double speed) {
    if (enemyPathLen[i] <= 0 || enemyPathPos[i] >= enemyPathLen[i]) {
        enemyUsePath[i] = 0;
        return 0;
    }

    double targetX = enemyPathX[i][enemyPathPos[i]];
    double targetY = enemyPathY[i][enemyPathPos[i]];
    double dx = targetX - g_game.enemies[i].x;
    double dy = targetY - g_game.enemies[i].y;
    double dist = sqrt(dx * dx + dy * dy);

    if (dist < NAV_CELL_SIZE / 2) {
        enemyPathPos[i]++;
        if (enemyPathPos[i] >= enemyPathLen[i]) {
            enemyUsePath[i] = 0;
            return 0;
        }
        targetX = enemyPathX[i][enemyPathPos[i]];
        targetY = enemyPathY[i][enemyPathPos[i]];
        dx = targetX - g_game.enemies[i].x;
        dy = targetY - g_game.enemies[i].y;
        dist = sqrt(dx * dx + dy * dy);
    }

    if (dist < 1e-6) {
        enemyUsePath[i] = 0;
        return 0;
    }

    double angleToPathPoint = atan2(dy, dx);
    g_game.enemies[i].angle = angleToPathPoint;

    if (TryMove(i, angleToPathPoint, speed) >= MOVE_SUCCESS_THRESHOLD) {
        enemyStuckTimer[i] = 0;
        return 1;
    }

    double sideAngles[] = {PI/6, -PI/6, PI/4, -PI/4, PI/3, -PI/3};
    for (int j = 0; j < 6; j++) {
        double tryAng = angleToPathPoint + sideAngles[j];
        if (TryMove(i, tryAng, speed) >= MOVE_SUCCESS_THRESHOLD) {
            g_game.enemies[i].angle = tryAng;
            enemyStuckTimer[i] = 0;
            return 1;
        }
    }

    enemyStuckTimer[i]++;
    if (enemyStuckTimer[i] > 30) {
        enemyStuckTimer[i] = 0;
        enemyPathPos[i]++;
        if (enemyPathPos[i] >= enemyPathLen[i]) {
            enemyUsePath[i] = 0;
            return 0;
        }
    }

    return 1;
}


// 波次系统实现（重置版）
void InitWaveSystem(void) {
    g_game.currentWave = 0;
    g_game.totalWaves = 0;
    g_game.waveSpawnTimer = 0;
    g_game.waveCooldownTimer = 0;
    g_game.allWavesCompleted = 0;
    
    // 清空波次数据
    for (int i = 0; i < MAX_WAVES; i++) {
        g_game.waves[i].waveNumber = 0;
        g_game.waves[i].normalTanks = 0;
        g_game.waves[i].eliteTanks = 0;
        g_game.waves[i].scoutTanks = 0;
        g_game.waves[i].suicideTanks = 0;
        g_game.waves[i].slowerTanks = 0;
        g_game.waves[i].totalTanks = 0;
        g_game.waves[i].spawnedTanks = 0;
        g_game.waves[i].waveCompleted = 0;
    }
    
    printf("波次系统初始化完成\n");
}

// 根据关卡配置波次
void SetupWavesForLevel(Level* level) {
    InitWaveSystem();
    
    int totalTanks = level->normalTanks + level->eliteTanks + level->scoutTanks + level->suicideTanks + level->slowerTanks;
    
    // 根据敌人数量决定总波次数
    if (totalTanks <= 2) {
        g_game.totalWaves = 1;  // 最少敌人，一波
    } else if (totalTanks <= 4) {
        g_game.totalWaves = 2;  // 较少敌人，两波
    } else if (totalTanks <= 8) {
        g_game.totalWaves = 3;  // 中等敌人，三波
    } else {
        g_game.totalWaves = 4;  // 较多敌人，四波
    }
    
    // 分配每波的敌人数量
    int remainingNormal = level->normalTanks;
    int remainingElite = level->eliteTanks;
    int remainingScout = level->scoutTanks;
    int remainingSuicide = level->suicideTanks;
    int remainingSlower = level->slowerTanks;
    
    printf("=== 关卡【%s】波次配置 ===\n", level->name);
    printf("总敌人: %d (普通:%d, 精英:%d, 侦察:%d, 自爆:%d)\n",
           totalTanks, level->normalTanks, level->eliteTanks, level->scoutTanks, level->suicideTanks);
    printf("总波数: %d\n", g_game.totalWaves);
    
    for (int i = 0; i < g_game.totalWaves; i++) {
        g_game.waves[i].waveNumber = i + 1;
        
        // 计算本波次的敌人数量（均匀分配）
        int waveNormal = (i == g_game.totalWaves - 1) ? 
                         remainingNormal :  // 最后一波用剩余数量
                         (level->normalTanks + g_game.totalWaves - 1) / g_game.totalWaves;  // 向上取整
        
        int waveElite = (i == g_game.totalWaves - 1) ? 
                        remainingElite : 
                        (level->eliteTanks + g_game.totalWaves - 1) / g_game.totalWaves;  // 向上取整
        
        int waveScout = (i == g_game.totalWaves - 1) ? 
                        remainingScout : 
                        (level->scoutTanks + g_game.totalWaves - 1) / g_game.totalWaves;  // 向上取整

        int waveSuicide = (i == g_game.totalWaves - 1) ?
                          remainingSuicide :
                          (level->suicideTanks + g_game.totalWaves - 1) / g_game.totalWaves;

        int waveSlower = (i == g_game.totalWaves - 1) ?
                         remainingSlower :
                         (level->slowerTanks + g_game.totalWaves - 1) / g_game.totalWaves;

        // 确保不超过剩余数量
        waveNormal = (waveNormal > remainingNormal) ? remainingNormal : waveNormal;
        waveElite = (waveElite > remainingElite) ? remainingElite : waveElite;
        waveScout = (waveScout > remainingScout) ? remainingScout : waveScout;
        waveSuicide = (waveSuicide > remainingSuicide) ? remainingSuicide : waveSuicide;
        waveSlower = (waveSlower > remainingSlower) ? remainingSlower : waveSlower;

        g_game.waves[i].normalTanks = waveNormal;
        g_game.waves[i].eliteTanks = waveElite;
        g_game.waves[i].scoutTanks = waveScout;
        g_game.waves[i].suicideTanks = waveSuicide;
        g_game.waves[i].slowerTanks = waveSlower;
        g_game.waves[i].totalTanks = waveNormal + waveElite + waveScout + waveSuicide + waveSlower;
        g_game.waves[i].spawnedTanks = 0;
        g_game.waves[i].waveCompleted = 0;
        
        // 扣减剩余数量
        remainingNormal -= waveNormal;
        remainingElite -= waveElite;
        remainingScout -= waveScout;
        remainingSuicide -= waveSuicide;
        remainingSlower -= waveSlower;
        
        printf("波次 %d: 普通%d 精英%d 侦察%d 自爆%d 减速%d\n",
               g_game.waves[i].waveNumber,
               g_game.waves[i].normalTanks,
               g_game.waves[i].eliteTanks,
               g_game.waves[i].scoutTanks,
               g_game.waves[i].suicideTanks,
               g_game.waves[i].totalTanks);
    }
    
    g_game.currentWave = 0;  // 从第一波开始
    printf("开始第 1 波\n");
}

// 生成当前波次的敌人
void SpawnCurrentWave(void) {
    if (g_game.allWavesCompleted) return;
    if (g_game.currentWave >= g_game.totalWaves) {
        g_game.allWavesCompleted = 1;
        return;
    }
    
    Wave* wave = &g_game.waves[g_game.currentWave];
    
    // 波次冷却等待
    if (g_game.waveCooldownTimer > 0) {
        g_game.waveCooldownTimer--;
        
        // 冷却结束，开始下一波
        if (g_game.waveCooldownTimer == 0 && g_game.currentWave < g_game.totalWaves) {
            printf("=== 开始第 %d 波 ===\n", g_game.currentWave + 1);
        }
        return;
    }
    
    // 本波敌人已生成完毕，等待清场
    if (wave->spawnedTanks >= wave->totalTanks) {
        // 检查是否所有敌人都被消灭
        if (g_game.enemyCount == 0) {
            wave->waveCompleted = 1;
            printf("波次 %d 完成！\n", wave->waveNumber);
            
            // 准备下一波
            g_game.currentWave++;
            
            if (g_game.currentWave < g_game.totalWaves) {
                g_game.waveCooldownTimer = 180;  // 3秒冷却
                printf("3秒后开始下一波...\n");
            } else {
                g_game.allWavesCompleted = 1;
                printf("所有波次完成！\n");
            }
        }
        return;
    }
    
    // 生成敌人（按节奏）
    g_game.waveSpawnTimer++;
    if (g_game.waveSpawnTimer >= 40) {  // 每约0.67秒尝试生成一次（15帧/秒）
        g_game.waveSpawnTimer = 0;
        
        int spawned = 0;
        
        // 尝试生成普通坦克
        if (wave->normalTanks > 0 && g_game.enemyCount < MAX_ENEMIES) {
            SpawnNormalTank();
            wave->normalTanks--;
            wave->spawnedTanks++;
            spawned = 1;
        }
        // 尝试生成精英坦克
        else if (wave->eliteTanks > 0 && g_game.enemyCount < MAX_ENEMIES) {
            SpawnEliteTank();
            wave->eliteTanks--;
            wave->spawnedTanks++;
            spawned = 1;
        }
        // 尝试生成侦察坦克
        else if (wave->scoutTanks > 0 && g_game.enemyCount < MAX_ENEMIES) {
            SpawnScoutTank();
            wave->scoutTanks--;
            wave->spawnedTanks++;
            spawned = 1;
        }
        // 最后生成自爆坦克
        else if (wave->suicideTanks > 0 && g_game.enemyCount < MAX_ENEMIES) {
            int before = g_game.enemyCount;
            SpawnSuicideTank();
            if (g_game.enemyCount > before) {
                wave->suicideTanks--;
                wave->spawnedTanks++;
                spawned = 1;
            }
        }
        // 减速坦克（辅助单位）
        else if (wave->slowerTanks > 0 && g_game.enemyCount < MAX_ENEMIES) {
            int before = g_game.enemyCount;
            SpawnSlowerTank();
            if (g_game.enemyCount > before) {
                wave->slowerTanks--;
                wave->spawnedTanks++;
                spawned = 1;
            }
        }
        
        if (spawned) {
            printf("波次 %d: 生成敌人 %d/%d (剩余容量: %d)\n",
                   wave->waveNumber,
                   wave->spawnedTanks,
                   wave->totalTanks,
                   g_game.enemyCount);
        }
    }
}

// 更新波次系统
void UpdateWaveSystem(void) {
    if (g_game.mode != GAME_MODE_LEVEL) return;
    if (g_game.state != GAME_STATE_PLAYING) return;
    
    SpawnCurrentWave();
}

// 获取波次状态文本
const char* GetWaveStatusText(void) {
    static char buffer[100];
    
    if (g_game.mode != GAME_MODE_LEVEL) {
        return "无尽模式";
    }
    
    if (g_game.allWavesCompleted) {
        return "所有波次完成";
    }
    
    if (g_game.currentWave >= g_game.totalWaves) {
        return "波次结束";
    }
    
    Wave* wave = &g_game.waves[g_game.currentWave];
    
    if (g_game.waveCooldownTimer > 0) {
        int seconds = g_game.waveCooldownTimer / 60 + 1;
        sprintf(buffer, "波次 %d/%d 冷却 - %d秒后下一波",
                wave->waveNumber, g_game.totalWaves, seconds);
    } else {
        sprintf(buffer, "波次 %d/%d - 进度 %d/%d",
                wave->waveNumber, g_game.totalWaves,
                wave->spawnedTanks, wave->totalTanks);
    }
    
    return buffer;
}

static int SpawnSpecificTank(TankType tankType);

// 统计坦克类型数量
int CountTankType(TankType tankType) {
    int count = 0;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        if (g_game.enemies[i].health > 0 && g_game.enemies[i].tankType == tankType) {
            count++;
        }
    }
    return count;
}

// 生成普通坦克
void SpawnNormalTank() {
    if (g_game.enemyCount >= MAX_ENEMIES) return;
    if (CountTankType(TANK_TYPE_NORMAL) >= 5) return;
    SpawnSpecificTank(TANK_TYPE_NORMAL);
}

// 生成精英坦克
void SpawnEliteTank() {
    if (g_game.enemyCount >= MAX_ENEMIES) return;
    
    if (g_game.mode == GAME_MODE_ENDLESS && g_game.score < g_config.tanks[TANK_TYPE_ELITE].spawnScore) return;
    if (CountTankType(TANK_TYPE_ELITE) >= 3) return;
    SpawnSpecificTank(TANK_TYPE_ELITE);
}

// 生成侦察坦克
void SpawnScoutTank() {
    if (g_game.enemyCount >= MAX_ENEMIES) return;
    
    if (g_game.mode == GAME_MODE_ENDLESS && g_game.score < g_config.tanks[TANK_TYPE_SCOUT].spawnScore) return;
    if (CountTankType(TANK_TYPE_SCOUT) >= 3) return;
    SpawnSpecificTank(TANK_TYPE_SCOUT);
}

// 生成自爆坦克
void SpawnSuicideTank() {
    if (g_game.enemyCount >= MAX_ENEMIES) return;

    if (g_game.mode == GAME_MODE_ENDLESS && g_game.score < g_config.tanks[TANK_TYPE_SUICIDE].spawnScore) return;
    if (CountTankType(TANK_TYPE_SUICIDE) >= g_config.tanks[TANK_TYPE_SUICIDE].maxOnField) return;
    SpawnSpecificTank(TANK_TYPE_SUICIDE);
}

// 生成减速坦克
void SpawnSlowerTank() {
    if (g_game.enemyCount >= MAX_ENEMIES) return;

    if (g_game.mode == GAME_MODE_ENDLESS && g_game.score < g_config.tanks[TANK_TYPE_SLOWER].spawnScore) return;
    if (CountTankType(TANK_TYPE_SLOWER) >= g_config.tanks[TANK_TYPE_SLOWER].maxOnField) return;
    SpawnSpecificTank(TANK_TYPE_SLOWER);
}

// 生成屏障坦克
void SpawnBarrierTank() {
    if (g_game.enemyCount >= MAX_ENEMIES) return;

    if (g_game.mode == GAME_MODE_ENDLESS && g_game.score < g_config.tanks[TANK_TYPE_BARRIER].spawnScore) return;
    if (!CanSpawnTank(TANK_TYPE_BARRIER)) return;
    SpawnSpecificTank(TANK_TYPE_BARRIER);
}

// 生成护盾坦克
void SpawnShieldTank() {
    if (g_game.enemyCount >= MAX_ENEMIES) return;

    if (g_game.mode == GAME_MODE_ENDLESS && g_game.score < g_config.tanks[TANK_TYPE_SHIELD].spawnScore) return;
    if (!CanSpawnTank(TANK_TYPE_SHIELD)) return;
    SpawnSpecificTank(TANK_TYPE_SHIELD);
}

/* ===== 上帝模式（调试用） =====
   无视分数、解锁、场上数量上限，只保留 MAX_ENEMIES 硬上限避免数组越界。
   自动设置对应解锁标志，让后续 AI 逻辑（如护盾分配、屏障投放）正常工作。 */
void GodSpawnTank(TankType type) {
    if (g_game.enemyCount >= MAX_ENEMIES) return;
    switch (type) {
        case TANK_TYPE_ELITE:   g_game.eliteUnlocked   = 1; break;
        case TANK_TYPE_SCOUT:   g_game.scoutUnlocked   = 1; break;
        case TANK_TYPE_SUICIDE: g_game.suicideUnlocked = 1; break;
        case TANK_TYPE_SLOWER:  g_game.slowerUnlocked  = 1; break;
        case TANK_TYPE_BARRIER: g_game.barrierUnlocked = 1; break;
        case TANK_TYPE_SHIELD:  g_game.shieldUnlocked  = 1; break;
        default: break;
    }
    SpawnSpecificTank(type);
}

/* ===== AI 可视化 getter（供 ImGui 调试覆盖层使用） ===== */
int NavDebug_GetCellSize(void)  { return NAV_CELL_SIZE; }
int NavDebug_GetCols(void)      { return navCols; }
int NavDebug_GetRows(void)      { return navRows; }
const unsigned char* NavDebug_GetGrid(void) { return navBlocked; }

/* 取指定敌人的 A* 路径，返回路径点数，outX/outY 填入路径点（逻辑坐标） */
int NavDebug_GetEnemyPath(int enemyIdx, int* outLen, int* outPos,
                          const int** outX, const int** outY) {
    if (enemyIdx < 0 || enemyIdx >= MAX_ENEMIES) return 0;
    if (outLen) *outLen = enemyPathLen[enemyIdx];
    if (outPos) *outPos = enemyPathPos[enemyIdx];
    if (outX)   *outX   = enemyPathX[enemyIdx];
    if (outY)   *outY   = enemyPathY[enemyIdx];
    return enemyUsePath[enemyIdx];
}

/* 取指定敌人的沿墙状态：0=直走, 1=沿墙, 2=挣脱 */
int NavDebug_GetWallState(int enemyIdx) {
    if (enemyIdx < 0 || enemyIdx >= MAX_ENEMIES) return 0;
    return wallFollowState[enemyIdx];
}

/* 确保导航网格已构建（游戏初始化时调用，避免 Nav Grid 可视化延迟） */
void EnsureNavGridBuilt(void) {
    if (!navBuilt) {
        BuildNavGrid(1);
    }
}

// 检查是否为有效的敌人生成位置
static int IsValidEnemySpawnPosition(int x, int y) {
    Tank temp = {0};
    temp.x = x;
    temp.y = y;

    if (x < TANK_SIZE || x > WIDTH - TANK_SIZE || y < TANK_SIZE || y > HEIGHT - TANK_SIZE) {
        return 0;
    }
    if (fabs(x - g_game.player.x) < g_config.aiSpawnClearRadius && fabs(y - g_game.player.y) < g_config.aiSpawnClearRadius) {
        return 0;
    }

    for (int i = 0; i < PERMANENT_OBSTACLE_COUNT; i++) {
        int dx = x - g_game.permanentObstacles[i].x;
        int dy = y - g_game.permanentObstacles[i].y;
        int minDist = TANK_SIZE + 40 + (g_game.permanentObstacles[i].width / 2);
        if (dx * dx + dy * dy < minDist * minDist) {
            return 0;
        }
    }

    for (int i = 0; i < DESTROYABLE_OBSTACLE_COUNT; i++) {
        if (g_game.destroyableObstacles[i].health <= 0) continue;
        int dx = x - g_game.destroyableObstacles[i].x;
        int dy = y - g_game.destroyableObstacles[i].y;
        int minDist = TANK_SIZE + 20 + (g_game.destroyableObstacles[i].width / 2);
        if (dx * dx + dy * dy < minDist * minDist) {
            return 0;
        }
    }

    if (CheckTankObstacleCollision(temp)) {
        return 0;
    }
    return 1;
}

/* --------- 坦克运行时统一状态表（新增类型只改这张表 + UpdateTank_XXX） ---------
   包含：属性初始化、生成冷却、独立冷却字段指针、
         初始化/额外清理回调位标志（避免每类型重复写 switch）。
   声明在 enemy_ai.c 顶部，与 TankConfig（game.c）分治：
   TankConfig  = 平衡数值/策划可改（压力/上限/解锁分/生成间隔）
   TankRuntime = 运行时数值/代码可改（速度/血量/攻击/冷却/特殊状态）
*/

/* 初始化回调：在 speed/maxHealth/health/atk/cooldown 基本属性赋值后，
   对特殊状态数组执行清零或非零初始值。返回 0 表示无额外。 */
typedef void (*TankInitPerSlotFn)(int slotIndex);

/* 独立冷却：无尽模式刷出后需要写的值。
   - writePtr=NULL 表示该类型无独立冷却（normal/elite/scout）
   - dynamicIntervalFn != NULL 时用函数返回值；否则用 fallbackInterval
*/
typedef int (*TankIntervalFn)(void);

/* 逐槽位额外初始化：自杀/屏障/护盾。
   barrierDeployCooldown 和 shieldAssignCooldown 的半除预热值改为从 g_config 读取。 */
static void InitPerSlot_Suicide(int i) {
    g_game.suicideFuse[i] = 0;
    g_game.suicideArmed[i] = 0;
    g_game.suicideExplosionTimer[i] = 0;
    g_game.explosionActive[i] = 0;
}
static void InitPerSlot_Barrier(int i) {
    g_game.barrierDeployCooldown[i] = g_config.tanks[TANK_TYPE_BARRIER].barrierDeployCooldown / 2;
}
static void InitPerSlot_Shield(int i) {
    g_game.shieldAssignCooldown[i] = 60;
}

typedef struct {
    int            speed;
    int            maxHealth;
    int            attackPower;
    int            hasNormalCooldown;          /* 0=屏障/自爆这种不射击或射击逻辑在 AI 里，=99999 占位 */
    int            cooldownBaseDivisor;        /* 通常 1/2 提前预热，0 代表使用 cooldownBaseDivisor2 直接赋值 */
    int            cooldownJitterRange;        /* ENEMY_COOLDOWN_JITTER_*：0 表示不用 jitter */
    int            cooldownFallbackFixed;      /* 非 0 直接覆盖：如自爆=99999，屏障=99999 */
    int           *indieCooldownWritePtr;      /* NULL=无，刷出后 *ptr = 间隔值 */
    TankIntervalFn indieCooldownFn;            /* 非 NULL 先函数返回；否则 fallback */
    int            indieCooldownFallback;      /* indieCooldownFn 为 NULL 时的 fallback 值，0 写 GetSpawnInterval(type) 默认 */
    TankInitPerSlotFn extraInit;               /* NULL=无 */
    int            scoutStartsCooldownHalf;    /* 仅 SCOUT：预热不半除，不射击冷却在普通射击时就等于 scout 默认值（=0） */
} TankRuntimeStats;

/* 注意：数值部分（speed/maxHealth/attackPower/cooldownJitterRange/cooldownFallbackFixed）
   在 ApplyConfigToRuntimeStats 中从 g_config 同步覆盖。这里仅初始化代码绑定的字段（函数指针/指针/除数）。*/
static TankRuntimeStats g_tankRuntime[TANK_TYPE_COUNT] = {
    [TANK_TYPE_NORMAL] = {
        .hasNormalCooldown = 1,
        .cooldownBaseDivisor = 2,
        .indieCooldownWritePtr = NULL,
    },
    [TANK_TYPE_ELITE] = {
        .hasNormalCooldown = 1,
        .cooldownBaseDivisor = 2,
        .indieCooldownWritePtr = NULL,
    },
    [TANK_TYPE_SCOUT] = {
        .hasNormalCooldown = 1,
        .cooldownBaseDivisor = 1,
        .scoutStartsCooldownHalf = 0,
        .indieCooldownWritePtr = NULL,
    },
    [TANK_TYPE_SUICIDE] = {
        .cooldownFallbackFixed = 99999,
        .extraInit = InitPerSlot_Suicide,
    },
    [TANK_TYPE_SLOWER] = {
        .hasNormalCooldown = 1,
        .cooldownBaseDivisor = 2,
    },
    [TANK_TYPE_BARRIER] = {
        .speed = 0, .attackPower = 0,
        .cooldownFallbackFixed = 99999,
        .extraInit = InitPerSlot_Barrier,
    },
    [TANK_TYPE_SHIELD] = {
        .hasNormalCooldown = 1,
        .cooldownBaseDivisor = 1,
        .extraInit = InitPerSlot_Shield,
    },
};

/* 把 g_config 的配置同步写入 g_tankRuntime（每次 LoadConfig 调用一次）。
   注意：函数指针、indieCooldownWritePtr 等代码绑定字段不重写。 */
void ApplyConfigToRuntimeStats(void) {
    for (int t = 0; t < TANK_TYPE_COUNT; t++) {
        TankTypeConfig const *tc = &g_config.tanks[t];
        g_tankRuntime[t].speed             = tc->speed;
        g_tankRuntime[t].maxHealth         = tc->health;
        g_tankRuntime[t].attackPower       = tc->attack;
        g_tankRuntime[t].cooldownJitterRange = tc->cooldownJitter;
        /* 自爆/屏障 cooldownFallbackFixed 在表初始化时硬填 99999，保持不变（配置里 cooldown=0 时） */
        if (g_tankRuntime[t].cooldownFallbackFixed == 0 && tc->cooldown == 0) {
            g_tankRuntime[t].cooldownFallbackFixed = 99999; /* 兼容：屏障/自爆无 cooldown 配置 */
        }
    }
}

/* 自爆坦克生成冷却（无尽模式） */
static int suicideSpawnCooldown = 0;

/* 独立冷却查询表（每类型有冷却值时，写入哪个 g_game 字段；刷出后再写冷却值）：
   无法全放进上面 TankRuntimeStats 的原因是 g_game.*Cooldown 类型不同，
   自杀在本地 static 变量。封装成一个 per-type write helper 就可以了。 */
static int *GetIndieCooldownWritePtrForType(TankType type)
{
    switch (type) {
        case TANK_TYPE_SUICIDE: return &suicideSpawnCooldown;
        case TANK_TYPE_SLOWER:  return &g_game.slowerSpawnCooldown;
        case TANK_TYPE_BARRIER: return &g_game.barrierSpawnCooldown;
        case TANK_TYPE_SHIELD:  return &g_game.shieldSpawnCooldown;
        default: return NULL;
    }
}
static int GetIndieCooldownIntervalForType(TankType type)
{
    switch (type) {
        case TANK_TYPE_SUICIDE: {
            int interval = g_config.tanks[TANK_TYPE_SUICIDE].spawnInterval;
            if (CountTankType(TANK_TYPE_SLOWER) > 0) interval = (int)(interval * 0.7);
            return interval;
        }
        case TANK_TYPE_SLOWER:  return g_config.tanks[TANK_TYPE_SLOWER].spawnInterval;
        case TANK_TYPE_BARRIER: return g_config.tanks[TANK_TYPE_BARRIER].spawnInterval;
        case TANK_TYPE_SHIELD:  return g_config.tanks[TANK_TYPE_SHIELD].spawnInterval;
        default: return 0;
    }
}

/* 供 CalcSpawnWeights 与 SpawnEndless 调：在冷却中则不允许刷 */
static int IsTypeInIndieCooldown(TankType type)
{
    int *p = GetIndieCooldownWritePtrForType(type);
    return p && *p > 0;
}

/* 统一减所有独立冷却（自杀/减速/屏障/护盾，
   新增类型只需扩展 GetIndieCooldownWritePtrForType 的 switch） */
static void TickAllIndieCooldowns(void)
{
    for (int t = 0; t < TANK_TYPE_COUNT; t++) {
        int *p = GetIndieCooldownWritePtrForType((TankType)t);
        if (p && *p > 0) (*p)--;
    }
}


// 无尽模式：计算各类型生成权重，返回总权重
int CalcSpawnWeights(int* weights, int* total) {
    for (int t = 0; t < TANK_TYPE_COUNT; t++) weights[t] = 0;
    int totalWeight = 0;

    for (int t = 0; t < TANK_TYPE_COUNT; t++) {
        TankType type = (TankType)t;
        if (!CanSpawnTank(type)) continue;

        /* 独立冷却中跳过 */
        if (IsTypeInIndieCooldown(type)) continue;

        int typeCap = GetTypePressureCap(type);
        int typeCurrent = CountTypePressure(type);
        int remaining = typeCap - typeCurrent;
        if (remaining <= 0) continue;

        // 权重 = 剩余容量（按压力值计），压力值大的类型不额外加权
        int w = remaining + 1;

        // 精英权重降低（纯肉，减少出场频率）
        if (type == TANK_TYPE_ELITE) {
            w = w * 7 / 10;  // ×0.7
            if (w < 1) w = 1;
        }

        weights[t] = w;
        totalWeight += w;
    }

    *total = totalWeight;
    return totalWeight;
}

// 查询某类型当前生成概率（0.0~1.0），调试用
double GetSpawnProbability(TankType type) {
    if (g_game.mode != GAME_MODE_ENDLESS) return 0.0;
    if (g_game.newlyUnlockedType != TANK_TYPE_COUNT) {
        // 解锁优先状态下，只有被解锁类型概率为1
        return (type == g_game.newlyUnlockedType) ? 1.0 : 0.0;
    }
    int weights[TANK_TYPE_COUNT];
    int total;
    CalcSpawnWeights(weights, &total);
    if (total <= 0) return 0.0;
    return (double)weights[type] / (double)total;
}

// 无尽模式：加权随机生成敌人
static void SpawnEndlessEnemyByWeight(void) {
    // 刚解锁的坦克类型优先生成（保证解锁后下一个就是它，绕过压力检查只保留硬上限）
    if (g_game.newlyUnlockedType != TANK_TYPE_COUNT) {
        TankType nu = (TankType)g_game.newlyUnlockedType;
        const TankConfig* nc = GetTankConfig(nu);
        if (nc && g_game.enemyCount < MAX_ENEMIES && CountTankType(nu) < nc->maxOnField) {
            if (SpawnSpecificTank(nu)) {
                int *cdPtr = GetIndieCooldownWritePtrForType(nu);
                if (cdPtr) *cdPtr = GetIndieCooldownIntervalForType(nu);
            }
            g_game.newlyUnlockedType = TANK_TYPE_COUNT;
            return;
        }
        // 硬上限已满（刚解锁几乎不可能），放弃优先权走正常流程
        g_game.newlyUnlockedType = TANK_TYPE_COUNT;
    }

    int weights[TANK_TYPE_COUNT] = {0};
    int totalWeight = 0;
    CalcSpawnWeights(weights, &totalWeight);

    if (totalWeight <= 0) return;

    int roll = rand() % totalWeight;
    for (int t = 0; t < TANK_TYPE_COUNT; t++) {
        if (roll < weights[t]) {
            TankType type = (TankType)t;
            if (SpawnSpecificTank(type)) {
                int *cdPtr = GetIndieCooldownWritePtrForType(type);
                if (cdPtr) *cdPtr = GetIndieCooldownIntervalForType(type);
            }
            return;
        }
        roll -= weights[t];
    }
}

/* 从配置读取冷却（不再依赖宏到枚举映射的 switch）。
   自爆/屏障返回 0,0（由 cooldownFallbackFixed=99999 兜底直接赋值）。
   其他 5 种类型从 g_config.tanks[type] 直接读取 cooldown 和 cooldownJitter。*/
static int ComputeInitCooldownForType(TankType type, int *pJitterOut)
{
    if (type < 0 || type >= TANK_TYPE_COUNT) {
        *pJitterOut = 0;
        return 0;
    }
    *pJitterOut = g_config.tanks[type].cooldownJitter;
    return g_config.tanks[type].cooldown;
}

static int SpawnSpecificTank(TankType tankType) {
    if (g_game.enemyCount >= MAX_ENEMIES) return 0;
    if (tankType < 0 || tankType >= TANK_TYPE_COUNT) return 0;

    TankRuntimeStats const *rs = &g_tankRuntime[tankType];

    for (int i = 0; i < MAX_ENEMIES; i++) {
        if (g_game.enemies[i].health <= 0) {
            int attempts = 0;

            while (attempts < 20) {
                attempts++;

                int tryX = 100 + rand() % (WIDTH - 200);
                int tryY = 50 + rand() % 200;

                if (!IsValidEnemySpawnPosition(tryX, tryY)) {
                    continue;
                }

                g_game.enemies[i].x = tryX;
                g_game.enemies[i].y = tryY;
                g_game.enemies[i].angle = 0;
                g_game.enemies[i].turretAngle = 0;
                g_game.enemies[i].tankType = tankType;

                /* 公共状态：完整清零槽位 AI 状态（修复 bug 10：上一只自爆/普通坦克
                   的 stuck/wall/path 残留不再污染下一只） */
                enemyStuckTimer[i] = 0;
                enemyUsePath[i] = 0;
                enemyPathLen[i] = 0;
                enemyPathPos[i] = 0;
                enemyPathAge[i] = 0;
                enemyPathTargetX[i] = 0.0;
                enemyPathTargetY[i] = 0.0;
                wallFollowState[i] = 0;
                wallFollowSide[i] = 0;
                wallFollowTimer[i] = 0;
                wallFollowAnchor[i] = 0.0;
                escapeTimer[i] = 0;
                escapeAngle[i] = 0.0;
                g_game.scoutDodgeState[i] = 0;
                g_game.scoutDodgeTimer[i] = 0;
                g_game.scoutDodgeCooldown[i] = 0;
                /* 通用属性（来自 TankRuntimeStats 表） */
                g_game.enemies[i].speed       = rs->speed;
                g_game.enemies[i].maxHealth   = rs->maxHealth;
                g_game.enemies[i].health      = rs->maxHealth;
                g_game.enemies[i].attackPower = rs->attackPower;

                /* 冷却：cooldownFallbackFixed>0 直接赋值（自爆/屏障 99999）；
                   否则按 base/divisor + jitter（对应原 7 种 case 语义） */
                if (rs->cooldownFallbackFixed > 0) {
                    g_game.enemies[i].cooldown = rs->cooldownFallbackFixed;
                } else {
                    int jtr = 0;
                    int baseC = ComputeInitCooldownForType(tankType, &jtr);
                    int cd;
                    if (rs->cooldownBaseDivisor >= 2) cd = baseC / rs->cooldownBaseDivisor;
                    else                               cd = baseC;
                    if (jtr > 0) cd += (rand() % jtr);
                    g_game.enemies[i].cooldown = cd;
                }

                /* 类型特定额外初始化（自杀/屏障/护盾），来自表回调 */
                if (rs->extraInit) rs->extraInit(i);

                /* 创建 C++ 行为组件（移动+攻击+特殊组合），由 EnemyBehavior_Update 调度。
                   防御性销毁旧 behavior（槽位重用时应为 NULL，兜底防泄漏） */
                if (g_game.enemies[i].behavior != NULL) {
                    EnemyBehavior_Destroy(g_game.enemies[i].behavior);
                }
                g_game.enemies[i].behavior = EnemyBehavior_Create(tankType);

                g_game.enemyCount++;
                return 1;
            }
            return 0;
        }
    }
    return 0;
}

// 关卡模式生成敌人
// 根据关卡配置数据生成
void SpawnLevelTanks() {
    if (g_game.mode != GAME_MODE_LEVEL) return;
    if (g_game.state != GAME_STATE_PLAYING) return;
    
    // 使用静态变量跟踪已生成的敌人
    static int normalSpawned = 0;
    static int eliteSpawned = 0;
    static int scoutSpawned = 0;
    static int spawnTimer = 0;
    
    // 获取当前关卡
    Level* level = &g_game.levels[g_game.currentLevelIndex];
    
    // 检测是否需要重置（关卡重新开始时）
    if (g_game.score == 0 && g_game.enemyCount == 0) {
        normalSpawned = 0;
        eliteSpawned = 0;
        scoutSpawned = 0;
        spawnTimer = 0;
    }
    
    // 增加生成计时器
    spawnTimer++;
    
    // 每隔1秒检查是否需要生成敌人
    if (spawnTimer >= 60) {  // 60帧 = 1秒（基于60fps）
        spawnTimer = 0;
        
        // 生成普通坦克
        if (normalSpawned < level->normalTanks && g_game.enemyCount < MAX_ENEMIES) {
            int spawned = SpawnSpecificTank(TANK_TYPE_NORMAL);
            if (spawned) normalSpawned++;
        }
        
        // 生成精英坦克
        else if (eliteSpawned < level->eliteTanks && g_game.enemyCount < MAX_ENEMIES) {
            int spawned = SpawnSpecificTank(TANK_TYPE_ELITE);
            if (spawned) eliteSpawned++;
        }
        
        // 生成侦察坦克
        else if (scoutSpawned < level->scoutTanks && g_game.enemyCount < MAX_ENEMIES) {
            int spawned = SpawnSpecificTank(TANK_TYPE_SCOUT);
            if (spawned) scoutSpawned++;
        }
    }
    
    // 调试信息
    static int debugTimer = 0;
    debugTimer++;
    if (debugTimer >= 180) {  // 每3秒打印一次
        debugTimer = 0;
        printf("关卡敌人状态: 普通=%d/%d, 精英=%d/%d, 侦察=%d/%d, 当前敌人=%d\n",
               normalSpawned, level->normalTanks,
               eliteSpawned, level->eliteTanks,
               scoutSpawned, level->scoutTanks,
               g_game.enemyCount);
    }
}



// 检查是否需要躲避子弹
int ShouldDodgeBullet(Tank enemy) {
    for (int i = 0; i < MAX_BULLETS; i++) {
        if (g_game.bullets[i].active && g_game.bullets[i].isPlayer) {
            double dx = g_game.bullets[i].x - enemy.x;
            double dy = g_game.bullets[i].y - enemy.y;
            double distance = sqrt(dx * dx + dy * dy);
            if (distance < 150) {
                return 1;
            }
        }
    }
    return 0;
}

// 设置躲避方向
void SetDodgeDirection(int enemyIndex) {
    Tank enemy = g_game.enemies[enemyIndex];
    double dx = g_game.player.x - enemy.x;
    double dy = g_game.player.y - enemy.y;
    double toPlayerAngle = atan2(dy, dx);

    if (g_game.scoutDodgeState[enemyIndex] == 0) {
        if (rand() % 2 == 0) {
            g_game.scoutDodgeState[enemyIndex] = 1;
            g_game.scoutDodgeAngle[enemyIndex] = toPlayerAngle - PI / 2;
        } else {
            g_game.scoutDodgeState[enemyIndex] = 2;
            g_game.scoutDodgeAngle[enemyIndex] = toPlayerAngle + PI / 2;
        }
    }
    g_game.scoutDodgeTimer[enemyIndex] = 10;
}

/* ===================== 分类型更新函数（组件化拆分） =====================
   原整体 UpdateTank_* 已按"移动 / 攻击 / 特殊"三段拆分，由 C++ 的 CEnemyBehavior
   按固定顺序调度（见 enemy_behavior.cpp）。EnemyUpdateCtx 已移至 game.h，
   各段函数声明见 enemy_ai.h。
   - 每段代码字面保持原版语义，仅按阶段切分
   - rand() 调用顺序：移动阶段 → 攻击阶段 → 特殊阶段，与原版一致
   - 边界限制（不含 rand）提取为公共 EnemyAI_ClampBoundaries
--------------------------------------------------------------------------------- */

/* 公共：边界限制（原版各 UpdateTank_* 末尾一致的 4 行 if） */
void EnemyAI_ClampBoundaries(int i)
{
    if (g_game.enemies[i].x < TANK_SIZE) g_game.enemies[i].x = TANK_SIZE;
    if (g_game.enemies[i].x > WIDTH - TANK_SIZE) g_game.enemies[i].x = WIDTH - TANK_SIZE;
    if (g_game.enemies[i].y < TANK_SIZE) g_game.enemies[i].y = TANK_SIZE;
    if (g_game.enemies[i].y > HEIGHT - TANK_SIZE) g_game.enemies[i].y = HEIGHT - TANK_SIZE;
}

/* 自爆坦克 - 移动：armed 与未armed 状态共用 A星寻路或沿墙冲向玩家；仅未armed 做卡住检测（原版 armed 分支不做） */
void EnemyAI_Move_Suicide(int i, const EnemyUpdateCtx *ctx)
{
    double distance = ctx->distance;
    double targetAngle = ctx->targetAngle;
    double oldX = ctx->oldX;
    double oldY = ctx->oldY;

    g_game.enemies[i].turretAngle = targetAngle;

    /* 移动：armed/!armed 逻辑一致（原版两分支移动代码相同） */
    if (enemyUsePath[i]) {
        if (!IsPathStillValid(i, 0)) {
            /* 路径已失效，下帧会因 stuckTimer 重规划 */
        } else if (!MoveAlongPath(i, g_game.enemies[i].speed)) {
            enemyUsePath[i] = 0;
        }
    } else {
        MoveWithWallFollow(i, targetAngle, g_game.enemies[i].speed);
    }

    /* 卡住检测：仅 !armed 状态执行（原版 armed 分支不做卡住检测） */
    if (!g_game.suicideArmed[i]) {
        double moveDist = hypot(g_game.enemies[i].x - oldX, g_game.enemies[i].y - oldY);
        if (moveDist < 0.5) {
            enemyStuckTimer[i]++;
            if (enemyStuckTimer[i] > 30 && !enemyUsePath[i]) {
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
            /* 自爆坦克：只有距离极近（马上要爆炸）才关路径，
               避免在中距离反复开/关路径导致只闪一下 */
            if (enemyUsePath[i] && distance < g_config.tanks[TANK_TYPE_SUICIDE].suicideTriggerDist - 10) {
                enemyUsePath[i] = 0;
            }
        }
    }

    EnemyAI_ClampBoundaries(i);
}

/* 自爆坦克 - 特殊：未引爆→到达触发距离进入引信；已引爆→倒计时到点爆炸(设 health=0) */
void EnemyAI_Special_SuicideExplode(int i, const EnemyUpdateCtx *ctx)
{
    double distance = ctx->distance;

    if (!g_game.suicideArmed[i]) {
        /* 到达触发距离，进入引爆倒计时 */
        if (distance < g_config.tanks[TANK_TYPE_SUICIDE].suicideTriggerDist) {
            g_game.suicideArmed[i] = 1;
            g_game.suicideFuse[i] = g_config.tanks[TANK_TYPE_SUICIDE].suicideFuseFrames;
            g_game.enemies[i].speed = g_config.tanks[TANK_TYPE_SUICIDE].suicideSpeedArmed;
        }
    } else {
        /* 已引爆：倒计时，到点爆炸 */
        g_game.suicideFuse[i]--;
        if (g_game.suicideFuse[i] <= 0) {
            /* 爆炸 */
            g_game.explosionX[i] = g_game.enemies[i].x;
            g_game.explosionY[i] = g_game.enemies[i].y;
            g_game.explosionActive[i] = 1;
            g_game.suicideExplosionTimer[i] = 30;
            ApplyExplosionDamage(g_game.enemies[i].x, g_game.enemies[i].y,
                                g_config.tanks[TANK_TYPE_SUICIDE].suicideExplosionRadius, g_config.tanks[TANK_TYPE_SUICIDE].attack, 0);
            g_game.enemies[i].health = 0;
            g_game.enemyCount--;
            g_game.score += 50;
        }
    }
}

/* 减速坦克 - 攻击：射击减速弹（含 cooldown jitter rand） */
void EnemyAI_Attack_Slower(int i, const EnemyUpdateCtx *ctx)
{
    (void)ctx;
    g_game.enemies[i].cooldown--;
    if (g_game.enemies[i].cooldown <= 0) {
        FireBullet(&g_game.enemies[i], 0);
        g_game.enemies[i].cooldown = g_config.tanks[TANK_TYPE_SLOWER].cooldown + rand() % g_config.tanks[TANK_TYPE_SLOWER].cooldownJitter;
    }
}

/* 屏障坦克 - 特殊：投放屏障（含冷却，无 rand） */
void EnemyAI_Special_BarrierDeploy(int i, const EnemyUpdateCtx *ctx)
{
    (void)ctx;
    g_game.barrierDeployCooldown[i]--;
    if (g_game.barrierDeployCooldown[i] <= 0) {
        DeployBarrier(i);
        g_game.barrierDeployCooldown[i] = g_config.tanks[TANK_TYPE_BARRIER].barrierDeployCooldown;
    }
}

/* 护盾坦克 - 特殊：分配护盾（优先级 自>侦察>减速>屏障，无 rand） */
void EnemyAI_Special_ShieldAssign(int i, const EnemyUpdateCtx *ctx)
{
    (void)ctx;
    g_game.shieldAssignCooldown[i]--;
    if (g_game.shieldAssignCooldown[i] <= 0) {
        /* 优先：自身 > 侦察 > 减速 > 屏障 */
        int priorityTargets[4] = { i, -1, -1, -1 };
        int pIdx = 1;
        /* 搜索侦察（优先最近的） */
        int scoutIdx = -1, scoutDist = 1e9;
        int slowerIdx = -1, slowerDist = 1e9;
        int barrierIdx = -1, barrierDist = 1e9;
        for (int j = 0; j < MAX_ENEMIES; j++) {
            if (j == i) continue;
            if (g_game.enemies[j].health <= 0) continue;
            double ddx = g_game.enemies[j].x - g_game.player.x;
            double ddy = g_game.enemies[j].y - g_game.player.y;
            int d2 = (int)(ddx*ddx + ddy*ddy);
            if (g_game.enemies[j].tankType == TANK_TYPE_SCOUT && d2 < scoutDist) {
                scoutDist = d2; scoutIdx = j;
            }
            if (g_game.enemies[j].tankType == TANK_TYPE_SLOWER && d2 < slowerDist) {
                slowerDist = d2; slowerIdx = j;
            }
            if (g_game.enemies[j].tankType == TANK_TYPE_BARRIER && d2 < barrierDist) {
                barrierDist = d2; barrierIdx = j;
            }
        }
        if (scoutIdx >= 0) priorityTargets[pIdx++] = scoutIdx;
        if (slowerIdx >= 0) priorityTargets[pIdx++] = slowerIdx;
        if (barrierIdx >= 0) priorityTargets[pIdx++] = barrierIdx;

        /* 尝试分配 */
        int assigned = 0;
        for (int p = 0; p < pIdx && !assigned; p++) {
            int tgt = priorityTargets[p];
            if (tgt < 0) continue;
            if (AssignShield(i, tgt)) assigned = 1;
        }
        /* 每次分配冷却 90 帧 */
        g_game.shieldAssignCooldown[i] = 90;
    }
}

/* 普通/精英/侦察/护盾 - 攻击：射击 + cooldown，按 tankType 取配置（含 jitter rand）。
   统一用 g_game.enemies[i].tankType 索引 g_config.tanks，覆盖 NORMAL/ELITE/SCOUT/SHIELD，
   rand() 调用次数与原版各分支一致（cooldown<=0 时调一次）。 */
void EnemyAI_Attack_Standard(int i, const EnemyUpdateCtx *ctx)
{
    (void)ctx;
    g_game.enemies[i].cooldown--;
    if (g_game.enemies[i].cooldown <= 0) {
        FireBullet(&g_game.enemies[i], 0);
        TankType tt = (TankType)g_game.enemies[i].tankType;
        int cd = g_config.tanks[tt].cooldown;
        int jtr = g_config.tanks[tt].cooldownJitter;
        g_game.enemies[i].cooldown = cd + (jtr > 0 ? (rand() % jtr) : 0);
    }
}

/* 空操作组件（自爆/屏障无攻击，多数类型无特殊） */
void EnemyAI_Attack_None(int i, const EnemyUpdateCtx *ctx) { (void)i; (void)ctx; }
void EnemyAI_Special_None(int i, const EnemyUpdateCtx *ctx) { (void)i; (void)ctx; }

void UpdateEnemies() {
    // P1：推进敌人减速 debuff 计时（必须在移动前调用，否则首帧减速不生效）
    UpdateEnemySlowDebuffs();
    // 更新减速区域计时
    UpdateSlowZones();
    // 更新屏障计时
    UpdateBarriers();
    // 更新护盾计时
    UpdateShields();

    for (int i = 0; i < MAX_BULLETS; i++) {
        if (g_game.bullets[i].active && g_game.bullets[i].isPlayer) {
            g_game.bullets[i].shooterIndex = -1;
        }
    }
    
    if (g_game.mode == GAME_MODE_ENDLESS) {
        // 无尽模式：统一生成计时器，到时间后加权随机选择类型
        g_game.normalSpawnTimer++;
        TickAllIndieCooldowns();

        // 统计当前已解锁的类型数量，用于平衡总刷新频率
        int unlockedCount = 0;
        for (int t = 0; t < TANK_TYPE_COUNT; t++) {
            if (GetTypePressureCap((TankType)t) > 0) {
                unlockedCount++;
            }
        }
        if (unlockedCount < 1) unlockedCount = 1;

        int baseInterval = GetSpawnInterval(TANK_TYPE_NORMAL);
        int currentInterval = baseInterval / unlockedCount;

        // 基于压力值的速率调整：75%压力为正常值
        // 0%→0.4×（快速补兵），75%→1.0×（正常），100%→1.8×（放慢）
        int pressureLimit = GetPressureLimit();
        int currentPressure = GetCurrentPressure();
        if (pressureLimit > 0) {
            double pressureRatio = (double)currentPressure / pressureLimit;
            if (pressureRatio < 0) pressureRatio = 0;
            if (pressureRatio > 1) pressureRatio = 1;
            double pressureMult;
            if (pressureRatio < 0.75) {
                pressureMult = 0.4 + (pressureRatio / 0.75) * 0.6;
            } else {
                pressureMult = 1.0 + ((pressureRatio - 0.75) / 0.25) * 0.8;
            }
            currentInterval = (int)(currentInterval * pressureMult);
        }

        if (currentInterval < 10) currentInterval = 10;

        if (g_game.normalSpawnTimer >= currentInterval) {
            SpawnEndlessEnemyByWeight();
            g_game.normalSpawnTimer = 0;
        }
    } else {
        // 关卡模式，使用波次系统
		UpdateWaveSystem();
    }

    // 更新敌人移动和攻击逻辑
    static int enemyMoveCounter = 0;
    enemyMoveCounter++;
    (void)enemyMoveCounter;  // 保留计数器变量，但不再用于隔帧移动

    for (int i = 0; i < MAX_ENEMIES; i++) {
        if (g_game.enemies[i].health > 0) {
            // P1：应用我方减速弹减速 debuff（临时改 speed，行为更新完恢复原值）
            int origSpeed = g_game.enemies[i].speed;
            double factor = g_game.enemySlowDebuffFactor[i];
            if (factor > 0.0 && factor < 1.0) {
                // 先转 double 再缩放，保证 speed=1 时也有 0.4 帧移而不是整数 0
                double scaled = (double)origSpeed * factor;
                if (scaled < 0.5) scaled = 0.5;  // 最小 0.5 像素/帧，防止"禁锢"
                // C++ 组件里 MoveWithWallFollow / TryMove 接受 double speed，
                // 所以直接把 tanks[i].speed 的实际语义视为当前帧移动标量即可；
                // 为兼容 int 字段，向下取整保证 speed >= 1（若 origSpeed >=1 且 factor=0.4 时）
                int newSpeed = (int)scaled;
                if (newSpeed < 1) newSpeed = 1;
                // 若 C++ 组件用 speed/2 整数除法的旧代码（已修复为 double /2.0，此处仍兜底）
                g_game.enemies[i].speed = newSpeed;
            }

            double vdx = g_game.player.x - g_game.enemies[i].x;
            double vdy = g_game.player.y - g_game.enemies[i].y;
            double distance = sqrt(vdx * vdx + vdy * vdy);
            double targetAngle = atan2(vdy, vdx);
            int safeDistance = g_config.aiSafeDistance;
            double oldX = g_game.enemies[i].x;
            double oldY = g_game.enemies[i].y;

            /* 打包公共上下文，移动/攻击/特殊组件共享（不重复计算） */
            EnemyUpdateCtx ctx = {
                .distance = distance,
                .targetAngle = targetAngle,
                .safeDistance = safeDistance,
                .oldX = oldX, .oldY = oldY,
            };
            /* C++ 组件层按"移动→攻击→特殊"顺序调度，等价原版 g_tankUpdateFns[type]。
               behavior 可能为 NULL（旧存档槽位或创建失败），Update 内部自检 NULL。 */
            EnemyBehavior_Update(g_game.enemies[i].behavior, i, &ctx);

            // P1：若行为（如自爆进入 armed）主动修改了 speed，则以修改后的新值作为"原始 speed"
            //   避免把 suicideSpeedArmed 恢复成 armed 之前的旧值。
            if (g_game.enemies[i].speed != origSpeed
                && g_game.suicideArmed[i]
                && g_game.enemies[i].tankType == TANK_TYPE_SUICIDE) {
                origSpeed = g_game.enemies[i].speed;
            }
            // 恢复 speed 原值（防止 debuff 缩放或 C++ 代码误改后残留）
            g_game.enemies[i].speed = origSpeed;
        }
    }

    // 敌间分离：距离过近的坦克互相推开，避免全部叠在一起
    {
        double sepDist = TANK_SIZE * 0.9;  // 小于这个距离就分离
        double sepForce = 0.8;              // 推开力度
        for (int i = 0; i < MAX_ENEMIES; i++) {
            if (g_game.enemies[i].health <= 0) continue;
            for (int j = i + 1; j < MAX_ENEMIES; j++) {
                if (g_game.enemies[j].health <= 0) continue;
                double dx = g_game.enemies[j].x - g_game.enemies[i].x;
                double dy = g_game.enemies[j].y - g_game.enemies[i].y;
                double dist = sqrt(dx*dx + dy*dy);
                if (dist < sepDist && dist > 0.1) {
                    double overlap = (sepDist - dist) * 0.5 * sepForce;
                    double nx = dx / dist;
                    double ny = dy / dist;
                    g_game.enemies[i].x -= nx * overlap;
                    g_game.enemies[i].y -= ny * overlap;
                    g_game.enemies[j].x += nx * overlap;
                    g_game.enemies[j].y += ny * overlap;
                }
            }
        }
        // 分离后再做一次边界限制
        for (int i = 0; i < MAX_ENEMIES; i++) {
            if (g_game.enemies[i].health <= 0) continue;
            if (g_game.enemies[i].x < TANK_SIZE) g_game.enemies[i].x = TANK_SIZE;
            if (g_game.enemies[i].x > WIDTH - TANK_SIZE) g_game.enemies[i].x = WIDTH - TANK_SIZE;
            if (g_game.enemies[i].y < TANK_SIZE) g_game.enemies[i].y = TANK_SIZE;
            if (g_game.enemies[i].y > HEIGHT - TANK_SIZE) g_game.enemies[i].y = HEIGHT - TANK_SIZE;
        }
    }

    // 更新爆炸动画计时（独立于敌人存活状态）
    for (int i = 0; i < MAX_ENEMIES; i++) {
        if (g_game.explosionActive[i] && g_game.suicideExplosionTimer[i] > 0) {
            g_game.suicideExplosionTimer[i]--;
            if (g_game.suicideExplosionTimer[i] <= 0) {
                g_game.explosionActive[i] = 0;
            }
        }
    }

    // 清理已死亡但 behavior 未销毁的敌人（自爆在 Special 阶段设 health=0，
    // 不经过 CheckCollisions 子弹击杀分支，需在此兜底销毁，防止内存泄漏）
    for (int i = 0; i < MAX_ENEMIES; i++) {
        if (g_game.enemies[i].health <= 0 && g_game.enemies[i].behavior != NULL) {
            EnemyBehavior_Destroy(g_game.enemies[i].behavior);
            g_game.enemies[i].behavior = NULL;
        }
    }
}
