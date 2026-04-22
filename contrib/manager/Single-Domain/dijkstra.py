"""
Information:
 @author   : plliu
 @contact  : plliu@tju.edu.cn
 @version  : 0.1
 @intro    : Create simplest Dijkstra function
 @file     : Dijkstra.py
 @time     : 2021/10/18
 @loac     : BJ THU
"""
from copy import deepcopy
from collections import Counter
from Topo_Generator_Class import ManhattanTopoClass
from TrafficClass import Deadline_traffic_Class, band_e2e_traffic_Class, Delay_traffic_Class, OneSlotTra
import copy
from TrafficGroupClass import DSTrafficGroupClass, BTrafficGroupClass, DLTrafficGroupClass
# from TopoClass import TopoClass
#from SimulationClass import Simulation, SimNetwork, SimTraffic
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

# 定义不可达距离
_ = float('inf')  # _ 为inf正无穷大

'''
# vectors点个数，edges边个数,graph路径连通图,start起点ID号,end终点ID号
def Dijkstra(vectors, edges, graph, start, end):
    map = [[_ for i in range(vectors + 1)] for j in range(vectors + 1)]  # 二维list，全是inf
    pre = [0] * (vectors + 1)  # 记录前驱节点号，本质上就是最短路径树，list初始化为全0，有vectors个元素
    vis = [0] * (vectors + 1)  # 记录节点遍历状态，list初始化为全0，有vectors个元素
    dis = [_ for i in range(vectors + 1)]  # 保存最短距离，list初始化为全0，有vectors个元素
    road = [0] * (vectors + 1)  # 保存最短路径
    roads = []  # 用于记录最终的路径？？？？
    map = graph

    # 初始化距离向量dis与最短路径树pre
    for i in range(vectors + 1):
        if i == start:
            dis[i] = 0  # 自己到自己的距离为1
        else:
            dis[i] = map[start][i]  # 邻接节点距离导入，非邻接节点距离为inf
        if map[start][i] != _:  # 如果是start的邻接节点
            pre[i] = start  # 记录节点i的前驱节点为start节点的ID号
        else:
            pre[i] = -1  # 记录节点i的前驱节点为-1，也即不存在
    vis[start] = 1  # 记录start节点已写入最短路径

    # 每循环一次确定一条最短路
    for i in range(vectors + 1):
        min = _
        for j in range(vectors + 1):  # 寻找当前距离最短路径树最近的j
            if vis[j] == 0 and dis[j] < min:  # 如果j未被计入最短路径树，且j到目前树的距离小于min
                t = j
                min = dis[j]
        vis[t] = 1  # 找到最近的一个节点，标记t进入vis

        for j in range(vectors + 1):  # 更新剩余的未进入树的节点与现在树的距离
            if vis[j] == 0 and dis[j] > dis[t] + map[t][j]:
                dis[j] = dis[t] + map[t][j]  # 更新节点j到树的距离
                pre[j] = t  # 更新节点j前驱节点为t，每一个节点只有1个前驱节点

    # 至此，得到了完整的最短路径树pre，此时vis应该包含所有节点
    p = end  # 圈定目的节点号
    len = 0
    while p >= 0 and len < vectors:  # 合法性校验
        road[len] = p
        p = pre[p]
        len += 1  # 距离加1
    mark = 0
    len -= 1
    while len >= 0:
        roads.append(road[len])
        len -= 1
    return dis[end], roads  # 距离与路径
'''


# vectors点个数，edges边个数,graph路径连通图,start起点ID号,end终点ID号（ID号从0开始！）
def Dijkstra_Simple(vectors, graph, start, end):
    #map = [[_ for i in range(vectors)] for j in range(vectors)]  # 二维list，全是inf
    pre = [0] * vectors  # 记录前驱节点号，本质上就是最短路径树，list初始化为全0，有vectors个元素
    vis = [0] * vectors  # 记录节点遍历状态，list初始化为全0，有vectors个元素
    dis = [_ for i in range(vectors)]  # 保存最短距离，list初始化为全0，有vectors个元素
    road = [0] * vectors  # 保存最短路径
    roads = []  # 用于记录最终的最短路径树
    map = graph

    # 初始化距离向量dis与最短路径树pre
    for i in range(vectors):  # i从0开始
        if i == start:
            dis[i] = 0  # 自己到自己的距离为1
            pre[i] = -1  # 起始点的前序节点为-1，即1个不存在的点ID
        else:
            dis[i] = map[start][i]  # 邻接节点距离导入，非邻接节点距离为inf
        if map[start][i] != _:  # 如果是start的邻接节点
            pre[i] = start  # 记录节点i的前驱节点为start节点的ID号
        else:
            pre[i] = -1  # 记录节点i的前驱节点为-1，也即不存在
    vis[start] = 1  # 记录start节点已写入最短路径

    # 每循环一次确定一条最短路
    for i in range(vectors):
        min = _
        for j in range(vectors):  # 寻找当前距离最短路径树最近的j
            if vis[j] == 0 and dis[j] < min:  # 如果j未被计入最短路径树，且j到目前树的距离小于min
                t = j
                min = dis[j]
        vis[t] = 1  # 找到最近的一个节点，标记t进入vis

        for j in range(vectors):  # 更新剩余的未进入树的节点与现在树的距离
            if vis[j] == 0 and dis[j] > dis[t] + map[t][j]:
                dis[j] = dis[t] + map[t][j]  # 更新节点j到树的距离
                pre[j] = t  # 更新节点j前驱节点为t，每一个节点只有1个前驱节点

    # 至此，得到了完整的最短路径树pre，此时vis应该包含所有节点
    p = end  # 圈定目的节点号
    len = 0
    while p >= 0 and p <= vectors - 1 and len <= vectors - 1:  # 合法性校验，节点ID应该是合法的，即0~vectors-1，而跳数len-1应当小于等于vectors-1 节点总数-1
        road[len] = p  # 从0开始算，记录从end到start的倒序的节点ID号
        p = pre[p]  # 找到前序节点
        len += 1  # 距离加1

    len -= 1  # 把最后一次无效的加1减回去

    while len >= 0:
        roads.append(road[len])
        len -= 1
    return dis[end], roads  # 距离与路径


