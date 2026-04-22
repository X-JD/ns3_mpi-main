from typing import Dict, List, Tuple
import heapq
from TopoClass import TopoClass
from TrafficClass import OneSlotTra
from FlowTrace_Method import FlowTrace_Method
from SimulationClass import SimNetwork
import copy
import numpy as np
from Solution_Generator import Traffic_Time

def dijkstra_path(graph: Dict[int, List[Tuple[int, float]]], src: int, dst: int) -> List[int]:
    """
    使用Dijkstra算法计算最短路径，返回节点路径列表。
    """
    queue: List[Tuple[float, int, List[int]]] = [(0.0, src, [src])]
    visited = set()
    while queue:
        cost, node, path = heapq.heappop(queue)
        if node == dst:
            return path
        if node in visited:
            continue
        visited.add(node)
        for neighbor, weight in graph.get(node, []):
            if neighbor not in visited:
                heapq.heappush(queue, (cost + float(weight), neighbor, path + [neighbor]))
    return []

def generate_FlowTrace_routing_table(
    graph: Dict[int, List[Tuple[int, float]]],
    business_pairs: List[Tuple[int, int, int, int, int]],
    current_time: int,
    orbitNum:int,
    orbitSat:int
) -> Dict[int, List[object]]:
    """
    生成LBBD路由表。每个业务分配最短路径，业务接纳标志位为True（可根据实际算法调整）。
    :param graph: 网络图，{节点: [(邻居, 距离), ...]}
    :param business_pairs: [(BusinessID, SourceUserID, DestinationUserID, BusinessWeight, BusinessBandwidth), ...]
    :return: {BusinessID: [[路径节点列表], 业务接纳标志位]}
    """
    #生成网络拓扑
    Num_sat=orbitNum*orbitSat
    #Sat_topo = Build_Graph(graph, Num_sat)
    if(Num_sat == 216):
        if (orbitNum == 12 and orbitSat == 18):
            net,Sat_topo = Read_Graph('Satellite_XW_12_18_single.txt')
    elif(Num_sat == 108):
        if(orbitNum == 12 and orbitSat == 9):
            net,Sat_topo = Read_Graph('Satellite_XW_12_9_single.txt')
    # print(Sat_topo)  # 关闭拓扑输出
    #生成业务需求
    Traffic_list, BusinessID_List = Build_Traffic(business_pairs, graph)
    # print(Traffic_list)  # 关闭业务列表输出
    # print(BusinessID_List)  # 关闭业务ID列表输出
    #生成网络实例
    filetest=open('LBBD_Method_XJD.txt', 'w')
    #生成业务开关时间表
    # 读取业务开关时间文件，生成每10s的业务开关状态表OnOffTable
    Traffic_num=len(Traffic_list)
    Total_time=60
    OnOffTable = Traffic_Time(Traffic_num, Total_time, filename = 'onofftime.txt')
    # print(OnOffTable)  # 关闭开关时间表输出
    #根据当前时间，生成业务开关状态
    current_time_index=current_time//10
    OnOffTable_current=OnOffTable[:,current_time_index]
    # print(OnOffTable_current)  # 关闭当前开关状态输出
    #根据业务开关状态，生成业务需求
    Traffic_list_current=[]
    BusinessID_List_current=[]
    for i in range(Traffic_num):
        if OnOffTable_current[i]==1 and Traffic_list[i].srcID != -1 and Traffic_list[i].destID != -1:
            Traffic_list_current.append(Traffic_list[i])
            BusinessID_List_current.append(BusinessID_List[i])
    print("=============当前业务列表=============")
    for i in range(len(Traffic_list_current)):
        print(f"ID: {BusinessID_List_current[i]}, 源: {Traffic_list_current[i].srcID}, 目标: {Traffic_list_current[i].destID}")
    print("=====================================")
    #分配资源
    NM_tra=copy.deepcopy(Traffic_list_current)
    band_remain=copy.deepcopy(Sat_topo.bandwidth_matrix)
    #矩阵所有元素除以10
    band_remain=np.array(band_remain)/10
    uplink_bandwidth=np.ones(Num_sat)*Sat_topo.access_cap
    downlink_bandwidth=np.ones(Num_sat)*Sat_topo.access_cap
    NM_tra = FlowTrace_Method(NM_tra, Sat_topo , band_remain, uplink_bandwidth, downlink_bandwidth)
    # print(NM_tra)  # 关闭LBBD结果输出
    #根据业务分配结果，生成路由表
    routing_table={}
    for i in range(len(NM_tra)):
        business_id=BusinessID_List_current[i]
        src=NM_tra[i].srcID#卫星ID
        dst=NM_tra[i].destID
        accepted = 0
        #或者分配NM_tra[i].optresult中最大值的位置
        if(sum(NM_tra[i].optresult)>= 0.9*NM_tra[i].bandwidth):
            max_path_index=NM_tra[i].optresult.index(max(NM_tra[i].optresult))
            path=copy.deepcopy(Sat_topo.mp_pool[max_path_index][src][dst])
            accepted=1
            routing_table[business_id]=path
        else:
            accepted=0
            routing_table[business_id]=[]
    #计算其他业务的路由表
    for business in business_pairs:
        business_id, src, dst, weight, bandwidth = business
        path = []
        accepted = 0#不接纳其他业务
        #如果当前业务已经Routing_table中，则为路由表添加起始和终止节点（分别为SourceUserID和DestinationUserID），其他业务的路由表为空
        if business_id in routing_table and routing_table[business_id] != []:
            path = routing_table[business_id]
            path.insert(0,src)
            path.append(dst)
            accepted = routing_table[business_id][1]
            if(business_id == 2822):
                accepted=1
                # print(routing_table[business_id])  # 关闭debug输出
            if(src == 598 and dst == 235):
                accepted=1
                # print(routing_table[business_id])  # 关闭debug输出
                
        else:
            path = []
            accepted = 0
        routing_table[business_id] = path

    return routing_table

