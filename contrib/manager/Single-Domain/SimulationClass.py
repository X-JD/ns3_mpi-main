"""
Information:
 @author   : plliu
 @contact  : plliu@tju.edu.cn
 @version  : 0.1
 @intro    : global parameters for simulation
 @file     : GlobalParameter.py
 @time     : 2021/11/15
 @loac     : BJ THU

Information:
 @author   : plliu
 @contact  : plliu@tju.edu.cn
 @version  : 0.2
 @intro    : introduce simulation class
 @file     : SimulationClass.py
 @time     : 2021/11/15
 @loac     : BJ THU
"""
from TopoClass import TopoClass
from Topo_Generator_Class import ManhattanTopoClass
from TrafficGroupClass import DSTrafficGroupClass, BTrafficGroupClass, DLTrafficGroupClass
import pickle

class SimAlgorithm:  # Record algorithm's parameters
    def __init__(self, ALTYPE):
        self.ALTYPE = ALTYPE

   # ALGORITHM = {'MPSP': 0, 'TDMPSP': 0, 'WATERFILL': 0, 'DWOBA_ONESTEP': 1, 'DWOBA_TWOSTEP': 0, 'DNONE': 0}

    @staticmethod
    def WATERFILLSET(ALO, ITERCNT, PRESENT_EN, QoSjitter_EN, QoSdelay_EN):
        ALO.ITERCNT = ITERCNT  # 每次执行注水法最大迭代次数
        ALO.PRESENT_EN = PRESENT_EN  # 是否详细打业务生成的过程？1为使能
        ALO.QoSjitter_EN = QoSjitter_EN
        ALO.QoSdelay_EN = QoSdelay_EN
        if ALO.ALTYPE != 'WATERFILL':
            print('ERROR IN SimAlgorithm SETTING')
            
    @staticmethod#改动
    def LOG_COMPSET(ALO, PRESENT_EN, QoSjitter_EN, QoSdelay_EN):
        ALO.PRESENT_EN = PRESENT_EN  # 是否详细打业务生成的过程？1为使能
        ALO.QoSjitter_EN = QoSjitter_EN
        ALO.QoSdelay_EN = QoSdelay_EN
        if ALO.ALTYPE != 'LOG_COMP':
            print('ERROR IN SimAlgorithm SETTING')
    
    @staticmethod#改动
    def TEMPUSSET(ALO, PRESENT_EN, QoSjitter_EN, QoSdelay_EN):
        ALO.PRESENT_EN = PRESENT_EN  # 是否详细打业务生成的过程？1为使能
        ALO.QoSjitter_EN = QoSjitter_EN
        ALO.QoSdelay_EN = QoSdelay_EN
        if ALO.ALTYPE != 'TEMPUS':
            print('ERROR IN SimAlgorithm SETTING')
    
    @staticmethod#改动
    def QSMRSET(ALO, PRESENT_EN, QoSjitter_EN, QoSdelay_EN):
        ALO.PRESENT_EN = PRESENT_EN  # 是否详细打业务生成的过程？1为使能
        ALO.QoSjitter_EN = QoSjitter_EN
        ALO.QoSdelay_EN = QoSdelay_EN
        if ALO.ALTYPE != 'QSMR':
            print('ERROR IN SimAlgorithm SETTING')
    
    @staticmethod#改动
    def My_MethodSET(ALO, PRESENT_EN, QoSjitter_EN, QoSdelay_EN):
        ALO.PRESENT_EN = PRESENT_EN  # 是否详细打业务生成的过程？1为使能
        ALO.QoSjitter_EN = QoSjitter_EN
        ALO.QoSdelay_EN = QoSdelay_EN
        if ALO.ALTYPE != 'My_Method':
            print('ERROR IN SimAlgorithm SETTING')
    
    @staticmethod#改动
    def My_Method_BN_OnlySET(ALO, PRESENT_EN, QoSjitter_EN, QoSdelay_EN):
        ALO.PRESENT_EN = PRESENT_EN  # 是否详细打业务生成的过程？1为使能
        ALO.QoSjitter_EN = QoSjitter_EN
        ALO.QoSdelay_EN = QoSdelay_EN
        if ALO.ALTYPE != 'My_Method_BN_Only':
            print('ERROR IN SimAlgorithm SETTING')
    
    @staticmethod#改动
    def My_Method_BNSET(ALO, PRESENT_EN, QoSjitter_EN, QoSdelay_EN):
        ALO.PRESENT_EN = PRESENT_EN  # 是否详细打业务生成的过程？1为使能
        ALO.QoSjitter_EN = QoSjitter_EN
        ALO.QoSdelay_EN = QoSdelay_EN
        if ALO.ALTYPE != 'My_Method_BN':
            print('ERROR IN SimAlgorithm SETTING')

    @staticmethod  # 改动
    def DQN_Method_TrainSET(ALO, PRESENT_EN, QoSjitter_EN, QoSdelay_EN):
        ALO.PRESENT_EN = PRESENT_EN  # 是否详细打业务生成的过程？1为使能
        ALO.QoSjitter_EN = QoSjitter_EN
        ALO.QoSdelay_EN = QoSdelay_EN
        if ALO.ALTYPE != 'DQN_Method_Train':
            print('ERROR IN SimAlgorithm SETTING')

    @staticmethod  # 改动
    def GCN_DQN_TrainSET(ALO, PRESENT_EN, QoSjitter_EN, QoSdelay_EN):
        ALO.PRESENT_EN = PRESENT_EN  # 是否详细打业务生成的过程？1为使能
        ALO.QoSjitter_EN = QoSjitter_EN
        ALO.QoSdelay_EN = QoSdelay_EN
        if ALO.ALTYPE != 'GCN_DQN_Train':
            print('ERROR IN SimAlgorithm SETTING')

    @staticmethod  # 改动
    def LBBD_Method_XJDSET(ALO, PRESENT_EN, QoSjitter_EN, QoSdelay_EN):
        ALO.PRESENT_EN = PRESENT_EN  # 是否详细打业务生成的过程？1为使能
        ALO.QoSjitter_EN = QoSjitter_EN
        ALO.QoSdelay_EN = QoSdelay_EN
        if ALO.ALTYPE != 'LBBD_Method_XJD':
            print('ERROR IN SimAlgorithm SETTING')

    @staticmethod  # 改动
    def TEAL_Method_TrainSET(ALO, PRESENT_EN, QoSjitter_EN, QoSdelay_EN):
        ALO.PRESENT_EN = PRESENT_EN  # 是否详细打业务生成的过程？1为使能
        ALO.QoSjitter_EN = QoSjitter_EN
        ALO.QoSdelay_EN = QoSdelay_EN
        if ALO.ALTYPE != 'TEAL_Method_Train':
            print('ERROR IN SimAlgorithm SETTING')

    @staticmethod  # 改动
    def GSSC_MethodSET(ALO, PRESENT_EN, QoSjitter_EN, QoSdelay_EN):
        ALO.PRESENT_EN = PRESENT_EN  # 是否详细打业务生成的过程？1为使能
        ALO.QoSjitter_EN = QoSjitter_EN
        ALO.QoSdelay_EN = QoSdelay_EN
        if ALO.ALTYPE != 'GSSC_Method':
            print('ERROR IN SimAlgorithm SETTING')

    @staticmethod
    def DWOBA_ONESTEPSET(ALO, DLT_ITER_EN, OPTINTEGER_EN, PRESENT_EN, AVG_DLTREQ, DYNAMICWEIGHT_EN, QoSjitter_EN, QoSdelay_EN):
        ALO.OPTINTEGER_EN = OPTINTEGER_EN  # 决策变量是int还是float？1为int，0为float，默认为0
        ALO.PRESENT_EN = PRESENT_EN  # 是否详细打业务生成的过程与结果？1为使能
        ALO.DLT_ITER_EN = DLT_ITER_EN  # 是否支持DLT业务回收功能，回收利用剩余业务带
        ALO.AVG_DLTREQ = AVG_DLTREQ  # 是否一次申请DLT的所有业务，还是平均拆分后申请？1为拆分宽
        ALO.DYNAMICWEIGHT_EN = DYNAMICWEIGHT_EN  # 是否使能动态权重
        ALO.QoSjitter_EN = QoSjitter_EN
        ALO.QoSdelay_EN = QoSdelay_EN
        if ALO.ALTYPE != 'DWOBA_ONESTEP':
            print('ERROR IN SimAlgorithm SETTING')

    @staticmethod
    def DWOBA_TWOSTEPSET(ALO, MINSTEPSIZE, Utility_Diff_Thres, PRESENT_EN, RESIDUALBAND_REUSE, AVG_DLTREQ, DYNAMICWEIGHT_EN, QoSjitter_EN, QoSdelay_EN, DP_EN):
        ALO.MINSTEPSIZE = MINSTEPSIZE  # 中心式集中分配的带宽分配的最小粒度，或者说是最小带宽分配单元 Unit Gbps
        ALO.Utility_Diff_Thres = Utility_Diff_Thres  # 终止梯度投影的效能函数增益最小值，是一个阈值，最小可为0
        ALO.PRESENT_EN = PRESENT_EN  # 是否详细打业务生成的过程与结果？1为使能
        ALO.RESIDUALBAND_REUSE = RESIDUALBAND_REUSE  # 是否再回收利用一个时片下来未用完的边角料
        ALO.AVG_DLTREQ = AVG_DLTREQ  # 是否一次申请DLT的所有业务，还是平均拆分后申请
        ALO.DYNAMICWEIGHT_EN = DYNAMICWEIGHT_EN  # 是否使能动态权重？1为使能
        ALO.QoSjitter_EN = QoSjitter_EN
        ALO.QoSdelay_EN = QoSdelay_EN
        ALO.DP_EN = DP_EN
        if ALO.ALTYPE != 'DWOBA_TWOSTEP':
            print('ERROR IN SimAlgorithm SETTING')

    @staticmethod
    def DNONESET(ALO, ACCEPT, SHORTESTPATH, QoSjitter_EN, QoSdelay_EN):
        ALO.ACCEPT = ACCEPT  # 控制器拒绝所有带宽申请需求还是接纳所有需求？如果1则全部接纳，0则全部拒绝
        ALO.SHORTESTPATH = SHORTESTPATH  # 如果接纳需求，所有业务是走最短路径还是所有有效路径均匀敷布？1走最短路径
        ALO.QoSjitter_EN = QoSjitter_EN
        ALO.QoSdelay_EN = QoSdelay_EN
        if ALO.ALTYPE != 'DNONE':
            print('ERROR IN SimAlgorithm SETTING')

    @staticmethod
    def MPSPSET(ALO, OPTINTEGER_EN, PRESENT_EN, QoSjitter_EN, QoSdelay_EN):
        ALO.OPTINTEGER_EN = OPTINTEGER_EN  # 决策变量是int还是float？1为int，0为float，默认为0
        ALO.PRESENT_EN = PRESENT_EN  # 是否详细打业务生成的过程与结果？1为使能
        ALO.QoSjitter_EN = QoSjitter_EN
        ALO.QoSdelay_EN = QoSdelay_EN
        if ALO.ALTYPE != 'MPSP':
            print('ERROR IN SimAlgorithm SETTING')

    @staticmethod
    def TDMPSPSET(ALO, OPTINTEGER_EN, PRESENT_EN, QoSjitter_EN, QoSdelay_EN):
        ALO.OPTINTEGER_EN = OPTINTEGER_EN  # 决策变量是int还是float？1为int，0为float，默认为0
        ALO.PRESENT_EN = PRESENT_EN  # 是否详细打业务生成的过程与结果？1为使能
        ALO.QoSjitter_EN = QoSjitter_EN
        ALO.QoSdelay_EN = QoSdelay_EN
        if ALO.ALTYPE != 'TDMPSP':
            print('ERROR IN SimAlgorithm SETTING')