def Dijkstra_Simpletree(vectors, graph, start):
    # map = [[_ for i in range(vectors)] for j in range(vectors)]  # 二维list，全是inf
    pre = [-1] * (vectors)  # 记录前驱节点号，本质上就是最短路径树，list初始化为全-1，即不存在的节点ID，有vectors个元素
    vis = [0] * (vectors)  # 记录节点遍历状态，list初始化为全0，有vectors个元素
    dis = [_ for i in range(vectors)]  # 保存最短距离，list初始化为全0，有vectors个元素
    road = [0] * (vectors)  # 保存最短路径
    roads = []  # 用于记录最终的最短路径树
    map = deepcopy(graph)

    # 初始化距离向量dis与最短路径树pre
    for i in range(vectors):  # i从0开始
        if i == start:
            dis[i] = 0  # 自己到自己的距离为0
            pre[i] = -1  # 起始点的前序节点为-1，即1个不存在的点ID
        else:
            dis[i] = map[start][i]  # 邻接节点距离导入，非邻接节点距离为inf

        if map[start][i] != _:  # 如果是start的单跳邻接节点
            pre[i] = start  # 记录节点i的前驱节点为start节点的ID号
        else:
            pre[i] = -1  # 记录节点i的前驱节点为-1，也即不存在
    vis[start] = 1  # 记录初始的start节点已写入最短路径

    # 每循环一次确定一条最短路
    for i in range(vectors):
        min = _
        for j in range(vectors):  # 寻找当前距离最短路径树最近的j
            if vis[j] == 0 and dis[j] < min:  # 如果j未被计入最短路径树，且j到目前树的距离小于min
                t = j  # 记录节点ID号
                min = dis[j]

        if min == _:  # 如果寻找最短路径，发现没有新的未进VIS的节点可见，即图断成了两个不连通的部分
            return pre  # 以start为起始ID的最短路径树，虽然是残缺的，但依然有意义
        else:
            vis[t] = 1  # 找到最近的一个节点，标记t进入vis

        for j in range(vectors):  # 更新剩余的未进入树的节点与现在树的距离
            if vis[j] == 0 and dis[j] > dis[t] + map[t][j]:
                dis[j] = dis[t] + map[t][j]  # 更新节点j到树的距离
                pre[j] = t  # 更新节点j前驱节点为t，每一个节点只有1个前驱节点
    # 至此，得到了完整的最短路径树pre，此时vis应该包含所有节点
    return pre  # 以start为起始ID的最短路径树


def calculate_shortestpath(src, dest, stree, vectors):
    # 至此，得到了完整的最短路径树stree，此时源节点已确定，本函数找到dest的最短路径
    road = [0] * (vectors)  # 用于暂时保存最短路径的反向路径
    roads = []  # 用于记录最终的路径
    len = 0
    while 0 <= dest <= vectors - 1 and len <= vectors - 1:  # 合法性校验，节点ID应该是合法的，即0~vectors-1，而跳数len-1应当小于等于vectors-1 节点总数-1
        road[len] = dest  # 从0开始算，记录从end到start的倒序的节点ID号
        dest = stree[dest]  # 找到前序节点
        len += 1  # 距离加1

    len -= 1  # 把最后一次无效的加1减回去

    if road[len] != src:  # 如果路径的起始点没有回到src，则说明网络分离成为两部分，最短路径不存在
        return []  # 返回空列表

    while len >= 0:
        roads.append(road[len])
        len -= 1
    return roads  # 返回最短路径的节点的list


