import torch
import torch.nn as nn
import torch.optim as optim
import torch.nn.functional as F
from torch_geometric.nn import GCNConv
import numpy as np
from itertools import combinations
import random
from collections import deque
# 添加yacs依赖
try:
    from torch_geometric.graphgym.config import cfg
except ImportError:
    # 如果没有安装yacs，创建一个模拟的cfg对象
    class MockConfig:
        def __init__(self):
            self.gnn = type('GNNConfig', (), {
                'dim_inner': 64
            })
            self.extra = type('ExtraConfig', (), {
                'more_mapping': True,
                'init_pe_dim': 2,
                'reweigh_self': 2
            })
    cfg = MockConfig()
    
# 模拟log_deg的生成函数
def to_dense_batch(x, batch):
    if batch is None:
        return x.unsqueeze(0), torch.tensor([x.size(0)])
    else:
        # 简单实现，只处理基本的batch情况
        return x.unsqueeze(0), torch.tensor([x.size(0)])

from TrafficClass import OneSlotTra, Deadline_traffic_Class, band_e2e_traffic_Class, Delay_traffic_Class
from TopoClass import TopoClass
from SimulationClass import Simulation, SimNetwork, SimTraffic
from dijkstra import dst_addto_bt, check_dst_profit, bt_shearto_dst, Yen_KShortestPath
# from MPSP_multipath import MPSP_multipath
from TrafficClass import Deadline_traffic_Class, band_e2e_traffic_Class, Delay_traffic_Class
from TrafficGroupClass import DSTrafficGroupClass, BTrafficGroupClass, DLTrafficGroupClass
import matplotlib.pyplot as plt
from math import ceil
import copy
import time
import simpy
import pickle
import pandas as pd
from openpyxl import load_workbook
from zipfile import BadZipFile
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
import os
#from gssc_layer import GSSC
import torch_scatter

device = torch.device('cuda' if torch.cuda.is_available() else 'cpu')


