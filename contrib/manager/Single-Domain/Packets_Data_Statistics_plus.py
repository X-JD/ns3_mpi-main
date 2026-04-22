import re
from collections import defaultdict
import csv
from openpyxl import Workbook
import matplotlib.pyplot as plt
import numpy as np
import pandas as pd
from openpyxl import load_workbook
import matplotlib.patches as patches
from matplotlib.colors import LinearSegmentedColormap
import cartopy.crs as ccrs
import cartopy.feature as cfeature
from scipy.stats import gaussian_kde
import random
import os
import glob
import shutil
from datetime import datetime
import json

# 设置字体
import matplotlib.font_manager as fm
font_path = '/usr/share/fonts/zh_CN/simhei.ttf'
font_prop = fm.FontProperties(fname=font_path)
plt.rcParams['font.family'] = font_prop.get_name()
plt.rcParams['axes.unicode_minus'] = False
# plt.rcParams['font.sans-serif'] = ['SimHei']  # 或 ['Microsoft YaHei']
# plt.rcParams['axes.unicode_minus'] = False

def Data_Stats(filename):
    """
    读取指定格式的统计文件，按10s统计业务流净丢包率和每个卫星设备的收发包信息，并输出每10s和总的统计结果。
    统计每个业务流的发包、收包、丢包、drop包、净丢包数据，并保存到csv文件。
    每10s的总丢包、总drop包、净丢包也保存到另一个csv文件。
    统计每个卫星的设备在10s内的发包、收包总数，并保存到sat_device_stats.csv。
    在per_flow_stats.csv的第二个sheet中，保存每个业务流的总发包数、总收包数、总丢包数、总drop数、总净丢包数（按10s时间的累加值）。
    """
     # 提取文件名（不含路径）
    base_name = os.path.basename(filename)  # '874_v4_NoneZero_system_0_12_9_MinHop_1300.txt'

    # 使用正则提取最后两个字段（匹配如 "_MinHop_1300"）
    match = re.search(r'((?:_[^_]+){4})\.txt$', base_name)
    if not match:
        print(f"⚠️ 文件名不符合预期格式: {base_name}")
        return

    suffix = match.group(1)  # e.g., "_MinHop_1300"

    # 构造输出文件名
    outfile1 = f"Statistics_874/data/per_flow_stats{suffix}.csv"
    outfile2 = f"Statistics_874/data/per_time_total_stats{suffix}.csv"
    outfile3 = f"Statistics_874/data/sat_device_stats{suffix}.csv"
    outfile4 = f"Statistics_874/data/per_flow_stats{suffix}.xlsx"
    outfile5 = f"Statistics_874/data/sat_device_stats{suffix}.xlsx"

    # 打印结果（或替换为你的处理逻辑）
    print(f"Processing {filename}")
    print(f" -> outfile1: {outfile1}")
    print(f" -> outfile2: {outfile2}")
    print(f" -> outfile3: {outfile3}")

    with open(filename, 'r', encoding='utf-8') as f:
        lines = f.readlines()

    time_re = re.compile(r"Time: (\d+)ms")
    flow_id_re = re.compile(r"Flow ID: (\d+)")
    sent_re = re.compile(r"Sent Packets: (\d+)")
    drop_re = re.compile(r"Flow ID: (\d+) DropPacketCount: (\d+)")
    received_re = re.compile(r"Received Packets: (\d+)")
    lost_re = re.compile(r"Lost Packets: (\d+)")
    node_re = re.compile(r"Node ID: (\d+)")
    device_re = re.compile(r"(GSLNetDevice|P2PNetDevice): (\d+)")
    tx_re = re.compile(r"Txcount: (\d+)")
    rx_re = re.compile(r"Rxcount: (\d+)")

    stats_per_time = []
    total_sent = 0
    total_net_lost = 0
    total_lost = 0
    total_drop = 0
    total_recv = 0
    total_device_stats = defaultdict(lambda: defaultdict(lambda: {'Txcount': 0, 'Rxcount': 0}))

    # 上一次累计值
    prev_flow_sent = defaultdict(int)
    prev_flow_lost = defaultdict(int)
    prev_flow_drop = defaultdict(int)
    prev_flow_recv = defaultdict(int)
    prev_device_tx = defaultdict(lambda: defaultdict(int))
    prev_device_rx = defaultdict(lambda: defaultdict(int))

    # 打开csv文件用于写入
    flow_csv = open(outfile1, 'w', newline='', encoding='utf-8')
    flow_writer = csv.writer(flow_csv)
    flow_writer.writerow(['Time(ms)', 'FlowID', 'Sent', 'Received', 'Lost', 'Drop', 'NetLost'])
    total_csv = open(outfile2, 'w', newline='', encoding='utf-8')
    total_writer = csv.writer(total_csv)
    total_writer.writerow(['Time(ms)', 'TotalLost', 'TotalDrop', 'NetLost'])
    satdev_csv = open(outfile3, 'w', newline='', encoding='utf-8')
    satdev_writer = csv.writer(satdev_csv)
    satdev_writer.writerow(['Time(ms)', 'NodeID', 'DeviceType', 'DeviceID', 'Txcount', 'Rxcount'])

    # 用于累计每个流的总量
    flow_total_stats = defaultdict(lambda: {'Sent': 0, 'Received': 0, 'Lost': 0, 'Drop': 0, 'NetLost': 0})

    i = 0
    n = len(lines)
    while i < n:
        # 找到一个时间区块
        line_stripped = lines[i].strip()
        time_match = time_re.match(line_stripped)
        
        # 如果不是时间行，继续查找
        if not time_match:
            i += 1
            continue
            
        cur_time = int(time_match.group(1))
        print(f"[DEBUG] 进入时间区块: {cur_time}ms @line {i}")
        flow_sent = {}
        flow_ids = set()
        flow_drop = {}
        flow_lost = {}
        flow_recv = {}
        device_stats = defaultdict(lambda: defaultdict(lambda: {'Txcount': 0, 'Rxcount': 0}))
        # 每10s统计量归零
        sent_sum = 0
        lost_sum = 0
        drop_sum = 0
        recv_sum = 0

        # 记录当前区块的起始位置
        block_start = i
        
        # 1. Clients区块，统计Sent Packets
        i += 1
        while i < n and not lines[i].strip().startswith('--------------------------------Servers'):
            l = lines[i].strip()
            # 如果遇到了下一个时间区块，回退并退出当前区块处理
            if time_re.match(l):
                i = block_start + 1
                break
            id_match = flow_id_re.match(l)
            if id_match and 'DropPacketCount' not in l:
                fid = int(id_match.group(1))
                flow_ids.add(fid)
                # 向下查找所有连续的Sent Packets并累加
                j = i + 1
                sent_sum_val = 0
                while j < n and lines[j].strip() != '' and not flow_id_re.match(lines[j].strip()) and not lines[j].strip().startswith('---'):
                    sent_match = sent_re.match(lines[j].strip())
                    if sent_match:
                        sent_sum_val += int(sent_match.group(1))
                    j += 1
                if sent_sum_val > 0:
                    flow_sent[fid] = sent_sum_val
            i += 1
            
        # 2. Servers区块，统计Received/Lost
        if i < n and lines[i].strip().startswith('--------------------------------Servers'):
            i += 1
            while i < n and not lines[i].strip().startswith('---') and not lines[i].strip().startswith('-----------------------------SatNetDevices') and not lines[i].strip().startswith('--------------------------------DropPacketCount'):
                l = lines[i].strip()
                # 如果遇到了下一个时间区块，回退并退出当前区块处理
                if time_re.match(l):
                    i = block_start + 1
                    break
                id_match = flow_id_re.match(l)
                if id_match:
                    fid = int(id_match.group(1))
                    # 向下查找Received/Lost
                    j = i + 1
                    while j < n and lines[j].strip() != '' and not flow_id_re.match(lines[j].strip()) and not lines[j].strip().startswith('---'):
                        recv_match = received_re.match(lines[j].strip())
                        lost_match = lost_re.match(lines[j].strip())
                        if recv_match:
                            flow_recv[fid] = int(recv_match.group(1))
                        if lost_match:
                            flow_lost[fid] = int(lost_match.group(1))
                        j += 1
                i += 1
                
        # 3. 设备区块 (在DropPacketCount之前)
        satdev_stats = []  # 每10s统计量
        # 查找SatNetDevices区块
        while i < n and not lines[i].strip().startswith('-----------------------------SatNetDevices-----------------------------'):
            # 如果遇到了下一个时间区块，回退并退出当前区块处理
            if time_re.match(lines[i].strip()):
                i = block_start + 1
                break
            i += 1
            
        if i < n and lines[i].strip().startswith('-----------------------------SatNetDevices-----------------------------'):
            i += 1
            # 遍历GSLNetDevices和P2PNetDevices区块
            while i < n and not lines[i].strip().startswith('--------------------------------DropPacketCount'):
                if lines[i].strip().startswith('Node ID:'):
                    node_match = node_re.match(lines[i].strip())
                    if node_match:
                        node_id = int(node_match.group(1))
                        i += 1
                        while i < n and not lines[i].strip().startswith('Node ID:') and not lines[i].strip().startswith('Time:') and not lines[i].strip().startswith('--------------------------------DropPacketCount'):
                            dev_line = lines[i].strip()
                            dev_match = device_re.match(dev_line)
                            if dev_match:
                                dev_type, dev_id = dev_match.group(1), int(dev_match.group(2))
                                i += 1
                                tx = rx = 0
                                if i < n:
                                    tx_match = tx_re.search(lines[i].strip())
                                    rx_match = rx_re.search(lines[i].strip())
                                    if tx_match:
                                        tx = int(tx_match.group(1))
                                    if rx_match:
                                        rx = int(rx_match.group(1))
                                    if not (tx_match and rx_match):
                                        if i+1 < n:
                                            tx_match2 = tx_re.search(lines[i+1].strip())
                                            rx_match2 = rx_re.search(lines[i+1].strip())
                                            if tx_match2:
                                                tx = int(tx_match2.group(1))
                                            if rx_match2:
                                                rx = int(rx_match2.group(1))
                                            if tx_match2 or rx_match2:
                                                i += 1
                                # 差分
                                tx_delta = tx - prev_device_tx[node_id][(dev_type, dev_id)]
                                rx_delta = rx - prev_device_rx[node_id][(dev_type, dev_id)]
                                satdev_stats.append((node_id, dev_type, dev_id, tx_delta, rx_delta))
                                total_device_stats[node_id][(dev_type, dev_id)]['Txcount'] += tx_delta
                                total_device_stats[node_id][(dev_type, dev_id)]['Rxcount'] += rx_delta
                                prev_device_tx[node_id][(dev_type, dev_id)] = tx
                                prev_device_rx[node_id][(dev_type, dev_id)] = rx
                            i += 1
                else:
                    i += 1
                    
        # 4. DropPacketCount区块
        while i < n and not lines[i].strip().startswith('--------------------------------DropPacketCount'):
            # 如果遇到了下一个时间区块，回退并退出当前区块处理
            if time_re.match(lines[i].strip()):
                i = block_start + 1
                break
            i += 1
            
        if i < n and lines[i].strip().startswith('--------------------------------DropPacketCount'):
            i += 1
            while i < n and not lines[i].strip().startswith('---') and not lines[i].strip().startswith('Time:'):
                l = lines[i].strip()
                drop_match = drop_re.match(l)
                if drop_match:
                    fid, drop = int(drop_match.group(1)), int(drop_match.group(2))
                    # 记录当前drop包数
                    flow_drop[fid] = drop
                i += 1
                
        # 统计每个流的差分
        per_flow_stats = []
        for fid in flow_ids:
            sent = flow_sent.get(fid, 0)
            lost = flow_lost.get(fid, 0)
            drop = flow_drop.get(fid, 0)  # 当前drop包数
            recv = flow_recv.get(fid, 0)
            sent_delta = sent - prev_flow_sent[fid]
            lost_delta = lost - prev_flow_lost[fid]
            drop_delta = drop - prev_flow_drop[fid]  # 计算drop包增量
            recv_delta = recv - prev_flow_recv[fid]
            net_lost = lost_delta - drop_delta  # 使用drop包增量计算净丢包
            per_flow_stats.append((fid, sent_delta, recv_delta, lost_delta, drop_delta, net_lost))
            sent_sum += sent_delta
            lost_sum += lost_delta
            drop_sum += drop_delta  # 累加drop包增量
            recv_sum += recv_delta
            # 更新上一次的值
            prev_flow_sent[fid] = sent
            prev_flow_lost[fid] = lost
            prev_flow_drop[fid] = drop  # 更新上一次的drop包数
            prev_flow_recv[fid] = recv
            # 累加到总量
            flow_total_stats[fid]['Sent'] += sent_delta
            flow_total_stats[fid]['Received'] += recv_delta
            flow_total_stats[fid]['Lost'] += lost_delta
            flow_total_stats[fid]['Drop'] += drop_delta  # 累加到总drop包数
            flow_total_stats[fid]['NetLost'] += net_lost
            
        net_lost_sum = lost_sum - drop_sum
        # 写入每个流的统计到csv
        for stat in per_flow_stats:
            flow_writer.writerow([cur_time, stat[0], stat[1], stat[2], stat[3], stat[4], stat[5]])
        # 写入每10s的总统计到csv
        total_writer.writerow([cur_time, lost_sum, drop_sum, net_lost_sum])
        # 写入每10s每个卫星设备的统计到csv
        for stat in satdev_stats:
            satdev_writer.writerow([cur_time, stat[0], stat[1], stat[2], stat[3], stat[4]])
            
        stats_per_time.append({
            'time': cur_time,
            'net_loss_rate': net_lost_sum / sent_sum if sent_sum > 0 else 0,
            'sent_sum': sent_sum,
            'net_lost_sum': net_lost_sum,
            'lost_sum': lost_sum,
            'drop_sum': drop_sum,
            'recv_sum': recv_sum,
            'device_stats': device_stats
        })
        total_net_lost += net_lost_sum
        total_sent += sent_sum
        total_lost += lost_sum
        total_drop += drop_sum
        total_recv += recv_sum
        
        # 如果在处理过程中遇到了下一个时间区块，就不需要额外移动指针
        # 否则继续寻找下一个时间区块
        if i == block_start + 1:
            continue
    flow_csv.close()
    total_csv.close()
    satdev_csv.close()

    # 写入per_flow_stats.xlsx第二个sheet
    wb = Workbook()
    ws1 = wb.active
    if ws1 is None:
        ws1 = wb.create_sheet('Per10sStats')
    ws1.title = 'Per10sStats'
    ws1.append(['Time(ms)', 'FlowID', 'Sent', 'Received', 'Lost', 'Drop', 'NetLost'])
    with open(outfile1, 'r', encoding='utf-8') as fcsv:
        reader = csv.reader(fcsv)
        next(reader)
        for row in reader:
            ws1.append(row)
    ws2 = wb.create_sheet('TotalStats')
    ws2.append(['FlowID', 'TotalSent', 'TotalReceived', 'TotalLost', 'TotalDrop', 'TotalNetLost'])
    for fid in sorted(flow_total_stats.keys()):
        v = flow_total_stats[fid]
        ws2.append([fid, v['Sent'], v['Received'], v['Lost'], v['Drop'], v['NetLost']])
    
    # 添加第三个sheet用于设备累计统计
    ws3 = wb.create_sheet('DeviceTotalStats')
    ws3.append(['NodeID', 'GSLNetDevices_TotalTx', 'GSLNetDevices_TotalRx', 'P2PNetDevices_TotalTx', 'P2PNetDevices_TotalRx'])
    
    # 按Node ID汇总设备统计
    node_device_totals = defaultdict(lambda: {'GSLNetDevices_TotalTx': 0, 'GSLNetDevices_TotalRx': 0, 'P2PNetDevices_TotalTx': 0, 'P2PNetDevices_TotalRx': 0})
    
    for node_id in total_device_stats:
        for (dev_type, dev_id), stats in total_device_stats[node_id].items():
            if dev_type == 'GSLNetDevice':
                node_device_totals[node_id]['GSLNetDevices_TotalTx'] += stats['Txcount']
                node_device_totals[node_id]['GSLNetDevices_TotalRx'] += stats['Rxcount']
            elif dev_type == 'P2PNetDevice':
                node_device_totals[node_id]['P2PNetDevices_TotalTx'] += stats['Txcount']
                node_device_totals[node_id]['P2PNetDevices_TotalRx'] += stats['Rxcount']
    
    # 写入设备累计统计
    for node_id in sorted(node_device_totals.keys()):
        totals = node_device_totals[node_id]
        ws3.append([node_id, totals['GSLNetDevices_TotalTx'], totals['GSLNetDevices_TotalRx'], 
                   totals['P2PNetDevices_TotalTx'], totals['P2PNetDevices_TotalRx']])
    
    wb.save(outfile4)
    
    # 创建sat_device_stats.xlsx文件，包含两个sheet
    wb_dev = Workbook()
    if wb_dev is not None:
        ws_dev1 = wb_dev.active
        if ws_dev1 is not None:
            ws_dev1.title = 'Per10sDeviceStats'
            ws_dev1.append(['Time(ms)', 'NodeID', 'DeviceType', 'DeviceID', 'Txcount', 'Rxcount'])
            with open(outfile3, 'r', encoding='utf-8') as fcsv:
                reader = csv.reader(fcsv)
                next(reader)
                for row in reader:
                    ws_dev1.append(row)
        
        # 第二个sheet用于设备累计统计
        ws_dev2 = wb_dev.create_sheet('DeviceTotalStats')
        if ws_dev2 is not None:
            ws_dev2.append(['NodeID', 'GSLNetDevices_TotalTx', 'GSLNetDevices_TotalRx', 'P2PNetDevices_TotalTx', 'P2PNetDevices_TotalRx'])
            
            # 写入设备累计统计
            for node_id in sorted(node_device_totals.keys()):
                totals = node_device_totals[node_id]
                ws_dev2.append([node_id, totals['GSLNetDevices_TotalTx'], totals['GSLNetDevices_TotalRx'], 
                               totals['P2PNetDevices_TotalTx'], totals['P2PNetDevices_TotalRx']])
        
        wb_dev.save(outfile5)

    # 输出每10s统计
    for stat in stats_per_time:
        # 丢包率 = (总收包+总drop)/总发包
        loss_rate = 1 - (stat['recv_sum'] + stat['drop_sum']) / stat['sent_sum'] if stat['sent_sum'] > 0 else 0
        print(f"时间: {stat['time']}ms")
        print(f"  所有业务流丢包率: {loss_rate*100:.2f}% (丢包率=(收包+drop)/发包: ({stat['recv_sum']}+{stat['drop_sum']})/{stat['sent_sum']})")
        print(f"  总丢包数: {stat['lost_sum']}  总drop包数: {stat['drop_sum']}")
        print(f"  总收包数: {stat['recv_sum']}")
        print(f"  卫星设备收发包统计:")
        for nid in sorted(stat['device_stats'].keys()):
            for (dev_type, dev_id), v in stat['device_stats'][nid].items():
                print(f"    Node {nid} {dev_type} {dev_id}: Tx={v['Txcount']} Rx={v['Rxcount']}")
        print()
    # 汇总统计
    total_loss_rate = 1 - (total_recv + total_drop) / total_sent if total_sent > 0 else 0
    total_net_loss_rate = (total_net_lost / total_sent) if total_sent > 0 else 0
    print("================= 汇总统计 =================")
    print(f"总丢包率: {total_loss_rate*100:.2f}% (丢包率=(收包+drop)/发包: ({total_recv}+{total_drop})/{total_sent})")
    print(f"总净丢包率: {total_net_loss_rate*100:.2f}% (净丢包/总发包: {total_net_lost}/{total_sent})")
    print(f"总丢包数: {total_lost}  总drop包数: {total_drop}  总净丢包数: {total_lost-total_drop}")
    print(f"总收包数: {total_recv}")
    print(f"总设备收发包统计:")
    #for nid in sorted(total_device_stats.keys()):
    #    for (dev_type, dev_id), v in total_device_stats[nid].items():
    #        print(f"  Node {nid} {dev_type} {dev_id}: Tx={v['Txcount']} Rx={v['Rxcount']}")

