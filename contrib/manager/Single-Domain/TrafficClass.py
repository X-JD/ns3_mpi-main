"""
Information:
 @author   : plliu
 @contact  : plliu@tju.edu.cn
 @version  : 0.1
 @intro    : Create traffic base class and 2subclass: bandwidth @ e2e deadline sensitive, deadline sensitive traffic
             the Class only consider single traffic flow
 @file     : TrafficClass.py
 @time     : 2021/10/18
 @loac     : BJ THU

 Information:
 @author   : plliu
 @contact  : plliu@tju.edu.cn
 @version  : 0.2
 @intro    : Add a simple traffic class for dynamic traffic requirements delivery
 @file     : TrafficClass.py
 @time     : 2021/12/24
 @loac     : BJ THU
"""
_ = float('inf')


class OneSlotTra:  # for dynamic traffic requirements delivery
    def __init__(self, srcID=-1, destID=-1, sslot=0, eslot=0, weight=1, pcnt=1, bandwidth=1, ji_bound=float('inf'),
                 debound=float('inf'), userID=0, type='None',managed=0,path_Let=[],position=[0,0,0,0,0,0],position_dest=[0,0,0,0,0,0]):  # 每个实例对象创建时，该方法内的代码无须调用就会自动运行(改动，添加了managed)
        self.srcID = srcID
        self.destID = destID
        self.sslot = sslot  # 起始时片，本质上就是开始真正传输的时片
        self.eslot = eslot
        self.weight = weight
        self.pcnt = pcnt  # 允许并发传输的多径数量
        self.bandwidth = bandwidth  # int
        self.resdiualbandreq = 0  # 用于高速控制器，除了这次申请的带宽，还有多少带宽需要申请（业务缺口）
        self.ji_bound = ji_bound
        self.debound = debound
        self.optresult = [0 for p in range(self.pcnt)]  # 实际使用时，行为路径，列为时片，元素为0-1或者路径上的带宽
        self.userID = userID  # 指此业务属于哪个用户
        self.traID = float('inf')  # 这个业务本来属于的ID号，有需要时记录
        self.type = type  # 业务类型
        self.managed = managed #业务是否在上个时隙被服务 改动
        self.path_Let=path_Let #改动，添加了用于log-competitive方法的路径参数
        self.position=position
        self.position_dest=position_dest
        self.Sat_list=[[srcID],[destID]]
        
class OneSlotTraCluster:  # for 2 step online routing - centralized part
    def __init__(self, srcID=-1, destID=-1, sslot=0, WEIGHT_VECTOR=[], pcnt=1, bandwidthmax=1, ji_bound=float('inf'),
                 debound=float('inf'), userID=0, type='None', BANDACCU_VECTOR=[], UTILITYACCU_VECTOR=[], settled=0):  # 每个实例对象创建时，该方法内的代码无须调用就会自动运行
        self.srcID = srcID
        self.destID = destID
        self.sslot = sslot  # 起始时片，本质上就是开始真正传输的时片
        self.WEIGHT_VECTOR = WEIGHT_VECTOR  # 该业务簇的业务权重向量
        self.pcnt = pcnt  # 允许并发传输的多径数量
        self.BANDACCU_VECTOR = BANDACCU_VECTOR  # 该业务簇的带宽累加向量
        self.UTILITYACCU_VECTOR = UTILITYACCU_VECTOR  # 效益累加向量，其元素含义为累加的权重乘以带宽得到的总效益！
        self.bandwidthmax = bandwidthmax  # 该业务簇要求的带宽上限！ int
        self.ji_bound = ji_bound
        self.debound = debound
        self.settled = settled  # 已完成带宽分配(已处理)，则设为1，未完成带宽分配则设为0
        self.optresult = [0 for p in range(self.pcnt)]  # 实际使用时，行为路径，列为时片，元素为0-1或者路径上的带宽
        # self.userID = userID  # 指此业务属于哪个用户-不需要此功能，因为可能来自于不同的user
        self.traclusterID = float('inf')  # 这个业务CLUSTER ID号，有需要时记录
        self.type = type  # 业务类型(未来可能1个cluster中有不同的业务类型)
        self.settled = 0  # 业务是否已经处理完毕？(有效业务，带宽未满足，则认为未处理完毕，无效业务或者0带宽需求业务，可以处理完毕)
        self.tr_en_list = []  # 保存不同效能(UTILITYACCU_VECTOR)下,哪些业务被使能，哪些被除能。



