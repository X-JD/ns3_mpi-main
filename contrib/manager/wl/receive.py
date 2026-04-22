import socket
import struct
import json
import time
import threading
from typing import Dict, Any, List, Tuple
from dataclasses import dataclass, field
from enum import Enum

from BFS import *
from dijkstra import *
import sys
import os
sys.path.append(os.path.join(os.path.dirname(__file__), '..', 'Single-Domain'))
from Solution_Generator import Traffic_Time

HOST = '127.0.0.1'
PORT = 9090

# keep track of last time we actually processed a request
last_processed_time = 0.0
process_lock = threading.Lock()
PROCESS_WINDOW = 10.0  # seconds

@dataclass
class BusinessSimple:
    BusinessID: int
    SourceUserID: int
    DestinationUserID: int

@dataclass
class AlgorithmInputData:
    Graph: Dict[int, List[Tuple[int, float]]]
    Businesses: List[BusinessSimple]
    CurrentTime: int

input_data = AlgorithmInputData(Graph={}, Businesses=[], CurrentTime=0)

def sendjson(output_json: str, host: str = '127.0.0.1', port: int = 9091):
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as sock:
            print(f"[INFO] Connecting to {host}:{port} ...")
            sock.connect((host, port))
            print(f"[INFO] Connected to {host}:{port}, sending result...")
            data = output_json.encode('utf-8')
            length_prefix = struct.pack('!I', len(data))
            sock.sendall(length_prefix + data)
            print(f"[INFO] Sent {len(data) + 4} bytes.")

        return True
    except socket.error as e:
        print(f"[ERROR] Failed to send data: {e}")
        return False

def start_server(host, port):
    server_socket = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    server_socket.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    server_socket.bind((host, port))
    server_socket.listen(5)
    print(f"NRM Server listening on {host}:{port}")
    try:
        while True:
            client_socket, addr = server_socket.accept()
            threading.Thread(target=handle_client, args=(client_socket,)).start()
    except KeyboardInterrupt:
        print("Server shutting down...")
    finally:
        server_socket.close()

def handle_client(client_socket: socket.socket):
    global last_processed_time
    try:
        # decide whether to drop this request
        # with process_lock:
        #     now = time.time()
        #     if now - last_processed_time < PROCESS_WINDOW:
        #         print(f"[INFO] Dropping request: only one processing allowed every {PROCESS_WINDOW}s")
        #         client_socket.close()
        #         return
        #     # mark this one as the one we're going to process
        #     last_processed_time = now
        raw_len = client_socket.recv(4)
        if len(raw_len) < 4:
            print("接收长度前缀失败")
            return
        data_len = struct.unpack("!I", raw_len)[0]
        print(f"预计接收 JSON 数据长度：{data_len} 字节")
        data = b''
        while len(data) < data_len:
            chunk = client_socket.recv(data_len - len(data))
            if not chunk:
                print("客户端提前关闭连接")
                return
            data += chunk
        json_str = data.decode('utf-8')
        try:
            json_data = json.loads(json_str)
            input_data = process_json_data(json_data)

            # # 打印 Graph 内容（邻接表）
            # print("=== Graph (Adjacency List) ===")
            # for node, neighbors in input_data.Graph.items():
            #     print(f"Node {node}: {neighbors}")

            # # 打印 Businesses 内容（所有业务对）
            # print("\n=== Business List ===")
            # for b in input_data.Businesses:
            #     print(f"BusinessID: {b.BusinessID}, SourceUserID: {b.SourceUserID}, DestinationUserID: {b.DestinationUserID}")

            # 添加业务过滤逻辑（与LBBD算法保持一致）
            print(f"=== WL算法业务过滤调试信息 ===")
            print(f"当前时间: {input_data.CurrentTime}秒")
            
            # 生成业务开关时间表
            Traffic_num = len(input_data.Businesses)
            Total_time = 60
            OnOffTable = Traffic_Time(Traffic_num, Total_time, filename='onofftime0.txt')
            
            # 根据当前时间，生成业务开关状态
            current_time_index = input_data.CurrentTime // 10
            OnOffTable_current = OnOffTable[:, current_time_index]
            
            print(f"时间索引: {current_time_index}")
            print(f"总业务数: {Traffic_num}")
            print(f"开关状态统计: 开启={sum(OnOffTable_current)}, 关闭={len(OnOffTable_current)-sum(OnOffTable_current)}")
            
            # 根据业务开关状态，生成业务需求
            Businesses_current = []
            filtered_businesses = []
            for i in range(Traffic_num):
                if OnOffTable_current[i] == 1:
                    Businesses_current.append(input_data.Businesses[i])
                else:
                    filtered_businesses.append(input_data.Businesses[i].BusinessID)
            
            print(f"过滤后的业务数: {len(Businesses_current)}")
            print(f"被过滤的业务ID: {filtered_businesses}")
            print("================================")
            
            graph = input_data.Graph
            business_pairs = [(b.BusinessID, b.SourceUserID, b.DestinationUserID) for b in Businesses_current]
            routing_table = generate_min_distance_routing_table(graph, business_pairs)


            # # 打印路由结果（路径分配）
            # print("\n=== Allocation Result (Routing Table) ===")
            # for business_id, path in routing_table.items():
            #     print(f"BusinessID: {business_id}, Path: {path}")

            allocation_result = [{"businessId": business_id, "path": path} for business_id, path in routing_table.items()]
            output_json = json.dumps({"allocationResult": allocation_result}, indent=4)

            if sendjson(output_json):
                print("结果成功发送给客户端")
            else:
                print("发送结果失败")
            # # 将 JSON 写入文件而不是发送
            # businessespath = "businessespath.txt"  # 可根据需要更换路径或用参数传入
            # try:
            #     with open(businessespath, "w", encoding="utf-8") as f:
            #         f.write(output_json)
            #     print(f"[INFO] 结果已写入文件 {businessespath}")
            # except Exception as e:
            #     print(f"[ERROR] 写入文件失败: {e}")
        except json.JSONDecodeError as e:
            print(f"JSON 解析失败: {e}")
    except Exception as e:
        print(f"客户端处理出错: {e}")
    finally:
        client_socket.close()

def process_json_data(json_data: Dict[str, Any]) -> AlgorithmInputData:
    global input_data
    print("\nProcessing JSON data...")
    
    input_data.Graph.clear()
    for graph_entry in json_data["Graph"]:
        node_id = int(graph_entry[0])
        neighbors_raw = graph_entry[1]
        neighbors = [(int(n[0]), float(n[1])) for n in neighbors_raw]
        input_data.Graph[node_id] = neighbors
    input_data.Businesses.clear()
    for b in json_data["Businesses"]:
        input_data.Businesses.append(BusinessSimple(
            BusinessID=int(b["BusinessID"]),
            SourceUserID=int(b["SourceUserID"]),
            DestinationUserID=int(b["DestinationUserID"])
        ))
    
    # 添加当前时间字段
    input_data.CurrentTime = int(json_data.get("CurrentTime", 0))
    return input_data

if __name__ == "__main__":
    start_server(HOST, PORT)