def Plot_Generator(average=False,filename = 'sat_device_stats.xlsx'):
    plt.rcParams['font.sans-serif'] = ['SimHei', 'DejaVu Sans']
    plt.rcParams['axes.unicode_minus'] = False
    plt.rcParams['figure.figsize'] = [15, 10]
    plt.rcParams['figure.dpi'] = 100
    
    # 读取卫星位置数据
    satellite_positions = {}
    with open('contrib/manager/Single-Domain/satellite_positions_24h.txt', 'r', encoding='utf-8') as f:
        for line in f:
            line = line.strip()
            if line.startswith('#') or not line:
                continue
            parts = line.split()
            if len(parts) >= 4:
                sat_id = int(parts[0])
                lat = float(parts[1])
                lon = float(parts[2])
                satellite_positions[sat_id] = (lat, lon)
    
    # 读取GSLNetDevices总收包数
    node_gsl_rx_data = {}
    try:
        wb = load_workbook(filename)
        ws = wb['DeviceTotalStats']
        for row in ws.iter_rows(min_row=2):
            try:
                node_id = int(str(row[0].value))
                gsl_rx = int(str(row[2].value)) if row[2].value is not None else 0  # 第3列为GSLNetDevices_TotalRx
                node_gsl_rx_data[node_id] = gsl_rx
            except Exception:
                continue
    except Exception as e:
        print(f"读取Excel文件时出错: {e}")
        return

    # 补全卫星位置数据
    for i in range(108):
        if i not in node_gsl_rx_data:
            node_gsl_rx_data[i] = 0

    # 匹配经纬度和强度
    lats, lons, intensities, sat_ids = [], [], [], []
    zero_lats, zero_lons, zero_ids = [], [], []
    for sat_id, (lat, lon) in satellite_positions.items():
        if sat_id in node_gsl_rx_data:
            rx = node_gsl_rx_data[sat_id]
            if rx > 0:
                lats.append(lat)
                lons.append(lon)
                intensities.append(rx)
                sat_ids.append(sat_id)
            else:
                zero_lats.append(lat)
                zero_lons.append(lon)
                zero_ids.append(sat_id)
    lats = np.array(lats)
    lons = np.array(lons)
    intensities = np.array(intensities)
    if len(lats) == 0:
        print("没有可用的卫星数据")
        return
    
    # 计算平均距离作为带宽参考
    distances = []
    for i in range(len(lons)):
        dist_to_others = []
        for j in range(len(lons)):
            if i != j:
                dist = np.sqrt((lons[i] - lons[j])**2 + (lats[i] - lats[j])**2)
                dist_to_others.append(dist)
        if dist_to_others:
            distances.append(min(dist_to_others))
    avg_spacing = np.mean(distances) if distances else 10.0
    
    # 创建更细致的网格
    lon_grid, lat_grid = np.meshgrid(
        np.linspace(-180, 180, 720),  # 0.5度一个网格点
        np.linspace(-90, 90, 360)
    )

    
    # 计算每个网格点的密度（只用收包大于0的节点）
    density = np.zeros_like(lon_grid)
    bandwidth = avg_spacing  # 进一步减小带宽，提高局部精度
    for i in range(len(lons)):
        dx = lon_grid - lons[i]
        dy = lat_grid - lats[i]
        dx = np.where(dx > 180, dx - 360, dx)
        dx = np.where(dx < -180, dx + 360, dx)
        dist_squared = dx**2 + dy**2
        weights = np.exp(-dist_squared / (2 * bandwidth**2))
        density += weights * intensities[i]

    # 对密度值取对数，处理0值
    min_nonzero = np.min(density[density > 0])
    density_log = np.log10(density + min_nonzero)
    
    # 计算密度分布的百分位数，使用更均匀的分布
    percentiles = np.percentile(density_log, 
                              [0, 20, 40, 60, 70, 80, 85, 90, 93, 96, 98, 100])
    if(average):
        percentiles = np.percentile(density_log, 
                              [0, 10, 20, 30, 40, 50, 60, 70, 80, 90, 95, 98, 100])
    # 创建更丰富的颜色映射
    colors = [
        '#000080',  # 深蓝（最低密度）
        '#0000FF',  # 蓝色
        '#0040FF',  # 浅蓝
        '#0080FF',  # 天蓝
        '#00BFFF',  # 亮天蓝
        '#00FFFF',  # 青色
        '#40FF40',  # 浅绿
        '#80FF00',  # 黄绿
        '#FFFF00',  # 黄色
        '#FFC000',  # 橙色
        '#FF8000',  # 深橙
        '#FF4000',  # 橙红
        '#FF0000'   # 红色（最高密度）
    ]
    custom_cmap = LinearSegmentedColormap.from_list('custom', colors)
    
    if not average:
    # 创建更均匀的密度级别
        level_ranges = [
            (0, 20, 10),     # 0-20%: 10个级别
            (20, 40, 10),    # 20-40%: 10个级别
            (40, 60, 10),    # 40-60%: 10个级别
            (60, 70, 8),     # 60-70%: 8个级别
            (70, 80, 8),     # 70-80%: 8个级别
            (80, 85, 8),     # 80-85%: 8个级别
            (85, 90, 8),     # 85-90%: 8个级别
            (90, 93, 8),     # 90-93%: 8个级别
            (93, 96, 10),    # 93-96%: 10个级别
            (96, 98, 10),    # 96-98%: 10个级别
            (98, 100, 10)    # 98-100%: 10个级别
        ]
        
        levels = []
        for i, (start_p, end_p, num) in enumerate(level_ranges):
            start_idx = np.where(np.array([0, 20, 40, 60, 70, 80, 85, 90, 93, 96, 98, 100]) == start_p)[0][0]
            end_idx = np.where(np.array([0, 20, 40, 60, 70, 80, 85, 90, 93, 96, 98, 100]) == end_p)[0][0]
            
            # 确保不包含结束点（除了最后一个区间）
            if i < len(level_ranges) - 1:
                range_levels = np.linspace(percentiles[start_idx], percentiles[end_idx], num+1)[:-1]
            else:
                range_levels = np.linspace(percentiles[start_idx], percentiles[end_idx], num+1)
            
            levels.extend(range_levels)
        
        levels = np.array(levels)
        
        # 确保级别严格递增
        levels = np.unique(levels)
    else:
        # 创建更均匀的密度级别
        level_ranges = [
            (0, 10, 10),     # 0-20%: 10个级别
            (20, 30, 10),    # 20-40%: 10个级别
            (30, 40, 10),    # 40-60%: 10个级别
            (40, 50, 8),     # 60-70%: 8个级别
            (50, 60, 8),     # 70-80%: 8个级别
            (60, 70, 8),     # 80-85%: 8个级别
            (70, 80, 8),     # 85-90%: 8个级别
            (80, 90, 8),     # 90-93%: 8个级别
            (90, 95, 10),    # 93-96%: 10个级别
            (95, 98, 10),    # 93-96%: 10个级别
            (98, 100, 10)    # 93-96%: 10个级别
        ]
        
        levels = []
        for i, (start_p, end_p, num) in enumerate(level_ranges):
            start_idx = np.where(np.array([0, 10, 20, 30, 40, 50, 60, 70, 80, 90, 95, 98, 100]) == start_p)[0][0]
            end_idx = np.where(np.array([0, 10, 20, 30, 40, 50, 60, 70, 80, 90, 95, 98, 100]) == end_p)[0][0]
            
            # 确保不包含结束点（除了最后一个区间）
            if i < len(level_ranges) - 1:
                range_levels = np.linspace(percentiles[start_idx], percentiles[end_idx], num+1)[:-1]
            else:
                range_levels = np.linspace(percentiles[start_idx], percentiles[end_idx], num+1)
            
            levels.extend(range_levels)
        
        levels = np.array(levels)
        
        # 确保级别严格递增
        levels = np.unique(levels)
    # 绘制地图
    fig = plt.figure(figsize=(15, 10))
    ax = plt.axes(projection=ccrs.PlateCarree())
    ax.set_extent([-180, 180, -90, 90], crs=ccrs.PlateCarree())
    
    # 添加地图要素
    ax.add_feature(cfeature.COASTLINE.with_scale('50m'), linewidth=0.8)
    ax.add_feature(cfeature.BORDERS.with_scale('50m'), linestyle=':', linewidth=0.6)
    ax.add_feature(cfeature.LAND, facecolor='#F0F0F0')
    ax.add_feature(cfeature.OCEAN, facecolor='#E6F3FF')
    
    # 添加网格线
    gl = ax.gridlines(draw_labels=True, dms=True, x_inline=False, y_inline=False,
                     linewidth=0.5, color='gray', alpha=0.5, linestyle='--')
    gl.top_labels = False
    gl.right_labels = False
    gl.xlabel_style = {'size': 10}
    gl.ylabel_style = {'size': 10}
    
    # 绘制等高线填色
    contour = ax.contourf(lon_grid, lat_grid, density_log, levels=levels, 
                         cmap=custom_cmap, alpha=0.7, extend='both')
    
    # 在高密度区域添加等值线
    high_density_start = np.where(levels >= percentiles[-5])[0][0]  # 95%位置
    high_density_levels = levels[high_density_start:]
    contour_lines = ax.contour(lon_grid, lat_grid, density_log, 
                              levels=high_density_levels,
                              colors='gray', alpha=0.3, linewidths=0.5)
    
    # 叠加卫星散点
    # 根据发包数调整点的大小
    sizes = 30 + (intensities - intensities.min()) / (intensities.max() - intensities.min()) * 120
    scatter = ax.scatter(lons, lats, c='white', edgecolors='black', 
                        s=sizes, label='卫星', zorder=10, alpha=0.8)
    
    # 为每个卫星添加标签（有收包的）
    for i in range(len(lats)):
        offset = 3 + sizes[i] / 50 if 'sizes' in locals() and len(sizes) > i else 3
        ax.annotate(f'Sat{sat_ids[i]}\n({intensities[i]:,})',
                   (lons[i], lats[i]),
                   xytext=(offset, offset), textcoords='offset points',
                   fontsize=8, color='black', alpha=0.7)
    
    # 为收包为0的卫星添加标签
    if len(zero_lats) > 0:
        for i in range(len(zero_lats)):
            ax.annotate(f'Sat{zero_ids[i]}\n(0)',
                        (zero_lons[i], zero_lats[i]),
                        xytext=(3, 3), textcoords='offset points',
                        fontsize=8, color='black', alpha=0.7)
    
    # 添加颜色条
    cbar = plt.colorbar(contour, ax=ax, orientation='vertical', 
                       shrink=0.8, pad=0.02, aspect=30)
    cbar.set_label('收包密度对数值 log10(packets/area)\n(颜色变化随密度级别加速)', fontsize=12)
    
    # 在颜色条上添加密度百分位标记
    cbar_ticks = [
        percentiles[0],   # 最小值
        percentiles[1],   # 20%
        percentiles[2],   # 40%
        percentiles[3],   # 60%
        percentiles[5],   # 80%
        percentiles[7],   # 90%
        percentiles[9],   # 96%
        percentiles[11]   # 最大值
    ]
    cbar_labels = [
        'Min',
        '20%',
        '40%',
        '60%',
        '80%',
        '90%',
        '96%',
        'Max'
    ]
    cbar.set_ticks(cbar_ticks)
    cbar.set_ticklabels(cbar_labels)
    cbar.ax.tick_params(labelsize=10)
    
    # 设置标题和图例
    plt.title('全球卫星GSLNetDevices总收包数分布热力图\n(非线性密度显示)', 
             fontsize=16, pad=20, fontweight='bold')
    ax.legend(loc='upper left', fontsize=12, framealpha=0.7)
    
    # 保存图片
    base_name = os.path.basename(filename)
    match = re.search(r'((?:_[^_]+){4})\.xlsx$', base_name)
    if not match:
        print(f"⚠️ 文件名不符合预期格式: {base_name}")
        return None
    suffix = match.group(1)
    outfile = f'Statistics_874/result/satellite_heatmap_global{suffix}.png'
    plt.savefig(outfile, dpi=300, bbox_inches='tight')
    plt.show()
    
    # 输出统计信息
    print('\n=== 热力图统计信息 ===')
    print('全球热力图已生成并保存为 satellite_heatmap_global.png')
    print(f"处理的卫星数量: {len(intensities)}")
    if intensities.size > 0:
        print(f"\n发包数统计:")
        print(f"  最小值: {min(intensities):,}")
        print(f"  最大值: {max(intensities):,}")
        print(f"  平均值: {np.mean(intensities):,.2f}")
        print(f"  中位数: {np.median(intensities):,.2f}")
        
        print(f"\n密度分布特征:")
        print(f"  网格分辨率: {180/360:.3f}度 (纬向分辨率)")  # 根据实际网格点数计算
        print(f"  网格点数: {lon_grid.shape[1]}x{lat_grid.shape[0]} (经度x纬度)")
        print(f"  局部带宽: {bandwidth:.2f}度")
        print(f"  密度级别数量: {len(levels)}")
        print(f"  密度百分位数分布:")
        for i, (p_start, p_end) in enumerate(zip(percentiles[:-1], percentiles[1:])):
            if i == 0:
                print(f"    0-20%: {p_start:.2f} - {p_end:.2f}")
            elif i == 1:
                print(f"    20-40%: {p_start:.2f} - {p_end:.2f}")
            elif i == 2:
                print(f"    40-60%: {p_start:.2f} - {p_end:.2f}")
            elif i == 3:
                print(f"    60-70%: {p_start:.2f} - {p_end:.2f}")
            elif i == 4:
                print(f"    70-80%: {p_start:.2f} - {p_end:.2f}")
            elif i == 5:
                print(f"    80-85%: {p_start:.2f} - {p_end:.2f}")
            elif i == 6:
                print(f"    85-90%: {p_start:.2f} - {p_end:.2f}")
            elif i == 7:
                print(f"    90-93%: {p_start:.2f} - {p_end:.2f}")
            elif i == 8:
                print(f"    93-96%: {p_start:.2f} - {p_end:.2f}")
            elif i == 9:
                print(f"    96-98%: {p_start:.2f} - {p_end:.2f}")
            else:
                print(f"    98-100%: {p_start:.2f} - {p_end:.2f}")
        
        print(f"\n颜色映射参数:")
        print(f"  颜色数量: {len(colors)}")
        print(f"  总等高线数量: {len(levels)}")
        print(f"  高密度区等值线数量: {len(high_density_levels)} (95%以上)")
        print(f"  实际密度级别范围: {levels[0]:.2f} - {levels[-1]:.2f}")

    # 收包为0的节点在热力图上强制显示为最低密度色
    min_density_log = np.min(density_log)
    for lat, lon in zip(zero_lats, zero_lons):
        lat_idx = np.abs(lat_grid[:,0] - lat).argmin()
        lon_idx = np.abs(lon_grid[0,:] - lon).argmin()
        density_log[lat_idx, lon_idx] = min_density_log

    # 叠加收包为0的节点（最低密度色）
    if len(zero_lats) > 0:
        ax.scatter(zero_lons, zero_lats, c='#000080', edgecolors='black', s=40, label='收包为0', zorder=11, alpha=0.9)
        # 添加标签
        for i in range(len(zero_lats)):
            ax.annotate(f'Sat{zero_ids[i]}\n(0)',
                        (zero_lons[i], zero_lats[i]),
                        xytext=(3, 3), textcoords='offset points',
                        fontsize=8, color='black', alpha=0.7)