def distcal(sp, dist_matrix):  # 根据路径节点list算出路径长度
    jumpcnt = len(sp)
    dist = 0  # 路径长度
    for i in range(jumpcnt - 1):  # 一共需要统计跳数-1个链路长度
        dist = dist + dist_matrix[sp[i]][sp[i + 1]]
    return dist


def check_exist(aID1, aID2, path):
    # check whether edge [src to des] is in path list, 存在则为1，不存在则为0
    if path == []:
        # print('Warning in check_exist, path is []')
        return 0

    if aID1 in path and aID2 in path:
        if path.index(aID1) == path.index(aID2) - 1:
            return 1
        else:
            return 0
    else:
        return 0  # edge not in path


def check_repetitive_edge(path2, path1):  # 检测newpath1与newpath2有没有任何重叠edge，有则返回0，没有返回1
    if not (isinstance(path1, list) and isinstance(path2, list)):  # 有非list输入，非法
        print('Error in check_repetitive_edge, illegal input')
        return 1
    elif path1 == [] or path2 == []:  # 有空路径，无交叠
        return 1
    else:  # 合法输入，开始判定交叠路径
        for i in range(len(path1) - 1):
            eexist = check_exist(path1[i], path1[i + 1], path2)  # 0表示不交叠，1表示交叠
            if eexist:
                return 0  # 如果交叠，返回0
    return 1  # 查了半天没有交叠，返回1


def check_repetitive_node(path):  # 检测path list有没有任何重复的node，有则返回0，没有返回1
    if not isinstance(path, list):  # 有非list输入，非法
        print('Error in check_repetitive_node, illegal input')
        return 1
    elif path == []:  # 空路径，无重复节点
        return 1
    else:  # 合法输入，开始判定重复节点
        bbb = dict(Counter(path))
        if [key for key, value in bbb.items() if value > 1] == []:
            return 1  # 查了半天没有重复节点，返回1
        else:
            return 0


