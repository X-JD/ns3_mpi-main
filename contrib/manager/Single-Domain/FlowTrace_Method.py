import logging
from ortools.linear_solver import pywraplp
from collections import defaultdict

from TrafficClass import OneSlotTra, Deadline_traffic_Class, band_e2e_traffic_Class, Delay_traffic_Class
from TopoClass import TopoClass
import numpy as np
from SimulationClass import Simulation, SimNetwork, SimTraffic
from TrafficClass import Deadline_traffic_Class, band_e2e_traffic_Class, Delay_traffic_Class
from TrafficGroupClass import DSTrafficGroupClass, BTrafficGroupClass, DLTrafficGroupClass
import numpy as np
import matplotlib.pyplot as plt
from math import ceil
import copy
import time
from numpy import random
#import random
import simpy
import pickle
from typing import (
    TYPE_CHECKING,
    Any,
    Callable,
    Dict,
    Generator,
    Iterable,
    Iterator,
    List,
    NewType,
    Optional,
    Tuple,
    TypeVar
)

logger = logging.getLogger(__name__)
# 设置日志级别
logger.setLevel(logging.DEBUG)

# 创建一个文件处理器，将日志保存到文件中
file_handler = logging.FileHandler('app.log')
file_handler.setLevel(logging.DEBUG)

# 创建一个格式化器，定义日志的输出格式
formatter = logging.Formatter('%(asctime)s - %(name)s - %(levelname)s - %(message)s')

# 将格式化器添加到文件处理器中
file_handler.setFormatter(formatter)

# 将文件处理器添加到日志记录器中
logger.addHandler(file_handler)

def LBBD_Method_XJD(network: TopoClass,  # 全网网络场景实例
                 net: SimNetwork,
                 tra: [OneSlotTra],  # 业务需求实例OneSlotTra的列表
                 TOTALUSER_CNT: int,  # 这次要分配的全网用户数(注意每个用户下面还有业务)
                 filetest: Optional[Any],  # 文件打印句柄
                 OPTPRINT_EN: bool = 1  # 是否打印过程信息，1为打印，0为不打印
                 ):
    # 初始化一些基本参数
    if OPTPRINT_EN == 1:
        filetest.write('\nStart LBBD_Method_XJD')
        print('Start LBBD_Method_XJD')
    Sorted_tra = copy.deepcopy(tra)
    # Sorted_tra=sorted(tra,key=lambda x : x.weight)#按照业务权重给所有业务进行排序（最后还需要按照用户ID和业务ID排序回来）
    Managed_tra: [OneSlotTra] = []  # 统计之前时隙已分配资源的业务
    NM_tra: [OneSlotTra] = []  # 统计之前时隙未分配资源的业务
    for i in range(len(Sorted_tra)):  # 统计已分配的DS业务，接纳其已有状态
        if (Sorted_tra[i].managed == 1):
            Managed_tra.append(Sorted_tra[i])
        else:
            NM_tra.append(Sorted_tra[i])

    bandwidtn_ma = copy.deepcopy(network.bandwidth_matrix)  # 复制带宽矩阵，用于递减分配带宽
    satellites_num = len(network.adk_dist_matrix)

    uplink_bandwidth = np.ones(satellites_num) * network.access_cap
    downlink_bandwidth = np.ones(satellites_num) * network.access_cap
    edges_num = 0
    edges_list = []
    # satellites_num=len(network.adk_dist_matrix)
    for i in range(len(network.adk_dist_matrix)):
        # columns=len(network.adk_dist_matrix[0])
        for j in range(len(network.adk_dist_matrix[i])):
            if (network.adk_dist_matrix[i][j] <= 999999):
                # Varbs_b.append(bandwidtn_ma[i][j])
                edges_num += 1
                edges_list.append(i * satellites_num + j)

    band_remain = copy.deepcopy(network.bandwidth_matrix)  # 复制带宽矩阵，用于递减分配带宽
    Managed_tra, band_remain = Tra_Valid(Managed_tra, network, band_remain, filetest, OPTPRINT_EN=OPTPRINT_EN)
    # 开始训练DQN
    if(len(NM_tra) > 0):
        #不再训练
        NM_tra = FlowTrace_Method(NM_tra, network , band_remain, uplink_bandwidth, downlink_bandwidth)
    for i in range(len(NM_tra)):
        band_nm = NM_tra[i].bandwidth
        if (sum(NM_tra[i].optresult) >= 0.95 * band_nm):
            NM_tra[i].managed = 1  # 将该业务标识为已接纳
    NM_tra, band_remain = Tra_Valid(NM_tra, network, band_remain,filetest, OPTPRINT_EN = OPTPRINT_EN)
    for i in range(len(Managed_tra)):
        NM_tra.append(Managed_tra[i])
    tra_return = sorted(NM_tra, key=lambda x: (x.userID, x.traID))  # 按照业务权重给所有业务进行排序（最后还需要按照用户ID和业务ID排序回来）
    return tra_return