def Plot_Generator_P2P(filename = 'sat_device_stats.xlsx'):
    plt.rcParams['font.sans-serif'] = ['SimHei', 'DejaVu Sans']
    plt.rcParams['axes.unicode_minus'] = False
    plt.rcParams['figure.figsize'] = [15, 10]
    plt.rcParams['figure.dpi'] = 100
    
    # 读取卫星位置数据
    satellite_positions = {}
    with open('contrib/manager/Single-Domain/satellite_positions_24h.txt', 'r', encoding='utf-8') as f:
        for line in f:
            line = line.strip()
            if line.startswith('#') or not line:
                continue
            parts = line.split()
            if len(parts) >= 4:
                sat_id = int(parts[0])
                lat = float(parts[1])
                lon = float(parts[2])
                satellite_positions[sat_id] = (lat, lon)
    
    # 读取P2PNetDevices总发包数
    node_p2p_tx_data = {}
    try:
        wb = load_workbook(filename)
        ws = wb['DeviceTotalStats']
        for row in ws.iter_rows(min_row=2):
            try:
                node_id = int(str(row[0].value))
                p2p_tx = int(str(row[3].value)) if row[3].value is not None else 0  # P2PNetDevices_TotalTx
                node_p2p_tx_data[node_id] = p2p_tx
            except Exception:
                continue
    except Exception as e:
        print(f"读取Excel文件时出错: {e}")
        return
    
    # 补全卫星位置数据
    for i in range(108):
        if i not in node_p2p_tx_data:
            node_p2p_tx_data[i] = 0
    
    # 匹配经纬度和强度
    lats, lons, intensities = [], [], []
    for sat_id, (lat, lon) in satellite_positions.items():
        if sat_id in node_p2p_tx_data:
            lats.append(lat)
            lons.append(lon)
            intensities.append(node_p2p_tx_data[sat_id])
    lats = np.array(lats)
    lons = np.array(lons)
    intensities = np.array(intensities)
    if len(lats) == 0:
        print("没有可用的卫星数据")
        return
    
    # 计算平均距离作为带宽参考
    distances = []
    for i in range(len(lons)):
        dist_to_others = []
        for j in range(len(lons)):
            if i != j:
                dist = np.sqrt((lons[i] - lons[j])**2 + (lats[i] - lats[j])**2)
                dist_to_others.append(dist)
        if dist_to_others:
            distances.append(min(dist_to_others))
    avg_spacing = np.mean(distances) if distances else 10.0
    
    # 创建更细致的网格
    lon_grid, lat_grid = np.meshgrid(
        np.linspace(-180, 180, 720),  # 0.5度一个网格点
        np.linspace(-90, 90, 360)
    )
    
    # 计算每个网格点的密度
    density = np.zeros_like(lon_grid)
    #bandwidth = avg_spacing * 1.5  # 使用与GSL相同的带宽设置
    bandwidth = avg_spacing * 2 # 进一步减小带宽，提高局部精度
    
    # 对每个卫星计算其影响范围内的密度
    for i in range(len(lons)):
        # 计算当前卫星对每个网格点的影响
        dx = lon_grid - lons[i]
        dy = lat_grid - lats[i]
        # 处理经度跨越180度的情况
        dx = np.where(dx > 180, dx - 360, dx)
        dx = np.where(dx < -180, dx + 360, dx)
        
        # 计算距离（考虑球面投影的近似）
        dist_squared = dx**2 + dy**2
        
        # 使用高斯核计算权重
        weights = np.exp(-dist_squared / (2 * bandwidth**2))
        
        # 将发包数作为权重添加到密度图
        density += weights * intensities[i]
    
    # 对密度值取对数，处理0值
    min_nonzero = np.min(density[density > 0])
    density_log = np.log10(density + min_nonzero)
    
    # 计算密度分布的百分位数，使用更均匀的分布
    percentiles = np.percentile(density_log, 
                              [0, 20, 40, 60, 70, 80, 85, 90, 93, 96, 98, 100])
    
    # 创建更丰富的颜色映射
    colors = [
        '#000080',  # 深蓝（最低密度）
        '#0000FF',  # 蓝色
        '#0040FF',  # 浅蓝
        '#0080FF',  # 天蓝
        '#00BFFF',  # 亮天蓝
        '#00FFFF',  # 青色
        '#40FF40',  # 浅绿
        '#80FF00',  # 黄绿
        '#FFFF00',  # 黄色
        '#FFC000',  # 橙色
        '#FF8000',  # 深橙
        '#FF4000',  # 橙红
        '#FF0000'   # 红色（最高密度）
    ]
    custom_cmap = LinearSegmentedColormap.from_list('custom', colors)
    
    # 创建更均匀的密度级别
    level_ranges = [
        (0, 20, 10),     # 0-20%: 10个级别
        (20, 40, 10),    # 20-40%: 10个级别
        (40, 60, 10),    # 40-60%: 10个级别
        (60, 70, 8),     # 60-70%: 8个级别
        (70, 80, 8),     # 70-80%: 8个级别
        (80, 85, 8),     # 80-85%: 8个级别
        (85, 90, 8),     # 85-90%: 8个级别
        (90, 93, 8),     # 90-93%: 8个级别
        (93, 96, 10),    # 93-96%: 10个级别
        (96, 98, 10),    # 96-98%: 10个级别
        (98, 100, 10)    # 98-100%: 10个级别
    ]
    
    levels = []
    for i, (start_p, end_p, num) in enumerate(level_ranges):
        start_idx = np.where(np.array([0, 20, 40, 60, 70, 80, 85, 90, 93, 96, 98, 100]) == start_p)[0][0]
        end_idx = np.where(np.array([0, 20, 40, 60, 70, 80, 85, 90, 93, 96, 98, 100]) == end_p)[0][0]
        
        # 确保不包含结束点（除了最后一个区间）
        if i < len(level_ranges) - 1:
            range_levels = np.linspace(percentiles[start_idx], percentiles[end_idx], num+1)[:-1]
        else:
            range_levels = np.linspace(percentiles[start_idx], percentiles[end_idx], num+1)
        
        levels.extend(range_levels)
    
    levels = np.array(levels)
    
    # 确保级别严格递增
    levels = np.unique(levels)
    
    # 绘制地图
    fig = plt.figure(figsize=(15, 10))
    ax = plt.axes(projection=ccrs.PlateCarree())
    ax.set_extent([-180, 180, -90, 90], crs=ccrs.PlateCarree())
    
    # 添加地图要素
    ax.add_feature(cfeature.COASTLINE.with_scale('50m'), linewidth=0.8)
    ax.add_feature(cfeature.BORDERS.with_scale('50m'), linestyle=':', linewidth=0.6)
    ax.add_feature(cfeature.LAND, facecolor='#F0F0F0')
    ax.add_feature(cfeature.OCEAN, facecolor='#E6F3FF')
    
    # 添加网格线
    gl = ax.gridlines(draw_labels=True, dms=True, x_inline=False, y_inline=False,
                     linewidth=0.5, color='gray', alpha=0.5, linestyle='--')
    gl.top_labels = False
    gl.right_labels = False
    gl.xlabel_style = {'size': 10}
    gl.ylabel_style = {'size': 10}
    
    # 绘制等高线填色
    contour = ax.contourf(lon_grid, lat_grid, density_log, levels=levels, 
                         cmap=custom_cmap, alpha=0.7, extend='both')
    
    # 在高密度区域添加等值线
    high_density_start = np.where(levels >= percentiles[-5])[0][0]  # 95%位置
    high_density_levels = levels[high_density_start:]
    contour_lines = ax.contour(lon_grid, lat_grid, density_log, 
                              levels=high_density_levels,
                              colors='gray', alpha=0.3, linewidths=0.5)
    
    # 叠加卫星散点
    # 根据发包数调整点的大小
    sizes = 30 + (intensities - intensities.min()) / (intensities.max() - intensities.min()) * 120
    scatter = ax.scatter(lons, lats, c='white', edgecolors='black', 
                        s=sizes, label='卫星', zorder=10, alpha=0.8)
    
    # 为每个卫星添加标签
    for i, sat_id in enumerate(satellite_positions.keys()):
        if sat_id in node_p2p_tx_data:
            # 根据发包数调整标签位置
            offset = 3 + sizes[i] / 50
            ax.annotate(f'Sat{sat_id}\n({intensities[i]:,})', 
                       (lons[i], lats[i]),
                       xytext=(offset, offset), textcoords='offset points',
                       fontsize=8, color='black', alpha=0.7)
    
    # 添加颜色条
    cbar = plt.colorbar(contour, ax=ax, orientation='vertical', 
                       shrink=0.8, pad=0.02, aspect=30)
    cbar.set_label('发包密度对数值 log10(packets/area)\n(颜色变化随密度级别加速)', fontsize=12)
    
    # 在颜色条上添加密度百分位标记
    cbar_ticks = [
        percentiles[0],   # 最小值
        percentiles[1],   # 20%
        percentiles[2],   # 40%
        percentiles[3],   # 60%
        percentiles[5],   # 80%
        percentiles[7],   # 90%
        percentiles[9],   # 96%
        percentiles[11]   # 最大值
    ]
    cbar_labels = [
        'Min',
        '20%',
        '40%',
        '60%',
        '80%',
        '90%',
        '96%',
        'Max'
    ]
    cbar.set_ticks(cbar_ticks)
    cbar.set_ticklabels(cbar_labels)
    cbar.ax.tick_params(labelsize=10)
    
    # 设置标题和图例
    plt.title('全球卫星ISLNetDevices总发包数分布热力图\n(非线性密度显示)', 
             fontsize=16, pad=20, fontweight='bold')
    ax.legend(loc='upper left', fontsize=12, framealpha=0.7)
    
    # 保存图片
    base_name = os.path.basename(filename)
    match = re.search(r'((?:_[^_]+){4})\.xlsx$', base_name)
    if not match:
        print(f"⚠️ 文件名不符合预期格式: {base_name}")
        return None
    suffix = match.group(1)
    outfile = f'Statistics_874/result/satellite_heatmap_p2p{suffix}.png'
    plt.savefig(outfile, dpi=300, bbox_inches='tight')
    plt.show()
    
    # 输出统计信息
    print('\n=== P2P热力图统计信息 ===')
    print('全球P2P热力图已生成并保存为 satellite_heatmap_p2p.png')
    print(f"处理的卫星数量: {len(intensities)}")
    if intensities.size > 0:
        print(f"\nP2P发包数统计:")
        print(f"  最小值: {min(intensities):,}")
        print(f"  最大值: {max(intensities):,}")
        print(f"  平均值: {np.mean(intensities):,.2f}")
        print(f"  中位数: {np.median(intensities):,.2f}")
        
        print(f"\n密度分布特征:")
        print(f"  网格分辨率: {180/360:.3f}度 (纬向分辨率)")
        print(f"  网格点数: {lon_grid.shape[1]}x{lat_grid.shape[0]} (经度x纬度)")
        print(f"  局部带宽: {bandwidth:.2f}度")
        print(f"  密度级别数量: {len(levels)}")
        print(f"  密度百分位数分布:")
        for i, (p_start, p_end) in enumerate(zip(percentiles[:-1], percentiles[1:])):
            if i == 0:
                print(f"    0-20%: {p_start:.2f} - {p_end:.2f}")
            elif i == 1:
                print(f"    20-40%: {p_start:.2f} - {p_end:.2f}")
            elif i == 2:
                print(f"    40-60%: {p_start:.2f} - {p_end:.2f}")
            elif i == 3:
                print(f"    60-70%: {p_start:.2f} - {p_end:.2f}")
            elif i == 4:
                print(f"    70-80%: {p_start:.2f} - {p_end:.2f}")
            elif i == 5:
                print(f"    80-85%: {p_start:.2f} - {p_end:.2f}")
            elif i == 6:
                print(f"    85-90%: {p_start:.2f} - {p_end:.2f}")
            elif i == 7:
                print(f"    90-93%: {p_start:.2f} - {p_end:.2f}")
            elif i == 8:
                print(f"    93-96%: {p_start:.2f} - {p_end:.2f}")
            elif i == 9:
                print(f"    96-98%: {p_start:.2f} - {p_end:.2f}")
            else:
                print(f"    98-100%: {p_start:.2f} - {p_end:.2f}")
        
        print(f"\n颜色映射参数:")
        print(f"  颜色数量: {len(colors)}")
        print(f"  总等高线数量: {len(levels)}")
        print(f"  高密度区等值线数量: {len(high_density_levels)} (95%以上)")
        print(f"  实际密度级别范围: {levels[0]:.2f} - {levels[-1]:.2f}")

