"""
Information:
 @author   : plliu
 @contact  : plliu@tju.edu.cn
 @version  : 0.1
 @intro    : Create the class of network topology
 @file     : TopoClass.py
 @time     : 2021/10/18
 @loac     : BJ THU
"""
from dijkstra import Dijkstra_Simpletree, calculate_shortestpath, Yen_KShortestPath
from Topo_Generator_Class import ManhattanTopoClass
import logging

logger = logging.getLogger('LBBD_Interface')

# 定义不可达距离
_ = float('inf')  # _ 为inf正无穷大


class TopoClass:
    # the number of nodes in topo
    vec_cnt = 5

    # the number of k shortest path
    kcnt = 5

    # the source and destination node of avaliable edge，有效单向链路列表
    edge_avai = []

    # the shortest path pool
    sp_pool = []

    # the k shortest path pool
    mp_pool = []

    # the k shortest path distance 注意自己到自己的hop是1但是距离是0
    mp_dist = []

    # the k shortest path hops
    mp_hops = []

    # distance list between nodes（_ means inf)
    # destID            0  1  2  3  4    sourceID
    adk_dist_matrix = [[_, 1, 1, _, _],  # 0
                       [1, _, _, _, 1],  # 1
                       [1, _, _, 1, 1],  # 2
                       [_, _, 1, _, 1],  # 3
                       [_, 1, 1, 1, _]]  # 4
    # bandiwdth between nodes（0 means same node or not adjacent)
    # destID             0  1  2  3  4    sourceID
    bandwidth_matrix = [[0, 1, 1, 0, 0],  # 0
                        [1, 0, 0, 0, 1],  # 1
                        [1, 0, 0, 1, 1],  # 2
                        [0, 0, 1, 0, 1],  # 3
                        [0, 1, 1, 1, 0]]  # 4
    stree = []  # 初始化为空list

    tlmax = 0  # 网络仿真终止的时片号

    # stree = [[-1 for i in range(vec_cnt)] for j in range(vec_cnt)]

    # 全网链路带宽（最大）Unit Mbps
    edge_cap = 10000

    # 全网点到点距离（最长） Unit km
    edge_len = 10000

    # 信息在节点间传播速率 Unit km/s
    lightspeed = 300000

    def __init__(self, vec_cnt=0, adk_dist_matrix=None, bandwidth_matrix=None, kcnt=1, tlmax=10, edge_cap=20000, edge_len=10000, lightspeed = 300000,access_cap=1600):  # 每个实例对象创建时，该方法内的代码无须调用就会自动运行
        self.vec_cnt = vec_cnt
        self.adk_dist_matrix = adk_dist_matrix
        self.bandwidth_matrix = bandwidth_matrix
        self.kcnt = kcnt
        self.tlmax = tlmax  # (此处设置对topo来说无用，顶层还会按需修改)
        self.edge_cap = edge_cap
        self.edge_len = edge_len
        self.lightspeed = lightspeed
        self.access_cap = access_cap

        logger.debug('开始初始化 TopoClass 实例，节点数: %d', vec_cnt)
        if self.vec_cnt > 0 and adk_dist_matrix is not None and bandwidth_matrix is not None:
            try:
                self.shortest_tree()  # 计算最短路径树
                self.edgelist()  # 计算有效的单向链路列表（相邻节点）
                self.shortest_path_pool()  # 记录所有源宿点最短路径并保存,待查
                self.Kshortest_path_pool()  # 计算k条相交最短路径，存入mp_pool中待查
                logger.debug('TopoClass 实例初始化完成')
            except Exception as e:
                logger.error('TopoClass 实例初始化失败: %s', str(e))
                raise

    def initw(self):
        logger.debug('开始初始化最短路径树')
        self.stree = [[-1 for i in range(self.vec_cnt)] for j in range(self.vec_cnt)]
        logger.debug('最短路径树初始化完成')

    def shortest_tree(self):
        logger.debug('开始计算最短路径树')
        if self.adk_dist_matrix is None:
            logger.error('邻接距离矩阵为空，计算最短路径树失败')
            return 'failed matric'
        else:
            self.initw()  # 初始化stree
            for i in range(self.vec_cnt):  # i为树的起始节点，start
                logger.debug('正在计算以节点 %d 为根的最短路径树', i)
                self.stree[i] = Dijkstra_Simpletree(self.vec_cnt, self.adk_dist_matrix, i)  # i为树的起始节点，start
            logger.debug('所有最短路径树计算完成')

    # provide avaliable edge sequence from topo, [[src1,des1],[src2,des2],...]
    def edgelist(self):
        logger.debug('开始计算有效的单向链路列表')
        self.edge_avai = []  # 初始化有效单向链路列表
        for i in range(self.vec_cnt):
            for j in range(self.vec_cnt):
                if self.adk_dist_matrix[i][j] < float('inf') and self.bandwidth_matrix[i][j] > 0:
                    self.edge_avai.append([i, j])
        logger.debug('有效的单向链路列表计算完成，链路数量: %d', len(self.edge_avai))

    def shortest_path_pool(self):
        logger.debug('开始初始化最短路径库')
        # 初始化最短路径库
        self.sp_pool = [[[] for j in range(self.vec_cnt)] for i in
                        range(self.vec_cnt)]  # i means source and j means dest
        for i in range(self.vec_cnt):  # 源点
            for j in range(self.vec_cnt):  # 宿点
                logger.debug('正在计算从节点 %d 到节点 %d 的最短路径', i, j)
                path = calculate_shortestpath(i, j, self.stree[i], self.vec_cnt)
                self.sp_pool[i][j] = path
                # sp_pool[i][j] means the shortest path list for source ID i and dest ID j
        logger.debug('最短路径库初始化完成')

    def Kshortest_path_pool(self):
        logger.debug('开始初始化K最短路径库')
        # 初始化K最短路径库
        self.mp_pool = [[[[] for j in range(self.vec_cnt)] for i in
                        range(self.vec_cnt)] for k in range(self.kcnt)]  # k means SP's seq, i means sourceID and j means destID
        self.mp_dist = [[[[] for j in range(self.vec_cnt)] for i in
                        range(self.vec_cnt)] for k in range(self.kcnt)]  # k means SP's seq, i means sourceID and j means destID
        self.mp_hops = [[[[] for j in range(self.vec_cnt)] for i in
                        range(self.vec_cnt)] for k in range(self.kcnt)]  # k means SP's seq, i means sourceID and j means destID

        for i in range(self.vec_cnt):  # 源点
            for j in range(self.vec_cnt):  # 宿点
                logger.debug('正在计算从节点 %d 到节点 %d 的 %d 条最短路径', i, j, self.kcnt)
                temp = Yen_KShortestPath(i, j, self.kcnt, self.vec_cnt, self.adk_dist_matrix)  # 返回（距离、跳数、路径）组成的list，1条路径都没有则返回(0,0,[])
                path = [temp[l][2] for l in range(len(temp))]  # 提取计算好的(多条)路径，如果本来1条路径都没有，则path为[[]]
                distcnt = [temp[l][0] for l in range(len(temp))]# 提取计算好的(多条)路径传播长度，如果本来1条路径都没有，则dist为[0]
                hopcnt = [temp[l][1] for l in range(len(temp))]# 提取计算好的(多条)路径跳数，如果本来1条路径都没有，则hop为[0]


                for k in range(self.kcnt):  # 保存k条最短路径
                    if path == [[]]:  # 如果一条路径都没有，全部置[]
                        self.mp_pool[k][i][j] = []  # 没有路径时，此多径保存为[]
                        self.mp_dist[k][i][j] = 0  # 没有路径时，此路径长度保存为0
                        self.mp_hops[k][i][j] = 0  # 没有路径时，此路径跳数保存为0
                    else:
                        if k >= len(path):
                            self.mp_pool[k][i][j] = []  # 没有路径时，此多径保存为[]
                            self.mp_dist[k][i][j] = 0  # 没有路径时，此路径长度保存为0
                            self.mp_hops[k][i][j] = 0  # 没有路径时，此路径跳数保存为0
                        else:
                            self.mp_pool[k][i][j] = path[k]
                            self.mp_dist[k][i][j] = distcnt[k]
                            self.mp_hops[k][i][j] = hopcnt[k]
        logger.debug('K最短路径库初始化完成')

    def display(self):
        logger.debug('开始显示拓扑信息')
        print(self.vec_cnt)
        print(self.stree)
        logger.debug('拓扑信息显示完成')