class TrafficClass:  # long term traffic parameters
    # the number of nodes
    vec_cnt = 0
    srcID = -1
    destID = -1
    sslot = 0
    eslot = 0
    # shortest_path = []
    weight = 0  # yuan per Gbit
    # 本次仿真中，有效的时片数量
    tlmax = 0
    # 时片有效性序列，effi[i] = 1有效，即业务在时片i内存在，0无效，即业务在此时片内要不已结束要不未开始
    effi = []
    # 此类型业务被允许考虑的单业务多径数量
    pcnt = 1
    # 优化结果，此业务是否被接纳，1为接纳，0为拒接
    accept = 0
    # 统计每条路径每个时片下跑多少带宽or是否被分配
    optresult = []
    managed=0 #改动：添加了managed标签
    path_Let=[] #改动，添加了用于log-competitive方法的路径参数
    def __init__(self, tlmax=0, vec_cnt=0, srcID=-1, destID=-1, sslot=0, eslot=0,
                 weight=0, pcnt=1):  # 每个实例对象创建时，该方法内的代码无须调用就会自动运行
        self.traID = float('inf')  # 给每个traffic设置1个全网唯一的ID号，整型。有使用需求时添加
        self.vec_cnt = vec_cnt
        self.srcID = srcID
        self.destID = destID
        self.sslot = sslot
        self.eslot = eslot
        self.weight = weight
        self.tlmax = tlmax
        self.pcnt = pcnt
        self.accept = 0
        self.optresult = [[0 for t in range(self.sslot, self.eslot)] for p in
                          range(self.pcnt)]  # 实际使用时，行为路径，列为时片，元素为0-1或者路径上的带宽
        # optresult[p][t]是取值手段
        if self.sslot < self.eslot:
            self.effi_cal()
        else:
            print('Error in traffic sslot or eslot')

    def display(self):
        print(self.vec_cnt, self.srcID, self.destID, self.sslot, self.eslot)

    def effi_cal(self):
        self.effi = [0] * self.tlmax
        for i in range(self.tlmax):
            if self.sslot <= i < self.eslot:
                self.effi[i] = 1
            else:
                self.effi[i] = 0


class Deadline_traffic_Class(TrafficClass):
    # the number of nodes
    totaldata = 0

    def __init__(self, tlmax=0, vec_cnt=0, srcID=-1, destID=-1, sslot=0, eslot=0, weight=0, pcnt=1,
                 totaldata=0,position=[0,0,0,0,0,0],position_dest=[0,0,0,0,0,0],Sat_list=[[0],[0]]):  # 每个实例对象创建时，该方法内的代码无须调用就会自动运行 
        super(Deadline_traffic_Class, self).__init__(tlmax=tlmax, vec_cnt=vec_cnt, srcID=srcID, destID=destID,
                                                     sslot=sslot, eslot=eslot, weight=weight, pcnt=pcnt)
        self.totaldata = totaldata
        self.position=position
        self.position_dest=position_dest
        self.Sat_list = Sat_list
    # def display(self):
    #    print(self.vec_cnt,self.srcID,self.destID,self.sslot,self.eslot,self.shortest_path)


class bandwidth_traffic_Class(TrafficClass):
    # the number of nodes
    bandwidth = 0

    def __init__(self, tlmax=0, vec_cnt=0, srcID=-1, destID=-1, sslot=0, eslot=0, weight=0, pcnt=1,
                 bandwidth=0):  # 每个实例对象创建时，该方法内的代码无须调用就会自动运行
        super(bandwidth_traffic_Class, self).__init__(tlmax=tlmax, vec_cnt=vec_cnt, srcID=srcID, destID=destID,
                                                      sslot=sslot, eslot=eslot, weight=weight, pcnt=pcnt)
        self.bandwidth = bandwidth


class band_e2e_traffic_Class(bandwidth_traffic_Class):
    # the number of nodes
    debound = float('inf')  # 设置端到端时延约束为无穷大！

    def __init__(self, tlmax=0, vec_cnt=0, srcID=-1, destID=-1, sslot=0, eslot=0, weight=0, pcnt=1, bandwidth=0,
                 debound=float('inf'),position=[0,0,0,0,0,0],position_dest=[0,0,0,0,0,0],Sat_list=[[0],[0]]):  # 每个实例对象创建时，该方法内的代码无须调用就会自动运行
        super(band_e2e_traffic_Class, self).__init__(tlmax=tlmax, vec_cnt=vec_cnt, srcID=srcID, destID=destID,
                                                     sslot=sslot, eslot=eslot, weight=weight, pcnt=pcnt,
                                                     bandwidth=bandwidth)
        self.debound = debound
        self.position=position
        self.position_dest=position_dest
        self.Sat_list = Sat_list