class SimNetwork:  # Record topo
    def __init__(self, RANDOM_SEED):
        self.RANDOM_SEED = RANDOM_SEED

    @staticmethod
    def newnetwork(net, filename):  # 建立新的网络

        '''-------------------------以下为供load scenario复制的区域-------------------------'''
        '''网络拓扑初始信息'''
        net.VECCNT = 9  # 节点数
        net.MAXPCNT = 6  # 网络拓扑类考虑并缓存的（每条点到点）最大多径数（影响计算复杂度）
        # 统一度量衡，单位有 km km/s Mbps Mbit, 时间单位待定
        net.TLMAX = 10  # (此处设置无用，顶层还会按需修改)最大时片数，start from 0 to tlmax - 1, Unit is min or second
        net.EDGE_CAP = 10000  # 全网链路带宽（最大）Unit Mbps
        net.EDGE_LEN = 10000  # 全网点到点距离（最长） Unit km
        net.LIGHTSPEED = 300000  # Unit km/s
        net.DIST_VIBRATION_EN = 1  # 是否允许节点间距离浮动，1为允许
        net.VIBRATION_RANGE = 0.7  # 如允许，设置浮动范围
        # 曼哈顿拓普东西南北贯通使能, 1为使能
        net.WE_CONNECT = 0
        net.NS_CONNECT = 0
        net.ROWCNT = 3  # 曼哈顿拓扑行数
        net.COLCNT = 3  # 曼哈顿拓扑列数
        net.MAXPLEN = 0.012  # 网络中最大报文bit数(1500B), Unit Mbit
        net.LEAKEY_BUCKET_LEN = net.MAXPLEN * 5  # 网络中逐业务漏桶大小，默认5个最大包长, Unit Mbit
        net.OPTINTEGER_EN = 1  # 网络中的优化，1为整数优化，否则0为连续优化  abondon
        net.OPTPRINT_EN = 1  # 是否详细打印优化算法的过程与结果？1为使能  abondon
        '''-------------------------以上为供load scenario复制的区域-------------------------'''

        '''开始topo与network的生成'''
        net.mtopo = ManhattanTopoClass(net.VECCNT, net.ROWCNT, net.COLCNT, net.WE_CONNECT, net.NS_CONNECT, net.EDGE_CAP, net.EDGE_LEN,
                                     net.DIST_VIBRATION_EN, net.VIBRATION_RANGE, net.RANDOM_SEED)
        net.network = TopoClass(net.VECCNT, net.mtopo.dist_mat, net.mtopo.band_mat, net.MAXPCNT, net.TLMAX, net.EDGE_CAP, net.EDGE_LEN,
                              net.LIGHTSPEED)

        '''开始存储network'''
        with open(filename, "wb") as f:
            pickle.dump(net.network, f)
        f.close()

    @staticmethod
    def loadnetwork(net, filename):  # 建立新的网络仿真场景

        if filename == 'Manhattan_2_3_we0_ns0.txt':  # 读取此网络场景，是一种network

            '''-------------------------以下为供load scenario复制的区域-------------------------'''
            '''网络拓扑初始信息'''
            net.VECCNT = 6  # 节点数
            net.MAXPCNT = 10  # 网络拓扑类考虑并缓存的（每条点到点）最大多径数（影响计算复杂度）
            # 统一度量衡，单位有 km km/s Mbps Mbit, 时间单位待定
            net.TLMAX = 10  # (此处设置无用，顶层还会按需修改)最大时片数，start from 0 to tlmax - 1, Unit is min or second
            net.EDGE_CAP = 10000  # 全网链路带宽（最大）Unit Mbps
            net.EDGE_LEN = 10000  # 全网点到点距离（最长） Unit km
            net.LIGHTSPEED = 300000  # Unit km/s
            net.DIST_VIBRATION_EN = 1  # 是否允许节点间距离浮动，1为允许
            net.VIBRATION_RANGE = 0.7  # 如允许，设置浮动范围
            # 曼哈顿拓普东西南北贯通使能, 1为使能
            net.WE_CONNECT = 0
            net.NS_CONNECT = 0
            net.ROWCNT = 2  # 曼哈顿拓扑行数
            net.COLCNT = 3  # 曼哈顿拓扑列数
            net.MAXPLEN = 0.012  # 网络中最大报文bit数(1500B), Unit Mbit
            net.LEAKEY_BUCKET_LEN = net.MAXPLEN * 5  # 网络中逐业务漏桶大小，默认5个最大包长, Unit Mbit
            net.OPTINTEGER_EN = 1  # 网络中的优化，1为整数优化，否则0为连续优化  abondon
            net.OPTPRINT_EN = 1  # 是否详细打印优化算法的过程与结果？1为使能  abondon
            '''-------------------------以上为供load scenario复制的区域-------------------------'''

            '''通过pickle读取network'''
            f = open(filename, "rb")
            net.network = pickle.load(f)  # load net.network from pickle
            f.close()

        elif filename == 'Manhattan_5_6_we0_ns0.txt':  # 读取此网络场景，是一种network

            '''-------------------------以下为供load scenario复制的区域-------------------------'''
            '''网络拓扑初始信息'''
            net.VECCNT = 30  # 节点数
            net.MAXPCNT = 10  # 网络拓扑类考虑并缓存的（每条点到点）最大多径数（影响计算复杂度）
            # 统一度量衡，单位有 km km/s Mbps Mbit, 时间单位待定
            net.TLMAX = 50  # (此处设置无用，顶层还会按需修改)最大时片数，start from 0 to tlmax - 1, Unit is min or second
            net.EDGE_CAP = 10000  # 全网链路带宽（最大）Unit Mbps
            net.EDGE_LEN = 10000  # 全网点到点距离（最长） Unit km
            net.LIGHTSPEED = 300000  # Unit km/s
            net.DIST_VIBRATION_EN = 1  # 是否允许节点间距离浮动，1为允许
            net.VIBRATION_RANGE = 0.7  # 如允许，设置浮动范围
            # 曼哈顿拓普东西南北贯通使能, 1为使能
            net.WE_CONNECT = 0
            net.NS_CONNECT = 0
            net.ROWCNT = 5  # 曼哈顿拓扑行数
            net.COLCNT = 6  # 曼哈顿拓扑列数
            net.MAXPLEN = 0.012  # 网络中最大报文bit数(1500B), Unit Mbit
            net.LEAKEY_BUCKET_LEN = net.MAXPLEN * 5  # 网络中逐业务漏桶大小，默认5个最大包长, Unit Mbit
            net.OPTINTEGER_EN = 1  # 网络中的优化，1为整数优化，否则0为连续优化  abondon
            net.OPTPRINT_EN = 1  # 是否详细打印优化算法的过程与结果？1为使能  abondon
            '''-------------------------以上为供load scenario复制的区域-------------------------'''

            '''通过pickle读取network'''
            f = open(filename, "rb")  # load net.network from pickle
            net.network = pickle.load(f)
            f.close()

        elif filename == 'Manhattan_3_3_we1_ns1.txt':  # 读取此网络场景，是一种network

            '''-------------------------以下为供load scenario复制的区域-------------------------'''
            '''网络拓扑初始信息'''
            net.VECCNT = 9  # 节点数
            net.MAXPCNT = 6  # 网络拓扑类考虑并缓存的（每条点到点）最大多径数（影响计算复杂度）
            # 统一度量衡，单位有 km km/s Mbps Mbit, 时间单位待定
            net.TLMAX = 10  # (此处设置无用，顶层还会按需修改)最大时片数，start from 0 to tlmax - 1, Unit is min or second
            net.EDGE_CAP = 10000  # 全网链路带宽（最大）Unit Mbps
            net.EDGE_LEN = 10000  # 全网点到点距离（最长） Unit km
            net.LIGHTSPEED = 300000  # Unit km/s
            net.DIST_VIBRATION_EN = 1  # 是否允许节点间距离浮动，1为允许
            net.VIBRATION_RANGE = 0.7  # 如允许，设置浮动范围
            # 曼哈顿拓普东西南北贯通使能, 1为使能
            net.WE_CONNECT = 1
            net.NS_CONNECT = 1
            net.ROWCNT = 3  # 曼哈顿拓扑行数
            net.COLCNT = 3  # 曼哈顿拓扑列数
            net.MAXPLEN = 0.012  # 网络中最大报文bit数(1500B), Unit Mbit
            net.LEAKEY_BUCKET_LEN = net.MAXPLEN * 5  # 网络中逐业务漏桶大小，默认5个最大包长, Unit Mbit
            net.OPTINTEGER_EN = 1  # 网络中的优化，1为整数优化，否则0为连续优化  abondon
            net.OPTPRINT_EN = 1  # 是否详细打印优化算法的过程与结果？1为使能  abondon
            '''-------------------------以上为供load scenario复制的区域-------------------------'''

            '''通过pickle读取network'''
            f = open(filename, "rb")  # load net.network from pickle
            net.network = pickle.load(f)
            f.close()

        elif filename == 'Manhattan_3_3_we0_ns0.txt':  # 读取此网络场景，是一种network

            '''-------------------------以下为供load scenario复制的区域-------------------------'''
            '''网络拓扑初始信息'''
            net.VECCNT = 9  # 节点数
            net.MAXPCNT = 6  # 网络拓扑类考虑并缓存的（每条点到点）最大多径数（影响计算复杂度）
            # 统一度量衡，单位有 km km/s Mbps Mbit, 时间单位待定
            net.TLMAX = 10  # (此处设置无用，顶层还会按需修改)最大时片数，start from 0 to tlmax - 1, Unit is min or second
            net.EDGE_CAP = 10000  # 全网链路带宽（最大）Unit Mbps
            net.EDGE_LEN = 10000  # 全网点到点距离（最长） Unit km
            net.LIGHTSPEED = 300000  # Unit km/s
            net.DIST_VIBRATION_EN = 1  # 是否允许节点间距离浮动，1为允许
            net.VIBRATION_RANGE = 0.7  # 如允许，设置浮动范围
            # 曼哈顿拓普东西南北贯通使能, 1为使能
            net.WE_CONNECT = 0
            net.NS_CONNECT = 0
            net.ROWCNT = 3  # 曼哈顿拓扑行数
            net.COLCNT = 3  # 曼哈顿拓扑列数
            net.MAXPLEN = 0.012  # 网络中最大报文bit数(1500B), Unit Mbit
            net.LEAKEY_BUCKET_LEN = net.MAXPLEN * 5  # 网络中逐业务漏桶大小，默认5个最大包长, Unit Mbit
            net.OPTINTEGER_EN = 1  # 网络中的优化，1为整数优化，否则0为连续优化  abondon
            net.OPTPRINT_EN = 1  # 是否详细打印优化算法的过程与结果？1为使能  abondon
            '''-------------------------以上为供load scenario复制的区域-------------------------'''

            '''通过pickle读取network'''
            f = open(filename, "rb")  # load net.network from pickle
            net.network = pickle.load(f)
            f.close()
            
        elif filename == 'Satellite_TSN_8_2.txt':  # 读取此网络场景，是一种network #改动，增加了TSN的拓扑

            '''-------------------------以下为供load scenario复制的区域-------------------------'''
            '''网络拓扑初始信息'''
            net.VECCNT = 10  # 节点数
            net.MAXPCNT = 2  # 网络拓扑类考虑并缓存的（每条点到点）最大多径数（影响计算复杂度）
            # 统一度量衡，单位有 km km/s Mbps Mbit, 时间单位待定
            net.TLMAX = 10  # (此处设置无用，顶层还会按需修改)最大时片数，start from 0 to tlmax - 1, Unit is min or second
            net.EDGE_CAP = 10000  # 全网链路带宽（最大）Unit Mbps
            net.EDGE_LEN = 25000  # 全网点到点距离（最长） Unit km
            net.LIGHTSPEED = 300000  # Unit km/s
            net.DIST_VIBRATION_EN = 1  # 是否允许节点间距离浮动，1为允许
            net.VIBRATION_RANGE = 0.7  # 如允许，设置浮动范围
            net.MAXPLEN = 0.012  # 网络中最大报文bit数(1500B), Unit Mbit
            net.LEAKEY_BUCKET_LEN = net.MAXPLEN * 5  # 网络中逐业务漏桶大小，默认5个最大包长, Unit Mbit
            
            '''-------------------------以上为供load scenario复制的区域-------------------------'''

            '''通过pickle读取network'''
            f = open(filename, "rb")  # load net.network from pickle
            net.network = pickle.load(f)
            f.close()
        
        elif filename == 'Satellite_telesat_72.txt':  # 读取此网络场景，是一种network #改动，增加了telesat的拓扑

            '''-------------------------以下为供load scenario复制的区域-------------------------'''
            '''网络拓扑初始信息'''
            net.VECCNT = 72  # 节点数
            net.MAXPCNT = 5  # 网络拓扑类考虑并缓存的（每条点到点）最大多径数（影响计算复杂度）
            # 统一度量衡，单位有 km km/s Mbps Mbit, 时间单位待定
            net.TLMAX = 10  # (此处设置无用，顶层还会按需修改)最大时片数，start from 0 to tlmax - 1, Unit is min or second
            net.EDGE_CAP = 10000  # 全网链路带宽（最大）Unit Mbps
            net.EDGE_LEN = 3800  # 全网点到点距离（最长） Unit km
            net.LIGHTSPEED = 300000  # Unit km/s
            net.DIST_VIBRATION_EN = 1  # 是否允许节点间距离浮动，1为允许
            net.VIBRATION_RANGE = 0.7  # 如允许，设置浮动范围
            net.MAXPLEN = 0.012  # 网络中最大报文bit数(1500B), Unit Mbit
            net.LEAKEY_BUCKET_LEN = net.MAXPLEN * 5  # 网络中逐业务漏桶大小，默认5个最大包长, Unit Mbit
            
            '''-------------------------以上为供load scenario复制的区域-------------------------'''

            '''通过pickle读取network'''
            f = open(filename, "rb")  # load net.network from pickle
            net.network = pickle.load(f)
            f.close()    
        
        
        elif filename == 'Satellite_telesat_72_NAC.txt':  # 读取此网络场景，是一种network #改动，增加了telesat的拓扑

            '''-------------------------以下为供load scenario复制的区域-------------------------'''
            '''网络拓扑初始信息'''
            net.VECCNT = 72  # 节点数
            net.MAXPCNT = 5  # 网络拓扑类考虑并缓存的（每条点到点）最大多径数（影响计算复杂度）
            # 统一度量衡，单位有 km km/s Mbps Mbit, 时间单位待定
            net.TLMAX = 10  # (此处设置无用，顶层还会按需修改)最大时片数，start from 0 to tlmax - 1, Unit is min or second
            net.EDGE_CAP = 10000  # 全网链路带宽（最大）Unit Mbps
            net.EDGE_LEN = 3800  # 全网点到点距离（最长） Unit km
            net.LIGHTSPEED = 300000  # Unit km/s
            net.DIST_VIBRATION_EN = 1  # 是否允许节点间距离浮动，1为允许
            net.VIBRATION_RANGE = 0.7  # 如允许，设置浮动范围
            net.MAXPLEN = 0.012  # 网络中最大报文bit数(1500B), Unit Mbit
            net.LEAKEY_BUCKET_LEN = net.MAXPLEN * 5  # 网络中逐业务漏桶大小，默认5个最大包长, Unit Mbit
            
            '''-------------------------以上为供load scenario复制的区域-------------------------'''

            '''通过pickle读取network'''
            f = open(filename, "rb")  # load net.network from pickle
            net.network = pickle.load(f)
            f.close()

        elif filename == 'Satellite_XW_108_NAC.txt':  # 读取此网络场景，是一种network #改动，增加了telesat的拓扑

            '''-------------------------以下为供load scenario复制的区域-------------------------'''
            '''网络拓扑初始信息'''
            net.VECCNT = 108  # 节点数
            net.MAXPCNT = 5  # 网络拓扑类考虑并缓存的（每条点到点）最大多径数（影响计算复杂度）
            # 统一度量衡，单位有 km km/s Mbps Mbit, 时间单位待定
            net.TLMAX = 10  # (此处设置无用，顶层还会按需修改)最大时片数，start from 0 to tlmax - 1, Unit is min or second
            net.EDGE_CAP = 10000  # 全网链路带宽（最大）Unit Mbps
            net.EDGE_LEN = 3800  # 全网点到点距离（最长） Unit km
            net.LIGHTSPEED = 300000  # Unit km/s
            net.DIST_VIBRATION_EN = 1  # 是否允许节点间距离浮动，1为允许
            net.VIBRATION_RANGE = 0.7  # 如允许，设置浮动范围
            net.MAXPLEN = 0.012  # 网络中最大报文bit数(1500B), Unit Mbit
            net.LEAKEY_BUCKET_LEN = net.MAXPLEN * 5  # 网络中逐业务漏桶大小，默认5个最大包长, Unit Mbit

            '''-------------------------以上为供load scenario复制的区域-------------------------'''

            '''通过pickle读取network'''
            f = open(filename, "rb")  # load net.network from pickle
            net.network = pickle.load(f)
            f.close()

        elif filename == 'Satellite_XW_12_9_single.txt':  # 读取此网络场景，是一种network #改动，增加了XW108的拓扑

            '''-------------------------以下为供load scenario复制的区域-------------------------'''
            '''网络拓扑初始信息'''
            net.VECCNT = 108  # 节点数
            net.MAXPCNT = 5  # 网络拓扑类考虑并缓存的（每条点到点）最大多径数（影响计算复杂度）
            # 统一度量衡，单位有 km km/s Mbps Mbit, 时间单位待定
            net.TLMAX = 10  # (此处设置无用，顶层还会按需修改)最大时片数，start from 0 to tlmax - 1, Unit is min or second
            net.EDGE_CAP = 500  # 全网链路带宽（最大）Unit Mbps
            net.EDGE_LEN = 3800  # 全网点到点距离（最长） Unit km
            net.LIGHTSPEED = 300000  # Unit km/s
            net.DIST_VIBRATION_EN = 1  # 是否允许节点间距离浮动，1为允许
            net.VIBRATION_RANGE = 0.7  # 如允许，设置浮动范围
            net.MAXPLEN = 0.012  # 网络中最大报文bit数(1500B), Unit Mbit
            net.LEAKEY_BUCKET_LEN = net.MAXPLEN * 5  # 网络中逐业务漏桶大小，默认5个最大包长, Unit Mbit

            '''-------------------------以上为供load scenario复制的区域-------------------------'''

            '''通过pickle读取network'''
            f = open(filename, "rb")  # load net.network from pickle
            net.network = pickle.load(f)
            f.close()
        
        elif filename == 'Satellite_XW_12_18_single.txt':  # 读取此网络场景，是一种network #改动，增加了XW108的拓扑

            '''-------------------------以下为供load scenario复制的区域-------------------------'''
            '''网络拓扑初始信息'''
            net.VECCNT = 216  # 节点数
            net.MAXPCNT = 5  # 网络拓扑类考虑并缓存的（每条点到点）最大多径数（影响计算复杂度）
            # 统一度量衡，单位有 km km/s Mbps Mbit, 时间单位待定
            net.TLMAX = 10  # (此处设置无用，顶层还会按需修改)最大时片数，start from 0 to tlmax - 1, Unit is min or second
            net.EDGE_CAP = 500  # 全网链路带宽（最大）Unit Mbps
            net.EDGE_LEN = 3800  # 全网点到点距离（最长） Unit km
            net.LIGHTSPEED = 300000  # Unit km/s
            net.DIST_VIBRATION_EN = 1  # 是否允许节点间距离浮动，1为允许
            net.VIBRATION_RANGE = 0.7  # 如允许，设置浮动范围
            net.MAXPLEN = 0.012  # 网络中最大报文bit数(1500B), Unit Mbit
            net.LEAKEY_BUCKET_LEN = net.MAXPLEN * 5  # 网络中逐业务漏桶大小，默认5个最大包长, Unit Mbit

            '''-------------------------以上为供load scenario复制的区域-------------------------'''

            '''通过pickle读取network'''
            f = open(filename, "rb")  # load net.network from pickle
            net.network = pickle.load(f)
            f.close()