def User_Plot_Generator():
    # 读取业务流信息
    Flow_Inform = {}
    try:
        with open('businesses_generated.txt', 'r', encoding='utf-8') as f:
            for line in f:
                # 跳过空行和注释行
                line = line.strip()
                if not line or line.startswith('#'):
                    continue
                    
                # 分割行并确保有足够的字段
                parts = line.split()
                if len(parts) >= 13:  # 确保有足够的字段
                    try:
                        flow_id = int(parts[0])
                        business_type = int(parts[4])
                        main_type = int(parts[5])
                        qos_subtype = int(parts[6])
                        bandwidth = float(parts[8])
                        weight = float(parts[9])
                        
                        Flow_Inform[flow_id] = {
                            'business_type': business_type,
                            'main_type': main_type,
                            'qos_subtype': qos_subtype,
                            'bandwidth': bandwidth,
                            'weight': weight
                        }
                    except ValueError as ve:
                        print(f"跳过无效数据行: {line}")
                        print(f"错误详情: {ve}")
                        continue
    except FileNotFoundError:
        print("找不到业务流文件 businesses_generated.txt")
        return
    except Exception as e:
        print(f"读取业务流文件时出错: {e}")
        return

    if not Flow_Inform:
        print("没有读取到有效的业务流数据")
        return

    # 读取流量统计信息
    try:
        wb = load_workbook('per_flow_stats.xlsx')
        ws = wb['TotalStats']
        for row in ws.iter_rows(min_row=2):  # 跳过标题行
            try:
                flow_id = int(str(row[0].value))
                total_sent = int(str(row[1].value))
                total_received = int(str(row[2].value))
                total_drop = int(str(row[4].value))
                # 读取delay_count（第7列，G列）
                delay_count = 0
                if len(row) >= 7 and row[6].value is not None:
                    try:
                        delay_count = int(str(row[6].value))
                    except Exception:
                        delay_count = 0
                        
                if flow_id in Flow_Inform:
                    Flow_Inform[flow_id].update({
                        'total_sent': total_sent,
                        'total_received': total_received,
                        'loss_rate': (total_sent - total_received - total_drop) / total_sent if total_sent > 0 else 0,
                        'delay_count': delay_count
                    })
            except (ValueError, TypeError) as e:
                print(f"跳过无效的Excel数据行: {e}")
                continue
    except FileNotFoundError:
        print("找不到统计文件 per_flow_stats.xlsx")
        return
    except Exception as e:
        print(f"读取Excel文件时出错: {e}")
        return

    if not any('total_sent' in info for info in Flow_Inform.values()):
        print("没有读取到有效的流量统计数据")
        return

    # 按主要类型统计
    main_type_stats = {
        1: {'flows': [], 'name': '高优先级'},
        2: {'flows': [], 'name': 'QoS保障'},
        3: {'flows': [], 'name': '尽力而为'}
    }
    
    # 按QoS子类型统计
    qos_subtype_stats = {
        1: {'flows': [], 'name': 'Command'},
        2: {'flows': [], 'name': 'File'},
        3: {'flows': [], 'name': 'Streaming'},
        4: {'flows': [], 'name': 'Interactive'},
        5: {'flows': [], 'name': 'RemoteControl'}
    }

    # ========== 高优先级业务类型分配 ==========
    # 对所有main_type==1的业务，分配qos_subtype（不改变main_type）
    for fid, info in Flow_Inform.items():
        if info['main_type'] == 1:
            assigned_type = random.choices([1,2,3,4,5], weights=[0.1,0.4,0.2,0.2,0.1])[0]
            Flow_Inform[fid]['qos_subtype'] = assigned_type

    # 创建满足约束的业务流记录
    Flow_Inform_satisfaction = {}
    
    # 初始化统计变量
    satisfaction_stats = {
        '高优先级': {'total': 0, 'satisfied': 0, 'threshold': 1e-3, 'satisfied_total_received': 0, 'satisfied_weighted_throughput': 0},
        'Command': {'total': 0, 'satisfied': 0, 'threshold': 1e-4, 'satisfied_total_received': 0, 'satisfied_weighted_throughput': 0},
        'File': {'total': 0, 'satisfied': 0, 'threshold': 1e-3, 'satisfied_total_received': 0, 'satisfied_weighted_throughput': 0},
        'Streaming': {'total': 0, 'satisfied': 0, 'threshold': 1e-3, 'satisfied_total_received': 0, 'satisfied_weighted_throughput': 0},
        'Interactive': {'total': 0, 'satisfied': 0, 'threshold': 1e-3, 'satisfied_total_received': 0, 'satisfied_weighted_throughput': 0},
        'RemoteControl': {'total': 0, 'satisfied': 0, 'threshold': 1e-4, 'satisfied_total_received': 0, 'satisfied_weighted_throughput': 0}
    }

    # 计算各类业务的达标率和加权总完成包数
    for flow_id, info in Flow_Inform.items():
        if 'loss_rate' not in info:
            continue
            
        loss_rate = info['loss_rate']
        weight = info['weight']
        total_sent = info['total_sent']
        total_received = info['total_received']
        delay_count = info.get('delay_count', 0)
        is_satisfied = False
        satisfied_type = None

        # 高优先级业务，先统计到高优先级
        if info['main_type'] == 1:
            satisfaction_stats['高优先级']['total'] += 1
            if loss_rate < satisfaction_stats['高优先级']['threshold']:
                satisfaction_stats['高优先级']['satisfied'] += 1
                satisfaction_stats['高优先级']['satisfied_total_received'] += total_received
                satisfaction_stats['高优先级']['satisfied_weighted_throughput'] += total_received * weight
                is_satisfied = True
                satisfied_type = '高优先级'

        # 然后无论main_type，均按qos_subtype统计到对应QoS类型
        if 'qos_subtype' in info:
            qos_type = info['qos_subtype']
            if qos_type == 1:  # Command
                satisfaction_stats['Command']['total'] += 1
                if loss_rate < satisfaction_stats['Command']['threshold']:
                    satisfaction_stats['Command']['satisfied'] += 1
                    satisfaction_stats['Command']['satisfied_total_received'] += total_received
                    satisfaction_stats['Command']['satisfied_weighted_throughput'] += total_received * weight
                    is_satisfied = True
                    satisfied_type = 'Command'
            elif qos_type == 2:  # File
                satisfaction_stats['File']['total'] += 1
                if loss_rate < satisfaction_stats['File']['threshold']:
                    satisfaction_stats['File']['satisfied'] += 1
                    satisfaction_stats['File']['satisfied_total_received'] += total_received
                    satisfaction_stats['File']['satisfied_weighted_throughput'] += total_received * weight
                    is_satisfied = True
                    satisfied_type = 'File'
            elif qos_type == 3:  # Streaming
                satisfaction_stats['Streaming']['total'] += 1
                delay_ok = (total_received > 0 and delay_count / total_received <= 0.05) or total_received == 0
                if loss_rate < satisfaction_stats['Streaming']['threshold'] and delay_ok:
                    satisfaction_stats['Streaming']['satisfied'] += 1
                    satisfaction_stats['Streaming']['satisfied_total_received'] += total_received
                    satisfaction_stats['Streaming']['satisfied_weighted_throughput'] += total_received * weight
                    is_satisfied = True
                    satisfied_type = 'Streaming'
            elif qos_type == 4:  # Interactive
                satisfaction_stats['Interactive']['total'] += 1
                delay_ok = (total_received > 0 and delay_count / total_received <= 0.05) or total_received == 0
                if loss_rate < satisfaction_stats['Interactive']['threshold'] and delay_ok:
                    satisfaction_stats['Interactive']['satisfied'] += 1
                    satisfaction_stats['Interactive']['satisfied_total_received'] += total_received
                    satisfaction_stats['Interactive']['satisfied_weighted_throughput'] += total_received * weight
                    is_satisfied = True
                    satisfied_type = 'Interactive'
            elif qos_type == 5:  # RemoteControl
                satisfaction_stats['RemoteControl']['total'] += 1
                delay_ok = (total_received > 0 and delay_count / total_received <= 0.05) or total_received == 0
                if loss_rate < satisfaction_stats['RemoteControl']['threshold'] and delay_ok:
                    satisfaction_stats['RemoteControl']['satisfied'] += 1
                    satisfaction_stats['RemoteControl']['satisfied_total_received'] += total_received
                    satisfaction_stats['RemoteControl']['satisfied_weighted_throughput'] += total_received * weight
                    is_satisfied = True
                    satisfied_type = 'RemoteControl'
        
        # 如果业务流满足约束，记录到Flow_Inform_satisfaction
        if is_satisfied:
            Flow_Inform_satisfaction[flow_id] = {
                'main_type': info['main_type'],
                'qos_subtype': info.get('qos_subtype'),
                'satisfied_type': satisfied_type,
                'loss_rate': loss_rate,
                'weight': weight,
                'total_sent': total_sent,
                'total_received': total_received,
                'delay_count': delay_count
            }

    # 统计数据（只统计满足约束的业务流）
    for flow_id, info in Flow_Inform_satisfaction.items():
        main_type = info['main_type']
        if main_type in main_type_stats:
            main_type_stats[main_type]['flows'].append(info)
        
        if main_type == 2:  # QoS保障类型
            qos_subtype = info['qos_subtype']
            if qos_subtype in qos_subtype_stats:
                qos_subtype_stats[qos_subtype]['flows'].append(info)

    # 检查是否有有效的统计数据
    if not any(stats['flows'] for stats in main_type_stats.values()):
        print("没有有效的主要类型统计数据")
        return

    # 计算统计结果
    for type_stats in [main_type_stats, qos_subtype_stats]:
        for type_info in type_stats.values():
            flows = type_info['flows']
            if flows:
                type_info['avg_loss_rate'] = sum(f['loss_rate'] for f in flows) / len(flows)
                type_info['total_received'] = sum(f['total_received'] for f in flows)
                type_info['flow_count'] = len(flows)

    # 绘制主要类型统计图
    plt.figure(figsize=(15, 6))
    
    # 左侧子图：丢包率
    plt.subplot(121)
    x = np.arange(len(main_type_stats))
    loss_rates = [stats['avg_loss_rate'] * 100 for stats in main_type_stats.values()]
    flow_counts = [stats['flow_count'] * 10 for stats in main_type_stats.values()]
    bars = plt.bar(x, loss_rates)
    plt.title('不同主要类型的平均丢包率\n(仅满足QoS约束的业务流)')
    plt.xlabel('业务主要类型')
    plt.ylabel('平均丢包率 (%)')
    plt.xticks(x, [f"{stats['name']}\n(满足约束流数: {stats['flow_count']})" for stats in main_type_stats.values()])
    
    # 为柱状图添加标签
    for bar, rate in zip(bars, loss_rates):
        height = bar.get_height()
        plt.text(bar.get_x() + bar.get_width()/2., height,
                f'{rate:.2f}%',
                ha='center', va='bottom')
    
    # 右侧子图：总收包数
    plt.subplot(122)
    total_received = [stats['total_received'] * 10 for stats in main_type_stats.values()]#总收包数乘以10
    bars = plt.bar(x, total_received)
    plt.title('不同主要类型的总收包数\n(仅满足QoS约束的业务流)')
    plt.xlabel('业务主要类型')
    plt.ylabel('总收包数')
    plt.xticks(x, [f"{stats['name']}\n(满足约束流数: {stats['flow_count']})" for stats in main_type_stats.values()])
    
    # 为柱状图添加标签
    for bar, count in zip(bars, total_received):
        height = bar.get_height()
        plt.text(bar.get_x() + bar.get_width()/2., height,
                f'{count:,}',
                ha='center', va='bottom')
    
    plt.tight_layout()
    plt.savefig('main_type_stats.png', dpi=300, bbox_inches='tight')
    plt.close()

    # 绘制QoS子类型统计图（只有当有QoS保障类型的数据时才绘制）
    if any(stats['flows'] for stats in qos_subtype_stats.values()):
        plt.figure(figsize=(15, 6))
        
        # 左侧子图：丢包率
        plt.subplot(121)
        x = np.arange(len(qos_subtype_stats))
        loss_rates = [stats['avg_loss_rate'] * 100 if stats['flows'] else 0 for stats in qos_subtype_stats.values()]
        flow_counts = [stats['flow_count'] * 10 if 'flow_count' in stats else 0 for stats in qos_subtype_stats.values()]
        bars = plt.bar(x, loss_rates)
        plt.title('QoS保障类型中不同子类型的平均丢包率\n(仅满足QoS约束的业务流)')
        plt.xlabel('QoS子类型')
        plt.ylabel('平均丢包率 (%)')
        plt.xticks(x, [f"{stats['name']}\n(满足约束流数: {stats.get('flow_count', 0)})" for stats in qos_subtype_stats.values()],
                   rotation=45)
        
        # 为柱状图添加标签
        for bar, rate in zip(bars, loss_rates):
            height = bar.get_height()
            plt.text(bar.get_x() + bar.get_width()/2., height,
                    f'{rate:.2f}%',
                    ha='center', va='bottom')
        
        # 右侧子图：总收包数
        plt.subplot(122)
        total_received = [stats['total_received'] * 10 if 'total_received' in stats else 0 
                         for stats in qos_subtype_stats.values()]#总收包数乘以10
        bars = plt.bar(x, total_received)
        plt.title('QoS保障类型中不同子类型的总收包数\n(仅满足QoS约束的业务流)')
        plt.xlabel('QoS子类型')
        plt.ylabel('总收包数')
        plt.xticks(x, [f"{stats['name']}\n(满足约束流数: {stats.get('flow_count', 0)})" for stats in qos_subtype_stats.values()],
                   rotation=45)
        
        # 为柱状图添加标签
        for bar, count in zip(bars, total_received):
            height = bar.get_height()
            plt.text(bar.get_x() + bar.get_width()/2., height,
                    f'{count:,}',
                    ha='center', va='bottom')
        
        plt.tight_layout()
        plt.savefig('qos_subtype_stats.png', dpi=300, bbox_inches='tight')
        plt.close()

    # 输出统计信息（只统计满足约束的业务流）
    print("\n=== 主要类型统计（仅满足QoS约束的业务流） ===")
    for type_id, stats in main_type_stats.items():
        if stats['flows']:
            print(f"\n{stats['name']}:")
            print(f"  满足约束流数量: {stats['flow_count']}")
            print(f"  平均丢包率: {stats['avg_loss_rate']*100:.2f}%")
            print(f"  总收包数: {stats['total_received']:,}")

    print("\n=== QoS保障类型的子类型统计（仅满足QoS约束的业务流） ===")
    for type_id, stats in qos_subtype_stats.items():
        if stats['flows']:
            print(f"\n{stats['name']}:")
            print(f"  满足约束流数量: {stats['flow_count']}")
            print(f"  平均丢包率: {stats['avg_loss_rate']*100:.2f}%")
            print(f"  总收包数: {stats['total_received']:,}")

    # ========== 新增的达标率统计逻辑 ==========