#分配上一时隙已接纳的业务的资源
def Tra_Valid(tra: [OneSlotTra], network , band_remain, filetest, OPTPRINT_EN = 1): # 业务需求实例OneSlotTra的列表
    for i in range(len(tra)):
        band_remain_copy = copy.deepcopy(band_remain)
        if (tra[i].managed == 1):
            band = tra[i].bandwidth
            optresult = tra[i].path_Let
            src = tra[i].srcID
            dest = tra[i].destID
            accept_flag = 1
            for Path_num in range(len(optresult)):
                if (optresult[Path_num] >= 0.1):
                    edgeseq = network.mp_pool[Path_num][src][dest]  # 得到路径号
                    if edgeseq and len(edgeseq) > 1:  # edgeseq非空且不是单点路径（至少有两个点）则认为此路径在拓扑中存在
                        # 开始逐edge判断此edge是否有足够带宽
                        for ecnt in range(len(edgeseq) - 1):  # 对路径上的每个edge，看是否大于需求的带宽band
                            src = edgeseq[ecnt]
                            dest = edgeseq[ecnt + 1]
                            if(band_remain_copy[src][dest] >= optresult[Path_num]):
                                band_remain_copy[src][dest] -= optresult[Path_num]  # 路径上所有edge容量递减
                            else:
                                accept_flag = 0
                                break
                    else:  # 路径为空，或者是自己到自己的单点路径，不能走，什么也不做（加上进入错误分支时的打印信息）
                        pass
            if (accept_flag == 0):
                tra[i].managed = 0
                for j in range(len(optresult)):
                    tra[i].optresult[j] = 0
            else:
                band_remain = band_remain_copy
                tra[i].optresult = optresult
                tra[i].managed = 1
            if OPTPRINT_EN == 1:
                filetest.write('\nThe required bandwidth for USER {} is {}，allocated band is {}，Flow type is {}'.format(
                    tra[i].userID, band, sum(tra[i].optresult), tra[i].type))
                print('\nThe required bandwidth for USER {} is {}，allocated band is {}, Flow type is {}'.format(
                    tra[i].userID, band, sum(tra[i].optresult), tra[i].type))
    return tra, band_remain