if __name__ == '__main__':
    # self-test code
    print('test start')

    # distance list between nodes（0 means same node， 999 means not adjacent)
    # destID              0  1  2  3  4    sourceID
    adk_dist_matrix = [[_, 2, 1, _, _],  # 0
                       [2, _, _, _, 1],  # 1
                       [1, _, _, 3, 1],  # 2
                       [_, _, 3, _, 1],  # 3
                       [_, 1, 1, 1, _]]  # 4

    # bandiwdth between nodes（0 means same node or not adjacent)
    # destID               0  1  2  3  4    sourceID
    bandwidth_matrix = [[0, 1, 1, 0, 0],  # 0
                        [1, 0, 0, 0, 1],  # 1
                        [1, 0, 0, 1, 1],  # 2
                        [0, 0, 1, 0, 1],  # 3
                        [0, 1, 1, 1, 0]]  # 4
    a = TopoClass(5, adk_dist_matrix, bandwidth_matrix)
    print(len(a.edge_avai))
    c = bandwidth_matrix[3]

    for [srcID, destID] in a.edge_avai:  # 所有带宽非0、距离非inf的单向edge的数量
        print([srcID, destID])

    ccc = a.sp_pool[3][4]
    # a.vec_cnt = 5
    # a.shortest_tree()
    a.display()

    graph = ManhattanTopoClass(12, 3, 4, 0, 0, 10, 10)
    graph.dist_mat[0][1] = float('inf')
    graph.dist_mat[0][4] = float('inf')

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
    ccc = Yen_KShortestPath(0, 11, 15, 12, graph.dist_mat)

    topo = TopoClass(12, graph.dist_mat, graph.band_mat, 5)
    abc = topo.mp_pool[1][0][0]
    test = 1
