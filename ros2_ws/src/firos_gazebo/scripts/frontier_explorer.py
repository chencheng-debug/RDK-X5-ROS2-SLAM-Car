#!/usr/bin/env python3
import heapq
import math
import threading
import time

import numpy as np
import rclpy
from geometry_msgs.msg import PoseStamped
from nav_msgs.msg import OccupancyGrid
from rclpy.executors import SingleThreadedExecutor
from rclpy.node import Node
from rclpy.qos import DurabilityPolicy, QoSProfile, ReliabilityPolicy
from scipy import ndimage
from tf2_ros import Buffer, TransformListener

from nav2_simple_commander.robot_navigator import BasicNavigator, TaskResult

INF = 1 << 29
STRUCT = np.ones((3, 3), bool)
NEIGH = ((-1, 0, 10), (1, 0, 10), (0, -1, 10), (0, 1, 10),
         (-1, -1, 14), (-1, 1, 14), (1, -1, 14), (1, 1, 14))


class MapBuffer(Node):
    def __init__(self):
        super().__init__('frontier_explorer')
        self.declare_parameter('min_cluster_size', 10)
        self.declare_parameter('retreat_cells', 6)
        self.declare_parameter('goal_timeout', 120.0)
        self.declare_parameter('max_goals', 200)
        self.declare_parameter('blacklist_radius', 1.0)
        self.declare_parameter('visited_penalty', 3.0)
        self.declare_parameter('min_goal_dist', 1.0)
        self.declare_parameter('max_goal_dist', 3.0)
        self.declare_parameter('min_free_area', 2.0)
        self.declare_parameter('min_unknown_size', 200)

        qos = QoSProfile(depth=1)
        qos.reliability = ReliabilityPolicy.BEST_EFFORT
        qos.durability = DurabilityPolicy.VOLATILE
        self.grid = None
        self.stamp = 0.0
        self.create_subscription(OccupancyGrid, '/map', self.on_map, qos)
        self.tf = Buffer()
        self.listener = TransformListener(self.tf, self)

    def on_map(self, msg):
        self.grid = msg
        self.stamp = time.time()

    def snapshot(self):
        if self.grid is None or time.time() - self.stamp > 10.0:
            return None
        return self.grid

    def robot_cell(self, info):
        try:
            t = self.tf.lookup_transform('map', 'base_link', rclpy.time.Time())
        except Exception:
            return None
        x = t.transform.translation.x
        y = t.transform.translation.y
        c = int(math.floor((x - info.origin.position.x) / info.resolution))
        r = int(math.floor((y - info.origin.position.y) / info.resolution))
        return (r, c)


def cell_to_world(info, r, c):
    return (info.origin.position.x + (c + 0.5) * info.resolution,
            info.origin.position.y + (r + 0.5) * info.resolution)


def rasterize(info, pts, radius):
    if not pts:
        return None
    h, w = info.height, info.width
    m = np.zeros((h, w), bool)
    rc = max(1, int(round(radius / info.resolution)))
    for x, y in pts:
        c = int(math.floor((x - info.origin.position.x) / info.resolution))
        r = int(math.floor((y - info.origin.position.y) / info.resolution))
        r0, r1 = max(0, r - rc), min(h, r + rc + 1)
        c0, c1 = max(0, c - rc), min(w, c + rc + 1)
        if r0 < r1 and c0 < c1:
            m[r0:r1, c0:c1] = True
    return m


def nearest_free(free, rpos, max_rad=60):
    h, w = free.shape
    r0, c0 = rpos
    if 0 <= r0 < h and 0 <= c0 < w and free[r0, c0]:
        return rpos
    for rad in range(1, max_rad):
        r1, r2 = max(0, r0 - rad), min(h, r0 + rad + 1)
        c1, c2 = max(0, c0 - rad), min(w, c0 + rad + 1)
        sub = free[r1:r2, c1:c2]
        if sub.any():
            idx = np.argwhere(sub)
            d = (idx[:, 0] + r1 - r0) ** 2 + (idx[:, 1] + c1 - c0) ** 2
            rr, cc = idx[int(np.argmin(d))]
            return (int(rr) + r1, int(cc) + c1)
    return rpos