def GSSC_DQN_Train(network: TopoClass,  # 全网网络场景实例
                   net: SimNetwork,
                   tra: [OneSlotTra],  # 业务需求实例OneSlotTra的列表
                   TOTALUSER_CNT: int,  # 这次要分配的全网用户数(注意每个用户下面还有业务)
                   filetest: Optional[Any],  # 文件打印句柄
                   OPTPRINT_EN: bool = 1  # 是否打印过程信息，1为打印，0为不打印
                   ):
    # 初始化一些基本参数
    if OPTPRINT_EN == 1:
        filetest.write('\nStart GSSC_DQN_Train')
        print('Start GSSC_DQN_Train')
    Sorted_tra = copy.deepcopy(tra)
    Managed_tra: [OneSlotTra] = []  # 统计之前时隙已分配资源的业务
    NM_tra: [OneSlotTra] = []  # 统计之前时隙未分配资源的业务
    for i in range(len(Sorted_tra)):  # 统计已分配的DS业务，接纳其已有状态
        if (Sorted_tra[i].managed == 1):
            Managed_tra.append(Sorted_tra[i])
        else:
            NM_tra.append(Sorted_tra[i])

    bandwidtn_ma = copy.deepcopy(network.bandwidth_matrix)  # 复制带宽矩阵，用于递减分配带宽
    satellites_num = len(network.adk_dist_matrix)

    uplink_bandwidth_orginal = np.ones(satellites_num) * network.access_cap
    downlink_bandwidth_orginal = np.ones(satellites_num) * network.access_cap

    uplink_bandwidth = copy.deepcopy(uplink_bandwidth_orginal)
    downlink_bandwidth = copy.deepcopy(downlink_bandwidth_orginal)

    edges_num = 0
    edges_list = []
    for i in range(len(network.adk_dist_matrix)):
        for j in range(len(network.adk_dist_matrix[i])):
            if (network.adk_dist_matrix[i][j] <= 999999):
                edges_num += 1
                edges_list.append(i * satellites_num + j)

    for i in range(len(Managed_tra)):
        band = Managed_tra[i].bandwidth
        Path_result = Managed_tra[i].path_Let
        pcnt = Managed_tra[i].pcnt
        src = Managed_tra[i].srcID
        dest = Managed_tra[i].destID

        for Path_num in range(len(Path_result)):
            if (Path_result[Path_num] >= 0.1):
                edgeseq = network.mp_pool[Path_num][src][dest]
                if edgeseq and len(edgeseq) > 1:
                    for ecnt in range(len(edgeseq) - 1):
                        src = edgeseq[ecnt]
                        dest = edgeseq[ecnt + 1]
                        bandwidtn_ma[src][dest] -= Path_result[Path_num]
                    Managed_tra[i].optresult[Path_num] = Path_result[Path_num]
                else:
                    pass
        if (sum(Path_result) >= 1):
            uplink_bandwidth[src] -= band
            downlink_bandwidth[dest] -= band
        if OPTPRINT_EN == 1:
            filetest.write('\nThe required bandwidth for USER {} is {}，allocated band is {}，Flow type is {}'.format(
                Managed_tra[i].userID, band, sum(Managed_tra[i].optresult), Managed_tra[i].type))
            print('\nThe required bandwidth for USER {} is {}，allocated band is {}, Flow type is {}'.format(
                Managed_tra[i].userID, band, sum(Managed_tra[i].optresult), Managed_tra[i].type))

    if (len(NM_tra) > 0):
        #train_gssc_dqn(NM_tra, network, bandwidtn_ma,uplink_bandwidth, downlink_bandwidth, save_path='D:\Paper_Result\GSSC_DQN_net.pth')
        NM_tra = eval_gssc_dqn(NM_tra, network, bandwidtn_ma,uplink_bandwidth, downlink_bandwidth, model_path='D:\Paper_Result\GSSC_DQN_net.pth')

    for i in range(len(NM_tra)):
        band_nm = NM_tra[i].bandwidth
        if (sum(NM_tra[i].optresult) >= 0.9 * band_nm):
            NM_tra[i].managed = 1

    band_remain = copy.deepcopy(network.bandwidth_matrix)
    up_remain = copy.deepcopy(uplink_bandwidth_orginal)
    down_remain = copy.deepcopy(downlink_bandwidth_orginal)
    Managed_tra, band_remain, up_remain, down_remain = Tra_Valid_Access(Managed_tra, network, band_remain, up_remain,
                                                                        down_remain)
    NM_tra, band_remain, up_remain, down_remain = Tra_Valid_Access(NM_tra, network, band_remain, up_remain, down_remain)

    for i in range(len(Managed_tra)):
        NM_tra.append(Managed_tra[i])

    tra_return = sorted(NM_tra, key=lambda x: (x.userID, x.traID))
    return tra_return

def Tra_Valid_Access(tra: [OneSlotTra], network , band_remain,uplink_bandwidth,downlink_bandwidth): # 业务需求实例OneSlotTra的列表
    for i in range(len(tra)):
        band_remain_copy = copy.deepcopy(band_remain)
        if (tra[i].managed == 1):
            band = tra[i].bandwidth
            optresult = tra[i].optresult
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
            if(uplink_bandwidth[src] >= band and downlink_bandwidth[dest] >= band):
                uplink_bandwidth[src] -= band
                downlink_bandwidth[dest] -= band
            else:
                accept_flag = 0
            if (accept_flag == 0):
                tra[i].managed = 0
                for j in range(len(optresult)):
                    tra[i].optresult[j] = 0
            else:
                band_remain = band_remain_copy
    return tra, band_remain,uplink_bandwidth,downlink_bandwidth


