"""
Information:
 @author   : plliu
 @contact  : plliu@tju.edu.cn
 @version  : 0.1
 @intro    : Create traffic group class for traffic deliver from main.py to algorithm functions
 @file     : TrafficGroupClass.py
 @time     : 2021/10/27
 @loac     : BJ THU
"""
import random
from math import floor, ceil
from TrafficClass import Deadline_traffic_Class, band_e2e_traffic_Class, Delay_traffic_Class

class TrafficGroupClass:
    # 全网节点数量
    vec_cnt = 0
    # 仿真的最大时片号
    tlmax = 0
    # 源ID列表
    srcID = []
    # 宿ID列表
    destID = []
    # 起始时片列表
    sslot = []
    # 结束时片列表
    eslot = []
    # 权重
    weight = []
    # the number of flows in a group
    tra_cnt = 0
    # 业务被允许考虑的多径数量（不一定要走多径，可以挑1路走）
    pcnt = 1
    # 业务类型实例的list
    tra = []
    # 随机种子
    seed = 0
    # 本group每个tra带来的的有效收益（具体业务对目标函数的贡献）
    group_profit = []
    # 本group的tra接纳情况
    group_accept = []
    # 全网链路带宽（或平均带宽）Unit Mbps
    #edge_cap = 10000
    # 全网（最长）点到点距离 Unit km
    #edge_len = 10000

    # 仿真后给本group分配的业务总收益 Unit yuan
    #total_profit = 0

    def __init__(self, vec_cnt=0, tra_cnt=0, pcnt=1, tlmax=0, seed=0):  # 每个实例对象创建时，该方法内的代码无须调用就会自动运行srcID=0, destID=0, sslot=0, eslot=0,  weight=0,
        self.vec_cnt = vec_cnt  # 节点数
        self.tra_cnt = tra_cnt  # 业务数
        self.pcnt = pcnt  # 最大路径数
        self.tlmax = tlmax  # 最大时片数
        self.seed = seed  # 业务生成随机数种子
        self.group_accept = [0 for i in range(tra_cnt)]  # 初始化所有业务接纳情况为0，即非接纳
        self.group_profit = [0 for i in range(tra_cnt)]  # 初始化本group总收益为0
        #self.total_profit = 0

    def InitBaseInf(self):  # Init Base Information, 用于白手起家直接生成traffic group时使用！
        # 开始计算srcID与destID序列
        self.srcID = [floor(random.uniform(0,0.999) * self.vec_cnt) for i in range(self.tra_cnt)]  # 收发节点的机会均匀分布
        self.destID = []
        for i in range(self.tra_cnt):
            destIDtemp = floor(random.uniform(0, 0.999) * self.vec_cnt)
            while destIDtemp == self.srcID[i]:  # 只要源点等于宿点，就一直重新计算，直至不重复为止
                destIDtemp = floor(random.uniform(0, 0.999) * self.vec_cnt)
            self.destID.append(destIDtemp)

        # 开始计算其实与终止的时片序号
        self.sslot = []
        self.eslot = []
        for i in range(self.tra_cnt):
            slottemp1 = floor(random.uniform(0, 0.999) * self.tlmax)
            slottemp2 = floor(random.uniform(0, 0.999) * self.tlmax)
            while slottemp1 == slottemp2:
                slottemp2 = floor(random.uniform(0, 0.999) * self.tlmax)
            self.sslot.append(min(slottemp1, slottemp2))
            self.eslot.append(max(slottemp1, slottemp2))

        # 开始指派weight
        self.weight = []
        for i in range(self.tra_cnt):
            self.weight.append(random.uniform(5, 10))  # 直接指派权重