# 新增：根据邻接表和卫星数构建邻接矩阵和带宽矩阵，并生成TopoClass实例

def Build_Graph(graph: Dict[int, List[Tuple[int, float]]], num_sat: int,
                edge_cap: int = 500, edge_len1: int = 3000, access_cap: int = 2000):
    """
    根据邻接表和卫星数，构建adk_dist_matrix和bandwidth_matrix，并生成TopoClass实例。
    :param graph: 邻接表，{节点: [(邻居, 距离), ...]}
    :param num_sat: 卫星节点数
    :param edge_cap: 链路带宽
    :param edge_len1: 链路长度
    :param access_cap: 接入带宽
    :return: Sat_topo (TopoClass实例)
    """
    _ = float('inf')
    adk_dist_matrix = [[_ for j in range(num_sat)] for i in range(num_sat)]
    bandwidth_matrix = [[0 for j in range(num_sat)] for i in range(num_sat)]
    for i in range(num_sat):
        for neighbor, dist in graph.get(i, []):
            if 0 <= neighbor < num_sat:
                adk_dist_matrix[i][neighbor] = dist
                adk_dist_matrix[neighbor][i] = dist  # 假设距离对称
                bandwidth_matrix[i][neighbor] = edge_cap
                bandwidth_matrix[neighbor][i] = edge_cap  # 带宽对称
    Sat_topo = TopoClass(vec_cnt=num_sat,
                         adk_dist_matrix=adk_dist_matrix,
                         bandwidth_matrix=bandwidth_matrix,
                         kcnt=5,
                         tlmax=100,
                         edge_cap=edge_cap,
                         edge_len=edge_len1,
                         lightspeed=300000,
                         access_cap=access_cap)
    return Sat_topo

# 新增：根据业务对和用户-卫星映射创建业务对象列表

def Build_Traffic(business_pairs: List[Tuple[int, int, int, int, int]],
                  graph: Dict[int, List[Tuple[int, float]]]) -> Tuple[List[OneSlotTra], List[int]]:
    """
    根据业务对信息和邻接表，创建OneSlotTra业务对象列表，并返回BusinessID映射表。
    :param business_pairs: [(BusinessID, SourceUserID, DestinationUserID, BusinessWeight, BusinessBandwidth), ...]
    :param graph: 邻接表，{节点: [(邻居, 距离), ...]}
    :return: (traffic_list, BusinessID_List)
    """
    traffic_list = []
    BusinessID_List = []
    for business in business_pairs:
        business_id, source_user, dest_user, weight, bandwidth = business
        # 直接通过graph[source_user]查找邻接卫星ID
        srcID_sat = -1
        if source_user in graph and len(graph[source_user]) > 0:
            srcID_sat = graph[source_user][0][0]
        # 直接通过graph[dest_user]查找邻接卫星ID
        destID_sat = -1
        if dest_user in graph and len(graph[dest_user]) > 0:
            destID_sat = graph[dest_user][0][0]

        tra = OneSlotTra(srcID=srcID_sat, destID=destID_sat, weight=weight, pcnt=5, bandwidth=bandwidth)
        traffic_list.append(tra)
        BusinessID_List.append(business_id)
    return traffic_list, BusinessID_List 

def Read_Graph(filename: str):
    net = SimNetwork(RANDOM_SEED=1)  # 所有算法只有1个网络场景，但是有独立的业务场景
    SimNetwork.loadnetwork(net, filename)  # 读取预存的网络拓扑
# 更新网络中的信息，这是每次仿真都可能变化的一些信息，不预存在net的数据文件中
    net.TLMAX = 60  # 最大时片数，start from 0 to tlmax - 1, Unit is min or second
    net.network.tlmax = 60  # 最大时片数，start from 0 to tlmax - 1, Unit is min or second
    net.OPTINTEGER_EN = False  # 优化算法是否是整数规划
    net.OPTPRINT_EN = True  # 是否详细打印优化算法的过程与结果？1为使能
    net.EDGE_CAP = 500
    return net, net.network