class GSSC(nn.Module):
    def __init__(self, dim_inner=64, init_pe_dim=2,
                 more_mapping=True, reweigh_self=1):
        """
        Args:
            dim_inner: 节点特征维度
            init_pe_dim: 位置编码维度
            more_mapping: 是否使用增强映射层
            reweigh_self: 自重加权模式
        """
        super().__init__()
        self.dim_inner = dim_inner
        self.init_pe_dim = init_pe_dim
        self.more_mapping = more_mapping
        self.reweigh_self = reweigh_self

        # 初始化系数参数
        self.deg_coef = nn.Parameter(torch.zeros(1, 1, dim_inner, 2))
        nn.init.xavier_normal_(self.deg_coef)

        # 映射层
        if self.more_mapping:
            self.x_head_mapping = nn.Linear(dim_inner, dim_inner, bias=False)
            self.q_pe_head_mapping = nn.Linear(init_pe_dim, init_pe_dim, bias=False)
            self.k_pe_head_mapping = nn.Linear(init_pe_dim, init_pe_dim, bias=False)
            self.out_mapping = nn.Linear(dim_inner, dim_inner, bias=True)
        else:
            self.x_head_mapping = nn.Identity()
            self.q_pe_head_mapping = nn.Identity()
            self.k_pe_head_mapping = nn.Identity()
            self.out_mapping = nn.Identity()

        # 重加权层
        if self.reweigh_self > 0:
            self.reweigh_pe = nn.Linear(init_pe_dim, init_pe_dim, bias=False)
            self.reweigh_x = nn.Linear(dim_inner, dim_inner, bias=False)
            if self.reweigh_self == 2:
                self.reweigh_pe_2 = nn.Linear(init_pe_dim, init_pe_dim, bias=False)

    def forward(self, x, data):
        # 确保data有batch属性
        #if not hasattr(data, 'batch'):
        data.batch = torch.zeros(x.size(0), dtype=torch.long, device=x.device)

        # 计算log_degree（计算了每个节点的对数出度）
        log_deg = self._compute_log_degree(data)

        # 特征增强
        # 修改张量扩展方式
        log_deg_expanded = log_deg.expand(-1, x.size(2))  # [N, D]
        # 增加batch维度并适配形状
        log_deg_expanded = log_deg_expanded.unsqueeze(0).expand(x.shape[0], -1, -1)  # [B, N, D]
        x = torch.stack([x, x * log_deg_expanded], dim=-1)  # [B, N, D, 2]
        
        # 修改deg_coef参数初始化方式
        self.deg_coef = nn.Parameter(torch.zeros(1, 1, self.dim_inner, 2 , device = x.device))  # [1,1,D,2]
        #self.deg_coef = self.deg_coef.to(x.device)
        x = (x * self.deg_coef).sum(dim=-1)

        # 处理位置编码
        if not hasattr(data, 'init_pe') or data.init_pe is None:
            # 创建正确维度的位置编码
            data.init_pe = torch.zeros(x.size(0), x.size(1), self.init_pe_dim, device=x.device)
        pe = data.init_pe

        # 映射处理
        x = self.x_head_mapping(x)
        
        # 添加维度扩展以匹配einsum需求
        if len(pe.shape) == 2:
            # 如果pe是二维的，增加一个维度
            pe = pe.unsqueeze(1)  # [B, 1, D]
        
        # 重构einsum操作
        q_pe = self.q_pe_head_mapping(pe)
        k_pe = self.k_pe_head_mapping(pe)
        
        # 修改einsum表达式以匹配实际维度
        # 原表达式"bnrd, bnl -> brdl"改为"bnd, bnl -> bdl"
        first = torch.einsum("bnd, bnl -> bdl", k_pe, x)
        # 增加维度适配
        #first = first.unsqueeze(1).expand(-1, x.size(1), -1)
        x = torch.einsum("bnd, bdl -> bnl", q_pe, first)

        x = self.out_mapping(x)

        # 自重加权
        if self.reweigh_self > 0:
            pe_reweigh = self.reweigh_pe(pe)
            x_reweigh = self.reweigh_x(x)
            pe_reweigh_2 = self.reweigh_pe_2(pe) if self.reweigh_self == 2 else pe_reweigh
            x = x + (pe_reweigh * pe_reweigh_2).sum(dim=(-1, -2))[..., None] * x_reweigh

        return x

    def _compute_log_degree(self, data):
        edge_index = data.edge_index
        num_nodes = data.num_nodes
        # 确保index是long类型，创建与index同类型的degree张量
        index = edge_index[0].long()
        degree = torch.zeros(num_nodes, device=edge_index.device, dtype=index.dtype)
        # 使用index.dtype确保类型一致
        degree = torch_scatter.scatter_add(torch.ones_like(index, dtype=index.dtype), index, out=degree)
        # 计算log(degree + 1)时转换为float类型
        return torch.log((degree + 1).float()).unsqueeze(-1)

