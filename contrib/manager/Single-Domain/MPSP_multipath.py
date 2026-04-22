"""
Information:
 @author   : plliu
 @contact  : plliu@tju.edu.cn
 @version  : 0.1
 @intro    : Create the first optimization model MPSP in single path
 @file     : MPSP_singlepath.py
 @time     : 2021/10/18
 @loac     : BJ THU

Information:
 @author   : plliu
 @contact  : plliu@tju.edu.cn
 @version  : 0.2
 @intro    : Create multipath optimization of MPSP
 @file     : MPSP_multipath.py
 @time     : 2021/10/24
 @loac     : BJ THU

 Information:
 @author   : plliu
 @contact  : plliu@tju.edu.cn
 @version  : 0.3
 @intro    : Create delay-sensitive MPSP
 @file     : DS_MPSP_multipath.py
 @time     : 2021/10/25
 @loac     : BJ THU

 Information:
 @author   : plliu
 @contact  : plliu@tju.edu.cn
 @version  : 0.4
 @intro    : Create a 3-dimention QoS guanrantee traffic engineering
 @file     : TD_multipath.py
 @time     : 2021/10/25
 @loac     : BJ THU

Information:
 @author   : plliu
 @contact  : plliu@tju.edu.cn
 @version  : 0.41
 @intro    : Delete delay-sensitive traffic class and become pure MPSP
 @file     : MPSP_multipath.py
 @time     : 2021/10/28
 @loac     : BJ THU

 Information:
 @author   : plliu
 @contact  : plliu@tju.edu.cn
 @version  : 0.42
 @intro    : Simplify！
 @file     : MPSP_multipath.py
 @time     : 2021/11/20
 @loac     : BJ THU
"""

from TrafficClass import Deadline_traffic_Class, band_e2e_traffic_Class, Delay_traffic_Class
from TopoClass import TopoClass
from dijkstra import check_exist
from mip import Model, xsum, maximize, BINARY, CONTINUOUS, INTEGER
from Topo_Generator_Class import ManhattanTopoClass
import numpy as np

