from collections import deque
from typing import Dict, List, Tuple

def is_same_orbit(sat1: int, sat2: int, orbit_sat: int = 9) -> bool:
    """
    判断两个卫星是否在同一轨道
    :param sat1: 卫星1的ID
    :param sat2: 卫星2的ID  
    :param orbit_sat: 每个轨道的卫星数量
    :return: 是否在同一轨道
    """
    orbit1 = sat1 // orbit_sat
    orbit2 = sat2 // orbit_sat
    return orbit1 == orbit2

def is_adjacent_in_orbit(sat1: int, sat2: int, orbit_sat: int = 9) -> bool:
    """
    判断两个卫星是否在同一轨道内相邻
    :param sat1: 卫星1的ID
    :param sat2: 卫星2的ID
    :param orbit_sat: 每个轨道的卫星数量
    :return: 是否在同一轨道内相邻
    """
    if not is_same_orbit(sat1, sat2, orbit_sat):
        return False
    
    pos1 = sat1 % orbit_sat
    pos2 = sat2 % orbit_sat
    
    # 考虑轨道是环形的，首尾相邻
    diff = abs(pos1 - pos2)
    return diff == 1 or diff == (orbit_sat - 1)

def generate_shortest_path_routing_table(graph: Dict[int, List[Tuple[int, float]]], 
                                       business_pairs: List[Tuple[int, int, int]],
                                       orbit_sat: int = 9) -> Dict[int, List[int]]:
    """
    使用最小跳数（BFS）计算每个起点到终点的路径，优先选择同轨道相邻卫星
    :param graph: 网络图，键是节点，值是邻居列表（邻居编号, 权重）
    :param business_pairs: 每个业务的 (BusinessID, start, end) 节点对
    :param orbit_sat: 每个轨道的卫星数量，默认为9
    :return: 路由表，键是业务号，值是最短路径（节点列表）
    """
    # 找出图中所有节点，并确定最后六个节点（编号最大的六个）
    all_nodes = set()
    for node in graph.keys():
        all_nodes.add(node)
        for neighbor, _ in graph[node]:
            all_nodes.add(neighbor)
    
    # 获取最后六个节点（编号最大的六个）
    sorted_nodes = sorted(all_nodes)
    last_six_nodes = set(sorted_nodes[-6:]) if len(sorted_nodes) >= 6 else set()
    
    routing_table = {}
   
    for BusinessID, start, end in business_pairs:
        if start == end:
            routing_table[BusinessID] = [start]
            continue
        
        # BFS 初始化
        queue = deque()
        visited = set() # 记录访问过的节点
        parent = {}  # 保存每个节点的父节点，用于回溯路径

        queue.append(start)
        visited.add(start)
        found = False # 标记是否找到终点

        while queue and not found:
            current = queue.popleft() # 当前要处理的节点
            
            # 获取当前节点的所有邻居
            neighbors = graph.get(current, [])
            
            # 将邻居分为两类：同轨道相邻的和其他的
            same_orbit_neighbors = []
            other_neighbors = []
            
            for neighbor, weight in neighbors:
                # 如果邻居是最后六个节点之一，且不是终点，则跳过
                if neighbor in last_six_nodes and neighbor != end:
                    continue
                
                if neighbor not in visited:
                    if is_adjacent_in_orbit(current, neighbor, orbit_sat):
                        same_orbit_neighbors.append((neighbor, weight))
                    else:
                        other_neighbors.append((neighbor, weight))
            
            # 优先处理同轨道相邻的邻居
            for neighbor, weight in same_orbit_neighbors + other_neighbors:
                if neighbor not in visited:
                    visited.add(neighbor) # 标记邻居为已访问
                    parent[neighbor] = current # 记录邻居的父节点为 current
                    queue.append(neighbor) # 邻居入队
                    if neighbor == end:
                        found = True # 找到目标节点，终止搜索
                        break
        
        # 回溯路径
        path = []
        if found:
            node = end
            while node != start:
                path.append(node)
                node = parent[node] # 回溯到父节点
            path.append(start)
            path.reverse()  # 反转路径得到从start到end的顺序
            routing_table[BusinessID] = path
        else:
            # 无法到达，记录空路径
            routing_table[BusinessID] = []

    return routing_table
    



# def min_hop_routing(graph: Dict[str, List[Dict[str, Any]]]) -> Dict[str, Dict[str, List[str]]]:
#     """
#     基于最小跳数算法计算路由表。
    
#     参数:
#         graph: 图的邻接表表示，格式为 {'节点ID': [{'Neighbor': '邻居ID', 'Weight': 权重}, ...]}
    
#     返回:
#         路由表，格式为 {'源节点ID': {'目标节点ID': ['路径节点1', '路径节点2', ...]}}
#         如果目标不可达，则路径为空列表 []。
#     """
#     # 获取图中所有节点（如 ["0", "1", "2", "3"]）
#     nodes = list(graph.keys())  # 所有节点列表
#     routing_table = {}
    
#     for src in nodes:
#         # 初始化：记录每个节点的前驱和每一个节点是否已访问
#         predecessor = {node: None for node in nodes}
#         visited = {node: False for node in nodes}
#         queue = deque()
        
#         # 从源节点开始BFS
#         queue.append(src)
#         visited[src] = True # 标记源节点为已访问
        
#         while queue:
#             current = queue.popleft() # 取出队列头部节点
#             # 遍历当前节点的所有邻居
#             for neighbor_info in graph.get(current, []):
#                 neighbor = str(neighbor_info['Neighbor'])  # 确保邻居节点是字符串类型
#                 if not visited[neighbor]:
#                     visited[neighbor] = True # 标记邻居为已访问
#                     predecessor[neighbor] = current # 记录邻居的前驱节点为现在在的这个节点
#                     queue.append(neighbor) # 将邻居加入队列
        
#         # 构建从src到所有节点的路径
#         routing_table[src] = {}
#         for dest in nodes:
#             if src == dest:
#                 routing_table[src][dest] = [src]  # 源到自身的路径
#             else:
#                 path = []
#                 current = dest
#                 # 从目标回溯到源
#                 while current is not None:
#                     path.append(current)
#                     current = predecessor[current]
#                 path.reverse()  # 反转得到正向路径
#                 if path and path[0] == src:  # 如果路径有效
#                     routing_table[src][dest] = path
#                 else:
#                     routing_table[src][dest] = []  # 不可达
    
#     return routing_table


# def print_routing_table(routing_table: Dict[str, Dict[str, List[str]]]):
#     """打印路由表（可选辅助函数）"""
#     for src in routing_table:
#         print(f"\n路由表 [源节点: {src}]:")
#         for dest, path in routing_table[src].items():
#             if path:  # 只打印可达路径
#                 print(f"  -> 目标节点 {dest}: 路径 {' -> '.join(path)}")
#             else:
#                 print(f"  -> 目标节点 {dest}: 不可达")