class DSTrafficGroupClass(TrafficGroupClass):
    bandwidth = []  # 单位：Mbps
    debound = []
    ji_bound = []

    def InitBaseInf(self,
                    network=0,
                    DST_DELAY_RELAX=1,
                    DST_JITTER_RELAX = 1,
                    DST_JITTER_ABS = 0.50,
                    filetest=0   # 打印文件的句柄
                    ):  # Init Base Information, 提前计算每个业务的带宽需求、时延需求、抖动需求，本质上是对INIT的补充！
        super(DSTrafficGroupClass, self).InitBaseInf()
        # 覆盖super中的权重weight赋值，dst权重应该更大！
        #self.weight = []
        #for i in range(self.tra_cnt):
        #    self.weight.append(random.uniform(50, 100))  # 直接指派dst权重

        self.bandwidth = []
        self.debound = []
        self.ji_bound = []

        # 开始计算业务的带宽需求（整数）序列
        self.bandwidth = [ceil(random.uniform(0.001, 0.999) * network.edge_cap) for i in range(self.tra_cnt)]  # 带宽需求平均为链路速率的50%

        # 明确抖动设置是否正确
        if DST_JITTER_RELAX < 0 and DST_JITTER_ABS < 0:
            filetest.write('\n Error in DST jitter settings(DSTrafficGroupClass)')
            print('\n Error in DST jitter settings(DSTrafficGroupClass)')

        # 开始计算业务端到端时延需求序列，需要根据源宿节点的最短跳数、最小端到端传播距离来计算传播时延的上限！
        for i in range(len(self.srcID)):  # 对于每个业务，独立核算！
            distanct = network.mp_dist[0][self.srcID[i]][self.destID[i]]  # 只看最短路径!，即路径0的端到端距离
            if distanct == 0:
                filetest.write('\n Error in DSTrafficGroupClass intbaseinf(DSTrafficGroupClass)')
                print('Error in DSTrafficGroupClass intbaseinf(DSTrafficGroupClass)')

            propdelay = distanct / network.lightspeed  # 计算最短路径的传播时延
            self.debound.append(DST_DELAY_RELAX * propdelay)  # 将每个业务的最短路径时延算进去

            # 开始计算每个业务的时延抖动 Unit second
            ji_bound_temp = float('inf')
            if DST_JITTER_RELAX >= 0:
                ji_bound_temp = propdelay * DST_JITTER_RELAX
            elif DST_JITTER_ABS >= 0:
                ji_bound_temp = DST_JITTER_ABS
            self.ji_bound.append(ji_bound_temp)  # 时延抖动相对值赋值方式(取值待调整)

    def creat_traffic(self, network=0):  # 基于traffic group内的信息，例化并建立tra list
        self.tra = [Delay_traffic_Class(network.tlmax, network.vec_cnt, self.srcID[i], self.destID[i], self.sslot[i], self.eslot[i],
                                        self.weight[i], self.pcnt, self.bandwidth[i], self.debound[i], self.ji_bound[i], 0, 0.012, 0.060)
                    for i in range(self.tra_cnt)]

        # calculate e2e delay for every traffic
        for i in range(self.tra_cnt):  # 计算ds业务的多路径的端到端时延,保存此数值至tra[i].spe2e_delay
            mp_dist_list = [x[self.tra[i].srcID][self.tra[i].destID] for x in network.mp_dist]  # 取出多路径的传播距离，list, 注意对于不存在的路径，其距离为0
            mp_hops_list = [x[self.tra[i].srcID][self.tra[i].destID] for x in network.mp_hops]  # 取出多路径的跳数，list，注意对于不存在的路径，其跳数为0
            self.tra[i].cal_spe2e_delay(mp_dist_list, mp_hops_list, network.lightspeed)  # 传入多径的距离与跳数信息，算每条链路的端到端时延并保存在traffic类中！
            # 注意，对于不存在的路径，其计算出来的e2e delay为inf无穷大

        testpoint = 1
    @staticmethod
    def creat_group_from_tra(TraGroup, tra, trainf, net):  # 根据traffic列表"tra"，补齐tra的spe2e_delay 以及traffic group其他信息，注意并不改变tra本身的信息
        tracnt = len(tra)  # 先得到传入业务列表的元素数量

        # 全网节点数量
        TraGroup.vec_cnt = net.VECCNT
        # 仿真的最大时片号
        TraGroup.tlmax = net.TLMAX
        # 源ID列表
        TraGroup.srcID = [tra[i].srcID for i in range(tracnt)]
        # 宿ID列表
        TraGroup.destID = [tra[i].destID for i in range(tracnt)]
        # 起始时片列表
        TraGroup.sslot = [tra[i].sslot for i in range(tracnt)]
        # 结束时片列表
        TraGroup.eslot = [tra[i].eslot for i in range(tracnt)]
        # 权重
        TraGroup.weight = [tra[i].weight for i in range(tracnt)]
        # the number of flows in a group
        TraGroup.tra_cnt = tracnt
        # 业务被允许考虑的多径数量
        TraGroup.pcnt = trainf.DST_PCNT
        # 业务类型实例的list
        TraGroup.tra = tra  # 首先赋值traffic列表
        # 随机种子
        TraGroup.seed = net.RANDOM_SEED
        # 本group每个tra带来的的有效收益（具体业务对目标函数的贡献）
        TraGroup.group_profit = [0 for i in range(tracnt)]  # 初始化所有业务接纳情况为0，即非接纳
        # 本group的tra接纳情况
        TraGroup.group_accept = [0 for i in range(tracnt)]  # 初始化本group总收益为0
        # 本group的带宽需求情况
        TraGroup.bandwidth = [tra[i].bandwidth for i in range(tracnt)]
        # 本group的端到端传播时延需求情况
        TraGroup.debound = [tra[i].debound for i in range(tracnt)]
        # 本group的端到端时延抖动需求情况
        TraGroup.ji_bound = [tra[i].ji_bound for i in range(tracnt)]

        # calculate e2e delay for every "tra" traffic
        for i in range(tracnt):  # 计算dst业务的多路径的端到端时延,保存此数值至TraGroup.tra[i].spe2e_delay
            mp_dist_list = [x[TraGroup.tra[i].srcID][TraGroup.tra[i].destID] for x in net.network.mp_dist]  # 取出多路径的传播距离，list
            mp_hops_list = [x[TraGroup.tra[i].srcID][TraGroup.tra[i].destID] for x in net.network.mp_hops]  # 取出多路径的跳数，list

            # 传入多径的距离与跳数信息，算走每条单路径下的端到端时延(含排队、传播等)并保存在traffic类中！
            TraGroup.tra[i].cal_spe2e_delay(mp_dist_list, mp_hops_list, net.LIGHTSPEED)