class SimTraffic:  # Record network traffic
    def __init__(self, RANDOM_SEED, TRA_GENE_PATTERN):
        self.RANDOM_SEED = RANDOM_SEED
        self.TRA_GENE_PATTERN = TRA_GENE_PATTERN
        self.DSTTrafficGroup = DSTrafficGroupClass()   # 缓存各类业务的traffic group，用于offline仿真
        self.BTTrafficGroup = BTrafficGroupClass()
        self.DLTTrafficGroup = DLTrafficGroupClass()

    @staticmethod
    def set_DSTTRA(tra, DST_USER_PER_PAIR, DST_DISTRIBUTION, DST_INTERVAL, DST_BANDWIDTH, DST_AVER_SLOT,
                   DST_DELAY_RELAX, DST_JITTER_RELAX, DST_JITTER_ABS, DST_PCNT):  # 设置DST业务参数
        tra.DST_USER_PER_PAIR = DST_USER_PER_PAIR  # 每个单向源宿对的用户数，仅用于动态业务生成
        tra.DST_DISTRIBUTION = DST_DISTRIBUTION  # 业务到达统计分布
        tra.DST_INTERVAL = DST_INTERVAL  # 业务间隙(时片数量)期望值
        tra.DST_BANDWIDTH = DST_BANDWIDTH  # 业务需求带宽的期望值
        tra.DST_AVER_SLOT = DST_AVER_SLOT  # 每个业务的平均持续时片数
        tra.DST_DELAY_RELAX = DST_DELAY_RELAX  # 时延需求为最短路径端到端传播时延的DELAY_RELAX倍
        tra.DST_JITTER_RELAX = DST_JITTER_RELAX  # 抖动需求为最短路径端到端传播时延的JITTER_RELAX倍
        tra.DST_JITTER_ABS = DST_JITTER_ABS  # 抖动的绝对值，与DST_JITTER_RELAX两个有1个必须为-1
        tra.DST_PCNT = DST_PCNT  # 多径业务实际能走的最大路径数，注意这些多径是K最短路径，这个值要小于等于network中缓存的多径数MAXPCNT

    @staticmethod
    def set_BTTRA(tra, BT_USER_PER_PAIR, BT_DISTRIBUTION, BT_INTERVAL, BT_BANDWIDTH, BT_AVER_SLOT,
                  BT_DELAY_RELAX, BT_PCNT, BT_DELAY_CONSTRAINT):
        tra.BT_USER_PER_PAIR = BT_USER_PER_PAIR  # 每个单向源宿对的用户数，仅用于动态业务生成
        tra.BT_DISTRIBUTION = BT_DISTRIBUTION  # 业务到达统计分布
        tra.BT_INTERVAL = BT_INTERVAL  # 业务间隙(时片数量)期望值
        tra.BT_BANDWIDTH = BT_BANDWIDTH  # 业务需求带宽的期望值
        tra.BT_AVER_SLOT = BT_AVER_SLOT  # 每个业务的平均持续时片数
        tra.BT_DELAY_RELAX = BT_DELAY_RELAX  # 时延需求为最短路径端到端传播时延的DELAY_RELAX倍
        tra.BT_PCNT = BT_PCNT  # 多径业务实际能走的最大路径数，注意这些多径是K最短路径，这个值要小于等于network中缓存的多径数MAXPCNT
        tra.BT_DELAY_CONSTRAINT = BT_DELAY_CONSTRAINT  # Bandwidth Sensitive业务传播时延约束的使能，1为使能

    @staticmethod
    def set_DLTTRA(tra, DLT_USER_PER_PAIR, DLT_DISTRIBUTION, DLT_INTERVAL, DLT_TOTALDATA, DLT_AVER_SLOT, DLT_PCNT):
        tra.DLT_USER_PER_PAIR = DLT_USER_PER_PAIR  # 每个单向源宿对的用户数，仅用于动态业务生成
        tra.DLT_DISTRIBUTION = DLT_DISTRIBUTION  # 业务到达统计分布
        tra.DLT_INTERVAL = DLT_INTERVAL  # 业务间隙(时片数量)期望值
        tra.DLT_TOTALDATA = DLT_TOTALDATA  # 每个业务需要的总数据量的期望值
        tra.DLT_AVER_SLOT = DLT_AVER_SLOT  # 每个业务的平均持续时片数
        tra.DLT_PCNT = DLT_PCNT  # 多径业务实际能走的最大路径数，注意这些多径是K最短路径，这个值要小于等于network中缓存的多径数MAXPCNT

    @staticmethod
    def OFFLINE_TRA_gene(tra, DST_TRACNT, BT_TRACNT, DLT_TRACNT):
        """本函数用于生成离线业务traffic group时使用"""
        tra.DST_TRACNT = DST_TRACNT
        tra.BT_TRACNT = BT_TRACNT
        tra.DLT_TRACNT = DLT_TRACNT


class Simulation:
    def __init__(self, netowrk: SimNetwork=[], traffic: SimTraffic=[], algorithm: SimAlgorithm=[]):  # 记录每一次仿真计算用到的网络、业务、算法与仿真结果
        self.net = netowrk
        self.tra = traffic
        self.alg = algorithm
        self.result = []  # 算法的结果
        self.tra_inform=[0,0,0]#改动，增加了业务的完成信息[完成业务、中断业务，总业务]
        self.compute_time=0#改动，增加了算法的运行时间

if __name__ == '__main__':  # 此处用于直接生成新的网络
    net = SimNetwork(9)  # 传入RANDOM_SEED
    SimNetwork.newnetwork(net, 'Manhattan_3_3_we0_ns0.txt')
    # SimNetwork.loadnetwork(g, 'Manhattan_2_3_we0_ns0.txt')

    test = 1