# 利用Yen方法，得到以src为起始点，des为终点的K条最短路径
def Yen_KShortestPath(src, des, k, vectors, graph):  # 源点、宿点、路径数、节点数、图
    spath_pool = []  # shortest path pool
    bupath_pool = []  # backup path pool
    graphc = deepcopy(graph)
    sp_cnt = 0

    sptree = Dijkstra_Simpletree(vectors, graphc, src)  # 求得以start为起始点的最短路径树
    sp = calculate_shortestpath(src, des, sptree, vectors)  # 求得以start到des的单条最短路径
    jumpcnt = len(sp)  # 跳数
    dist = distcal(sp, graphc)  # 距离
    sp_cnt = sp_cnt + 1
    spath_pool.append((dist, jumpcnt, sp))  # 距离、跳数、路径list

    while sp_cnt < k:  # 只要最短路径树还不够k个，则必须继续寻找
        targetpath = spath_pool[sp_cnt - 1][2]  # 基于spath_pool中的最差路径找偏离路径
        if targetpath == [0, 3, 6, 7, 4, 5, 8]:  # sp_cnt == 5:  #
            aaaaa = 1
        jumpcnt = len(targetpath)  # 跳数
        dist = distcal(targetpath, graphc)  # 距离
        updated = 0  # 路径更新指示，指本次迭代是否找到新的有效的偏离路径送放入bupath中
        path_recal = 0  # 偏离点重计算指示，1为重新计算偏离点

        i = 0
        while i < jumpcnt - 1:  # 分离点可以是除宿点之外的所有点，遍历所有可能的分离点

            breaknode = targetpath[i]  # 设定分离点

            # if targetpath == [0,1,2,5,4,7,8] and breaknode == 4:  # sp_cnt == 5:  #and breaknode == 4
            #   aaaaa = 1
            #  修改拓扑，将上一条最短edge砍断
            if path_recal == 0:  # 如果不是重计算的分离点，则正常修改拓扑，删除1个edge
                graphch = deepcopy(graphc)  # 复制拓扑
                graphch[targetpath[i]][targetpath[i + 1]] = _  # 修改拓扑，进行路径偏离
            elif path_recal == 1:  # 如果是分离点重计算，则图的修改多删除路径
                path_recal = 0  # 已经用完了这个数值，清零即可
                # graphch = graphch  # 拓扑修改在下面已经做完了
            else:
                print('ERROR in Yen_KShortestPath')

            #  基于新图求dijkstra，得到分离点breaknode到宿点的最优路径
            temptree = Dijkstra_Simpletree(vectors, graphch, breaknode)  # 求得以偏离点breaknode为起始点的最短路径树
            newpath2 = calculate_shortestpath(breaknode, des, temptree, vectors)  # 求得以偏离点breaknode到des的单条最短路径
            #  如果偏离路径不存在（无法到达），newpath2就是[]
            if newpath2 == []:
                i = i + 1
                continue  # 偏离路径不存在，跳出这个分离点i，不管它了

            newpath1 = targetpath[0:i + 1]  # 从起始点0到偏离点i的完整路径
            newpath = newpath1 + newpath2[1:]  # 合并形成新的偏离路径,小心偏离点重合，所以删除newpath2的1个起始点

            #  计算确认分立前后的路径不包含重复edge，但允许反向edge
            if check_repetitive_edge(newpath2, newpath1):  # 检测newpath1与newpath2有没有任何重叠edge，有交叠则返回0，没有交叠返回1

                if check_repetitive_node(newpath):  # 检查新生成路径里是否有重复节点。有重复节点则返回0，没有返回1
                    #  路径有效时则与bupath查重
                    newdata = (distcal(newpath, graphc), len(newpath), newpath,)  # 形成元组
                else:
                    # 如果路径里有重复节点，则此事不算完，重新删除这个偏离edge，重新计算分离点i的偏离路径！
                    updated = 0
                    path_recal = 1  # 偏离点i的路径重计算
                    # 删除这次的不合理（导致重复）偏离edge，等待下次重新计算
                    graphch[newpath[i]][newpath[i + 1]] = _  # 修改拓扑，准备进行多次路径偏离
                    # i = i 下次循环还是处理偏离点i
                    continue
            else:
                # 如果路径里有重复edge，则此事不算完，重新删除这个偏离edge，重新计算分离点i的偏离路径！
                updated = 0
                path_recal = 1  # 偏离点i的路径重计算
                # 删除这次的不合理（导致重复）偏离edge，等待下次重新计算
                graphch[newpath[i]][newpath[i + 1]] = _  # 修改拓扑，准备进行多次路径偏离
                # i = i 下次循环还是处理偏离点i
                continue

            if newdata not in bupath_pool and newdata not in spath_pool:  # 如果与现有的bupath、spath库中没有重复，则加入backup path
                updated = 1
                bupath_pool.append(newdata)  # 距离、跳数、路径list
            else:  # 如果搜索出重复路径，则此事不算完，重新删除这个偏离edge，重新计算分离点i的偏离路径！
                updated = 0
                path_recal = 1  # 偏离点i的路径重计算，下次for循环重新算
                # 删除这次的不合理（导致重复）路径，等待下次重新计算
                graphch[newpath[i]][newpath[i + 1]] = _  # 修改拓扑，进行多次路径偏离
                # i = i 下次循环还是处理偏离点i
                continue

        # 完成了一次次优路径搜索，要在bu中剥离出最短路径，作为本次计算的结果送入spath_pool
        # 进行bupath排序，将最近、跳数最小的路径排在前面
        bupath_pool = sorted(bupath_pool, key=lambda temp: (temp[0], temp[1]))  # sort by dist first and then hops
        if updated == 1:  # 如果本次搜索发现新的有效偏离路径且已存入bupath_pool，则排序后从bupath_pool剔除最优路径，并存入spath_pool
            spath_pool.append(bupath_pool[0])
            bupath_pool.pop(0)
            sp_cnt = sp_cnt + 1  # 最短路径又新增一员大将
        elif updated == 0 and len(bupath_pool) > 0:  # 如果本次搜索没有发现任何新的有效偏离路径，且bupath中不为空，则把bupath中的最优路径放到sppath中
            spath_pool.append(bupath_pool[0])
            bupath_pool.pop(0)
            sp_cnt = sp_cnt + 1  # 最短路径又新增一员大将
        elif updated == 0 and len(bupath_pool) == 0:  # 如果本次搜索没有发现任何新的有效偏离路径，且bupath1已空，终止while搜索，把所有的备选路径按路径长度顺序放进sp中
            spath_pool = spath_pool + bupath_pool
            if len(spath_pool) > k:  # 逻辑无意义，但暂时保留
                return spath_pool[0:k]
            else:
                return spath_pool
    return spath_pool

def dst_addto_bt(dst, bt, network):
    # 本函数用于将DST业务组的全部业务翻译到bt业务组中去，一般用于MPSP算法前的业务处理
    btflowcnt = len(bt.tra)  # 得到bt业务中已有的业务数
    dstflowcnt = len(dst.tra)  # 得到待转换的dst业务数
    if dstflowcnt == 0:
        return bt
    #for i in range(dstflowcnt):  # 把dst业务一个一个搬移到bt中去
        # 建立虚拟的bt业务类
    for i in range(dstflowcnt):  # 逐一将dst的traffic类实例专为bt traffic类实例
        temp = band_e2e_traffic_Class(network.tlmax, network.vec_cnt, dst.tra[i].srcID, dst.tra[i].destID,
                                      dst.tra[i].sslot, dst.tra[i].eslot, dst.tra[i].weight, dst.tra[i].pcnt,
                                       dst.tra[i].bandwidth, dst.tra[i].debound)
        # 把dst的业务类逐个放入bt中
        bt.tra.append(temp)

    # 把dst group的其他信息存入bt group中，bt group的总体信息要更新
    bt.srcID = bt.srcID+dst.srcID
    bt.destID = bt.destID+dst.destID
    bt.sslot = bt.sslot+dst.sslot
    bt.eslot = bt.eslot+dst.eslot
    bt.weight = bt.weight+dst.weight
    bt.bandwidth = bt.bandwidth+dst.bandwidth
    bt.debound = bt.debound+dst.debound
    bt.tra_cnt = bt.tra_cnt+dst.tra_cnt
    bt.group_accept = bt.group_accept + dst.group_accept
    bt.group_profit = bt.group_profit + dst.group_profit
    return bt