# 修改后的MPNN模型，集成GSSC模块
class GSSC_MPNN(nn.Module):
    def __init__(self, node_dim, edge_dim=1, hidden_dim=64, output_dim=64):
        super(GSSC_MPNN, self).__init__()
        # MPNN分支
        self.conv1 = GCNConv(node_dim, hidden_dim)
        self.conv2 = GCNConv(hidden_dim, output_dim)
        self.edge_encoder = nn.Linear(edge_dim, 1)  # 边特征编码器
        
        # GSSC分支（使用迁移过来的完整实现）
        self.gssc = GSSC(
            dim_inner=output_dim,
            init_pe_dim=2,  # 与业务特征维度匹配
            more_mapping=True,
            reweigh_self=1
        )
        
        # 输出融合层
        self.fusion = nn.Linear(2 * output_dim, output_dim)  # 融合MPNN和GSSC输出

    def forward(self, data):
        x, edge_index, edge_attr = data.x, data.edge_index, data.edge_attr
        
        # 确保edge_attr维度正确
        if edge_attr.dim() == 1:
            edge_attr = edge_attr.unsqueeze(-1)
        # 编码边特征作为权重
        edge_weight = torch.sigmoid(self.edge_encoder(edge_attr)).squeeze()
        
        # MPNN分支
        x_mpnn = F.relu(self.conv1(x, edge_index, edge_weight))
        x_mpnn = self.conv2(x_mpnn, edge_index, edge_weight)
        x_mpnn = F.relu(x_mpnn)
        
        # GSSC分支 - 修改为使用MPNN的中间输出
        # 增加维度检查和调试信息
        #print(f"MPNN输出形状: {x_mpnn.shape}")  # 调试信息
        x_gssc = self.gssc(x_mpnn.unsqueeze(0), data)  # 添加batch维度
        x_gssc = x_gssc.squeeze(0)  # 移除batch维度
        x_gssc = F.relu(x_gssc)
        
        # 融合两个分支的输出
        x = torch.cat([x_mpnn, x_gssc], dim=-1)
        x = self.fusion(x)
        
        # 应用激活函数
        x = F.relu(x)
        return x

# 修改后的DQN模型，使用GSSC_MPNN
class GSSC_DQN(nn.Module):
    def __init__(self, mpnn_hidden, feature_dim, hidden_dim, action_space):
        super(GSSC_DQN, self).__init__()
        self.mpnn = GSSC_MPNN(node_dim=5, edge_dim=2, hidden_dim=mpnn_hidden, output_dim=mpnn_hidden)
        self.fusion = nn.Linear(mpnn_hidden*2 + feature_dim, hidden_dim)
        self.fc = nn.Linear(hidden_dim, action_space)

    def forward(self, data, traffic_feat):
        # 图特征提取
        node_emb = self.mpnn(data)
        # 获取源节点和目的节点嵌入
        src_emb = node_emb[data.src_idx].unsqueeze(0)
        dst_emb = node_emb[data.dst_idx].unsqueeze(0)
        
        # 拼接业务特征
        combined = torch.cat([src_emb, dst_emb, traffic_feat], dim=-1)
        # 决策网络
        x = F.relu(self.fusion(combined))
        return self.fc(x)