class SatelliteScheduler:
    def __init__(self, tra, network, band_remain, uplink_bandwidth, downlink_bandwidth):
        self.tra = tra
        self.network = network
        self.vec_cnt = network.vec_cnt
        self.num_business = len(tra)

        # 构建链路ID映射和容量信息
        self.edge_to_id = {}
        self.id_to_edge = {}
        self.link_capacity = {}
        self.band_remain = band_remain
        current_id = 0
        for i in range(self.vec_cnt):
            for j in range(i + 1, self.vec_cnt):
                if network.bandwidth_matrix[i][j] > 0:
                    self.edge_to_id[(i, j)] = current_id
                    self.edge_to_id[(j, i)] = current_id
                    cap = network.bandwidth_matrix[i][j]
                    self.link_capacity[current_id] = band_remain[i][j]
                    self.id_to_edge[current_id] = (i, j)
                    current_id += 1
        self.num_links = current_id

        # 卫星上下行容量
        self.uplink_cap = uplink_bandwidth
        self.downlink_cap = downlink_bandwidth

        # 预处理业务路径
        self.prepare_tra_paths()

        logger.info(f"初始化卫星调度器，总业务数：{self.num_business}，链路数：{self.num_links}")
        print(f"初始化卫星调度器，总业务数：{self.num_business}，链路数：{self.num_links}")

    def prepare_tra_paths(self):
        """预处理业务路径，将节点路径转换为链路ID路径"""
        for t in self.tra:
            src_list = t.Sat_list[0]
            dest_list = t.Sat_list[1]
            paths = []  # 存储链路ID路径
            path_src = []  # 路径的源卫星
            path_dest = []  # 路径的目的卫星

            # 生成所有可能的源-目的组合(不再迭代目的卫星）
            for src in src_list:
                dest = t.destID
                # 从k最短路径池中获取路径
                for k in range(self.network.kcnt):
                    node_path = self.network.mp_pool[k][src][dest]
                    if not node_path:
                        continue

                    # 将节点路径转换为链路路径
                    edge_path = []
                    for i in range(len(node_path) - 1):
                        u, v = node_path[i], node_path[i + 1]
                        edge_id = self.edge_to_id.get((u, v)) or self.edge_to_id.get((v, u))
                        if edge_id is None:
                            continue
                        edge_path.append(edge_id)

                    if edge_path:
                        paths.append(edge_path)
                        path_src.append(src)
                        path_dest.append(dest)
            # 保存路径信息到业务对象
            t.paths = paths
            t.path_src = path_src
            t.path_dest = path_dest
            t.num_paths = len(paths)

            # 确保路径数不超过业务允许的最大路径数
            #if t.num_paths > t.pcnt:
            #    t.paths = t.paths[:t.pcnt]
            #    t.path_src = t.path_src[:t.pcnt]
            #    t.path_dest = t.path_dest[:t.pcnt]
            #    t.num_paths = t.pcnt

    def phase1_identify_critical_links(self):
        """迭代识别关键链路：流量可能超过容量的链路，添加利用率约束并持续优化"""
        logger.info("开始迭代识别关键链路...")
        print("开始迭代识别关键链路...")
        self.active_edges = set()
        iteration = 0
        max_iterations = 10  # 设置最大迭代次数

        while iteration < max_iterations:
            iteration += 1
            solver = pywraplp.Solver.CreateSolver('GLOP')
            if not solver:
                logger.error("无法创建GLOP求解器")
                print("无法创建GLOP求解器")
                return self.active_edges

            # 决策变量：业务i在路径p上的分配比例
            x = {}
            for i, t in enumerate(self.tra):
                for p in range(t.num_paths):
                    x[i, p] = solver.NumVar(0, 1, f"x_{i}_{p}")
                solver.Add(sum(x[i, p] for p in range(t.num_paths)) == 1)

            # 目标：最小化最大链路利用率
            t_var = solver.NumVar(0, solver.infinity(), 't')
            for e in range(self.num_links):
                cap = self.link_capacity[e]
                ct = solver.Constraint(-solver.infinity(), 0)
                for (i, p), var in x.items():
                    if e in self.tra[i].paths[p]:
                        ct.SetCoefficient(var, self.tra[i].bandwidth)
                ct.SetCoefficient(t_var, -cap)

            # 添加关键链路利用率≤1.05的约束
            for e in self.active_edges:
                cap = self.link_capacity[e]
                ct = solver.Constraint(-solver.infinity(), 1.00 * cap)
                for (i, p), var in x.items():
                    if e in self.tra[i].paths[p]:
                        ct.SetCoefficient(var, self.tra[i].bandwidth)

            solver.Minimize(t_var)
            solver.Solve()

            # 计算链路流量
            edge_flows = [0.0] * self.num_links
            for (i, p), var in x.items():
                val = var.solution_value()
                for e in self.tra[i].paths[p]:
                    edge_flows[e] += val * self.tra[i].bandwidth

            # 识别新增关键链路
            new_edges = set()
            for e in range(self.num_links):
                if edge_flows[e] > self.link_capacity[e] * 1.05 and e not in self.active_edges:
                    new_edges.add(e)
            logger.info(f"本次迭代识别关键链路，找到{len(new_edges)}条关键链路")
            print(f"本次迭代识别关键链路，找到{len(new_edges)}条关键链路")
            self.active_edges.update(new_edges)

            # 检查停止条件
            if len(new_edges) <= 5:
                break

        logger.info(f"迭代识别关键链路完成，找到{len(self.active_edges)}条关键链路")
        print(f"迭代识别关键链路完成，找到{len(self.active_edges)}条关键链路")
        return self.active_edges

    def phase1_identify_critical_links1(self):
        """识别关键链路：流量可能超过容量的链路"""
        logger.info("开始识别关键链路...")
        print("开始识别关键链路...")
        solver = pywraplp.Solver.CreateSolver('GLOP')

        # 变量：业务i在路径p上的分配比例
        x = {}
        for i, t in enumerate(self.tra):
            for p in range(t.num_paths):
                x[i, p] = solver.NumVar(0, 1, f"x_{i}_{p}")
            solver.Add(sum(x[i, p] for p in range(t.num_paths)) == 1)

        # 目标：最小化最大链路利用率
        t_var = solver.NumVar(0, solver.infinity(), 't')
        for e in range(self.num_links):
            cap = self.link_capacity[e]
            ct = solver.Constraint(-solver.infinity(), 0)
            for (i, p), var in x.items():
                if e in self.tra[i].paths[p]:
                    ct.SetCoefficient(var, self.tra[i].bandwidth)
            ct.SetCoefficient(t_var, -cap)

        solver.Minimize(t_var)
        solver.Solve()

        # 计算链路流量
        edge_flows = [0.0] * self.num_links
        for (i, p), var in x.items():
            val = var.solution_value()
            for e in self.tra[i].paths[p]:
                edge_flows[e] += val * self.tra[i].bandwidth

        # 识别关键链路（流量超过容量105%）
        self.active_edges = set()
        for e in range(self.num_links):
            if edge_flows[e] > self.link_capacity[e] * 1.05:
                self.active_edges.add(e)

        logger.info(f"关键链路识别完成，找到{len(self.active_edges)}条关键链路")
        print(f"关键链路识别完成，找到{len(self.active_edges)}条关键链路")
        return self.active_edges

    def solve_master_problem(self, cuts, fixed_decisions=None):
        """求解主问题（线性规划）：业务接纳决策和源卫星选择"""
        logger.info(f"求解主问题，当前割集数量：{len(cuts)}")
        print(f"求解主问题，当前割集数量：{len(cuts)}")
        solver = pywraplp.Solver.CreateSolver('GLOP')
        if not solver:
            logger.error("无法创建GLOP求解器")
            print("无法创建GLOP求解器")
            return None

        # 决策变量：
        # z[i][s] 表示业务i在源卫星s上的分配比例 (0 <= z[i][s] <= 1)
        z = {}
        for i, t in enumerate(self.tra):
            z[i] = {}
            # 跳过已固定的业务
            if fixed_decisions and i in fixed_decisions:
                continue

            for s in t.Sat_list[0]:
                z[i][s] = solver.NumVar(0, 1, f'z_{i}_{s}')
            # 每个业务的总分配比例不超过1
            solver.Add(sum(z[i][s] for s in t.Sat_list[0]) <= 1)

        # 添加上行容量约束
        for sat in range(self.vec_cnt):
            cap = float(self.uplink_cap[sat])
            if cap <= 0:
                continue
            # 计算该卫星作为源的所有业务带宽和
            expr = 0
            for i, t in enumerate(self.tra):
                # 已固定的业务
                if fixed_decisions and i in fixed_decisions:
                    if sat in fixed_decisions[i]:
                        expr += fixed_decisions[i][sat] * float(t.bandwidth)
                # 未固定的业务
                elif sat in t.Sat_list[0]:
                    expr += z[i][sat] * float(t.bandwidth)
            solver.Add(expr <= cap, f'uplink_{sat}')

        # 添加下行容量约束
        for sat in range(self.vec_cnt):
            cap = float(self.downlink_cap[sat])
            if cap <= 0:
                continue
            # 计算该卫星作为目的的所有业务带宽和
            expr = 0
            for i, t in enumerate(self.tra):
                if sat == int(t.destID):
                    # 已固定的业务
                    if fixed_decisions and i in fixed_decisions:
                        expr += sum(fixed_decisions[i].values()) * float(t.bandwidth)
                    # 未固定的业务
                    else:
                        expr += sum(z[i][s] for s in t.Sat_list[0]) * float(t.bandwidth)
            solver.Add(expr <= cap, f'downlink_{sat}')

        # 添加割集约束
        for cut in cuts:
            if cut['type'] == 'reject_low':
                for i in cut['businesses']:
                    # 跳过已固定的业务
                    if fixed_decisions and i in fixed_decisions:
                        continue
                    # 业务i必须被拒绝，即所有源卫星选择为0
                    for s in self.tra[i].Sat_list[0]:
                        solver.Add(z[i][s] == 0)
            elif cut['type'] == 'switch_or_reject':
                expr = 0
                for i in cut['businesses']:
                    # 跳过已固定的业务
                    if fixed_decisions and i in fixed_decisions:
                        continue
                    # 业务i被拒绝（所有源卫星未选择）
                    expr += (1 - sum(z[i][s] for s in self.tra[i].Sat_list[0]))
                solver.Add(expr >= 1)

        # 目标函数：最大化权重带宽积
        objective = solver.Objective()
        for i, t in enumerate(self.tra):
            # 跳过已固定的业务
            if fixed_decisions and i in fixed_decisions:
                continue

            for s in t.Sat_list[0]:
                objective.SetCoefficient(z[i][s], float(t.weight) * float(t.bandwidth))
        objective.SetMaximization()

        status = solver.Solve()
        if status != solver.OPTIMAL:
            logger.warning("主问题未找到最优解")
            print("主问题未找到最优解")
            #将固定的解作为最优解返回
            z_val = {}
            for i, t in enumerate(self.tra):
                # 已固定的业务直接使用固定值
                if fixed_decisions and i in fixed_decisions:
                    z_val[i] = fixed_decisions[i]
                else:
                    z_val[i] = {}
                    for s in t.Sat_list[0]:
                        z_val[i][s] = 0
            return z_val

        # 解析解
        z_val = {}
        for i, t in enumerate(self.tra):
            # 已固定的业务直接使用固定值
            if fixed_decisions and i in fixed_decisions:
                z_val[i] = fixed_decisions[i]
            else:
                z_val[i] = {}
                for s in t.Sat_list[0]:
                    z_val[i][s] = z[i][s].solution_value()

        # 计算总分配比例
        total_ratio = 0
        for i in z_val:
            total_ratio += sum(z_val[i].values())
        logger.info(f"主问题求解完成，总分配比例：{total_ratio:.2f}")
        print(f"主问题求解完成，总分配比例：{total_ratio:.2f}")
        return z_val

    def fix_high_ratio_businesses(self, master_sol, all_fixed_decisions):
        """固定高比例业务的选择：只处理新满足条件的业务"""
        new_fixed_decisions = {}
        new_fixed = False

        for i, t in enumerate(self.tra):
            # 如果业务已经被固定，跳过处理
            if i in all_fixed_decisions:
                continue

            # 计算业务的总分配比例
            total_ratio = sum(master_sol[i].values())

            # 如果总比例>=0.9，且最大卫星传输比例大于0.7，则固定该业务
            if total_ratio >= 0.95 and max(master_sol[i].values()) > 0.9:
                # 找出比例最高的源卫星
                best_sat = None
                best_ratio = -1
                for s, ratio in master_sol[i].items():
                    if ratio > best_ratio:
                        best_ratio = ratio
                        best_sat = s

                # 固定选择：最佳卫星比例设为1，其他设为0
                new_fixed_decisions[i] = {}
                for s in t.Sat_list[0]:
                    if s == best_sat:
                        new_fixed_decisions[i][s] = 1.0
                    else:
                        new_fixed_decisions[i][s] = 0.0

                logger.info(f"固定业务{i}到卫星{best_sat}，总比例{total_ratio:.2f}")
                print(f"固定业务{i}到卫星{best_sat}，总比例{total_ratio:.2f}")
                new_fixed = True

        return new_fixed_decisions, new_fixed

    def solve_sub_problem(self, master_sol: Dict[int, Dict[int, float]]) -> Tuple[Dict, float, Dict, Dict]:
        """求解子问题：路径分配与资源分配"""
        # 确定被接纳的业务及其源卫星
        accepted_biz = {}
        for i, t in enumerate(self.tra):
            for s in t.Sat_list[0]:
                if master_sol[i][s] > 0.9:  # 业务i被接纳到源卫星s
                    accepted_biz[i] = s
                    break

        logger.info(f"求解子问题，接纳业务数：{len(accepted_biz)}")
        print(f"求解子问题，接纳业务数：{len(accepted_biz)}")

        if not accepted_biz:
            return {}, 0.0, {}, {}

        solver = pywraplp.Solver.CreateSolver('SCIP')
        if not solver:
            logger.error("无法创建SCIP求解器")
            print("无法创建SCIP求解器")
            return {}, 0.0, {}, {}

        # 变量：业务i在路径p上的分配比例
        x = {}
        # 变量：业务i的满足度
        f = {}
        for i, s in accepted_biz.items():
            t = self.tra[i]
            # 只考虑从选定源卫星s到固定目的t.destID的路径
            valid_paths = []
            for p_idx in range(t.num_paths):
                if t.path_src[p_idx] == s and t.path_dest[p_idx] == t.destID:
                    valid_paths.append(p_idx)

            if not valid_paths:  # 没有有效路径
                continue

            x[i] = [solver.NumVar(0, 1, f'x_{i}_{p}') for p in valid_paths]
            f[i] = solver.NumVar(0, 1, f'f_{i}')
            solver.Add(sum(x[i]) == f[i])  # 路径分配比例之和等于满足度

        # 约束：关键链路容量（仅考虑关键链路）
        for e in self.active_edges:
            cap = float(self.link_capacity[e])  # 转换为原生Python float
            ct = solver.Constraint(0, cap, f'link_{e}')
            for i, s in accepted_biz.items():
                if i not in x:  # 跳过没有有效路径的业务
                    continue

                t = self.tra[i]
                valid_paths = []
                for p_idx in range(t.num_paths):
                    if t.path_src[p_idx] == s and t.path_dest[p_idx] == t.destID:
                        valid_paths.append(p_idx)

                for p_idx, var in zip(valid_paths, x[i]):
                    if e in t.paths[p_idx]:
                        # 使用原生Python float
                        ct.SetCoefficient(var, float(t.bandwidth))

        # 目标：最大化总满足度
        objective = solver.Objective()
        for i in accepted_biz:
            if i in f:  # 确保业务有f变量
                # 使用原生Python float
                objective.SetCoefficient(f[i], float(self.tra[i].weight) * float(self.tra[i].bandwidth))
        objective.SetMaximization()

        # 求解
        status = solver.Solve()
        if status != pywraplp.Solver.OPTIMAL:
            logger.warning("子问题未找到最优解")
            print("子问题未找到最优解")
            # 返回默认值，确保字典键一致
            return {i: 0.0 for i in accepted_biz}, 0.0, {}, {}

        # 解析结果
        f_val = {}
        x_val = {}
        for i in accepted_biz:
            if i in f:
                f_val[i] = f[i].solution_value()
                x_val[i] = [var.solution_value() for var in x[i]]
            else:
                f_val[i] = 0.0
                x_val[i] = []

        total_obj = objective.Value()
        logger.info(f"子问题求解完成，总满足度：{total_obj:.2f}")
        print(f"子问题求解完成，总满足度：{total_obj:.2f}")

        return f_val, total_obj, {}, x_val

    def generate_satellite_cuts(self, f_val: Dict, resource_usage: Dict, x_val: Dict) -> List[Dict]:
        """生成基于卫星资源冲突的割集（不再需要，因为约束已移到主问题）"""
        return []

    def benders_loop(self, max_iter: int = 100) -> Tuple[Optional[Dict], float]:
        """Benders分解主循环（增加固定业务迭代）"""
        cuts = []
        best_sol = None
        best_obj = -1
        all_fixed_decisions = {}  # 存储所有已固定的业务决策
        converged = False

        for iter in range(max_iter):
            # 步骤1：求解主问题（考虑已固定的决策）
            master_sol = self.solve_master_problem(cuts, all_fixed_decisions)
            if master_sol is None:
                break

            # 步骤2：只固定新满足条件的业务
            new_fixed_decisions, new_fixed = self.fix_high_ratio_businesses(master_sol, all_fixed_decisions)

            # 如果有新固定的业务，更新已固定决策并继续迭代
            if new_fixed:
                all_fixed_decisions.update(new_fixed_decisions)
                logger.info(f"迭代{iter}：固定了{len(new_fixed_decisions)}个新业务")
                print(f"迭代{iter}：固定了{len(new_fixed_decisions)}个新业务")
                continue  # 继续下一轮主问题求解（不进入子问题）

            # 步骤3：求解子问题
            f_val, sub_obj, resource_usage, x_val = self.solve_sub_problem(master_sol)

            # 步骤4：检查收敛条件
            converged = True
            for i in f_val:
                if f_val[i] < 0.8:#0.7改为0.8
                    converged = False
                    break

            if converged:
                best_sol = master_sol
                best_obj = sub_obj
                logger.info("迭代收敛，满足所有业务需求")
                print("迭代收敛，满足所有业务需求")
                break

            # 步骤5：生成割集
            new_cuts = []
            low_flow = [i for i in f_val if f_val[i] < 0.3]#0.2的效果已经很好，优化为0.3
            if low_flow:
                new_cuts.append({'type': 'reject_low', 'businesses': low_flow})
                logger.info(f"添加低接受度业务割:约束业务{low_flow}")
                print(f"添加低接受度业务割:约束业务{low_flow}")

            medium_flow = [i for i in f_val if 0.3 <= f_val[i] < 0.9]#0.7改为0.8，0.8效果不错，但改为0.9
            if medium_flow:
                new_cuts.append({'type': 'switch_or_reject', 'businesses': medium_flow})
                logger.info(f"添加中接受度业务割:约束业务{medium_flow}")
                print(f"添加中接受度业务割:约束业务{medium_flow}")
            #添加新的割时，主问题重新求解
            if new_cuts:
                all_fixed_decisions = {}
                logger.info("由于添加了新的业务割，主问题重新求解")
                print("由于添加了新的业务割，主问题重新求解")
            cuts.extend(new_cuts)

        return best_sol, best_obj

    def run(self) -> List[OneSlotTra]:
        """执行调度算法"""
        try:
            self.phase1_identify_critical_links()
            master_sol, master_obj = self.benders_loop()

            if master_sol is None:
                logger.warning("无可行解，拒绝所有业务")
                print("无可行解，拒绝所有业务")
                for t in self.tra:
                    t.optresult = [0] * t.pcnt
                    t.path_Let = t.optresult
                return self.tra

            # 最终分配
            allocation = []

            # 最后一次求解子问题获取分配方案
            f_val, _, _, x_val = self.solve_sub_problem(master_sol)

            for i, t in enumerate(self.tra):
                # 确定业务是否被接纳
                accepted = False
                selected_src = None
                for s in t.Sat_list[0]:
                    if master_sol[i][s] > 0.9:
                        accepted = True
                        selected_src = s
                        break

                if accepted and i in f_val and f_val[i] > 0.9:
                    # 业务被接纳且满足度高
                    t.managed = 1

                    # 初始化分配结果
                    t.optresult = [0] * t.pcnt

                    # 获取有效的路径索引
                    valid_paths = []
                    for p_idx in range(t.num_paths):
                        if t.path_src[p_idx] == selected_src and t.path_dest[p_idx] == t.destID:
                            valid_paths.append(p_idx)

                    # 分配带宽
                    if i in x_val:
                        for idx, p in enumerate(valid_paths):
                            if idx < len(x_val[i]):
                                t.optresult[idx] = x_val[i][idx] * t.bandwidth / f_val[i]

                    t.path_Let = t.optresult
                    allocation.append(t)
                    t.managed = 1
                    #修改业务的接入卫星
                    t.srcID = selected_src
                else:
                    t.optresult = [0] * t.pcnt
                    t.path_Let = t.optresult
                    t.managed = 0

            logger.info(f"调度完成，满足业务数：{len(allocation)}/{self.num_business}")
            print(f"调度完成，满足业务数：{len(allocation)}/{self.num_business}")
            return self.tra
        except Exception as e:
            logger.error(f"调度器运行失败: {str(e)}")
            print(f"调度器运行失败: {str(e)}")
            for t in self.tra:
                t.optresult = [0] * t.pcnt
                t.path_Let = t.optresult
            return self.tra

def FlowTrace_Method(tra, network, band_remain, uplink_bandwidth, downlink_bandwidth):
    """基于Benders分解的卫星网络调度主函数（添加异常处理）"""
    try:
        scheduler = SatelliteScheduler(tra, network, band_remain, uplink_bandwidth, downlink_bandwidth)
        return scheduler.run()
    except Exception as e:
        logging.error(f"FlowTrace_Method执行失败: {str(e)}")
        for t in tra:
            t.optresult = [0] * t.pcnt
            t.path_Let = t.optresult
        return tra