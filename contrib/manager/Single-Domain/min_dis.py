import heapq
from typing import Dict, List, Tuple, Optional

def generate_min_distance_routing_table(
    graph: Dict[int, List[Tuple[int, float]]],
    business_pairs: List[Tuple[int, int, int]],
    satellite_count: Optional[int] = None,
) -> Dict[int, List[int]]:
    """
    使用 Dijkstra 算法计算每一对 (start, end) 的最短路径（按最小权重）
    :param graph: 网络图，格式为 {节点: [(邻居, 距离/权重)]}
    :param business_pairs: 所有业务的 (起点BusinessID, 终点SourceUserID) 对
    :return: 路由表，格式为 {BusinessID: [路径节点列表]}
    """
    routing_table = {}
    print(f"=== Dijkstra算法业务过滤调试信息 ===")
    print(f"graph: {graph}")
    print(f"business_pairs: {business_pairs}")
    print(f"routing_table: {routing_table}")
    print("================================")  
    for BusinessID, start, end in business_pairs:
        if start == end:
            # 起点和终点一样，路径就是自己
            routing_table[BusinessID] = [start]
            continue
        print(f"BusinessID: {BusinessID}, start: {start}, end: {end}")
        # ---------- 初始化 Dijkstra ----------
        heap = [(0, start)]             # 优先队列，(累计距离, 当前节点)
        distances = {start: 0}          # 记录到各节点的最小距离
        parent = {}                     # 记录最短路径中的父节点
        visited = set()                 # 记录已访问节点

        while heap:
            current_dist, current = heapq.heappop(heap) # 弹出距离最小的节点及其距离

            if current in visited:
                continue

            visited.add(current) # 标记该节点为已访问

            if current == end:
                break  # 找到目标节点，提前结束

            for neighbor, weight in graph.get(current, []): 
                if neighbor in visited: # 邻居已访问过，跳过
                    continue
                if satellite_count is not None:
                    # 只允许首尾为地面节点，中间转发必须是卫星节点
                    if neighbor >= satellite_count and neighbor != end:
                        continue
                new_dist = current_dist + weight # 计算从起点到邻居节点的新距离
                if neighbor not in distances or new_dist < distances[neighbor]: # 如果邻居节点没被记录过最短距离或者新距离小于已记录的距离
                    distances[neighbor] = new_dist
                    parent[neighbor] = current
                    heapq.heappush(heap, (new_dist, neighbor)) # 将邻居和新距离加入队列

        # ---------- 回溯路径 ----------
        path = []
        if end in parent or start == end: #如果有记录过end的父节点
            node = end
            while node != start: #start=end的情形前面已经设置过了
                path.append(node) 
                node = parent.get(node)
                if node is None:  # 如果中途断链，表示路径不连通
                    path = []
                    break
            if path:
                path.append(start)
                path.reverse()
        routing_table[BusinessID] = path
        print(f"routing_table: {routing_table[BusinessID]}")
    return routing_table