# DQNAgent类保持不变（需要替换DQN为GSSC_DQN）
class GSSC_DQNAgent:
    def __init__(self, network, feature_dim, action_dim, device=device):
        self.device = device
        self.policy_net = GSSC_DQN(mpnn_hidden=64, feature_dim=feature_dim,
                             hidden_dim=128, action_space=action_dim).to(device)
        self.target_net = GSSC_DQN(mpnn_hidden=64, feature_dim=feature_dim,
                             hidden_dim=128, action_space=action_dim).to(device)
        self.target_net.load_state_dict(self.policy_net.state_dict())
        self.optimizer = torch.optim.Adam(self.policy_net.parameters(), lr=2e-3)
        self.replay_buffer = deque(maxlen=10000)
        self.gamma = 0.99
        self.epsilon = 1.0
        self.epsilon_min = 0.01
        self.epsilon_decay = 0.99
        self.batch_size = 32
        self.action_dim = action_dim

    def select_action(self, graph_data, traffic_feat, training=True):
        graph_data = graph_data.to(self.device)
        if training and random.random() < self.epsilon:
            return random.randint(0, self.action_dim-1)
        else:
            with torch.no_grad():
                qvals = self.policy_net(graph_data,
                                      traffic_feat.to(self.device))
                return qvals.argmax().item()

    def update_network(self):
        if len(self.replay_buffer) < self.batch_size:
            return

        batch = random.sample(self.replay_buffer, self.batch_size)
        states, traffic_feats, actions, rewards, next_states, dones = zip(*batch)

        states = [s.to(self.device) for s in states]
        next_states = [ns.to(self.device) for ns in next_states]
        traffic_feats = torch.stack(traffic_feats).to(self.device)
        actions = torch.tensor(actions, device=self.device).long().unsqueeze(1)
        rewards = torch.tensor(rewards, dtype=torch.float32, device=self.device).unsqueeze(1)
        dones = torch.tensor(dones, dtype=torch.float32, device=self.device).unsqueeze(1)

        current_q = torch.cat([
            self.policy_net(s, tf).gather(1, a)  # a形状为 [1,1]
            for s, tf, a in zip(states, traffic_feats, actions.split(1))
        ])

        with torch.no_grad():
            next_q = torch.cat([
                self.target_net(ns, tf).max(1, keepdim=True)[0]  # 保持维度
                for ns, tf in zip(next_states, traffic_feats)
            ])
            target_q = rewards + (1 - dones) * self.gamma * next_q

        loss = F.mse_loss(current_q, target_q)
        self.optimizer.zero_grad()
        loss.backward()
        self.optimizer.step()

        self.epsilon = max(self.epsilon_min, self.epsilon * self.epsilon_decay)
        return loss.item()

# 训练函数保持不变（需要替换Agent为GSSC_DQNAgent）
def train_gssc_dqn(tra_list, network, remaining_bandwidth , uplink_bandwidth, downlink_bandwidth, episodes=20, save_path='D:\Paper_Result\GSSC_DQN_net.pth'):
    device = torch.device('cuda' if torch.cuda.is_available() else 'cpu')
    print(f"Training on device: {device}")
    action_dim = len(list(combinations(range(network.kcnt), tra_list[0].pcnt))) + 1
    feature_dim = 2  # bandwidth和weight归一化后的特征

    agent = GSSC_DQNAgent(network, feature_dim, action_dim, device)
    loss_history = []
    reward_history = []


    for episode in range(episodes):
        episode_reward = 0
        remaining_bw = copy.deepcopy(remaining_bandwidth)
        up_band = copy.deepcopy(uplink_bandwidth)
        down_band = copy.deepcopy(downlink_bandwidth)
        for i,tra in enumerate(tra_list):
            graph_data = build_graph_data(network, remaining_bw, up_band, down_band, tra)
            traffic_feat = torch.FloatTensor([
                tra.bandwidth / network.edge_cap,
                tra.weight / 10.0
            ]).unsqueeze(0).to(device)

            action = agent.select_action(graph_data, traffic_feat)

            reward, new_bw, up_band, down_band, _ = process_traffic(tra, action, remaining_bw, up_band, down_band, network)
            episode_reward += reward

            if(i < len(tra_list) - 1):
                next_graph_data = build_graph_data(network, new_bw,up_band, down_band, tra_list[i+1])

                agent.replay_buffer.append((
                    graph_data.cpu(),
                    traffic_feat.cpu(),
                    action,
                    reward,
                    next_graph_data.cpu(),
                    False
                ))
            else:
                next_graph_data = build_graph_data(network, new_bw, up_band, down_band, tra)

                agent.replay_buffer.append((
                    graph_data.cpu(),
                    traffic_feat.cpu(),
                    action,
                    reward,
                    next_graph_data.cpu(),
                    True
                ))


            remaining_bw = new_bw

            loss = agent.update_network()
            if loss is not None:
                loss_history.append(loss)

        if episode % 10 == 0:
            agent.target_net.load_state_dict(agent.policy_net.state_dict())
            print(f"GPU memory: {torch.cuda.memory_allocated() / 1e6:.2f} MB / {torch.cuda.memory_reserved() / 1e6:.2f} MB")

        reward_history.append(episode_reward)
        print(f"Episode {episode+1}/{episodes}, Reward: {episode_reward:.1f}, Epsilon: {agent.epsilon:.3f}")

    torch.save(agent.policy_net.state_dict(), save_path)
    print(f"Model saved to {save_path}")
    return loss_history, reward_history