'''
dstra, btra, dltra是三种traffic的汇总类, belonging to TrafficGroupClass
'''
def MPSP_multipath(network, bt, dlt, filetest, OPTINTEGER_EN, OPTPRINT_EN):
    # 定义不可达距离
    _ = float('inf')  # _ 为inf正无穷大

    # prepare Values for optimization
    print('prepare Values for optimization')
    # Traffic Weight
    Wj = [bt.tra[j].weight for j in range(bt.tra_cnt)]
    Wk = [dlt.tra[k].weight for k in range(dlt.tra_cnt)]

    # Total Traffic Volumn in bits
    Dj = [bt.tra[j].bandwidth * (bt.tra[j].eslot - bt.tra[j].sslot) for j in range(bt.tra_cnt)]
    Dk = [dlt.tra[k].totaldata for k in range(dlt.tra_cnt)]

    #test_point = 1

    # model initiate, could add Formal Parameter  e.g.(sense=MAXIMIZE, solver_name=CBC)
    m = Model()

    # add variable definition
    print('Add variable definition')

    # 1.bandwidth sensitive traffic variable,i,p,t 3 dimension
    y = [[] for j in range(bt.tra_cnt)]
    for j in range(bt.tra_cnt):
        if OPTINTEGER_EN == 0:
            y[j] = [[m.add_var(var_type=CONTINUOUS) for t in range(bt.tra[j].sslot, bt.tra[j].eslot)] for p in range(bt.pcnt)]
        elif OPTINTEGER_EN == 1:  # 只做整数规划
            y[j] = [[m.add_var(var_type=INTEGER, lb=0, ub=network.edge_cap) for t in range(bt.tra[j].sslot, bt.tra[j].eslot)] for p in range(bt.pcnt)]
    # 取值时为y[j][p][t]，注意与赋值顺序是反过来的！


    # 2.bandwidth tolarant traffic variable
    z = [[] for k in range(dlt.tra_cnt)]
    for k in range(dlt.tra_cnt):
        if OPTINTEGER_EN == 0:
            z[k] = [[m.add_var(var_type=CONTINUOUS) for t in range(dlt.tra[k].sslot, dlt.tra[k].eslot)] for p in
                    range(dlt.pcnt)]
        elif OPTINTEGER_EN == 1:  # 只做整数规划
            z[k] = [[m.add_var(var_type=INTEGER, lb=0, ub=network.edge_cap) for t in range(dlt.tra[k].sslot, dlt.tra[k].eslot)] for p in
                    range(dlt.pcnt)]
    # 取值时为z[k][p][t]，注意与赋值顺序是反过来的！

    # 3.Utility function
    Fj = [m.add_var(var_type=BINARY) for j in range(bt.tra_cnt)]  # bandwidth-e2e sensitive traffic utility
    Fk = [m.add_var(var_type=BINARY) for k in range(dlt.tra_cnt)]  # deadline sensitive traffic utility

    # add objective function
    print('Add objective function')
    m.objective = maximize(
                           xsum(Fj[j] * Dj[j] * Wj[j] for j in range(bt.tra_cnt)) +
                           xsum(Fk[k] * Dk[k] * Wk[k] for k in range(dlt.tra_cnt)))  # xsum可以互加！

    # add constraint function
    print('Add constraint function')

    # 3.be2e traffic end to end delay constraint
    if bt.prop_contraint_en == 1:  # 如果要约束bt业务的纯传播时延
        bt_toolongpath = []
        for j in range(bt.tra_cnt):  # 遍历所有带宽约束业务，看哪些路径为过长路径
            for p in range(bt.pcnt):  # 遍历业务j的所有的p条路径
                path_dist = network.mp_dist[p][bt.tra[j].srcID][bt.tra[j].destID]  # get traffic k's pth shortest path传播时延，不存在的路径和自发自收，传播距离为0，传播时延无穷大
                if path_dist <= 0:  # 对于不存在的路径和自发自收场景,也认定为"bt_toolongpath"，让业务不从上面走
                    for t in range(0, bt.tra[j].eslot-bt.tra[j].sslot):
                        bt_toolongpath.append([j, p, t])  # 把传播时延过长的路径全部考虑进去
                if path_dist/network.lightspeed >= bt.tra[j].debound:  # 如果此路径传播时延path_prop大于等于（加上等于是为了防止两边都是inf）业务k要求的端到端时延上限y_tra[i].debound
                    for t in range(0, bt.tra[j].eslot-bt.tra[j].sslot):
                        bt_toolongpath.append([j, p, t])  # 把传播时延过长的路径全部考虑进去
                        #print(be2e_toolongpath)
        for [j, p, t] in bt_toolongpath:  # 完成了所有业务端到端时延的清理
            m += y[j][p][t] == 0  # 根据传播时延约束，不满足要求的y全部置0

    # 4.be2e traffic bandwidth constraint
    for j in range(bt.tra_cnt):
        for t in range(0, bt.tra[j].eslot-bt.tra[j].sslot):  # 不包含eslot时片
            m += xsum(y[j][p][t] for p in range(bt.pcnt)) == bt.tra[j].bandwidth * Fj[j]  # >= 改为 ==

    # 5.dl traffic total throughput constraint
    for k in range(dlt.tra_cnt):  # 对每个业务，检验其总吞吐
        m += xsum(z[k][p][t] for p in range(dlt.pcnt) for t in range(0, dlt.tra[k].eslot-dlt.tra[k].sslot)) == Dk[k] * Fk[k]  # >= 改为 ==

    # 6.link bandwidth constraint
    for t in range(network.tlmax):  # start from timeslot 0
        for [aID1, aID2] in network.edge_avai:  # 所有带宽非0、距离非inf的单向edge，要求其上的业务总速率小于全网的edge带宽上限
            bt_tp_pair = []
            dlt_tp_pair = []

            for j in range(bt.tra_cnt):  # 遍历所有带宽敏感业务，看哪些路径经过[aID1, aID2]
                if bt.tra[j].sslot <= t < bt.tra[j].eslot:  # 只有时间有效的业务才会考虑进这个edge带宽约束！
                    for p in range(bt.pcnt):  # 遍历业务j的所有p条路径
                        path_list = network.mp_pool[p][bt.tra[j].srcID][
                            bt.tra[j].destID]  # get traffic j's pth shortest path, 如不存在则为[]
                        if check_exist(aID1, aID2, path_list):
                            # 假定业务j的第p条路径经过aID1到aID2的单向链路，且在业务的有效时间之内，则记录此业务的业务号与路径号，作为一个二元素列表存入be2e_tp_pair。
                            bt_tp_pair.append([j, p, t-bt.tra[j].sslot])  # 走了这个路径的有效业务、时片与路径的编号

            for k in range(dlt.tra_cnt):  # 遍历所有块业务，看哪些路径经过[aID1, aID2]
                if dlt.tra[k].sslot <= t < dlt.tra[k].eslot:  # 只有时间有效的业务才会考虑进这个edge带宽约束！
                    for p in range(dlt.pcnt):  # 遍历业务k的所有的路径
                        path_list = network.mp_pool[p][dlt.tra[k].srcID][
                            dlt.tra[k].destID]  # get traffic k's pth shortest path, 如不存在则为[]
                        if check_exist(aID1, aID2, path_list):
                            # 假定业务k的第p条路径经过aID1到aID2的单向链路，且在业务的有效时间之内，则记录此业务的业务号与路径号，作为一个二元素列表存入be2e_tp_pair。
                            dlt_tp_pair.append([k, p, t-dlt.tra[k].sslot])  # 走了这个路径的有效业务、时片与路径的编号

            # 针对1个链路的1个时片下，总带宽的约束
            m += xsum(y[j][p][t] for [j, p, t] in bt_tp_pair) + \
                 xsum(z[k][p][t] for [k, p, t] in dlt_tp_pair) <= \
                 network.bandwidth_matrix[aID1][aID2]

        # 对于所有的空路径，设置其上的业务累加和为0，防止空路径上跑业务
        bt_failpath = []
        dlt_failpath = []

        for j in range(bt.tra_cnt):  # 遍历所有流业务，看哪些路径为空路径
            if bt.tra[j].sslot <= t < bt.tra[j].eslot:  # 只有时间有效的业务才会考虑
                for p in range(bt.pcnt):  # 遍历业务k的所有的路径
                    path_list = network.mp_pool[p][bt.tra[j].srcID][
                        bt.tra[j].destID]  # get traffic k's pth shortest path, 如不存在则为[]
                    if path_list == []:  # 如果此路径为空
                        bt_failpath.append([j, p, t-bt.tra[j].sslot])  # 缓存路径无效的编号

        for k in range(dlt.tra_cnt):  # 遍历所有块业务，看哪些路径经过[aID1, aID2]
            if dlt.tra[k].sslot <= t < dlt.tra[k].eslot:  # 只有时间有效的业务才会考虑
                for p in range(dlt.pcnt):  # 遍历业务k的所有的路径
                    path_list = network.mp_pool[p][dlt.tra[k].srcID][
                        dlt.tra[k].destID]  # get traffic k's pth shortest path, 如不存在则为[]
                    if path_list == []:  # 如果此路径为空
                        dlt_failpath.append([k, p, t-dlt.tra[k].sslot])  # 路径无效的编号

        m += xsum(y[j][p][t] for [j, p, t] in bt_failpath) +  \
             xsum(z[k][p][t] for [k, p, t] in dlt_failpath)   \
             == 0

    # optimize actions
    print('Start optimization')
    # m.optimize(max_seconds=5000)  # (max_nodes=30)
    m.threads = -1  # 最大多线程能力
    m.optimize(max_seconds=1800)  # 200)

    present = OPTPRINT_EN  # 是否详细打印优化结果
    if present == 1:
        np.set_printoptions(precision=2)  # 配置nparray输出的小数点有效位数

        for j in range(bt.tra_cnt):

            print("bt业务{}持续时间为{}至{}(不含)，带宽需求为{:.3f},时延约束为{:.4f}(约束使能为{})，业务有效性为{}"
                  .format(j, bt.tra[j].sslot, bt.tra[j].eslot, bt.tra[j].bandwidth, bt.tra[j].debound, bt.prop_contraint_en, Fj[j].x))

            print("bt业务{}总数据量 = {:.2f}".format(j, sum(
                sum(np.array([[y[j][p][t].x for t in range(0, bt.tra[j].eslot-bt.tra[j].sslot)] for p in range(bt.pcnt)])))))

            print("bt业务{}每条路径传输的总数据量分配为 = {}".format(j, sum(
                np.array([[y[j][p][t].x for p in range(bt.pcnt)] for t in range(0, bt.tra[j].eslot-bt.tra[j].sslot)]))))

            for p in range(bt.pcnt):
                tra_allo_print = np.array([y[j][p][t].x for t in range(0, bt.tra[j].eslot - bt.tra[j].sslot)])
                print("bt业务{}的第{}条路径{}业务分配为{}，预期路径传播时延为{:.4f}(要求小于{:.4f})".format(j, p, network.mp_pool[p][bt.tra[j].srcID][
                    bt.tra[j].destID], tra_allo_print, network.mp_dist[p][bt.tra[j].srcID][bt.tra[j].destID]/network.lightspeed
                      , bt.tra[j].debound))

        for k in range(dlt.tra_cnt):
            print("dlt业务{}持续时间为{}至{}(不含)，总数据量需求为{:.3f}，业务有效性为{}"
                  .format(k, dlt.tra[k].sslot, dlt.tra[k].eslot, dlt.tra[k].totaldata, Fk[k].x))

            print("dlt业务{}实际传输的总数据量为{}".format(k, sum(
                sum(np.array([[z[k][p][t].x for t in range(0, dlt.tra[k].eslot-dlt.tra[k].sslot)] for p in range(dlt.pcnt)])))))

            print("dlt业务{}每条路径传输的总数据量分配为{}".format(k, sum(
                np.array([[z[k][p][t].x for p in range(dlt.pcnt)] for t in range(0, dlt.tra[k].eslot-dlt.tra[k].sslot)]))))

            for p in range(dlt.pcnt):
                print("dlt业务{}的第{}条路径{}业务分配为{}".
                      format(k, p, network.mp_pool[p][dlt.tra[k].srcID][dlt.tra[k].destID],
                             np.array([z[k][p][t].x for t in range(0, dlt.tra[k].eslot-dlt.tra[k].sslot)])))

        print("object_value = {:.4f}".format(m.objective_value))
        print("BT traffic utilitys = {}".format([Fj[j].x for j in range(bt.tra_cnt)]))
        print("DLT traffic utilitys = {}".format([Fk[k].x for k in range(dlt.tra_cnt)]))

    # collect optimization result
    bt.profit = 0
    dlt.profit = 0

    for j in range(bt.tra_cnt):
        bt.tra[j].accept = Fj[j].x  # 逐业务缓存接纳
        bt.group_accept[j] = Fj[j].x  # group集中缓存接纳
        bt.tra[j].optresult = [[y[j][p][t].x for t in range(0, bt.tra[j].eslot-bt.tra[j].sslot)] for p in range(bt.pcnt)]
        bt.group_profit[j] = Fj[j].x * Fj[j].obj  # 缓存本group的总收益
    for k in range(dlt.tra_cnt):
        dlt.tra[k].accept = Fk[k].x  # 逐业务缓存接纳
        dlt.group_accept[k] = Fk[k].x  # group集中缓存接纳
        dlt.tra[k].optresult = [[z[k][p][t].x for t in range(0, dlt.tra[k].eslot-dlt.tra[k].sslot)] for p in range(dlt.pcnt)]
        dlt.group_profit[k] = Fk[k].x * Fk[k].obj  # 缓存本group的总收益

# return to main
    return m.objective_value, network, bt, dlt