def distance_field(free, start):
    dist = np.full(free.shape, INF, np.int32)
    parent = np.full(free.shape, -1, np.int64)
    h, w = free.shape
    r0, c0 = start
    if not (0 <= r0 < h and 0 <= c0 < w) or not free[r0, c0]:
        return dist, parent
    dist[r0, c0] = 0
    heap = [(0, r0, c0)]
    while heap:
        d, r, c = heapq.heappop(heap)
        if d > dist[r, c]:
            continue
        for dr, dc, step in NEIGH:
            nr, nc = r + dr, c + dc
            if 0 <= nr < h and 0 <= nc < w and free[nr, nc]:
                nd = d + step
                if nd < dist[nr, nc]:
                    dist[nr, nc] = nd
                    parent[nr, nc] = r * w + c
                    heapq.heappush(heap, (nd, nr, nc))
    return dist, parent


def choose_goal(grid, rpos, blocked, min_cluster, retreat, visited, penalty,
                min_dist, max_dist, min_unknown=200):
    info = grid.info
    w, h = info.width, info.height
    res = info.resolution
    data = np.asarray(grid.data, dtype=np.int16).reshape(h, w)
    free = (data >= 0) & (data < 25)
    unknown = data < 0
    if unknown.any():
        ul, un = ndimage.label(unknown, STRUCT)
        if un:
            us = np.bincount(ul.ravel(), minlength=un + 1)
            keep = us >= min_unknown
            keep[0] = False
            unknown = keep[ul]
    frontier = free & ndimage.binary_dilation(unknown, STRUCT)

    rx, ry = cell_to_world(info, rpos[0], rpos[1])
    yy, xx = np.mgrid[0:h, 0:w]
    wx = info.origin.position.x + (xx + 0.5) * res
    wy = info.origin.position.y + (yy + 0.5) * res
    frontier &= ((wx - rx) ** 2 + (wy - ry) ** 2) >= min_dist ** 2

    if blocked is not None:
        frontier &= ~blocked
    if not frontier.any():
        return None
    labels, n = ndimage.label(frontier, STRUCT)
    start = nearest_free(free, rpos)
    dist, parent = distance_field(free, start)
    lab_at = labels[frontier]
    min_d = np.full(n + 1, INF, np.int64)
    np.minimum.at(min_d, lab_at, dist[frontier].astype(np.int64))
    size = np.bincount(lab_at, minlength=n + 1)

    best = None
    for lab in range(1, n + 1):
        if size[lab] < min_cluster or min_d[lab] >= INF:
            continue
        d = np.where(labels == lab, dist, INF)
        r, c = np.unravel_index(int(np.argmin(d)), d.shape)
        x, y = cell_to_world(info, r, c)
        cost = min_d[lab] / 10.0 * info.resolution
        if cost < min_dist:
            continue
        for vx, vy in visited:
            if math.hypot(vx - x, vy - y) < 1.0:
                cost += penalty
                break
        if best is None or cost < best[0]:
            best = (cost, lab, r, c)

    if best is None:
        return None

    cost, lab, r, c = best
    steps = 0
    while steps < 600:
        nr, nc = r, c
        p = parent[r, c]
        if p >= 0:
            nr, nc = divmod(int(p), w)
        nx, ny = cell_to_world(info, nr, nc)
        if math.hypot(nx - rx, ny - ry) < min_dist:
            break
        if steps >= retreat and cost - res <= max_dist:
            break
        r, c = nr, nc
        cost -= res
        steps += 1

    cells = np.argwhere(labels == lab)
    cx = cells[:, 1].mean()
    cy = cells[:, 0].mean()
    gx, gy = cell_to_world(info, r, c)
    ux, uy = cell_to_world(info, cy, cx)
    yaw = math.atan2(uy - gy, ux - gx)
    return (gx, gy, yaw, lab, cost)