class Delay_traffic_Class(band_e2e_traffic_Class):
    # end to end delay of a single path deployed, including propagation delay and queueing delay
    spe2e_delay = []
    # end to end delay of multi path deployed, including propagation delay and queueing delay
    mpe2e_delay = []
    # end to end delay when deploy multi path, do not consider time slot
    mpe2e_delay_static = []
    # jitter bound
    ji_bound = _
    plen = 0.012  # max packet length = 1.5kByte = 12000bit， Unit Mbit
    lb_len = plen * 5  # Leaky bucket buffer size = 5 * MAX packet len

    def __init__(self, tlmax=0, vec_cnt=0, srcID=-1, destID=-1, sslot=0, eslot=0, weight=0, pcnt=1, bandwidth=0,
                 debound=_, ji_bound=_, spe2e_delay=0, plen=0.012, lb_len=0.060,position=[0,0,0,0,0,0],position_dest=[0,0,0,0,0,0],Sat_list=[[0],[0]]):  # 每个实例对象创建时，该方法内的代码无须调用就会自动运行
        super(Delay_traffic_Class, self).__init__(tlmax=tlmax, vec_cnt=vec_cnt, srcID=srcID, destID=destID,
                                                  sslot=sslot, eslot=eslot, weight=weight, pcnt=pcnt,
                                                  bandwidth=bandwidth,
                                                  debound=debound)
        self.ji_bound = ji_bound
        self.spe2e_delay = spe2e_delay
        self.plen = plen
        self.lb_len = lb_len
        self.position=position
        self.position_dest=position_dest
        self.Sat_list = Sat_list

    def cal_spe2e_delay(self, distlist, hopcntlist, lightspeed):  # 计算单路径传输的端到端时延(只走其中1条路径，包含排队与传播时延)
        self.spe2e_delay = [0 for p in range(self.pcnt)]  # 初始化
        if distlist == [] or hopcntlist == [] or len(distlist) != len(hopcntlist):
            print('error in cal_spe2e_delay, illegal input')
            return 0
        for p in range(
                min(len(distlist), self.pcnt)):  # self.pcnt可能会比distlist长，即有可能topo类算不出来那么多多径,也可能更短，即toppo算出了更多的路径数
            # distlist[p] Unit km, lightspeed Unit km/s, plen Unit Mbit, lb_len Unit Mbit, bandwidth Unit Mbit/s
            aaa = distlist[p] / lightspeed
            bbb = ((2 * hopcntlist[p] - 1) * self.plen + self.lb_len) / self.bandwidth
            if distlist[p] > 0:  # 如果这个路径的传播距离大于0，则路径有效
                self.spe2e_delay[p] = distlist[p] / lightspeed + (
                        (2 * hopcntlist[p] - 1) * self.plen + self.lb_len) / self.bandwidth  # 端到端时延的计算要考虑排队时延，因此与链路带宽有关
            else:  # 如果路径传播距离小于等于0，认为路径不存在，则对应传播时延应为无穷大
                self.spe2e_delay[p] = float('inf')

    def cal_mpe2e_delay(self, distlist, hopcntlist, lightspeed):  # 由bt_shearto_dst调用，计算多径中每一条路径的端到端时延（当DST允许多径并行同时传输时才使用，目前只有MPSP使用此方法）
        self.mpe2e_delay = [[float('inf') for t in range(self.tlmax)] for p in range(self.pcnt)]  # 初始化,看每个时片下每个路径传输速率决定端到端时延
        self.mpe2e_delay_static = [float('inf') for p in range(self.pcnt)]  # 初始化,看每个路径端到端时延，从最终的宏观角度考虑
        if distlist == [] or hopcntlist == [] or len(distlist) != len(hopcntlist):  # 如果为真，说明network的网络模型有问题！
            print('error in cal_mpe2e_delay, illegal input')
            return 0
        for p in range(min(len(distlist), self.pcnt)):  # self.pcnt可能会比distlist长，即有可能topo类算不出来那么多多径,也可能更短，即toppo算出了更多的路径数
            for t in range(self.tlmax):  # 对于每个时片，抓传输速率，只看有传输的路径上的排队时延
                # distlist[p] Unit km, lightspeed Unit km/s, plen Unit Mbit, lb_len Unit Mbit, optresult Unit Mbit/s
                if (self.sslot <= t < self.eslot) and self.optresult[p][t - self.sslot] > 0:  # 如果实际走了这条路径，则对应optresult(带宽分配)大于0
                    self.mpe2e_delay[p][t] = distlist[p] / lightspeed + ((2 * hopcntlist[p] - 1) * self.plen + self.lb_len) / self.optresult[p][t - self.sslot]  # 路径p在时片t的的端到端时延
                    self.mpe2e_delay_static[p] = distlist[p] / lightspeed + ((2 * hopcntlist[p] - 1) * self.plen + self.lb_len) / self.optresult[p][t - self.sslot]  # 统计路径p的端到端时延，只要在服务时间内路径p被实际用过，则这个时延为非inf
                else:  # 如果实际这条路径optresult(带宽分配)小于等于0，则认为端到端时延无穷大
                    self.mpe2e_delay[p][t] = float('inf')  # 定义-1是因为路径时延不存在，因为根本就没走这条路径！

if __name__ == '__main__':
    a = TrafficClass()
    b = Deadline_traffic_Class(100, 5, 0, 4, 5, 16, 7, 8)
    #   b.eslot = 5
    c = bandwidth_traffic_Class(100, 5, 0, 4, 5, 16, 7, 8)
    d = band_e2e_traffic_Class(100, 5, 0, 4, 5, 16, 7, 8, 3)
    print(d.effi)

    #    a = [i * t for t in range(d.sslot, d.eslot) for i in range(3)]

    e = 1
