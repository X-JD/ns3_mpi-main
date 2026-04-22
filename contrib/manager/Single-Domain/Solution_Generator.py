import numpy as np

def Traffic_Time(num_traffic: int, max_time: int, filename: str = 'onofftime.txt'):
    """
    读取业务开关时间文件，生成每10s的业务开关状态表OnOffTable。
    :param num_traffic: 读取的业务总数
    :param filename: 业务开关时间文件名，默认为'onofftime.txt'
    :return: OnOffTable，形状为(num_traffic, T)，T为最大时间/10
    """
    onoff_list = []
    #max_time = 0
    # 读取前num_traffic行
    with open(filename, 'r') as f:
        for idx, line in enumerate(f):
            if idx >= num_traffic:
                break
            times = list(map(int, line.strip().split()))
            onoff_list.append(times)
            if times:
                max_time = max(max_time, max(times))
    if max_time == 0:
        return np.zeros((num_traffic, 1), dtype=int)
    T = max_time // 10 + 1
    OnOffTable = np.zeros((num_traffic, T), dtype=int)
    for i, times in enumerate(onoff_list):
        # times: [off1, on1, off2, on2, ...]
        status = 1  # 第一个时间为开启
        for j in range(len(times)):
            t = times[j]
            t_idx = t // 10
            if j == len(times) - 1:
                # 最后一段，若为on则持续到末尾
                if status == 0:
                    # 最后一个是off，直接break
                    break
                else:
                    OnOffTable[i, t_idx:] = 1
            else:
                next_t = times[j + 1]
                next_t_idx = next_t // 10
                if status == 0:
                    # off到on，下一段是开启
                    status = 1
                else:
                    # on到off，下一段是关闭
                    OnOffTable[i, t_idx:next_t_idx] = 1
                    status = 0
    return OnOffTable 

OnOffTable = Traffic_Time(10, 1000)
print(OnOffTable)