def bt_shearto_dst(dst, bt, network, bt_tracnt, dst_tracnt):
    # 本函数用于将bt业务组中最后dst_tracnt个业务翻译并剪切到dst业务组中去，一般用于MPSP算法后的业务处理
    """
    filetest = open('siminf.txt', 'a')
    if len(dst.tra) != dst_tracnt:
        filetest.write('ERROR in bt_shearto_dst, dst traffic number error!')
        return 'ERROR'
    if len(bt.tra) != bt_tracnt:
        filetest.write('ERROR in bt_shearto_dst, bt traffic number error!')
        return 'ERROR'
    filetest.close()
    """

    # 开始逐业务地从bt中copy到dst中
    for i in range(bt_tracnt-dst_tracnt, bt_tracnt):  # 将bt业务最后dst_tracnt个业务的优化后分配信息存入dst对应的业务类中
        aaa = i - bt_tracnt + dst_tracnt
        dst.tra[i - bt_tracnt + dst_tracnt].accept = copy.deepcopy(bt.tra[i].accept)  # accept拷贝
        dst.tra[i - bt_tracnt + dst_tracnt].optresult = copy.deepcopy(bt.tra[i].optresult)  # opresult拷贝，其内信息为业务的在每个时片、路径下的带宽分配

        # [x[bt.tra[i].srcID][bt.tra[i].destID] for x in network.mp_dist] 中，取值的维度是后两个维度，即srcID与destID
        mp_dist_list = [x[bt.tra[i].srcID][bt.tra[i].destID] for x in network.mp_dist]  # 从network中取出多路径的传播距离，list，对于不存在的路径，其值为0
        mp_hops_list = [x[bt.tra[i].srcID][bt.tra[i].destID] for x in network.mp_hops]  # 从network中取出多路径的跳数，list，对于不存在的路径，其值为0

        # dst更新1个业务后，重新计算这个业务的多径传输下的每条路径的端到端时延并存入dst中的mpe2e_delay[p][t]
        dst.tra[i - bt_tracnt + dst_tracnt].cal_mpe2e_delay(mp_dist_list, mp_hops_list, network.lightspeed)

    # 开始将业务group的group_accept、group_profit从bt复制到dst中
    dst.group_accept = copy.deepcopy(bt.group_accept[(bt_tracnt-dst_tracnt):])
    dst.group_profit = copy.deepcopy(bt.group_profit[(bt_tracnt-dst_tracnt):])

    # 开始将业务group bt中删除dst的信息
    del bt.group_accept[-dst_tracnt:]
    del bt.group_profit[-dst_tracnt:]
    del bt.bandwidth[-dst_tracnt:]
    del bt.debound[-dst_tracnt:]
    del bt.destID[-dst_tracnt:]
    del bt.srcID[-dst_tracnt:]
    del bt.sslot[-dst_tracnt:]
    del bt.eslot[-dst_tracnt:]
    del bt.weight[-dst_tracnt:]
    del bt.tra[-dst_tracnt:]
    bt.tra_cnt = len(bt.tra)

    return bt, dst

def bt_copyto_dst(dst, bt, network, bt_tracnt, dst_tracnt):  # 老函数，不可直接使用，需要修改！
    # 本函数用于将bt业务组中最后dst_tracnt个业务翻译到dst业务组中去
    if len(dst.tra) != dst_tracnt:
        print('ERROR in bt_copyto_dst, dst traffic number error!')
        return 'ERROR'
    if len(bt.tra) != bt_tracnt:
        print('ERROR in bt_copyto_dst, bt traffic number error!')
        return 'ERROR'

    # 开始逐业务地从bt中copy到dst中
    for i in range(bt_tracnt-dst_tracnt, bt_tracnt):  # 将bt业务最后dst_tracnt个业务的优化后分配信息存入dst对应的业务类中
        dst.tra[i - bt_tracnt+dst_tracnt].accept = copy.deepcopy(bt.tra[i].accept)
        dst.tra[i - bt_tracnt+dst_tracnt].optresult = copy.deepcopy(bt.tra[i].optresult)

        # [x[bt.tra[i].srcID][bt.tra[i].destID] for x in network.mp_dist] 中，取值的维度是后两个维度，即srcID与destID
        mp_dist_list = [x[bt.tra[i].srcID][bt.tra[i].destID] for x in network.mp_dist]  # 取出多路径的传播距离，list
        mp_hops_list = [x[bt.tra[i].srcID][bt.tra[i].destID] for x in network.mp_hops]  # 取出多路径的跳数，list
        dst.tra[i - bt_tracnt+dst_tracnt].cal_mpe2e_delay(mp_dist_list, mp_hops_list, network.lightspeed)  # dst更新1个业务后，重新计算这个业务的多径传输下的每条路径的端到端时延
    return dst