class BTrafficGroupClass(TrafficGroupClass):
    bandwidth = []
    debound = []
    prop_contraint_en = 0  # 约束bandwidth sensitive业务传播时延的使能，1为使能

    def __init__(self, vec_cnt=0, tra_cnt=0, pcnt=1, tlmax=0, seed=0, prop_contraint_en=0):  # 每个实例对象创建时，该方法内的代码无须调用就会自动运行srcID=0, destID=0, sslot=0, eslot=0,  weight=0,
        self.prop_contraint_en = prop_contraint_en  # 节点数
        super(BTrafficGroupClass, self).__init__(vec_cnt=vec_cnt, tra_cnt=tra_cnt, pcnt=pcnt, tlmax=tlmax, seed=seed)

    def InitBaseInf(self,
                    network=0,
                    BT_DELAY_RELAX=1):  # Init Base Information 直接指定每个业务的带宽需求与时延需求，本质上是对INIT的补充！
        super(BTrafficGroupClass, self).InitBaseInf()
        self.bandwidth = []
        self.debound = []

        # 开始计算业务的带宽需求(整数)序列
        self.bandwidth = [ceil(random.uniform(0.001, 0.999) * network.edge_cap) for i in range(self.tra_cnt)]  # 带宽需求平均为链路速率的50%

        # 开始计算业务端到端时延需求序列，需要根据源宿节点的最短跳数、最小端到端传播距离来计算传播时延的上限！
        for i in range(len(self.srcID)):
            distanct = network.mp_dist[0][self.srcID[i]][self.destID[i]]  # 只看最短路径，即路径0的端到端距离
            if distanct == 0:
                print('Error in DSTrafficGroupClass  intbaseinf')
            propdelay = distanct / network.lightspeed  # 计算传播时延
            self.debound.append(BT_DELAY_RELAX * propdelay)

    def creat_traffic(self, network=0):  # 基于traffic group内的信息，例化并建立tra list
        self.tra = [band_e2e_traffic_Class(network.tlmax, network.vec_cnt, self.srcID[i], self.destID[i], self.sslot[i], self.eslot[i],
                                        self.weight[i], self.pcnt, self.bandwidth[i], self.debound[i])
                    for i in range(self.tra_cnt)]

    @staticmethod
    def creat_group_from_tra(TraGroup, tra, trainf, net):  # 根据traffic列表"tra"，补齐traffic group其他信息，注意并不改变tra本身的信息
        tracnt = len(tra)  # 先得到传入业务列表的元素数量

        # 全网节点数量
        TraGroup.vec_cnt = net.VECCNT
        # 仿真的最大时片号
        TraGroup.tlmax = net.TLMAX
        # 源ID列表
        TraGroup.srcID = [tra[i].srcID for i in range(tracnt)]
        # 宿ID列表
        TraGroup.destID = [tra[i].destID for i in range(tracnt)]
        # 起始时片列表
        TraGroup.sslot = [tra[i].sslot for i in range(tracnt)]
        # 结束时片列表
        TraGroup.eslot = [tra[i].eslot for i in range(tracnt)]
        # 权重
        TraGroup.weight = [tra[i].weight for i in range(tracnt)]
        # the number of flows in a group
        TraGroup.tra_cnt = tracnt
        # 业务被允许考虑的多径数量
        TraGroup.pcnt = trainf.BT_PCNT
        # 业务类型实例的list
        TraGroup.tra = tra  # 首先赋值traffic列表
        # 随机种子
        TraGroup.seed = net.RANDOM_SEED
        # 本group每个tra带来的的有效收益（具体业务对目标函数的贡献）
        TraGroup.group_profit = [0 for i in range(tracnt)]  # 初始化所有业务接纳情况为0，即非接纳
        # 本group的tra接纳情况
        TraGroup.group_accept = [0 for i in range(tracnt)]  # 初始化本group总收益为0
        # 本group的带宽需求情况
        TraGroup.bandwidth = [tra[i].bandwidth for i in range(tracnt)]
        # 本group的端到端传播时延需求情况
        TraGroup.debound = [tra[i].debound for i in range(tracnt)]
        # 本group的BT业务是否要求端到端传播时延约束？1为使能
        TraGroup.prop_contraint_en = trainf.BT_DELAY_CONSTRAINT