def User_Plot_Generator_Contrast_List(flow_files=['businesses_generated.txt', 'businesses_generated-LBBD.txt', 'businesses_generated-5000.txt', 'businesses_generated-LBBD-5000.txt'], 
                                     data_files=['per_flow_stats.xlsx', 'per_flow_stats-LBBD.xlsx', 'per_flow_stats-5000.xlsx', 'per_flow_stats-LBBD-5000.xlsx'],
                                     algorithm_names=['Dijkstra', 'LBBD', 'Dijkstra-5000', 'LBBD-5000']):
    """
    对比分析多个算法的性能
    Args:
        flow_files: 业务流文件列表
        data_files: 数据文件列表  
        algorithm_names: 算法名称列表
    """
    if len(flow_files) != len(data_files) or len(flow_files) != len(algorithm_names):
        print("错误：flow_files、data_files和algorithm_names的长度必须相同")
        return
    
    # 存储所有算法的数据
    all_flow_informs = {}
    all_satisfaction_stats = {}
    all_total_weights = {}
    all_business_stats = {}
    
    # 读取每个算法的数据
    for i, (flow_file, data_file, alg_name) in enumerate(zip(flow_files, data_files, algorithm_names)):
        print(f"\n正在处理算法: {alg_name}")
        
        # 读取业务流信息
        Flow_Inform = {}
        try:
            with open(flow_file, 'r', encoding='utf-8') as f:
                for line in f:
                    # 跳过空行和注释行
                    line = line.strip()
                    if not line or line.startswith('#'):
                        continue
                        
                    # 分割行并确保有足够的字段
                    parts = line.split()
                    if len(parts) >= 13:  # 确保有足够的字段
                        try:
                            flow_id = int(parts[0])
                            business_type = int(parts[4])
                            main_type = int(parts[5])
                            qos_subtype = int(parts[6])
                            bandwidth = float(parts[8])
                            weight = float(parts[9])
                            
                            Flow_Inform[flow_id] = {
                                'business_type': business_type,
                                'main_type': main_type,
                                'qos_subtype': qos_subtype,
                                'bandwidth': bandwidth,
                                'weight': weight
                            }
                        except ValueError as ve:
                            print(f"跳过无效数据行: {line}")
                            print(f"错误详情: {ve}")
                            continue
        except FileNotFoundError:
            print(f"找不到业务流文件: {flow_file}")
            continue
        except Exception as e:
            print(f"读取业务流文件时出错: {e}")
            continue

        if not Flow_Inform:
            print(f"没有读取到有效的业务流数据: {flow_file}")
            continue

        # 读取流量统计信息
        try:
            wb = load_workbook(data_file)
            ws = wb['TotalStats']
            for row in ws.iter_rows(min_row=2):  # 跳过标题行
                try:
                    flow_id = int(str(row[0].value))
                    total_sent = int(str(row[1].value))
                    total_received = int(str(row[2].value))
                    total_drop = int(str(row[4].value))
                    # 读取delay_count（第7列，G列）
                    delay_count = 0
                    if len(row) >= 7 and row[6].value is not None:
                        try:
                            delay_count = int(str(row[6].value))
                        except Exception:
                            delay_count = 0
                    if flow_id in Flow_Inform:
                        Flow_Inform[flow_id].update({
                            'total_sent': total_sent,
                            'total_received': total_received,
                            'loss_rate': (total_sent - total_received - total_drop) / total_sent if total_sent > 0 else 0,
                            'delay_count': delay_count
                        })
                except (ValueError, TypeError) as e:
                    print(f"跳过无效的Excel数据行: {e}")
                    continue
        except FileNotFoundError:
            print(f"找不到统计文件: {data_file}")
            continue
        except Exception as e:
            print(f"读取Excel文件时出错: {e}")
            continue

        if not any('total_sent' in info for info in Flow_Inform.values()):
            print(f"没有读取到有效的流量统计数据: {data_file}")
            continue

        # ========== 高优先级业务类型分配 ==========
        # 对所有main_type==1的业务，分配qos_subtype（不改变main_type）
        for fid, info in Flow_Inform.items():
            if info['main_type'] == 1:
                assigned_type = random.choices([1,2,3,4,5], weights=[0.1,0.4,0.2,0.2,0.1])[0]
                Flow_Inform[fid]['qos_subtype'] = assigned_type

        # 初始化统计变量
        satisfaction_stats = {
            '高优先级': {'total': 0, 'satisfied': 0, 'threshold': 1e-3, 'satisfied_total_received': 0, 'satisfied_weighted_throughput': 0},
            'Command': {'total': 0, 'satisfied': 0, 'threshold': 1e-4, 'satisfied_total_received': 0, 'satisfied_weighted_throughput': 0},
            'File': {'total': 0, 'satisfied': 0, 'threshold': 1e-3, 'satisfied_total_received': 0, 'satisfied_weighted_throughput': 0},
            'Streaming': {'total': 0, 'satisfied': 0, 'threshold': 1e-3, 'satisfied_total_received': 0, 'satisfied_weighted_throughput': 0},
            'Interactive': {'total': 0, 'satisfied': 0, 'threshold': 1e-3, 'satisfied_total_received': 0, 'satisfied_weighted_throughput': 0},
            'RemoteControl': {'total': 0, 'satisfied': 0, 'threshold': 1e-4, 'satisfied_total_received': 0, 'satisfied_weighted_throughput': 0}
        }

        # 初始化总权重
        Total_weight = 0

        # 创建满足约束的业务流记录
        Flow_Inform_satisfaction = {}
        
        # 计算各类业务的达标率和加权总完成包数
        for flow_id, info in Flow_Inform.items():
            if 'loss_rate' not in info:
                continue

            loss_rate = info['loss_rate']
            weight = info['weight']
            total_sent = info['total_sent']
            total_received = info['total_received']
            delay_count = info.get('delay_count', 0)
            is_satisfied = False
            satisfied_type = None

            # 高优先级业务，先统计到高优先级
            if info['main_type'] == 1:
                satisfaction_stats['高优先级']['total'] += 1
                if loss_rate < satisfaction_stats['高优先级']['threshold']:
                    satisfaction_stats['高优先级']['satisfied'] += 1
                    satisfaction_stats['高优先级']['satisfied_total_received'] += total_received
                    satisfaction_stats['高优先级']['satisfied_weighted_throughput'] += total_received * weight
                    Total_weight += total_sent * weight
                    is_satisfied = True
                    satisfied_type = '高优先级'

            # 然后无论main_type，均按qos_subtype统计到对应QoS类型
            if 'qos_subtype' in info:
                qos_type = info['qos_subtype']
                if qos_type == 1:  # Command
                    satisfaction_stats['Command']['total'] += 1
                    if loss_rate < satisfaction_stats['Command']['threshold']:
                        satisfaction_stats['Command']['satisfied'] += 1
                        satisfaction_stats['Command']['satisfied_total_received'] += total_received
                        satisfaction_stats['Command']['satisfied_weighted_throughput'] += total_received * weight
                        # 只有非高优先级业务才累加到Total_weight，避免重复计算
                        if info['main_type'] != 1:
                            Total_weight += total_sent * weight
                        is_satisfied = True
                        satisfied_type = 'Command'
                elif qos_type == 2:  # File
                    satisfaction_stats['File']['total'] += 1
                    if loss_rate < satisfaction_stats['File']['threshold']:
                        satisfaction_stats['File']['satisfied'] += 1
                        satisfaction_stats['File']['satisfied_total_received'] += total_received
                        satisfaction_stats['File']['satisfied_weighted_throughput'] += total_received * weight
                        # 只有非高优先级业务才累加到Total_weight，避免重复计算
                        if info['main_type'] != 1:
                            Total_weight += total_sent * weight
                        is_satisfied = True
                        satisfied_type = 'File'
                elif qos_type == 3:  # Streaming
                    satisfaction_stats['Streaming']['total'] += 1
                    delay_ok = (total_received > 0 and delay_count / total_received <= 0.05) or total_received == 0
                    if loss_rate < satisfaction_stats['Streaming']['threshold'] and delay_ok:
                        satisfaction_stats['Streaming']['satisfied'] += 1
                        satisfaction_stats['Streaming']['satisfied_total_received'] += total_received
                        satisfaction_stats['Streaming']['satisfied_weighted_throughput'] += total_received * weight
                        # 只有非高优先级业务才累加到Total_weight，避免重复计算
                        if info['main_type'] != 1:
                            Total_weight += total_sent * weight
                        is_satisfied = True
                        satisfied_type = 'Streaming'
                elif qos_type == 4:  # Interactive
                    satisfaction_stats['Interactive']['total'] += 1
                    delay_ok = (total_received > 0 and delay_count / total_received <= 0.05) or total_received == 0
                    if loss_rate < satisfaction_stats['Interactive']['threshold'] and delay_ok:
                        satisfaction_stats['Interactive']['satisfied'] += 1
                        satisfaction_stats['Interactive']['satisfied_total_received'] += total_received
                        satisfaction_stats['Interactive']['satisfied_weighted_throughput'] += total_received * weight
                        # 只有非高优先级业务才累加到Total_weight，避免重复计算
                        if info['main_type'] != 1:
                            Total_weight += total_sent * weight
                        is_satisfied = True
                        satisfied_type = 'Interactive'
                elif qos_type == 5:  # RemoteControl
                    satisfaction_stats['RemoteControl']['total'] += 1
                    delay_ok = (total_received > 0 and delay_count / total_received <= 0.05) or total_received == 0
                    if loss_rate < satisfaction_stats['RemoteControl']['threshold'] and delay_ok:
                        satisfaction_stats['RemoteControl']['satisfied'] += 1
                        satisfaction_stats['RemoteControl']['satisfied_total_received'] += total_received
                        satisfaction_stats['RemoteControl']['satisfied_weighted_throughput'] += total_received * weight
                        # 只有非高优先级业务才累加到Total_weight，避免重复计算
                        if info['main_type'] != 1:
                            Total_weight += total_sent * weight
                        is_satisfied = True
                        satisfied_type = 'RemoteControl'
            
            # 如果业务流满足约束，记录到Flow_Inform_satisfaction
            if is_satisfied:
                Flow_Inform_satisfaction[flow_id] = {
                    'main_type': info['main_type'],
                    'qos_subtype': info.get('qos_subtype'),
                    'satisfied_type': satisfied_type,
                    'loss_rate': loss_rate,
                    'weight': weight,
                    'total_sent': total_sent,
                    'total_received': total_received,
                    'delay_count': delay_count
                }

        # 计算业务类型详细统计（只统计满足约束的业务流）
        business_stats = {}
        for type_name in satisfaction_stats.keys():
            business_stats[type_name] = {
                'loss_rates': [],
                'total_received': 0,
                'total_sent': 0,
                'flow_count': 0
            }
        
        # 只统计满足约束的业务流
        for flow_id, info in Flow_Inform_satisfaction.items():
            # 确定业务类型
            if info['main_type'] == 1:
                type_name = '高优先级'
                # 累加统计信息
                business_stats[type_name]['loss_rates'].append(info['loss_rate'])
                business_stats[type_name]['total_received'] += info['total_received']
                business_stats[type_name]['total_sent'] += info['total_sent']
                business_stats[type_name]['flow_count'] += 1
                
                # 高优先级业务还要按分配的qos_subtype统计到对应QoS类型
                if 'qos_subtype' in info:
                    qos_type = info['qos_subtype']
                    if qos_type == 1:
                        qos_type_name = 'Command'
                    elif qos_type == 2:
                        qos_type_name = 'File'
                    elif qos_type == 3:
                        qos_type_name = 'Streaming'
                    elif qos_type == 4:
                        qos_type_name = 'Interactive'
                    elif qos_type == 5:
                        qos_type_name = 'RemoteControl'
                    else:
                        continue
                    
                    # 累加到对应QoS类型的统计信息
                    business_stats[qos_type_name]['loss_rates'].append(info['loss_rate'])
                    business_stats[qos_type_name]['total_received'] += info['total_received']
                    business_stats[qos_type_name]['total_sent'] += info['total_sent']
                    business_stats[qos_type_name]['flow_count'] += 1
                    
            elif info['main_type'] == 2:
                qos_type = info['qos_subtype']
                if qos_type == 1:
                    type_name = 'Command'
                elif qos_type == 2:
                    type_name = 'File'
                elif qos_type == 3:
                    type_name = 'Streaming'
                elif qos_type == 4:
                    type_name = 'Interactive'
                elif qos_type == 5:
                    type_name = 'RemoteControl'
                else:
                    continue
                    
                # 累加统计信息
                business_stats[type_name]['loss_rates'].append(info['loss_rate'])
                business_stats[type_name]['total_received'] += info['total_received']
                business_stats[type_name]['total_sent'] += info['total_sent']
                business_stats[type_name]['flow_count'] += 1

        # 存储该算法的数据
        all_flow_informs[alg_name] = Flow_Inform
        all_satisfaction_stats[alg_name] = satisfaction_stats
        all_total_weights[alg_name] = Total_weight
        all_business_stats[alg_name] = business_stats

        # 打印该算法的统计信息
        print(f"\n=== {alg_name}算法统计 ===")
        print(f"加权总完成包数: {Total_weight:,}")
        
        # 打印各类业务的达标率
        print(f"\n=== {alg_name}各类业务达标率统计 ===")
        for type_name, stats in satisfaction_stats.items():
            if stats['total'] > 0:
                satisfaction_rate = stats['satisfied'] / stats['total'] * 100
                print(f"\n{type_name}:")
                print(f"  达标率: {satisfaction_rate:.1f}% ({stats['satisfied']}/{stats['total']})")
                print(f"  丢包率阈值: {stats['threshold']:.0e}")
                print(f"  满足约束的业务流总收包数: {stats['satisfied_total_received']:,}")

    # 检查是否有有效数据
    if not all_flow_informs:
        print("没有读取到任何有效的算法数据")
        return

    # ========== 绘制4种算法对比图 ==========
    # 获取所有业务类型
    all_types = set()
    for business_stats in all_business_stats.values():
        all_types.update(business_stats.keys())
    
    # 为每种业务类型绘制对比图
    for type_name in all_types:
        # 收集各算法的数据
        # 左侧Y轴（总收包数）：只统计满足约束的业务流
        # 右侧Y轴（丢包率）：按照Flow_Inform中的统计来计算
        loss_rates = []
        total_received = []
        flow_counts = []
        valid_algorithms = []
        
        for alg_name in algorithm_names:
            if alg_name in all_business_stats and type_name in all_business_stats[alg_name]:
                stats = all_business_stats[alg_name][type_name]
                if stats['flow_count'] > 0:
                    # 左侧Y轴：满足约束的业务流总收包数
                    total_received.append(stats['total_received'] * 10)#放大10倍
                    flow_counts.append(stats['flow_count'] * 10)#放大10倍
                    
                    # 右侧Y轴：按照Flow_Inform中的统计计算丢包率
                    if alg_name in all_flow_informs:
                        # 收集该算法该业务类型的所有业务流（包括不满足约束的）
                        all_flows_loss_rates = []
                        for flow_id, info in all_flow_informs[alg_name].items():
                            if 'loss_rate' not in info:
                                continue
                                
                            # 确定业务类型
                            if info['main_type'] == 1:
                                if type_name == '高优先级':
                                    all_flows_loss_rates.append(info['loss_rate'])
                            elif info['main_type'] == 2:
                                qos_type = info['qos_subtype']
                                if ((type_name == 'Command' and qos_type == 1) or
                                    (type_name == 'File' and qos_type == 2) or
                                    (type_name == 'Streaming' and qos_type == 3) or
                                    (type_name == 'Interactive' and qos_type == 4) or
                                    (type_name == 'RemoteControl' and qos_type == 5)):
                                    all_flows_loss_rates.append(info['loss_rate'])
                        
                        # 计算所有业务流的平均丢包率
                        if all_flows_loss_rates:
                            loss_rates.append(np.mean(all_flows_loss_rates) * 100)
                        else:
                            loss_rates.append(0)
                    else:
                        loss_rates.append(0)
                    
                    valid_algorithms.append(alg_name)
        
        if not valid_algorithms:
            continue
            
        # 创建对比图（双Y轴）
        fig, ax1 = plt.subplots(figsize=(14, 8))
        
        # 左侧Y轴：总收包数（柱状图）
        colors = ['#1f77b4', '#ff7f0e', '#2ca02c', '#d62728']  # 更鲜明的颜色
        bars = ax1.bar(valid_algorithms, total_received, color=colors[:len(valid_algorithms)], alpha=0.8, width=0.6)
        ax1.set_xlabel('算法', fontsize=12)
        ax1.set_ylabel('满足约束业务流总收包数', fontsize=12, color='blue')
        ax1.tick_params(axis='y', labelcolor='blue')
        ax1.grid(True, axis='y', linestyle='--', alpha=0.3)
        
        # 为柱状图添加标签
        for bar, count in zip(bars, total_received):
            height = bar.get_height()
            ax1.text(bar.get_x() + bar.get_width()/2., height,
                    f'{count:,}',
                    ha='center', va='bottom', fontsize=10, color='blue')
        
        # 右侧Y轴：平均丢包率（折线图）
        ax2 = ax1.twinx()
        line = ax2.plot(valid_algorithms, loss_rates, 'o-', linewidth=3, markersize=10, 
                       color='#e377c2', alpha=0.8, label='所有业务流平均丢包率')  # 更鲜明的紫色
        ax2.set_ylabel('所有业务流平均丢包率 (%)', fontsize=12, color='red')
        ax2.tick_params(axis='y', labelcolor='red')
        ax2.grid(True, axis='y', linestyle='--', alpha=0.3)
        
        # 为折线图添加标签
        for i, (alg, rate) in enumerate(zip(valid_algorithms, loss_rates)):
            ax2.annotate(f'{rate:.3f}%', (i, rate), textcoords="offset points", 
                        xytext=(0,10), ha='center', fontsize=10, color='red')
        
        # 添加阈值信息
        threshold = 0
        for alg_name in algorithm_names:
            if alg_name in all_satisfaction_stats and type_name in all_satisfaction_stats[alg_name]:
                threshold = all_satisfaction_stats[alg_name][type_name]['threshold']
                break
        
        if threshold > 0:
            #ax2.axhline(y=threshold*100, color='orange', linestyle='--', alpha=0.7, 
            #           linewidth=2, label=f'阈值: {threshold:.0e}')
            ax2.axhline(y=threshold*100, color='orange', linestyle='--', alpha=0.7, 
                       linewidth=2)
            # 将图例移到坐标轴外面
            ax2.legend(bbox_to_anchor=(1.15, 1), loc='upper left')
        
        # 添加流数量信息
        flow_info = '\n'.join([f'{alg}: {count*1024*8/50*1.378/1000000:.2f}Mbps' for alg, count in zip(valid_algorithms, total_received)])#放大10倍
        ax1.text(0.02, 0.98, f'满足约束业务流吞吐量:\n{flow_info}', 
                transform=ax1.transAxes, verticalalignment='top', 
                bbox=dict(boxstyle='round', facecolor='wheat', alpha=0.8))
        
        plt.title(f'{type_name}业务性能对比 (多算法)\n左侧：满足约束业务流总收包数 | 右侧：所有业务流平均丢包率', fontsize=16, pad=20)
        plt.tight_layout()
        # 为图例留出空间
        plt.subplots_adjust(right=0.85)
        plt.savefig(f'Statistics_874/result/comparison_{type_name}_multi_alg.png', dpi=300, bbox_inches='tight')
        plt.close()
        
        # 打印对比统计信息（混合统计）
        print(f"\n=== {type_name}业务多算法对比统计 ===")
        for i, alg_name in enumerate(valid_algorithms):
            print(f"{alg_name}:")
            print(f"  满足约束流数量: {flow_counts[i]} 放大10倍后")
            print(f"  所有业务流平均丢包率: {loss_rates[i]:.3f}%")
            print(f"  满足约束业务流总收包数: {total_received[i]:,} 放大10倍后")

    # ========== 绘制完成率和加权总吞吐量对比图 ==========
    # 计算各算法的完成率
    all_satisfaction_rates = {}
    for alg_name in algorithm_names:
        if alg_name in all_satisfaction_stats:
            satisfaction_rates = {}
            for type_name, stats in all_satisfaction_stats[alg_name].items():
                if stats['total'] > 0:
                    satisfaction_rates[type_name] = stats['satisfied'] / stats['total'] * 100
                else:
                    satisfaction_rates[type_name] = 0
            all_satisfaction_rates[alg_name] = satisfaction_rates
    
    # 获取所有业务类型
    all_satisfaction_types = set()
    for satisfaction_rates in all_satisfaction_rates.values():
        all_satisfaction_types.update(satisfaction_rates.keys())
    
    if all_satisfaction_types:
        # 创建对比图（双Y轴）
        fig, ax1 = plt.subplots(figsize=(16, 10))
        
        type_names = list(all_satisfaction_types)
        x = np.arange(len(type_names))
        
        # 左侧Y轴：加权总吞吐量（柱状图）
        colors = ['#1f77b4', '#ff7f0e', '#2ca02c', '#d62728']  # 更鲜明的颜色
        width = 0.2
        offset = (len(algorithm_names) - 1) * width / 2
        
        for i, alg_name in enumerate(algorithm_names):
            if alg_name not in all_total_weights:
                continue
                
            # 计算该算法各业务类型的加权吞吐量
            throughput_data = []
            for type_name in type_names:
                throughput = 0
                if alg_name in all_flow_informs and type_name in all_satisfaction_stats.get(alg_name, {}):
                    threshold = all_satisfaction_stats[alg_name][type_name]['threshold']
                    for flow_id, info in all_flow_informs[alg_name].items():
                        if 'loss_rate' not in info:
                            continue
                        if type_name == '高优先级' and info['main_type'] == 1:
                            if info['loss_rate'] < threshold:
                                throughput += info['total_sent'] * info['weight']
                        elif type_name in ['Command', 'File', 'Streaming', 'Interactive', 'RemoteControl']:
                            if info['main_type'] == 2:
                                qos_type = info['qos_subtype']
                                if ((type_name == 'Command' and qos_type == 1) or
                                    (type_name == 'File' and qos_type == 2) or
                                    (type_name == 'Streaming' and qos_type == 3) or
                                    (type_name == 'Interactive' and qos_type == 4) or
                                    (type_name == 'RemoteControl' and qos_type == 5)):
                                    if info['loss_rate'] < threshold:
                                        throughput += info['total_sent'] * info['weight']
                throughput_data.append(throughput * 10)
            
            bars = ax1.bar(x + i * width - offset, throughput_data, width, 
                          label=alg_name, color=colors[i % len(colors)], alpha=0.8)
            
            # 为柱状图添加标签
            for bar, value in zip(bars, throughput_data):
                height = bar.get_height()
                if height > 0:
                    ax1.text(bar.get_x() + bar.get_width()/2., height,
                            f'{value:,.0f}',
                            ha='center', va='bottom', fontsize=8, color='blue')
        
        ax1.set_xlabel('业务类型', fontsize=12)
        ax1.set_ylabel('加权总吞吐量', fontsize=12, color='blue')
        ax1.tick_params(axis='y', labelcolor='blue')
        ax1.set_xticks(x)
        ax1.set_xticklabels(type_names, rotation=45)
        ax1.grid(True, axis='y', linestyle='--', alpha=0.3)
        # 将左侧图例移到坐标轴外面
        ax1.legend(bbox_to_anchor=(-0.15, 1), loc='upper right')
        
        # 右侧Y轴：完成率（折线图）
        ax2 = ax1.twinx()
        
        markers = ['o', 's', '^', 'D']
        for i, alg_name in enumerate(algorithm_names):
            if alg_name not in all_satisfaction_rates:
                continue
                
            rates = [all_satisfaction_rates[alg_name].get(type_name, 0) for type_name in type_names]
            line = ax2.plot(x, rates, marker=markers[i % len(markers)], linewidth=2, markersize=8, 
                          color=colors[i % len(colors)], alpha=0.8, label=f'{alg_name}完成率')
            
            # 为折线图添加标签
            for j, rate in enumerate(rates):
                if rate > 0:
                    ax2.annotate(f'{rate:.1f}%', (j, rate), textcoords="offset points", 
                                xytext=(0,10), ha='center', fontsize=8, color=colors[i % len(colors)])
        
        ax2.set_ylabel('完成率 (%)', fontsize=12, color='red')
        ax2.tick_params(axis='y', labelcolor='red')
        ax2.grid(True, axis='y', linestyle='--', alpha=0.3)
        # 将右侧图例移到坐标轴外面
        ax2.legend(bbox_to_anchor=(1.15, 1), loc='upper left')
        
        plt.title('多算法性能对比：完成率 vs 加权总吞吐量', fontsize=16, pad=20) #这里有两个
        plt.tight_layout()
        # 为左右图例留出空间
        plt.subplots_adjust(left=0.1, right=0.85)
        plt.savefig('Statistics_874/result/algorithm_comparison_multi_overall.png', dpi=300, bbox_inches='tight')
        plt.close()
        
        # 打印总体对比统计
        print("\n=== 多算法总体性能对比 ===")
        for alg_name in algorithm_names:
            if alg_name in all_total_weights:
                print(f"{alg_name}算法总加权吞吐量: {all_total_weights[alg_name]:,} 放大10倍后")
        
        print("\n=== 各业务类型完成率对比 ===")
        for type_name in type_names:
            print(f"\n{type_name}:")
            for alg_name in algorithm_names:
                if alg_name in all_satisfaction_rates:
                    rate = all_satisfaction_rates[alg_name].get(type_name, 0)
                    print(f"  {alg_name}完成率: {rate:.1f}%")

    # ========== 新增：满足丢包率约束的业务流total_received对比图 ==========
    # 获取所有业务类型
    all_satisfaction_types = set()
    for satisfaction_stats in all_satisfaction_stats.values():
        all_satisfaction_types.update(satisfaction_stats.keys())
    
    if all_satisfaction_types:
        # 创建对比图（双Y轴）
        fig, ax1 = plt.subplots(figsize=(16, 10))
        
        type_names = list(all_satisfaction_types)
        x = np.arange(len(type_names))
        
        # 左侧Y轴：满足约束的业务流总收包数（柱状图）
        colors = ['#1f77b4', '#ff7f0e', '#2ca02c', '#d62728']  # 更鲜明的颜色
        width = 0.2
        offset = (len(algorithm_names) - 1) * width / 2
        
        for i, alg_name in enumerate(algorithm_names):
            if alg_name not in all_satisfaction_stats:
                continue
                
            # 收集该算法各业务类型满足约束的总收包数
            satisfied_received_data = []
            for type_name in type_names:
                if type_name in all_satisfaction_stats[alg_name]:
                    satisfied_received = all_satisfaction_stats[alg_name][type_name]['satisfied_total_received'] * 10  # 放大10倍
                else:
                    satisfied_received = 0
                satisfied_received_data.append(satisfied_received)
            
            bars = ax1.bar(x + i * width - offset, satisfied_received_data, width, 
                          label=alg_name, color=colors[i % len(colors)], alpha=0.8)
            
            # 为柱状图添加标签
            for bar, value in zip(bars, satisfied_received_data):
                height = bar.get_height()
                if height > 0:
                    ax1.text(bar.get_x() + bar.get_width()/2., height,
                            f'{value:,.0f}',
                            ha='center', va='bottom', fontsize=8, color='blue')
        
        ax1.set_xlabel('业务类型', fontsize=12)
        ax1.set_ylabel('满足约束的业务流总收包数', fontsize=12, color='blue')
        ax1.tick_params(axis='y', labelcolor='blue')
        ax1.set_xticks(x)
        ax1.set_xticklabels(type_names, rotation=45)
        ax1.grid(True, axis='y', linestyle='--', alpha=0.3)
        # 将左侧图例移到坐标轴外面
        ax1.legend(bbox_to_anchor=(-0.15, 1), loc='upper right')
        
        # 右侧Y轴：完成率（折线图）
        ax2 = ax1.twinx()
        
        markers = ['o', 's', '^', 'D']
        for i, alg_name in enumerate(algorithm_names):
            if alg_name not in all_satisfaction_rates:
                continue
                
            rates = [all_satisfaction_rates[alg_name].get(type_name, 0) for type_name in type_names]
            line = ax2.plot(x, rates, marker=markers[i % len(markers)], linewidth=2, markersize=8, 
                          color=colors[i % len(colors)], alpha=0.8, label=f'{alg_name}完成率')
            
            # 为折线图添加标签
            for j, rate in enumerate(rates):
                if rate > 0:
                    ax2.annotate(f'{rate:.1f}%', (j, rate), textcoords="offset points", 
                                xytext=(0,10), ha='center', fontsize=8, color=colors[i % len(colors)])
        
        ax2.set_ylabel('完成率 (%)', fontsize=12, color='red')
        ax2.tick_params(axis='y', labelcolor='red')
        ax2.grid(True, axis='y', linestyle='--', alpha=0.3)
        # 将右侧图例移到坐标轴外面
        ax2.legend(bbox_to_anchor=(1.15, 1), loc='upper left')
        
        plt.title('多算法性能对比：完成率 vs 满足约束的业务流总收包数', fontsize=16, pad=20)
        plt.tight_layout()
        # 为左右图例留出空间
        plt.subplots_adjust(left=0.1, right=0.85)
        plt.savefig('Statistics_874/result/algorithm_comparison_satisfied_received.png', dpi=300, bbox_inches='tight')
        plt.close()
        
        # 打印满足约束的业务流总收包数对比统计
        print("\n=== 满足约束的业务流总收包数对比 ===")
        for type_name in type_names:
            print(f"\n{type_name}:")
            for alg_name in algorithm_names:
                if alg_name in all_satisfaction_stats and type_name in all_satisfaction_stats[alg_name]:
                    satisfied_received = all_satisfaction_stats[alg_name][type_name]['satisfied_total_received'] * 10
                    print(f"  {alg_name}满足约束总收包数: {satisfied_received:,} 放大10倍后")
    

    # ========== 新增：统计不同算法满足约束的总吞吐量和加权吞吐量 ==========
    # 计算各算法的总吞吐量和加权吞吐量
    algorithm_total_throughput = {}
    algorithm_weighted_throughput = {}
    
    for alg_name in algorithm_names:
        if alg_name not in all_satisfaction_stats:
            continue
            
        total_throughput = 0
        weighted_throughput = 0
        
        for type_name, stats in all_satisfaction_stats[alg_name].items():
            # 计算总吞吐量（所有满足约束的业务流收包数）
            satisfied_received = stats['satisfied_total_received'] * 10  # 放大10倍
            throughput = satisfied_received * 1024 * 8 / 50 * 1.378 / 1000000  # 转换为Mbps
            total_throughput += throughput
            
            # 加权吞吐量已经在统计时计算好了
            weighted_throughput += stats['satisfied_weighted_throughput'] * 10 * 1024 * 8 / 50 * 1.378 / 1000000  # 转换为Mbps
        
        algorithm_total_throughput[alg_name] = total_throughput
        algorithm_weighted_throughput[alg_name] = weighted_throughput
    
    # 绘制总吞吐量和加权吞吐量对比图
    if algorithm_total_throughput:
        fig, (ax1, ax2) = plt.subplots(2, 1, figsize=(14, 12))
        
        # 上半部分：总吞吐量对比
        alg_names = list(algorithm_total_throughput.keys())
        total_throughput_values = list(algorithm_total_throughput.values())
        
        colors = ['#1f77b4', '#ff7f0e', '#2ca02c', '#d62728', '#9467bd', '#8c564b']
        bars1 = ax1.bar(alg_names, total_throughput_values, color=colors[:len(alg_names)], alpha=0.8, width=0.6)
        ax1.set_xlabel('算法', fontsize=12)
        ax1.set_ylabel('满足约束的总吞吐量 (Mbps)', fontsize=12, color='blue')
        ax1.tick_params(axis='y', labelcolor='blue')
        ax1.grid(True, axis='y', linestyle='--', alpha=0.3)
        ax1.set_title('各算法满足约束的总吞吐量对比', fontsize=14, pad=20)
        
        # 为柱状图添加标签
        for bar, value in zip(bars1, total_throughput_values):
            height = bar.get_height()
            ax1.text(bar.get_x() + bar.get_width()/2., height,
                    f'{value:.2f}Mbps',
                    ha='center', va='bottom', fontsize=10, color='blue')
        
        # 下半部分：加权吞吐量对比
        weighted_throughput_values = [algorithm_weighted_throughput[alg] for alg in alg_names]
        bars2 = ax2.bar(alg_names, weighted_throughput_values, color=colors[:len(alg_names)], alpha=0.8, width=0.6)
        ax2.set_xlabel('算法', fontsize=12)
        ax2.set_ylabel('满足约束的服务收益 (Mbps)', fontsize=12, color='red')
        ax2.tick_params(axis='y', labelcolor='red')
        ax2.grid(True, axis='y', linestyle='--', alpha=0.3)
        ax2.set_title('各算法满足约束的服务收益对比', fontsize=14, pad=20)
        
        # 为柱状图添加标签
        for bar, value in zip(bars2, weighted_throughput_values):
            height = bar.get_height()
            ax2.text(bar.get_x() + bar.get_width()/2., height,
                    f'{value:.2f}Mbps',
                    ha='center', va='bottom', fontsize=10, color='red')
        
        plt.tight_layout()
        plt.savefig('Statistics_874/result/algorithm_throughput_comparison.png', dpi=300, bbox_inches='tight')
        plt.close()
        
        # 打印吞吐量统计信息
        print("\n=== 各算法吞吐量统计 ===")
        for alg_name in alg_names:
            print(f"\n{alg_name}:")
            print(f"  满足约束总吞吐量: {algorithm_total_throughput[alg_name]:.2f}Mbps")
            print(f"  满足约束加权吞吐量: {algorithm_weighted_throughput[alg_name]:.2f}Mbps")
            
            # 计算各业务类型的贡献
            print(f"  各业务类型贡献:")
            for type_name, stats in all_satisfaction_stats[alg_name].items():
                if stats['satisfied'] > 0:
                    type_throughput = stats['satisfied_total_received'] * 10 * 1024 * 8 / 50 * 1.378 / 1000000
                    type_weighted_throughput = stats['satisfied_weighted_throughput'] * 10 * 1024 * 8 / 50 * 1.378 / 1000000
                    print(f"    {type_name}: 总吞吐量{type_throughput:.2f}Mbps, 加权吞吐量{type_weighted_throughput:.2f}Mbps")
        

    # ========== 新增：分业务类别对比满足约束的业务流总收包数 ==========
    # 为每种业务类型单独绘制对比图
    for type_name in all_satisfaction_types:
        # 收集各算法的数据
        satisfied_received_data = []
        satisfaction_rates_data = []
        valid_algorithms = []
        
        for alg_name in algorithm_names:
            if alg_name in all_satisfaction_stats and type_name in all_satisfaction_stats[alg_name]:
                stats = all_satisfaction_stats[alg_name][type_name]
                if stats['total'] > 0:
                    satisfied_received = stats['satisfied_total_received'] * 10  # 放大10倍
                    satisfaction_rate = stats['satisfied'] / stats['total'] * 100
                    satisfied_received_data.append(satisfied_received)
                    satisfaction_rates_data.append(satisfaction_rate)
                    valid_algorithms.append(alg_name)
        
        if not valid_algorithms or len(valid_algorithms) < 2:
            continue
            
        # 创建对比图（双Y轴）
        fig, ax1 = plt.subplots(figsize=(12, 8))
        
        # 左侧Y轴：满足约束的业务流总收包数（柱状图）
        colors = ['#1f77b4', '#ff7f0e', '#2ca02c', '#d62728', '#9467bd', '#8c564b']  # 更多颜色
        bars = ax1.bar(valid_algorithms, satisfied_received_data, color=colors[:len(valid_algorithms)], alpha=0.8, width=0.6)
        ax1.set_xlabel('算法', fontsize=12)
        ax1.set_ylabel('满足约束的业务流总收包数', fontsize=12, color='blue')
        ax1.tick_params(axis='y', labelcolor='blue')
        ax1.grid(True, axis='y', linestyle='--', alpha=0.3)
        
        # 为柱状图添加标签
        for bar, count in zip(bars, satisfied_received_data):
            height = bar.get_height()
            if height > 0:
                ax1.text(bar.get_x() + bar.get_width()/2., height,
                        f'{count:,}',
                        ha='center', va='bottom', fontsize=10, color='blue')
        
        # 右侧Y轴：完成率（折线图）
        ax2 = ax1.twinx()
        line = ax2.plot(valid_algorithms, satisfaction_rates_data, 'o-', linewidth=3, markersize=10, 
                       color='#e377c2', alpha=0.8, label='完成率')  # 紫色
        ax2.set_ylabel('完成率 (%)', fontsize=12, color='red')
        ax2.tick_params(axis='y', labelcolor='red')
        ax2.grid(True, axis='y', linestyle='--', alpha=0.3)
        
        # 为折线图添加标签
        for i, (alg, rate) in enumerate(zip(valid_algorithms, satisfaction_rates_data)):
            ax2.annotate(f'{rate:.1f}%', (i, rate), textcoords="offset points", 
                        xytext=(0,10), ha='center', fontsize=10, color='red')
        
        # 添加阈值信息
        threshold = 0
        for alg_name in algorithm_names:
            if alg_name in all_satisfaction_stats and type_name in all_satisfaction_stats[alg_name]:
                threshold = all_satisfaction_stats[alg_name][type_name]['threshold']
                break
        
        if threshold > 0:
            ax2.axhline(y=threshold*100, color='orange', linestyle='--', alpha=0.7, 
                       linewidth=2, label=f'阈值: {threshold:.0e}')
            # 将图例移到坐标轴外面
            ax2.legend(bbox_to_anchor=(1.15, 1), loc='upper left')
        
        # 添加统计信息
        total_flows = sum(all_satisfaction_stats[alg][type_name]['total'] for alg in valid_algorithms if alg in all_satisfaction_stats)
        satisfied_flows = sum(all_satisfaction_stats[alg][type_name]['satisfied'] for alg in valid_algorithms if alg in all_satisfaction_stats)
        
        # 构建各算法满足约束吞吐量统计信息
        throughput_info = []
        for i, alg_name in enumerate(valid_algorithms):
            throughput = satisfied_received_data[i] * 1024 * 8 / 50 * 1.378 / 1000000
            throughput_info.append(f'{alg_name}: {throughput:.2f}Mbps')
        
        info_text = f'总流数: {total_flows}\n满足约束流数: {satisfied_flows}\n各算法满足约束吞吐量:\n' + '\n'.join(throughput_info)
        ax1.text(0.02, 0.98, info_text, 
                transform=ax1.transAxes, verticalalignment='top', 
                bbox=dict(boxstyle='round', facecolor='wheat', alpha=0.8))
        
        plt.title(f'{type_name}业务满足约束性能对比 (多算法)\n仅满足QoS约束的业务流', fontsize=16, pad=20)
        plt.tight_layout()
        # 为图例留出空间
        plt.subplots_adjust(right=0.85)
        plt.savefig(f'Statistics_874/result/satisfied_received_comparison_{type_name}.png', dpi=300, bbox_inches='tight')
        plt.close()
        
        # 打印该业务类型的详细对比统计（只统计满足约束的业务流）
        print(f"\n=== {type_name}业务满足约束性能详细对比（仅满足QoS约束的业务流） ===")
        for i, alg_name in enumerate(valid_algorithms):
            stats = all_satisfaction_stats[alg_name][type_name]
            print(f"{alg_name}:")
            print(f"  总流数: {stats['total']}")
            print(f"  满足约束流数: {stats['satisfied']}")
            print(f"  完成率: {satisfaction_rates_data[i]:.1f}%")
            print(f"  满足约束总收包数: {satisfied_received_data[i]:,} 放大10倍后")
            print(f"  平均每流满足约束收包数: {satisfied_received_data[i]//stats['satisfied'] if stats['satisfied'] > 0 else 0:,}")

    # ========== 新增：业务类别汇总对比图 ==========
    # 创建业务类别汇总对比图，展示各算法在不同业务类型上的表现
    if all_satisfaction_types:
        # 准备数据
        type_names = list(all_satisfaction_types)
        x = np.arange(len(type_names))
        
        # 创建子图
        fig, (ax1, ax2) = plt.subplots(2, 1, figsize=(16, 12))
        
        # 上半部分：满足约束的业务流总收包数对比
        colors = ['#1f77b4', '#ff7f0e', '#2ca02c', '#d62728', '#9467bd', '#8c564b']
        width = 0.15
        offset = (len(algorithm_names) - 1) * width / 2
        
        for i, alg_name in enumerate(algorithm_names):
            if alg_name not in all_satisfaction_stats:
                continue
                
            satisfied_received_data = []
            for type_name in type_names:
                if type_name in all_satisfaction_stats[alg_name]:
                    satisfied_received = all_satisfaction_stats[alg_name][type_name]['satisfied_total_received'] * 10
                else:
                    satisfied_received = 0
                satisfied_received_data.append(satisfied_received)
            
            bars = ax1.bar(x + i * width - offset, satisfied_received_data, width, 
                          label=alg_name, color=colors[i % len(colors)], alpha=0.8)
            
            # 为柱状图添加标签
            for bar, value in zip(bars, satisfied_received_data):
                height = bar.get_height()
                if height > 0:
                    ax1.text(bar.get_x() + bar.get_width()/2., height,
                            f'{value:,.0f}',
                            ha='center', va='bottom', fontsize=8, color='blue')
        
        ax1.set_xlabel('业务类型', fontsize=12)
        ax1.set_ylabel('满足约束的业务流总收包数', fontsize=12, color='blue')
        ax1.tick_params(axis='y', labelcolor='blue')
        ax1.set_xticks(x)
        ax1.set_xticklabels(type_names, rotation=45)
        ax1.grid(True, axis='y', linestyle='--', alpha=0.3)
        ax1.legend(bbox_to_anchor=(1.02, 1), loc='upper left')
        ax1.set_title('各算法满足约束的业务流总收包数对比\n仅满足QoS约束的业务流', fontsize=14, pad=20)
        
        # 下半部分：完成率对比
        for i, alg_name in enumerate(algorithm_names):
            if alg_name not in all_satisfaction_rates:
                continue
                
            rates = [all_satisfaction_rates[alg_name].get(type_name, 0) for type_name in type_names]
            line = ax2.plot(x, rates, marker='o', linewidth=2, markersize=8, 
                          color=colors[i % len(colors)], alpha=0.8, label=alg_name)
            
            # 为折线图添加标签
            for j, rate in enumerate(rates):
                if rate > 0:
                    ax2.annotate(f'{rate:.1f}%', (j, rate), textcoords="offset points", 
                                xytext=(0,10), ha='center', fontsize=8, color=colors[i % len(colors)])
        
        ax2.set_xlabel('业务类型', fontsize=12)
        ax2.set_ylabel('完成率 (%)', fontsize=12, color='red')
        ax2.tick_params(axis='y', labelcolor='red')
        ax2.set_xticks(x)
        ax2.set_xticklabels(type_names, rotation=45)
        ax2.grid(True, axis='y', linestyle='--', alpha=0.3)
        ax2.legend(bbox_to_anchor=(1.02, 1), loc='upper left')
        ax2.set_title('各算法完成率对比', fontsize=14, pad=20)
        
        plt.tight_layout()
        plt.subplots_adjust(right=0.85)
        plt.savefig('Statistics_874/result/business_category_summary_comparison.png', dpi=300, bbox_inches='tight')
        plt.close()
        
        # 打印汇总统计（只统计满足约束的业务流）
        print("\n=== 业务类别汇总对比统计（仅满足QoS约束的业务流） ===")
        for type_name in type_names:
            print(f"\n{type_name}业务汇总:")
            for alg_name in algorithm_names:
                if alg_name in all_satisfaction_stats and type_name in all_satisfaction_stats[alg_name]:
                    stats = all_satisfaction_stats[alg_name][type_name]
                    satisfied_received = stats['satisfied_total_received'] * 10
                    satisfaction_rate = stats['satisfied'] / stats['total'] * 100 if stats['total'] > 0 else 0
                    print(f"  {alg_name}: 完成率{satisfaction_rate:.1f}%, 满足约束收包数{satisfied_received:,}")

    # ========== 新增：各算法不同业务类型总吞吐量对比图 ==========
    # 统计所有算法的main_type=1的高优先级业务、各类qos_subtype的QoS保障业务、以及main_type=3的尽力而为业务的总吞吐量
    business_type_throughput = {}
  
    # 定义业务类型(改动)
    business_types = {
        '高优先级': {'main_type': 1, 'qos_subtype': None, 'use_satisfied': False},
        'Command': {'main_type': 2, 'qos_subtype': 1, 'use_satisfied': False},
        'File': {'main_type': 2, 'qos_subtype': 2, 'use_satisfied': False},
        'Streaming': {'main_type': 2, 'qos_subtype': 3, 'use_satisfied': False},
        'Interactive': {'main_type': 2, 'qos_subtype': 4, 'use_satisfied': False},
        'RemoteControl': {'main_type': 2, 'qos_subtype': 5, 'use_satisfied': False},
        '尽力而为': {'main_type': 3, 'qos_subtype': None, 'use_satisfied': False}
    }
    high_priority_throughput = {}
    # 计算各算法各业务类型的吞吐量
    for alg_name in algorithm_names:
        if alg_name not in all_flow_informs:
            continue
            
        business_type_throughput[alg_name] = {}
        high_priority_total = 0 # 高优先级业务总吞吐量
        for type_name, type_config in business_types.items():
            total_throughput = 0
            
            for flow_id, info in all_flow_informs[alg_name].items():
                if 'loss_rate' not in info:
                    continue
                    
                # 检查业务类型匹配
                if type_config['main_type'] == 1:  # 高优先级业务
                    if info['main_type'] == 1:
                        if type_config['use_satisfied']:
                            # 使用满足约束的收包数
                            if info['loss_rate'] < 1e-3:  # 高优先级阈值
                                total_throughput += info['total_received']
                                high_priority_total += info['total_received']
                        else:
                            # 使用总收包数
                            total_throughput += info['total_received']
                            high_priority_total += info['total_received']
                            
                elif type_config['main_type'] == 2:  # QoS保障业务
                    if info['main_type'] == 2 and info['qos_subtype'] == type_config['qos_subtype']:
                        if type_config['use_satisfied']:
                            # 使用满足约束的收包数
                            threshold = 1e-4 if type_config['qos_subtype'] in [1, 5] else 1e-3  # Command和RemoteControl阈值
                            delay_ok = True
                            if type_config['qos_subtype'] in [3, 4, 5]:  # Streaming, Interactive, RemoteControl需要检查时延
                                delay_count = info.get('delay_count', 0)
                                delay_ok = (info['total_received'] > 0 and delay_count / info['total_received'] <= 0.05) or info['total_received'] == 0
                            
                            if info['loss_rate'] < threshold and delay_ok:
                                total_throughput += info['total_received']
                        else:
                            # 使用总收包数
                            total_throughput += info['total_received']
                            
                elif type_config['main_type'] == 3:  # 尽力而为业务
                    if info['main_type'] == 3:
                        if type_config['use_satisfied']:
                            # 使用满足约束的收包数（尽力而为业务没有明确的QoS约束，这里使用总收包数）
                            total_throughput += info['total_received']
                        else:
                            # 使用总收包数
                            total_throughput += info['total_received']
            
            # 转换为Mbps
            business_type_throughput[alg_name][type_name] = total_throughput * 10 * 1024 * 8 / 50 * 1.378 / 1000000
            # 存储高优先级业务总吞吐量（转换为Mbps）
        high_priority_throughput[alg_name] = high_priority_total * 10 * 1024 * 8 / 50 * 1.378 / 1000000
    
    # 绘制各算法不同业务类型总吞吐量对比图
    if business_type_throughput:
        # 准备数据
        type_names = list(business_types.keys())
        x = np.arange(len(type_names))
        
        # 创建子图
        fig, ax = plt.subplots(figsize=(16, 10))
        
        # 绘制柱状图
        colors = ['#1f77b4', '#ff7f0e', '#2ca02c', '#d62728', '#9467bd', '#8c564b']
        width = 0.15
        offset = (len(algorithm_names) - 1) * width / 2
        
        for i, alg_name in enumerate(algorithm_names):
            if alg_name not in business_type_throughput:
                continue
                
            throughput_data = []
            for type_name in type_names:
                throughput = business_type_throughput[alg_name].get(type_name, 0)
                throughput_data.append(throughput)
            
            bars = ax.bar(x + i * width - offset, throughput_data, width, 
                          label=alg_name, color=colors[i % len(colors)], alpha=0.8)
            
            # 为柱状图添加标签
            for bar, value in zip(bars, throughput_data):
                height = bar.get_height()
                if height > 0:
                    ax.text(bar.get_x() + bar.get_width()/2., height,
                            f'{value:.2f}',
                            ha='center', va='bottom', fontsize=8, color='blue')
        
        ax.set_xlabel('业务类型', fontsize=12)
        ax.set_ylabel('总吞吐量 (Mbps)', fontsize=12)
        ax.set_xticks(x)
        ax.set_xticklabels(type_names, rotation=45)
        ax.grid(True, axis='y', linestyle='--', alpha=0.3)
        ax.legend(bbox_to_anchor=(1.02, 1), loc='upper left')
        ax.set_title('各算法不同业务类型总吞吐量对比\n(高优先级和QoS保障业务：满足约束收包数 | 尽力而为业务：总收包数)', fontsize=14, pad=20)
        
        plt.tight_layout()
        plt.subplots_adjust(right=0.85)
        plt.savefig('Statistics_874/result/business_type_throughput_comparison.png', dpi=300, bbox_inches='tight')
        plt.close()
        
        # 打印吞吐量统计信息
        print("\n=== 各算法不同业务类型总吞吐量统计 ===")
        for alg_name in algorithm_names:
            if alg_name in business_type_throughput:
                print(f"\n{alg_name}算法:")
                for type_name in type_names:
                    throughput = business_type_throughput[alg_name].get(type_name, 0)
                    print(f"  {type_name}: {throughput:.2f}Mbps")
    return algorithm_total_throughput,all_satisfaction_rates,high_priority_throughput #各算法总吞吐量，完成率
    
    

