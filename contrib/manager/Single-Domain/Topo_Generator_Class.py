"""
Information:
 @author   : plliu
 @contact  : plliu@tju.edu.cn
 @version  : 0.1
 @intro    : Create the class of network topo generator
 @file     : Topo_Generator_Class.py
 @time     : 2021/10/22
 @loac     : BJ THU
"""
from math import floor
import random

# 定义不可达距离
_ = float('inf')  # _ 为inf正无穷大


class TopoBaseClass:
    # the number of nodes
    vec_cnt = 0
    dist_mat = []  # 距离矩阵,可直接指定
    band_mat = []  # 带宽矩阵，可直接指定

    def __init__(self, vec_cnt=0, dist_mat=None, band_mat=None):  # 每个实例对象创建时，该方法内的代码无须调用就会自动运行
        self.vec_cnt = vec_cnt
        self.dist_mat = dist_mat
        self.band_mat = band_mat


class ManhattanTopoClass(TopoBaseClass):
    we_interconnection = 0  # 1为东西联通
    ns_interconnection = 0  # 1为南北联通
    rowcnt = 0  # 行数
    column = 0  # 列数
    bandwidth = 0
    distance = _
    vibration_en = 0  # 距离浮动使能
    vibration_range = 0.0  # 距离浮动比例，0意味着无浮动，1意味着100%范围内浮动

    def __init__(self, vec_cnt=0, rowcnt=0, column=0, we_interconnection=0, ns_interconnection=0, bandwidth=0,
                 distance=_, vibration_en=0, vibration_range=0, seed=0):
        super(ManhattanTopoClass, self).__init__(vec_cnt=vec_cnt, dist_mat=[], band_mat=[])
        self.we_interconnection = we_interconnection
        self.ns_interconnection = ns_interconnection
        self.rowcnt = rowcnt
        self.column = column
        self.bandwidth = bandwidth
        self.distance = distance
        random.seed(seed)
        self.vibration_en = vibration_en
        self.vibration_range = vibration_range
        self.topocal()

    def topocal(self):
        if self.vec_cnt == 0 or self.vec_cnt != self.rowcnt * self.column:
            return 'Error in topo calculation, vec_cnt is 0'
        else:
            self.dist_mat = [[_ for i in range(self.vec_cnt)] for j in range(self.vec_cnt)]
            self.band_mat = [[0 for i in range(self.vec_cnt)] for j in range(self.vec_cnt)]
            for i in range(self.vec_cnt):  # 对每一个源点来说
                for j in range(self.vec_cnt):  # 对每一个宿点来说
                    if i == j:
                        self.dist_mat[i][j] = _  # 不考虑自己传递给自己的情况
                        self.band_mat[i][j] = 0
                        self.dist_mat[j][i] = _  # 不考虑自己传递给自己的情况
                        self.band_mat[j][i] = 0
                    elif (i == j - 1 or i == j + 1) and floor(i / self.column) == floor(j / self.column):  # 相邻且同行
                        self.dist_mat[i][j] = self.distance * (random.uniform(1-self.vibration_range, 1) if self.vibration_en == 1 else 1)
                        self.band_mat[i][j] = self.bandwidth
                        self.dist_mat[j][i] = self.dist_mat[i][j]
                        self.band_mat[j][i] = self.band_mat[i][j]
                    elif i == j - self.column or i == j + self.column:  # 相邻且同列
                        self.dist_mat[i][j] = self.distance * (random.uniform(1-self.vibration_range, 1) if self.vibration_en == 1 else 1)
                        self.band_mat[i][j] = self.bandwidth
                        self.dist_mat[j][i] = self.dist_mat[i][j]
                        self.band_mat[j][i] = self.band_mat[i][j]

                    if self.we_interconnection == 1:  # 如果东西贯通
                        if (i == j - self.column + 1 or i == j + self.column - 1) and \
                                floor(i / self.column) == floor(j / self.column):  # 同行首尾
                            self.dist_mat[i][j] = self.distance * (random.uniform(1-self.vibration_range, 1) if self.vibration_en == 1 else 1)
                            self.band_mat[i][j] = self.bandwidth
                            self.dist_mat[j][i] = self.dist_mat[i][j]
                            self.band_mat[j][i] = self.band_mat[i][j]

                    if self.ns_interconnection == 1:  # 如果南北贯通
                        if (i == j - self.column * (self.rowcnt - 1) or i == j + self.column * (
                                self.rowcnt - 1)):  # 同列首尾
                            self.dist_mat[i][j] = self.distance * (random.uniform(1-self.vibration_range, 1) if self.vibration_en == 1 else 1)
                            self.band_mat[i][j] = self.bandwidth
                            self.dist_mat[j][i] = self.dist_mat[i][j]
                            self.band_mat[j][i] = self.band_mat[i][j]


if __name__ == '__main__':
    a = ManhattanTopoClass(15, 5, 3, 0, 0, 10, 10000, 1, 0.4, 5)
    b = 0