class DLTrafficGroupClass(TrafficGroupClass):
    totaldata = []

    def InitBaseInf(self, network=0, avedata_volumn=3):  # Init Base Information 指定每个业务的总数据量需求
        # avedata_volumn不能太大，超过节点的一般联通度数不行！因为如果超过节点能够接受的度数，则根本无法传出，更别提网络中继了！
        super(DLTrafficGroupClass, self).InitBaseInf()
        self.totaldata = []

        # 开始计算业务的总数据量需求序列
        for i in range(len(self.srcID)):
            # 尝试直接指定totaldata(整数)，为链路带宽的若干倍值
            self.totaldata.append(ceil((1+self.eslot[i]-self.sslot[i]) * random.uniform(0.001, 0.999) * network.edge_cap))

    def creat_traffic(self, network=0):  # 基于traffic group内的信息，例化并建立tra list
        self.tra = [Deadline_traffic_Class(network.tlmax, network.vec_cnt, self.srcID[i], self.destID[i], self.sslot[i], self.eslot[i],
                                        self.weight[i], self.pcnt, self.totaldata[i])
                    for i in range(self.tra_cnt)]

    @staticmethod
    def creat_group_from_tra(TraGroup, tra, trainf, net):  # 根据traffic列表"tra"，补齐traffic group其他信息，注意并不改变tra本身的信息
        tracnt = len(tra)  # 先得到传入业务列表的元素数量

        # 全网节点数量
        TraGroup.vec_cnt = net.VECCNT
        # 仿真的最大时片号
        TraGroup.tlmax = net.TLMAX
        # 源ID列表
        TraGroup.srcID = [tra[i].srcID for i in range(tracnt)]
        # 宿ID列表
        TraGroup.destID = [tra[i].destID for i in range(tracnt)]
        # 起始时片列表
        TraGroup.sslot = [tra[i].sslot for i in range(tracnt)]
        # 结束时片列表
        TraGroup.eslot = [tra[i].eslot for i in range(tracnt)]
        # 权重
        TraGroup.weight = [tra[i].weight for i in range(tracnt)]
        # the number of flows in a group
        TraGroup.tra_cnt = tracnt
        # 业务被允许考虑的多径数量
        TraGroup.pcnt = trainf.DLT_PCNT
        # 业务类型实例的list
        TraGroup.tra = tra  # 首先赋值traffic列表
        # 随机种子
        TraGroup.seed = net.RANDOM_SEED
        # 本group每个tra带来的的有效收益（具体业务对目标函数的贡献）
        TraGroup.group_profit = [0 for i in range(tracnt)]  # 初始化所有业务接纳情况为0，即非接纳
        # 本group的tra接纳情况
        TraGroup.group_accept = [0 for i in range(tracnt)]  # 初始化本group总收益为0
        # 每个业务的总数据量列表
        TraGroup.totaldata = [tra[i].totaldata for i in range(tracnt)]


if __name__ == '__main__':
    aaa = TrafficGroupClass(9,3,5,10,0)
    aaa.InitBaseInf()

    bbb = 1