def Policy_plot():
    Total_Packets_LBBD = [22308004,30159288]
    Total_Packets_LBBD_Weight = [83182227,198170930]
    Total_Gbps_LBBD = []
    Total_Gbps_LBBD_Weight = []
    for i in range(len(Total_Packets_LBBD)):
        Total_Gbps_LBBD.append(Total_Packets_LBBD[i] * 8 *10240 / 1000000000 / 50 * 1.378)
        Total_Gbps_LBBD_Weight.append(Total_Packets_LBBD_Weight[i] * 8 *10240 / 1000000000 / 50 * 1.378)
    Lost_Rate_LBBD = [0]



    Total_Packets_DB = []
    Total_Gbps_DB = []
    Lost_Rate_DB = []

    Total_Packets_MinHop = [18482657]
    Total_Packets_MinHop_Weight = [75112499]
    Total_Gbps_DB = []
    Lost_Rate_DB = []

    Total_Packets_GSSC = [21423442]
    Total_Packets_GSSC_Weight = [98670930]
    Total_Gbps_GSSC = []
    Lost_Rate_GSSC = []
    

def Count_Delay(filename = 'Server_Trace_MinHop_1300.txt'):
    """
    统计Server_Trace文件中保存的时延信息
    记录对于任意一个Flow ID，时延值大于300ms的包的数量
    将其以Flow ID的顺序保存到per_flow_stats.xlsx文件的第2个sheet的第7列中
    """
    import re
    from openpyxl import load_workbook
    
    # 正则表达式匹配时延信息
    delay_pattern = re.compile(r'TraceDelay:.*?Flow ID: (\d+).*?Delay: \+(\d+\.?\d*e?[+-]?\d*)ns')
    
    # 存储每个Flow ID的时延大于300ms的包数量
    flow_delay_count = defaultdict(int)
    
    try:
        # 读取Server_Trace.txt文件
        with open(filename, 'r', encoding='utf-8') as f:
            for line_num, line in enumerate(f, 1):
                # 查找包含时延信息的行
                if 'TraceDelay:' in line:
                    match = delay_pattern.search(line)
                    if match:
                        flow_id = int(match.group(1))
                        delay_ns = float(match.group(2))
                        
                        # 将纳秒转换为毫秒
                        delay_ms = delay_ns / 1_000_000
                        
                        # 统计时延大于500ms的包
                        if delay_ms > 500:
                            flow_delay_count[flow_id] += 1
                            
        print(f"成功读取{filename}文件，共处理了{line_num}行")
        
    except FileNotFoundError:
        print(f"错误：找不到{filename}文件")
        return
    except Exception as e:
        print(f"读取{filename}文件时出错: {e}")
        return
    
    # 检查是否有有效的时延数据
    if not flow_delay_count:
        print("警告：没有找到有效的时延数据")
        return
    
    try:
        # 提取文件名（不含路径）
        base_name = os.path.basename(filename) # 例如 'Server_Trace_12_9_MinHop_1300.txt'

        #使用正则提取：后四段并保留下划线（_12_9_MinHop_1300）
        match = re.search(r'((?:_[^_]+){4})\.txt$', base_name)
        if not match:
            raise ValueError(f"❌ 文件名不符合后四字段格式: {base_name}")
        suffix = match.group(1)  # _12_9_MinHop_1300

        # 构造输出文件名
        file = f"Statistics_874/data/per_flow_stats{suffix}.xlsx"
        # 加载现有的Excel文件
        wb = load_workbook(file)
        
        # 获取第2个sheet（TotalStats）
        if 'TotalStats' in wb.sheetnames:
            ws = wb['TotalStats']
        else:
            print("错误：找不到TotalStats工作表")
            return
        
        # 在第7列添加标题
        ws['G1'] = 'DelayCount_>500ms'
        
        # 获取现有的Flow ID列表
        existing_flow_ids = []
        for row in ws.iter_rows(min_row=2, max_col=1):
            if row[0].value is not None:
                try:
                    existing_flow_ids.append(int(row[0].value))
                except (ValueError, TypeError):
                    continue
        
        # 按Flow ID顺序添加时延统计
        for i, flow_id in enumerate(existing_flow_ids, start=2):
            delay_count = flow_delay_count.get(flow_id, 0)
            ws[f'G{i}'] = delay_count
        
        # 保存文件
        wb.save(file)
        
        print(f"成功将时延统计信息保存到{file}文件的第2个sheet第7列")
        print(f"统计了{len(flow_delay_count)}个Flow ID的时延信息")
        
        # 输出统计摘要
        total_delayed_packets = sum(flow_delay_count.values())
        print(f"时延大于500ms的总包数: {total_delayed_packets}")
        
        if flow_delay_count:
            max_delay_flow = max(flow_delay_count.items(), key=lambda x: x[1])
            print(f"时延大于500ms包数最多的Flow ID: {max_delay_flow[0]}，包数: {max_delay_flow[1]}")
        
    except FileNotFoundError:
        print("错误：找不到{file}文件，请先运行Data_Stats函数生成该文件")
        return
    except Exception as e:
        print(f"保存Excel文件时出错: {e}")
        return