def check_dst_profit(dst: DSTrafficGroupClass, network):  # network is TopoClass
    # 检查MPSP中DST业务被当成BT业务，进行多径并行传输后，这些路径是否满足DST业务的时延要求、抖动要求。若不满足，则取消业务收益。
    # 本函数返回被取消的总收益，以及被更正的DST业务组（DSTrafficGroupClass）。
    dstflowcnt = len(dst.tra)
    # 逐业务、逐路径、逐时片地核对是否满足时延要求

    pathtoolang_tra = [0 for i in range(dstflowcnt)]  # 初始化时延过大的失效业务index，失效为1，有效为0
    pathjitter_tra = [0 for i in range(dstflowcnt)]  # 初始化抖动过大的失效业务index，失效为1，有效为0

    # 逐业务检查时延是否合规
    for i in range(dstflowcnt):
        for p in range(dst.pcnt):
            for t in range(network.tlmax):
                if dst.tra[i].mpe2e_delay[p][t] != float('inf') and dst.tra[i].mpe2e_delay[p][t] >= dst.tra[i].debound:  # 如果1个时片内1条路径时延过大(但未到无穷大)，则标记此业务失效！
                    # 当根本没走这条路径时，mpe2e_delay[p][t]为inf
                    pathtoolang_tra[i] = 1

    # 逐业务检查抖动是否合规
    for i in range(dstflowcnt):
        for t in range(dst.tra[i].sslot, dst.tra[i].eslot-1):  # 检查sslot(含)到eslot(不含)的抖动情况
            mindelay1 = float('inf')
            maxdelay1 = 0
            mindelay2 = float('inf')
            maxdelay2 = 0
            # 搜索两个时片下每个路径的有效性
            for p in range(dst.pcnt):
                # 更新时片t的最小时延路径
                if dst.tra[i].mpe2e_delay[p][t] > 0 and dst.tra[i].mpe2e_delay[p][t] < mindelay1:
                    mindelay1 = dst.tra[i].mpe2e_delay[p][t]
                # 更新时片t的最大时延路径
                if dst.tra[i].mpe2e_delay[p][t] != float('inf') and dst.tra[i].mpe2e_delay[p][t] > maxdelay1:
                    maxdelay1 = dst.tra[i].mpe2e_delay[p][t]

                # 更新时片t+1的最小时延路径
                if dst.tra[i].mpe2e_delay[p][t+1] > 0 and dst.tra[i].mpe2e_delay[p][t+1] < mindelay2:
                    mindelay2 = dst.tra[i].mpe2e_delay[p][t+1]
                # 更新时片t+1的最大时延路径
                if dst.tra[i].mpe2e_delay[p][t+1] != float('inf') and dst.tra[i].mpe2e_delay[p][t+1] > maxdelay2:
                    maxdelay2 = dst.tra[i].mpe2e_delay[p][t+1]

            # 如果2个时片间有效路径抖动过大，则标记此业务失效！
            if abs(mindelay1 - maxdelay2) > dst.tra[i].ji_bound or abs(mindelay2 - maxdelay1) > dst.tra[i].ji_bound or \
               abs(mindelay1 - maxdelay1) > dst.tra[i].ji_bound or abs(mindelay2 - maxdelay2) > dst.tra[i].ji_bound:
                    pathjitter_tra[i] = 1

    # 如果pathtoolang_tra为1或者pathjitter_tra为1，且accept为1，则此业务的收益要被回收
    cancellation_income = 0
    for i in range(dstflowcnt):
        if (pathtoolang_tra[i] == 1 or pathjitter_tra[i] == 1) and dst.tra[i].accept == 1:
            cancellation_income = cancellation_income + dst.tra[i].weight * dst.tra[i].bandwidth * (dst.tra[i].eslot - dst.tra[i].sslot)

    # 修改调整dst.tra业务的信息，把不满足时延或抖动要求的业务accept清0
    for i in range(dstflowcnt):
        if (pathtoolang_tra[i] == 1 or pathjitter_tra[i] == 1) and dst.tra[i].accept == 1:
            dst.tra[i].accept = 0  # 更新具体业务接纳情况
            dst.group_accept[i] = 0  # 更新group接纳情况
            dst.group_profit[i] = 0  # 更新group业务收益

    return cancellation_income, dst