# 评估函数保持不变（需要替换模型加载）
def eval_gssc_dqn(tra_list, network, remaining_bandwidth, uplink_bandwidth, downlink_bandwidth,  model_path='D:\Paper_Result\GSSC_DQN_net.pth', penalty_weight=10):
    device = torch.device('cuda' if torch.cuda.is_available() else 'cpu')
    print(f"Evaluating on device: {device}")
    #action_dim = len(list(combinations(range(network.kcnt), tra_list[0].pcnt))) + 1
    action_dim = len(list(combinations(range(network.kcnt), 5))) + 1
    feature_dim = 2

    policy_net = GSSC_DQN(
        mpnn_hidden=64,
        feature_dim=feature_dim,
        hidden_dim=128,
        action_space=action_dim
    ).to(device)

    try:
        policy_net.load_state_dict(torch.load(model_path, map_location=device))
    except Exception as e:
        print(f"模型加载失败: {e}")
        return None, 0, None

    policy_net.eval()

    remaining_bw = remaining_bandwidth
    up_band = copy.deepcopy(uplink_bandwidth)
    down_band = copy.deepcopy(downlink_bandwidth)
    total_reward = 0
    tra_result = []

    for tra in tra_list:
        graph_data = build_graph_data(network, remaining_bw, up_band, down_band, tra)
        traffic_feat = torch.FloatTensor([
            tra.bandwidth / network.edge_cap,
            tra.weight / 10.0
        ]).unsqueeze(0).to(device)

        with torch.no_grad():
            q_values = policy_net(graph_data, traffic_feat)
            action = q_values.argmax().item()

        reward, new_bw,new_up_band,new_down_band, optresult = process_traffic(
            tra, action, remaining_bw, up_band, down_band, network, penalty_weight
        )

        total_reward += reward
        remaining_bw = new_bw

        up_band = new_up_band
        down_band = new_down_band

        tra.optresult = optresult
        tra.path_Let = optresult
        tra_result.append(tra)

    print(f"评估完成，总奖励: {total_reward:.2f}")
    return tra_result

# 构建图数据的函数保持不变
def build_graph_data(network, remaining_bw, uplink_bandwidth, downlink_bandwidth, current_traffic):
    node_feats = []
    for nid in range(network.vec_cnt):
        feat = [
            float(nid == current_traffic.srcID),
            float(nid == current_traffic.destID),
            float(nid in current_traffic.Sat_list[0]),
            uplink_bandwidth[nid],
            downlink_bandwidth[nid]
        ]
        node_feats.append(feat)

    edge_index = []
    edge_attr = []
    for i in range(network.vec_cnt):
        for j in range(network.vec_cnt):
            if network.bandwidth_matrix[i][j] >= 0.1:
                edge_index.append([i, j])
                edge_attr.append([remaining_bw[i][j] / network.edge_cap, remaining_bw[i][j]])

    if len(edge_index) == 0:
        edge_index = [[0, 0]]
        edge_attr = [[0.0, 0.0]]

    from torch_geometric.data import Data
    data = Data(
        x=torch.FloatTensor(node_feats).to(device),
        edge_index=torch.LongTensor(edge_index).t().contiguous().to(device),
        edge_attr=torch.FloatTensor(edge_attr).to(device),
        src_idx=current_traffic.srcID,
        dst_idx=current_traffic.destID
    )
    return data