def Calculate_Congest(flow_files):
    """
    计算设备负载率和Jain公平性指数
    
    Args:
        flow_files: 包含sat_device_stats.xlsx文件路径的列表
    
    Returns:
        dict: 包含每个文件的Jain公平性指数的字典
    """
    import pandas as pd
    from openpyxl import load_workbook
    import numpy as np
    
    # 设备最大吞吐量配置（Gbps）
    device_max_throughput = {
        1: 25, 2: 25, 3: 25, 4: 25,      # Device ID 1-4: 25Gbps
        5: 100, 6: 100,                   # Device ID 5-6: 100Gbps
        7: 250, 8: 250, 9: 250, 10: 250  # Device ID 7-10: 250Gbps
    }
    
    # 数据包大小（字节）
    packet_size = 10240  # 10KB
    
    # 存储每个文件的Jain公平性指数
    jain_fairness_indices = {}
    
    for file_path in flow_files:
        try:
            print(f"正在处理文件: {file_path}")
            
            # 读取Excel文件的第一个sheet
            wb = load_workbook(file_path)
            ws = wb['Per10sDeviceStats']
            
            # 将工作表数据转换为DataFrame
            data = []
            for row in ws.iter_rows(min_row=2, values_only=True):
                if row[0] is not None:  # 跳过空行
                    data.append(row)
            
            df = pd.DataFrame(data, columns=['Time(ms)', 'NodeID', 'DeviceType', 'DeviceID', 'Txcount', 'Rxcount'])
            
            # 确保数值列的数据类型正确
            df['Time(ms)'] = pd.to_numeric(df['Time(ms)'], errors='coerce')
            df['NodeID'] = pd.to_numeric(df['NodeID'], errors='coerce')
            df['DeviceID'] = pd.to_numeric(df['DeviceID'], errors='coerce')
            df['Txcount'] = pd.to_numeric(df['Txcount'], errors='coerce')
            df['Rxcount'] = pd.to_numeric(df['Rxcount'], errors='coerce')
            
            # 删除包含NaN的行
            df = df.dropna()
            
            # 按NodeID和DeviceID分组，计算总收包数和发包数
            device_stats = df.groupby(['NodeID', 'DeviceType', 'DeviceID']).agg({
                'Txcount': 'sum',
                'Rxcount': 'sum'
            }).reset_index()
            
            # 计算吞吐量（Gbps）
            # 吞吐量 = (包数 * 包大小 * 8位) / (时间间隔 * 10^9)
            # 假设总时间为所有时间点的总和，这里简化计算
            total_time_ms = float(df['Time(ms)'].max()) - float(df['Time(ms)'].min()) + 10000  # 假设每个时间间隔为10秒
            total_time_seconds = total_time_ms / 1000
            
            device_stats['Tx_throughput_gbps'] = (device_stats['Txcount'] * packet_size * 8) / (1e9)
            device_stats['Rx_throughput_gbps'] = (device_stats['Rxcount'] * packet_size * 8) / (1e9)
            
            # 计算负载率
            device_stats['Tx_load_rate'] = 0.0
            device_stats['Rx_load_rate'] = 0.0
            
            for idx, row in device_stats.iterrows():
                device_id = int(row['DeviceID'])
                max_throughput = device_max_throughput.get(device_id, 25)  # 默认25Gbps
                
                # 计算负载率
                tx_throughput = float(row['Tx_throughput_gbps'])
                rx_throughput = float(row['Rx_throughput_gbps'])
                
                device_stats.at[idx, 'Tx_load_rate'] = (tx_throughput / max_throughput) * 100 if max_throughput > 0 else 0
                device_stats.at[idx, 'Rx_load_rate'] = (rx_throughput / max_throughput) * 100 if max_throughput > 0 else 0
            
            # 计算Jain公平性指数
            # 使用收包负载率计算公平性指数
            rx_load_rates = device_stats['Rx_load_rate'].values
            rx_load_rates = rx_load_rates[rx_load_rates > 0]  # 只考虑有负载的设备
            
            if len(rx_load_rates) > 0:
                # Jain's Fairness Index = (sum(x_i))^2 / (n * sum(x_i^2))
                sum_rates = float(np.sum(rx_load_rates))
                sum_squared_rates = float(np.sum(rx_load_rates ** 2))
                n = len(rx_load_rates)
                
                jain_index = (sum_rates ** 2) / (n * sum_squared_rates) if sum_squared_rates > 0 else 1.0
            else:
                jain_index = 1.0  # 如果没有负载，认为完全公平
            
            filename = os.path.basename(file_path)  # 取文件名 'sat_device_stats_12_18_Dijkstra_1400.xlsx'

            # 去掉前缀 'sat_device_stats_' 和后缀 '.xlsx'
            algo = filename[len('sat_device_stats_') : -len('.xlsx')]
            jain_fairness_indices[algo] = jain_index
            
            # 添加Jain公平性指数到设备统计中
            device_stats['Jain_Fairness_Index'] = jain_index
            
            # 保存到第三个sheet
            # 先检查是否存在第三个sheet，如果不存在则创建
            if len(wb.sheetnames) < 3:
                ws3 = wb.create_sheet('DeviceLoadAnalysis')
            else:
                ws3 = wb['DeviceLoadAnalysis']
            
            # 清空现有数据
            ws3.delete_rows(1, ws3.max_row)
            
            # 写入标题行
            headers = ['NodeID', 'DeviceType', 'DeviceID', 'TotalTxcount', 'TotalRxcount', 
                      'Tx_throughput_gbps', 'Rx_throughput_gbps', 'Tx_load_rate(%)', 'Rx_load_rate(%)', 'Jain_Fairness_Index']
            for col, header in enumerate(headers, 1):
                ws3.cell(row=1, column=col, value=header)
            
            # 写入数据
            for row_idx, (_, row) in enumerate(device_stats.iterrows(), 2):
                ws3.cell(row=row_idx, column=1, value=int(row['NodeID']))
                ws3.cell(row=row_idx, column=2, value=str(row['DeviceType']))
                ws3.cell(row=row_idx, column=3, value=int(row['DeviceID']))
                ws3.cell(row=row_idx, column=4, value=int(row['Txcount']))
                ws3.cell(row=row_idx, column=5, value=int(row['Rxcount']))
                ws3.cell(row=row_idx, column=6, value=round(float(row['Tx_throughput_gbps']), 4))
                ws3.cell(row=row_idx, column=7, value=round(float(row['Rx_throughput_gbps']), 4))
                ws3.cell(row=row_idx, column=8, value=round(float(row['Tx_load_rate']), 2))
                ws3.cell(row=row_idx, column=9, value=round(float(row['Rx_load_rate']), 2))
                ws3.cell(row=row_idx, column=10, value=round(float(row['Jain_Fairness_Index']), 4))
            
            # 保存文件
            wb.save(file_path)
            
            print(f"文件 {file_path} 处理完成")
            print(f"Jain公平性指数: {jain_index:.4f}")
            print(f"设备数量: {len(device_stats)}")
            print(f"有负载的设备数量: {len(rx_load_rates)}")
            
            # 输出一些统计信息
            if len(device_stats) > 0:
                print(f"平均发包负载率: {device_stats['Tx_load_rate'].mean():.2f}%")
                print(f"平均收包负载率: {device_stats['Rx_load_rate'].mean():.2f}%")
                print(f"最大发包负载率: {device_stats['Tx_load_rate'].max():.2f}%")
                print(f"最大收包负载率: {device_stats['Rx_load_rate'].max():.2f}%")
            
            print("-" * 50)
            
        except FileNotFoundError:
            print(f"错误：找不到文件 {file_path}")
            jain_fairness_indices[file_path] = None
        except Exception as e:
            print(f"处理文件 {file_path} 时出错: {e}")
            jain_fairness_indices[file_path] = None
    
    # 输出所有文件的Jain公平性指数对比
    print("\n=== 所有文件的Jain公平性指数对比 ===")
    for algo, jain_index in jain_fairness_indices.items():
        if jain_index is not None:
            print(f"{algo}: {jain_index:.4f}")
        else:
            print(f"{algo}: 处理失败")
    
    return jain_fairness_indices #负载均衡能力