def main():
    rclpy.init()
    node = MapBuffer()
    executor = SingleThreadedExecutor()
    executor.add_node(node)
    threading.Thread(target=executor.spin, daemon=True).start()

    min_cluster = node.get_parameter('min_cluster_size').value
    retreat = node.get_parameter('retreat_cells').value
    timeout = node.get_parameter('goal_timeout').value
    max_goals = node.get_parameter('max_goals').value
    radius = node.get_parameter('blacklist_radius').value
    penalty = node.get_parameter('visited_penalty').value
    min_dist = node.get_parameter('min_goal_dist').value
    max_dist = node.get_parameter('max_goal_dist').value
    min_area = node.get_parameter('min_free_area').value
    min_unknown = node.get_parameter('min_unknown_size').value

    nav = BasicNavigator('frontier_navigator')
    nav.waitUntilNav2Active(localizer='robot_localization')
    log = node.get_logger()
    log.info('探索开始')

    visited = []
    blocked_pts = []
    done = 0
    fails = 0
    t_start = time.time()
    best_area = 0.0
    wait_start = time.time()

    while rclpy.ok() and done < max_goals:
        grid = node.snapshot()
        if grid is None:
            log.warning('等待 /map ...')
            time.sleep(0.5)
            continue
        pos = node.robot_cell(grid.info)
        if pos is None:
            log.warning('等待 map->base_link TF ...')
            time.sleep(0.5)
            continue

        info = grid.info
        data = np.asarray(grid.data, dtype=np.int16)
        area = float((data >= 0).sum()) * info.resolution ** 2
        if area < min_area:
            if area > best_area + 0.05:
                best_area = area
                wait_start = time.time()
            if time.time() - wait_start < 15.0:
                log.info('地图还太小（%.1f m²），等待...' % area)
                time.sleep(1.0)
                continue
            log.warning('地图 %.1f m² 且 15s 不增长，先继续' % area)

        blocked = rasterize(info, blocked_pts, radius)
        res = choose_goal(grid, pos, blocked, min_cluster, retreat,
                          visited, penalty, min_dist, max_dist, min_unknown)
        if res is None and min_dist > 0.4:
            res = choose_goal(grid, pos, blocked, min_cluster, retreat,
                              visited, penalty, 0.4, max_dist, min_unknown)
        if res is None:
            log.info('没有可达 frontier，探索结束（成功 %d 个目标）' % done)
            break
        x, y, yaw, lab, cost = res
        log.info('目标 (%.2f, %.2f) yaw %.2f 预计 %.2f m'
                 % (x, y, yaw, cost))

        goal = PoseStamped()
        goal.header.frame_id = 'map'
        goal.header.stamp = grid.header.stamp
        goal.pose.position.x = x
        goal.pose.position.y = y
        goal.pose.orientation.z = math.sin(yaw / 2.0)
        goal.pose.orientation.w = math.cos(yaw / 2.0)

        if not nav.goToPose(goal):
            log.warning('目标被拒绝，加入黑名单')
            blocked_pts.append((x, y))
            fails += 1
            if fails >= 5:
                break
            continue

        t0 = time.time()
        while rclpy.ok() and not nav.isTaskComplete():
            if timeout > 0 and time.time() - t0 > timeout:
                log.warning('超时 %.0f s，取消' % timeout)
                nav.cancelTask()
                while rclpy.ok() and not nav.isTaskComplete():
                    time.sleep(0.2)
                break
            time.sleep(0.2)

        result = nav.getResult()
        end = node.robot_cell(info)
        moved = 0.0
        if end is not None:
            sx, sy = cell_to_world(info, pos[0], pos[1])
            ex, ey = cell_to_world(info, end[0], end[1])
            moved = math.hypot(ex - sx, ey - sy)

        if result == TaskResult.SUCCEEDED and moved >= 0.3:
            done += 1
            fails = 0
            visited.append((x, y))
            log.info('到达，累计 %d 个目标，移动 %.2f m' % (done, moved))
        elif result == TaskResult.SUCCEEDED:
            fails += 1
            blocked_pts.append((x, y))
            log.warning('到达但只移动 %.2f m，拉黑 (%.2f, %.2f)，连续 %d'
                        % (moved, x, y, fails))
            if fails >= 5:
                log.error('连续 5 次原地打转，停止探索')
                break
        else:
            fails += 1
            blocked_pts.append((x, y))
            log.warning('失败(%s)，黑名单 (%.2f, %.2f)，连续失败 %d'
                        % (result, x, y, fails))
            if fails >= 5:
                log.error('连续失败 5 次，停止探索')
                break

    log.info('探索结束，用时 %.1f s' % (time.time() - t_start))
    node.destroy_node()
    nav.destroy_node()
    rclpy.shutdown()


if __name__ == '__main__':
    main()