def cal_path_e2e_delay(net,  # SimNetwork
                       path_dist: float,
                       path_hop: int,
                       bandwidth: float or int,
                       filetest: Optional[Any]):  # 计算每一条路径的端到端时延，传入距离、跳数、光速、带宽

    if path_dist <= 0 or path_hop <= 1 or bandwidth <= 0:
        filetest.write('\n ERROR in cal_path_e2e_delay, illegal input, path_dist is {} path_hopis {} bandwidth is {}'.format(path_dist, path_hop, bandwidth))
        print('\n ERROR in cal_path_e2e_delay, illegal input, path_dist is {} path_hopis {} bandwidth is {}'.format(path_dist, path_hop, bandwidth))
        return -1  # 只需要报错就好，这个问题不需要时延系统管，是路径资源分配的问题
    else:
        e2e_delay = path_dist / net.LIGHTSPEED + ((2 * path_hop - 1) * net.MAXPLEN + net.LEAKEY_BUCKET_LEN) / bandwidth  # 单路径的端到端时延
        return e2e_delay


def check_oneslot_e2edelay(tra: OneSlotTra,
                           net,  # SimNetwork
                           filetest: Optional[Any]
                           ):  # 检查1个单时片业务是否满足端到端时延要求

    # 逐路径检查所有走过的路径的端到端时延是否合规
    for p in range(tra.pcnt):
        if tra.optresult[p] > 0:
            path_dist = net.network.mp_dist[p][tra.srcID][tra.destID]  # 路径距离(Unit km)
            path_hop = net.network.mp_hops[p][tra.srcID][tra.destID]  # 路径跳数
            e2e_delay = cal_path_e2e_delay(net, path_dist, path_hop, tra.optresult[p], filetest)
            if e2e_delay > tra.debound:  # 如果算出来的1条路径端到端时延不满足业务需求，则报错
                return 0  # 返回0，意味着不满足要求
    return 1  # 满足端到端时延要求，返回1


def check_adjslot_jitter(tra, #: Delay_traffic_Class,
                         now: int,  # 当前时片(实际使用时+1)
                         net,  # SimNetwork
                         filetest: Optional[Any]
                         ):  # 检查最后1或2个单时片业务是否满足时延抖动要求
    if tra.ji_bound == float('inf'):
        return 1  # 如果时延抖动需求无穷大，那么直接返回满足抖动要求即可

    # 计算now时片下的optresult中，每1路的端到端时延
    e2e_delay_now = [-1 for p in range(tra.pcnt)]  # 初始化，默认-1为此路径没有走
    delay_now_min = float('inf')
    delay_now_max = 0
    for p in range(tra.pcnt):
        if tra.optresult[p][now-tra.sslot] > 0:  # 如果业务走了path p，则计算这条路径的时延
            edgeseq = net.network.mp_pool[p][tra.srcID][tra.destID]
            path_dist = net.network.mp_dist[p][tra.srcID][tra.destID]  # 路径距离(Unit km)
            path_hop = net.network.mp_hops[p][tra.srcID][tra.destID]  # 路径跳数
            e2e_delay_now[p] = cal_path_e2e_delay(net, path_dist, path_hop, tra.optresult[p][now-tra.sslot], filetest)  # 计算路径时延
            if delay_now_min > e2e_delay_now[p]:
                delay_now_min = e2e_delay_now[p]
            if delay_now_max < e2e_delay_now[p]:
                delay_now_max = e2e_delay_now[p]
    jitter_now = abs(delay_now_max - delay_now_min)

    if jitter_now > tra.ji_bound:  # 如果本时片的多径抖动就已经超过限制，则返回0
        return 0

    # 计算now-1时片下(如果有)的optresult中，每1路的端到端时延
    if now-tra.sslot > 0:  # 如果上一个时片确实存在
        e2e_delay_past = [-1 for p in range(tra.pcnt)]  # 初始化，默认-1为此路径没有走
        delay_past_min = float('inf')
        delay_past_max = 0
        for p in range(tra.pcnt):
            if tra.optresult[p][now-tra.sslot-1] > 0:  # 如果上一个时片中，业务走了path p，则计算这条路径的时延
                edgeseq = net.network.mp_pool[p][tra.srcID][tra.destID]
                path_dist = net.network.mp_dist[p][tra.srcID][tra.destID]  # 路径距离(Unit km)
                path_hop = net.network.mp_hops[p][tra.srcID][tra.destID]  # 路径跳数
                e2e_delay_past[p] = cal_path_e2e_delay(net, path_dist, path_hop, tra.optresult[p][now-tra.sslot-1] , filetest)  # 计算路径时延
                if delay_past_min > e2e_delay_past[p]:
                    delay_past_min = e2e_delay_past[p]
                if delay_past_max < e2e_delay_past[p]:
                    delay_past_max = e2e_delay_past[p]
        jitter_past = abs(delay_past_max - delay_past_min)

        if jitter_past > tra.ji_bound:  # 如果上一时片的多径抖动就已经超过限制，则返回0，理论上这是不合理的，因为上一时片理论上已经被检验过了
            return 0

        if abs(delay_past_max - delay_now_min) > tra.ji_bound or abs(delay_now_max - delay_past_min) > tra.ji_bound:  # 如果2时片的抖动超过限制，则返回0
            return 0  # 加abs的原因是，如果有的时片没有任何业务传输，则认为，此时片时延无穷大，此时min是inf，可用ABS方法判定抖动超标

    return 1  # 至此认为满足端到端时延抖动要求，返回1