def create_all_xlsx(filepath):
    prefix = "874_v4_NoneZero_system_0"
    suffix = ".txt"

    for filename in os.listdir(filepath):
        if filename.startswith(prefix) and filename.endswith(suffix):
            full_path = os.path.join(filepath, filename)
            Data_Stats(full_path)

def add_all_delay(path):
    pattern = os.path.join(path, "Server_Trace*.txt")
    for fullpath in glob.glob(pattern):
        print(f"正在处理: {fullpath}")
        Count_Delay(fullpath)

def plot_all_generator(path):
    pattern = os.path.join(path, "sat_device_stats*.xlsx")
    for fullpath in glob.glob(pattern):
        print(f"正在处理: {fullpath}")
        Plot_Generator(True,fullpath)
def plot_all_generator_p2p(path):
    pattern = os.path.join(path, "sat_device_stats*.xlsx")
    for fullpath in glob.glob(pattern):
        print(f"正在处理: {fullpath}")
        Plot_Generator_P2P(fullpath)

def extract_suffix(filename):
    """提取文件名中最后四个字段，格式如 _12_9_MinHop_1300"""
    name = os.path.splitext(os.path.basename(filename))[0]
    parts = name.split('_')
    if len(parts) >= 4:
        return "_".join(parts[-4:])
    return ""

def collect_input_lists(path):
    # 搜索文件
    flow_files = sorted(glob.glob(os.path.join(path, "businesses_generated*.txt")))
    data_files = sorted(glob.glob(os.path.join(path, "per_flow_stats*.xlsx")))
    sat_device_files = sorted(glob.glob(os.path.join(path, "sat_device_stats*.xlsx")))
    # 提取算法后缀
    suffixes = set()
    for fname in flow_files + data_files:
        suffix = extract_suffix(fname)
        if suffix:
            suffixes.add(suffix)

    # 生成算法名列表（按字典序排序）
    algorithm_names = sorted(suffixes)

    return flow_files, data_files, sat_device_files, algorithm_names

def Get_Total_Capacity(path,algorithm_names):
    """
    获取算法的能力列表
    """
    capacity_dict = {}
    simulate_time_dict = {}
    for name in algorithm_names:
        # 1. 构造匹配模式（必须以 name+.json 结尾）
        pattern = os.path.join(path, f"*{name}.json")
        matched_files = glob.glob(pattern)

        # 2. 检查匹配数量
        if len(matched_files) != 1:
            raise ValueError(f"[错误] 算法名 {name} 匹配到 {len(matched_files)} 个文件，必须有且仅有一个！")

        # 3. 打开并解析唯一文件
        file = matched_files[0]
        try:
            with open(file, 'r') as f:
                data = json.load(f)

                # ======= 卫星部分 ========
                constellations = data.get("constellations", [])
                satellite_count = len(constellations)
                beam_count = constellations[0]["commParams"]["beamCount"]
                beam_capacity = constellations[0]["commParams"]["beamCapacity"]

                # ======= 信关部分 ========
                gateways = data.get("gateway", {})
                gateway_count = len(gateways.get("positions", []))
                uplink = gateways.get("uplink", 0)
                downlink = gateways.get("downlink", 0)

                # ======= 仿真时间 ========
                simulate_end = data.get("simulate_end", None)
                if simulate_end is None:
                    raise KeyError(f"[错误] 文件 {file} 中缺少 'simulate_end' 字段")

                # ======= 计算总容量 ========
                sat_capacity = satellite_count * beam_count * beam_capacity
                gateway_capacity = gateway_count * uplink
                total_capacity = sat_capacity + gateway_capacity

                capacity_dict[name] = total_capacity
                simulate_time_dict[name] = simulate_end

        except Exception as e:
            raise RuntimeError(f"[错误] 读取或解析文件 {file} 失败：{e}")

    return capacity_dict, simulate_time_dict

def compute_efficiency(algorithm_total_throughput, simulate_time_dict, capacity_dict):
    """
    根据吞吐量、仿真时间、容量 计算费效比
    """
    efficiency_dict = {}
    for algo in algorithm_total_throughput:
        throughput = algorithm_total_throughput[algo]
        sim_time = simulate_time_dict.get(algo)
        capacity = capacity_dict.get(algo)

        if sim_time is None or capacity is None:
            raise ValueError(f"{algo} 缺失 simulate_time 或 capacity")

        if sim_time == 0 or capacity == 0:
            efficiency_dict[algo] = 0.0
        else:
            efficiency_dict[algo] =1e6 * throughput / (sim_time * capacity)
    
    return efficiency_dict

import pandas as pd
import numpy as np

def evaluate_multidomain_network(
    algorithm_total_throughput: dict,
    efficiency_dict: dict,
    jain_indices: dict,
    all_satisfaction_rates: dict
):
    """
    评估多域网络架构方案的综合性能
    使用AHP方法确定高层级维度权重（网络效率 vs 服务质量）
    
    Args:
        algorithm_total_throughput: 各算法总吞吐量 (Mbps)
        efficiency_dict: 各算法费效比
        jain_indices: 各算法Jain公平性指数
        all_satisfaction_rates: 各算法QoS完成率
        
    Returns:
        pd.DataFrame: 包含各算法综合评分的排序结果
    """
    # ========== Step 1: 构造原始数据DataFrame ==========
    rows = []
    for algo in algorithm_total_throughput:
        row = {
            '算法': algo,
            '吞吐量': algorithm_total_throughput[algo],
            '费效比': efficiency_dict.get(algo, np.nan),
            '负载均衡': jain_indices.get(algo, np.nan),
            'QoS完成率': np.mean(list(all_satisfaction_rates.get(algo, {}).values()))
        }
        rows.append(row)
    df = pd.DataFrame(rows).set_index("算法")

    # ========== Step 2: 数据预处理 ==========
    def max_normalize(col: pd.Series) -> pd.Series:
        """最大值归一化（正向指标）"""
        return col / (col.max() + 1e-9)  # 避免除零

    # 统一归一化所有指标
    df_norm = df.apply(max_normalize)


    # ========== Step 3: AHP确定高层权重 ==========
    def calculate_ahp_weights() -> dict:
        """AHP计算网络效率与服务质量的权重"""
        judgment_matrix = np.array([
            [1, 3],    # 网络效率 vs 服务质量 = 3 (稍微重要)
            [1/3, 1]
        ])
        eigenvalues, eigenvectors = np.linalg.eig(judgment_matrix)
        max_idx = np.argmax(eigenvalues)
        weights = np.real(eigenvectors[:, max_idx])
        return {
            '网络效率': weights[0] / weights.sum(),
            '服务质量': weights[1] / weights.sum()
        }

    ahp_weights = calculate_ahp_weights()
    print("\n=== AHP高层权重 ===")
    print(f"网络效率: {ahp_weights['网络效率']:.4f}")
    print(f"服务质量: {ahp_weights['服务质量']:.4f}")

    # ========== Step 4: 熵值法计算网络效率指标权重 ==========
    def entropy_weight(sub_df: pd.DataFrame) -> dict:
        """熵值法计算权重（输入需为比例标准化数据）"""
        # 比例标准化 (p_ij = x_ij / sum(x_ij))
        P = sub_df / (sub_df.sum(axis=0) + 1e-9)
        # 计算熵值
        E = - (P * np.log(P + 1e-9)).sum(axis=0) / np.log(len(sub_df))
        # 计算权重
        return (1 - E) / (1 - E).sum()

    # 仅对网络效率维度计算熵权
    eff_weights = entropy_weight(df_norm[['吞吐量', '费效比', '负载均衡']]).to_dict()
    qos_weights = {'QoS完成率': 1.0}  # 服务质量单指标权重

    # ========== Step 5: 综合权重计算 ==========
    total_weights = {
        **{k: v * ahp_weights['网络效率'] for k, v in eff_weights.items()},
        **{'QoS完成率': 1.0 * ahp_weights['服务质量']}
    }
    print("\n=== 最终指标权重 ===")
    for metric, w in total_weights.items():
        print(f"{metric}: {w:.4f}")

    # ========== Step 6: 计算综合得分 ==========
    df['综合得分'] = df_norm.mul(total_weights, axis=1).sum(axis=1)
    
    return df.sort_values('综合得分', ascending=False)
def get_radar_chart(high_priority_throughput: dict, df: pd.DataFrame,path: str):
     # 指标标签
    metrics = ['吞吐量', '高优先级业务吞吐量', '费效比', '负载均衡', 'QoS完成率']
    algos = df.index.tolist()

    # ====== Step 1: 构造原始数据表 ======
    data = {}
    for algo in algos:
        data[algo] = [
            df.loc[algo, '吞吐量'],
            high_priority_throughput.get(algo, np.nan),
            df.loc[algo, '费效比'],
            df.loc[algo, '负载均衡'],
            df.loc[algo, 'QoS完成率']
        ]

    # ====== Step 2: 转为归一化矩阵 ======
    data_array = np.array(list(data.values()))
    data_min = np.nanmin(data_array, axis=0)
    data_max = np.nanmax(data_array, axis=0)
    # data_norm = (data_array - data_min) / (data_max - data_min + 1e-8)
    # 归一化 + 缩放，避免出现0
    epsilon = 0.1  # 最低得分
    data_norm = (data_array - data_min) / (data_max - data_min + 1e-8)
    data_norm = data_norm * (1 - epsilon) + epsilon


    # 打印归一化后的数据矩阵
    print("\n==== 各算法归一化指标值 ====")
    for i, algo in enumerate(algos):
        print(f"{algo}:")
        for metric, value in zip(metrics, data_norm[i]):
            print(f"  {metric}: {value:.4f}")


    # ====== Step 3: 画雷达图 ======
    angles = np.linspace(0, 2 * np.pi, len(metrics), endpoint=False).tolist()
    angles += angles[:1]  # 闭合多边形

    fig, ax = plt.subplots(figsize=(6, 6), subplot_kw=dict(polar=True))

    for i, algo in enumerate(algos):
        values = data_norm[i].tolist()
        values += values[:1]  # 闭合
        ax.plot(angles, values, label=algo)
        ax.fill(angles, values, alpha=0.1)

    ax.set_xticks(angles[:-1])
    ax.set_xticklabels(metrics, fontsize=10)
    ax.set_ylim(0, 1)
    plt.legend(loc='upper right', bbox_to_anchor=(1.3, 1.1))
    plt.title("各算法在五项指标下的性能雷达图", fontsize=14)
    plt.tight_layout()
    # 保存图像到指定路径
    plt.savefig(f"{path}/radar_chart.png", dpi=300, bbox_inches='tight')
    plt.show()


if __name__ == "__main__":
    create_all_xlsx('Statistics_874/data') 
    # 统计时延信息
    # add_all_delay('Statistics_874/data') 
    # # 生成GSL热力图 
    # plot_all_generator('Statistics_874/data') 
    # # 生成P2P热力图
    # plot_all_generator_p2p('Statistics_874/data')
    # 生成对比图
    #User_Plot_Generator_Contrast_List(flow_files=['businesses_generated-TW-MinHop.txt','businesses_generated-TW-Dis.txt','businesses_generated-TW-GSSC-400.txt','businesses_generated-TW-LBBD.txt'], 
    #                                 data_files=['per_flow_stats-TW-MinHop.xlsx','per_flow_stats-TW-Dis.xlsx','per_flow_stats-TW-GSSC-400.xlsx','per_flow_stats-TW-LBBD.xlsx'],
    #                                 algorithm_names=['Min-Hop', 'Dijkstra','GSSC','LBBD'])
    # User_Plot_Generator_Contrast_List(flow_files=['businesses_generated.txt', 'businesses_generated-1500-Dis.txt', 'businesses_generated-1300-GSSC.txt','businesses_generated-4000-LBBD.txt'], 
    #                                  data_files=['per_flow_stats.xlsx', 'per_flow_stats-1500-Dis-delay.xlsx', 'per_flow_stats-1300-GSSC-delay.xlsx','per_flow_stats-4000-LBBD-delay.xlsx'],
    #                                  algorithm_names=['Min-Hop', 'Dijkstra', 'GSSC', 'LBBD'])
    #User_Plot_Generator_Contrast_List(flow_files=['businesses_generated.txt', 'businesses_generated-LBBD.txt', 'businesses_generated-5000.txt', 'businesses_generated-LBBD-5000.txt'], 
    #                                     data_files=['per_flow_stats.xlsx', 'per_flow_stats-LBBD.xlsx', 'per_flow_stats-5000.xlsx', 'per_flow_stats-LBBD-5000.xlsx'],
    #                                     algorithm_names=['Dijkstra', 'LBBD', 'Dijkstra-5000', 'LBBD-5000'])
    flow_files, data_files, sat_device_files, algorithm_names = collect_input_lists('Statistics_874/data')
    # 获得返回的算法总吞吐量和完成率
    algorithm_total_throughput, all_satisfaction_rates, high_priority_throughput = User_Plot_Generator_Contrast_List(
        flow_files=flow_files,
        data_files=data_files,
        algorithm_names=algorithm_names
    )
    # 打印各算法总吞吐量和完成率
    print("=== 各算法总吞吐量对比 ===")
    print(algorithm_total_throughput)
    print("=== 各算法完成率对比 ===")
    print(all_satisfaction_rates)
    print("=== 各算法高优先级业务吞吐量对比 ===")
    print(high_priority_throughput)

    capacity_dict, simulate_dict = Get_Total_Capacity('Statistics_874/data', algorithm_names)
    print("=== 各算法的总容量对比 ===")
    print(capacity_dict)
    #计算费效比
    efficiency_dict = compute_efficiency(algorithm_total_throughput, simulate_dict, capacity_dict)
    print("=== 各算法的费效比 ===") 
    print(efficiency_dict)
    
    # 计算设备负载率和Jain公平性指数
    #获得负载均衡能力
    jain_indices = Calculate_Congest(sat_device_files) #这里有一个
    print("=== 各算法的Jain公平性指数 ===")
    print(jain_indices)

    # 计算多域网络架构方案的综合评分
    sorted_scores = evaluate_multidomain_network(
        algorithm_total_throughput,
        efficiency_dict,
        jain_indices,
        all_satisfaction_rates
    )
    # 打印综合评分结果
    print("\n=== 单域网络架构方案综合评分 ===") 
    print(sorted_scores)

    get_radar_chart(high_priority_throughput, sorted_scores, 'Statistics_874/result')
    # 备份数据

    # 1. 获取当前时间作为文件夹名
    timestamp = datetime.now().strftime("%Y-%m-%d_%H-%M-%S")
    # 把备份目录放在 history_result 文件夹下
    history_root = os.path.join(os.getcwd(), "Statistics_874/history_result")
    backup_dir = os.path.join(history_root, timestamp)
    os.makedirs(backup_dir, exist_ok=True)

    # 2. 要复制的文件夹列表
    folders_to_backup = ['Statistics_874/data', 'Statistics_874/result']

    for folder in folders_to_backup:
        src = os.path.join(os.getcwd(), folder)
        dst = os.path.join(backup_dir, folder)
        
        # 3. 如果源文件夹存在就复制
        if os.path.exists(src):
            shutil.copytree(src, dst)
            
            # # 4. 清空原始文件夹内容（保留文件夹本身）
            # for root, dirs, files in os.walk(src):
            #     for f in files:
            #         os.remove(os.path.join(root, f))
            #     for d in dirs:
            #         shutil.rmtree(os.path.join(root, d))