# 业务处理函数保持不变
def process_traffic(traffic, action, remaining_bw, uplink_bandwidth, downlink_bandwidth, network, penalty_weight=2):
    pcnt = traffic.pcnt
    k = network.kcnt
    candidate_paths = [network.mp_pool[i][traffic.srcID][traffic.destID] for i in range(pcnt)]
    path_combinations = list(combinations(candidate_paths, k)) + [[]]

    if action >= len(path_combinations):
        new_bw = copy.deepcopy(remaining_bw)
        return 0, new_bw, traffic.optresult

    selected_paths = path_combinations[action]
    new_bw = copy.deepcopy(remaining_bw)
    new_up_band = copy.deepcopy(uplink_bandwidth)
    new_down_band = copy.deepcopy(downlink_bandwidth)
    total_overused = 0

    if not selected_paths:
        traffic.optresult = [0] * pcnt
        return 0, new_bw,new_up_band,new_down_band, traffic.optresult

    alloc_per_path = traffic.bandwidth / len(selected_paths)
    for path in selected_paths:
        for i in range(len(path)-1):
            u, v = path[i], path[i+1]
            allocated = min(alloc_per_path, new_bw[u][v])
            overused = alloc_per_path - allocated
            new_bw[u][v] -= allocated
            total_overused += overused
    new_up_band[traffic.srcID] -= traffic.bandwidth
    new_down_band[traffic.destID] -= traffic.bandwidth
    reward = traffic.weight * traffic.bandwidth - penalty_weight * total_overused
    traffic.optresult = [alloc_per_path if p in selected_paths else 0 for p in candidate_paths]
    return reward, new_bw,new_up_band,new_down_band, traffic.optresult

# 验证函数保持不变
def Tra_Valid(tra: [OneSlotTra], network , band_remain):
    for i in range(len(tra)):
        band_remain_copy = copy.deepcopy(band_remain)
        if (tra[i].managed == 1):
            band = tra[i].bandwidth
            optresult = tra[i].optresult
            src = tra[i].srcID
            dest = tra[i].destID
            accept_flag = 1
            for Path_num in range(len(optresult)):
                if (optresult[Path_num] >= 0.1):
                    edgeseq = network.mp_pool[Path_num][src][dest]
                    if edgeseq and len(edgeseq) > 1:
                        for ecnt in range(len(edgeseq) - 1):
                            src = edgeseq[ecnt]
                            dest = edgeseq[ecnt + 1]
                            if(band_remain_copy[src][dest] >= optresult[Path_num]):
                                band_remain_copy[src][dest] -= optresult[Path_num]
                            else:
                                accept_flag = 0
                                break
                    else:
                        pass
            if (accept_flag == 0):
                tra[i].managed = 0
                for j in range(len(optresult)):
                    tra[i].optresult[j] = 0
            else:
                band_remain = band_remain_copy
    return tra, band_remain

# 安全保存函数保持不变
def safe_save_excel(filename, data, max_retries=3, retry_delay=1):
    for attempt in range(max_retries):
        try:
            directory = os.path.dirname(filename)
            if directory:
                os.makedirs(directory, exist_ok=True)

            temp_filename = f"temp_{os.path.basename(filename)}"
            temp_path = os.path.join(directory, temp_filename) if directory else temp_filename

            if os.path.exists(filename):
                book = load_workbook(filename)
                sheet = book.active
                startrow = sheet.max_row
                if startrow == 0:
                    startrow = 1
                for i, value in enumerate(data, start=startrow + 1):
                    sheet.cell(row=i, column=1, value=value)
                book.save(temp_path)
                book.close()
            else:
                pd.DataFrame(data).to_excel(temp_path, header=False, index=False)

            if os.path.exists(filename):
                os.remove(filename)
            os.rename(temp_path, filename)
            return True

        except PermissionError as e:
            print(f"权限不足（尝试 {attempt + 1}/{max_retries} ），原因：{e}。正在重试...")
            time.sleep(retry_delay)
        except (BadZipFile, OSError) as e:
            print(f"文件损坏或路径错误（尝试 {attempt + 1}/{max_retries} ），原因：{e}。正在重试...")
            time.sleep(retry_delay)
        except Exception as e:
            print(f"未知错误: {e}")
            return False
    return False

# 在文件末尾添加测试流程