'''
def check_dst_profit(dst, network):
    # check dst 多径并行传输是否满足dst的时延要求，未来要看抖动要求。
    dstflowcnt = len(dst.tra)
    # 逐业务、逐路径、逐时片地核对是否满足时延要求

    pathtoolang_tra = [0 for i in range(dstflowcnt)]  # 初始化时延过大的失效业务index，失效为1
    for i in range(dstflowcnt):
        for p in range(dst.pcnt):
            for t in range(network.tlmax):
                if dst.tra[i].mpe2e_delay[p][t] > dst.tra[i].debound:  # 如果1个时片内1条路径时延过大，则标记此路径不满足条件
                    # 当根本没走这条路径时，mpe2e_delay[p][t]为-1
                    pathtoolang_tra[i] = 1

    # 对于每个失效业务，如果failed_tra为1且accept为0，则此业务的收益要被回收
    cancellation_income = 0
    for i in range(dstflowcnt):
        if pathtoolang_tra[i] == 1 and dst.tra[i].accept == 1:
            cancellation_income = cancellation_income + dst.tra[i].weight * dst.tra[i].bandwidth * (dst.tra[i].eslot - dst.tra[i].sslot)
    return cancellation_income, dst
'''
'''
network.tlmax, network.vec_cnt, dst.tra[i].srcID, dst.tra[i].destID,
                                       dst.tra[i].sslot, dst.tra[i].eslot, dst.tra[i].weight, dst.tra[i].pcnt,
                                       dst.tra[i].bandwidth, dst.tra[i].debound
'''
# 固定map图
def map():
    map = [[_, _, _, _, _, _],
           [_, _, 2, 3, _, 7],
           [_, 2, _, _, 2, _],
           [_, 3, _, _, _, 5],
           [_, _, 2, _, _, 3],
           [_, 7, _, 5, 3, _]
           ]
    # destID    0  1  2  3  4    sourceID
    map = [[_, 2, _, _, _],  # 0
           [2, _, 1, _, _],  # 1
           [_, 2, _, 3, _],  # 2
           [_, _, 2, _, 3],  # 3
           [_, _, _, 2, _]  # 4
           ]

    s, e = input("输入起点和终点：").split()
    dis, road = Dijkstra_Simple(5, map, int(s), int(e))
    print("最短距离：", dis)
    print("最短路径：", road)


'''
# 输入边关系构造map图
def createmap():
    a, b = input("输入节点数和边数：").split()
    n = int(a)
    m = int(b)
    map = [[_ for i in range(n + 1)] for j in range(n + 1)]
    for i in range(m + 1):
        x, y, z = input("输入两边和长度：").split()
        point = int(x)
        edge = int(y)
        map[point][edge] = float(z)
        map[edge][point] = float(z)
    s, e = input("输入起点和终点：").split()
    start = int(s)
    end = int(e)
    dis, road = Dijkstra(n, m, map, start, end)
    print("最短距离：", dis)
    print("最短路径：", road)
'''

if __name__ == '__main__':
    # map()

    #a = check_exist(1, 2, [1, 2, 3, 4, 5])
    #b = 1

    #graph = ManhattanTopoClass(9, 3, 3, 0, 0, 10, 10)
   # graph.dist_mat[0][1] = _
   # graph.dist_mat[0][3] = _
    '''
    graph.dist_mat[2][6] = _
    graph.dist_mat[5][6] = _
    graph.dist_mat[7][6] = _
    graph.dist_mat[10][6] = _
    graph.dist_mat[3][7] = _
    graph.dist_mat[9][10] = _    
    '''

    #   atree =  Dijkstra_Simpletree(12, graph.dist_mat, 0)
    #   bbb = calculate_shortestpath(0, 11, atree, 12)

    #   def Yen_KShortestPath(src, des, k, vectors, graph):
    #ccc = Yen_KShortestPath(0, 8, 5, 9, graph.dist_mat)

    #path = [ccc[l][2] for l in range(len(ccc))]  # 提取计算好的(多条)路径
    #test = 1

    filetest = 5