if __name__ == "__main__":
    _ = float('inf')
    edge_len = 10000
    edge_cap = 10000

    # 模拟加载网络数据
    try:
        filename = 'Satellite_XW_108_NAC.txt'
        f = open(filename, "rb")
        network = pickle.load(f)
        f.close()
    except FileNotFoundError:
        # 如果没有真实数据，创建模拟网络
        class MockNetwork:
            def __init__(self):
                self.vec_cnt = 5
                self.kcnt = 5
                self.edge_cap = 10000
                self.adk_dist_matrix = [[_] * 5 for _ in range(5)]
                self.bandwidth_matrix = [[10000] * 5 for _ in range(5)]
                self.mp_pool = [[[[] for _ in range(5)] for _ in range(5)] for _ in range(2)]
                # 创建简单拓扑
                for i in range(5):
                    for j in range(5):
                        if i != j:
                            self.adk_dist_matrix[i][j] = 1000 if abs(i-j) == 1 else 2000
                            self.mp_pool[0][i][j] = [i, j]  # 简单路径
        network = MockNetwork()

    # 创建模拟业务需求
    tra = [
        OneSlotTra(srcID=0, destID=4, weight=5, pcnt=5, bandwidth=500),
        OneSlotTra(srcID=1, destID=3, weight=1, pcnt=5, bandwidth=500),
        OneSlotTra(srcID=1, destID=3, weight=6, pcnt=5, bandwidth=300),
        OneSlotTra(srcID=2, destID=3, weight=2, pcnt=5, bandwidth=200),
        OneSlotTra(srcID=3, destID=4, weight=3, pcnt=5, bandwidth=400)
    ]

    # 初始化剩余带宽
    band_remain = copy.deepcopy(network.bandwidth_matrix)
    for i in range(len(band_remain)):
        for j in range(len(band_remain[0])):
            if band_remain[i][j] > 0:
                band_remain[i][j] = 8000  # 设置初始剩余带宽为8000

    # 创建文件写入句柄
    class DummyFile:
        def write(self, *args, **kwargs):
            pass
    filetest = DummyFile()

    # 调用训练函数
    print("开始训练GSSC_DQN模型...")
    # 使用完整的GSSC_DQN_Train流程
    trained_tra = GSSC_DQN_Train(
        network=network,
        net=None,  # SimNetwork未使用
        tra=tra,
        TOTALUSER_CNT=len(tra),
        filetest=filetest,
        OPTPRINT_EN=1
    )
    print("训练完成")

    # 直接使用eval_gssc_dqn进行评估
    print("\n开始评估GSSC_DQN模型...")
    evaluated_tra = eval_gssc_dqn(
        tra_list=tra,
        network=network,
        remaining_bandwidth=band_remain,
        model_path='D:\Paper_Result\GSSC_DQN_net.pth'
    )

    # 打印评估结果
    print("\n评估结果：")
    for i, traffic in enumerate(evaluated_tra):
        print(f"业务 {i} (源: {traffic.srcID}, 目的: {traffic.destID}, 权重: {traffic.weight}):")
        print(f"  带宽需求: {traffic.bandwidth} Mbps")
        print(f"  路径分配比例: {traffic.optresult}")
        print(f"  处理状态: {'已处理' if traffic.managed else '未处理'}")
        print(f"  带宽分配: {sum(traffic.optresult)} Mbps")

    # try:
    #     # 使用完整的GSSC_DQN_Train流程
    #     trained_tra = GSSC_DQN_Train(
    #         network=network,
    #         net=None,  # SimNetwork未使用
    #         tra=tra,
    #         TOTALUSER_CNT=len(tra),
    #         filetest=filetest,
    #         OPTPRINT_EN=1
    #     )
    #     print("训练完成")
    #
    #     # 直接使用eval_gssc_dqn进行评估
    #     print("\n开始评估GSSC_DQN模型...")
    #     evaluated_tra = eval_gssc_dqn(
    #         tra_list=tra,
    #         network=network,
    #         remaining_bandwidth=band_remain,
    #         model_path='D:\Paper_Result\GSSC_DQN_net.pth'
    #     )
    #
    #     # 打印评估结果
    #     print("\n评估结果：")
    #     for i, traffic in enumerate(evaluated_tra):
    #         print(f"业务 {i} (源: {traffic.srcID}, 目的: {traffic.destID}, 权重: {traffic.weight}):")
    #         print(f"  带宽需求: {traffic.bandwidth} Mbps")
    #         print(f"  路径分配比例: {traffic.optresult}")
    #         print(f"  处理状态: {'已处理' if traffic.managed else '未处理'}")
    #         print(f"  带宽分配: {sum(traffic.optresult)} Mbps")
    #
    # except Exception as e:
    #     print(f"执行过程中发生错误: {e}")
