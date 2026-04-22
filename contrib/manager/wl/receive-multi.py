import json
import os
import socket
import struct
import threading
from dataclasses import dataclass
from typing import Any, Dict, List, Tuple

from BFS import *
from dijkstra import *

import sys
sys.path.append(os.path.join(os.path.dirname(__file__), "..", "Single-Domain"))
from Solution_Generator import Traffic_Time

HOST = "127.0.0.1"
PORT = 9090  # NS3 -> algorithm

SEND_BACK_PORT = 9001  # algorithm -> NS3 (multi_s.cc)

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


def _resolve_onoff_path() -> str:
    base_dir = os.path.dirname(__file__)
    repo_root = os.path.abspath(os.path.join(base_dir, "..", "..", ".."))
    onoff_path = os.path.join(repo_root, "onofftime0.txt")
    if os.path.exists(onoff_path):
        return onoff_path
    return os.path.join(repo_root, "onofftime.txt")


def _dump_graph_adjlist(graph: Dict[int, List[Tuple[int, float]]], sim_time: int) -> None:
    base_dir = os.path.dirname(__file__)
    repo_root = os.path.abspath(os.path.join(base_dir, "..", "..", ".."))
    out_path = os.path.join(repo_root, f"graph_adjlist_{sim_time}.txt")
    try:
        with open(out_path, "w", encoding="utf-8") as f:
            for node in sorted(graph.keys()):
                neighbors = graph.get(node, [])
                if neighbors:
                    parts = [f"{nbr}({weight})" for nbr, weight in neighbors]
                    f.write(f"{node}: " + " ".join(parts) + "\n")
                else:
                    f.write(f"{node}: \n")
        print(f"[INFO] Graph adjacency list written to {out_path}")
    except Exception as e:
        print(f"[ERROR] Failed to write graph adjacency list: {e}")


def sendjson(output_json: str, host: str = "127.0.0.1", port: int = SEND_BACK_PORT) -> bool:
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as sock:
            print(f"[INFO] Connecting to {host}:{port} ...")
            sock.connect((host, port))
            print(f"[INFO] Connected to {host}:{port}, sending result...")
            data = output_json.encode("utf-8")
            length_prefix = struct.pack("!I", len(data))
            sock.sendall(length_prefix + data)
            print(f"[INFO] Sent {len(data) + 4} bytes.")
        return True
    except socket.error as e:
        print(f"[ERROR] Failed to send data: {e}")
        return False


def start_server(host: str, port: int) -> None:
    server_socket = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    server_socket.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    server_socket.bind((host, port))
    server_socket.listen(5)
    print(f"NRM Server listening on {host}:{port}")
    try:
        while True:
            client_socket, _addr = server_socket.accept()
            threading.Thread(target=handle_client, args=(client_socket,)).start()
    except KeyboardInterrupt:
        print("Server shutting down...")
    finally:
        server_socket.close()


def handle_client(client_socket: socket.socket) -> None:
    global last_processed_time
    try:
        # # decide whether to drop this request
        # with process_lock:
        #     now = time.time()
        #     if now - last_processed_time < PROCESS_WINDOW:
        #         print(f"[INFO] Dropping request: only one processing allowed every {PROCESS_WINDOW}s")
        #         client_socket.close()
        #         return
        #     last_processed_time = now
        raw_len = client_socket.recv(4)
        if len(raw_len) < 4:
            print("Failed to receive length prefix")
            return
        data_len = struct.unpack("!I", raw_len)[0]
        print(f"Expecting {data_len} bytes JSON")
        data = b""
        while len(data) < data_len:
            chunk = client_socket.recv(data_len - len(data))
            if not chunk:
                print("Client closed connection early")
                return
            data += chunk
        json_str = data.decode("utf-8")
        try:
            json_data = json.loads(json_str)
            input_data = process_json_data(json_data)

            print("=== WL multi-domain filtering ===")
            safe_time = input_data.CurrentTime
            if safe_time < 0:
                safe_time = 0
            print(f"Current time: {safe_time}s")

            traffic_num = len(input_data.Businesses)
            onoff_path = _resolve_onoff_path()
            onoff_table = Traffic_Time(traffic_num, 0, filename=onoff_path)

            current_time_index = safe_time // 10
            if current_time_index >= onoff_table.shape[1]:
                current_time_index = onoff_table.shape[1] - 1

            onoff_current = onoff_table[:, current_time_index]
            print(
                f"Time index: {current_time_index}, total: {traffic_num}, "
                f"on={int(onoff_current.sum())}, off={traffic_num - int(onoff_current.sum())}"
            )

            _dump_graph_adjlist(input_data.Graph, safe_time)

            businesses_current = []
            for i in range(traffic_num):
                if onoff_current[i] == 1:
                    businesses_current.append(input_data.Businesses[i])

            graph = input_data.Graph
            business_pairs = [
                (b.BusinessID, b.SourceUserID, b.DestinationUserID)
                for b in businesses_current
            ]
            routing_table = generate_min_distance_routing_table(graph, business_pairs)

            # Debug: explain empty paths
            node_set = set(graph.keys())
            empty_count = 0
            missing_start = 0
            missing_end = 0
            isolated_start = 0
            isolated_end = 0
            disconnected = 0
            both_missing = 0
            both_isolated = 0
            sample_limit = 20
            for business_id, start, end in business_pairs:
                path = routing_table.get(business_id, [])
                if path:
                    continue
                empty_count += 1
                start_in = start in node_set
                end_in = end in node_set
                start_missing = not start_in
                end_missing = not end_in
                start_isolated = start_in and len(graph.get(start, [])) == 0
                end_isolated = end_in and len(graph.get(end, [])) == 0

                if start_missing:
                    missing_start += 1
                if end_missing:
                    missing_end += 1
                if start_missing and end_missing:
                    both_missing += 1
                if start_isolated:
                    isolated_start += 1
                if end_isolated:
                    isolated_end += 1
                if start_isolated and end_isolated:
                    both_isolated += 1

                if not (start_missing or end_missing or start_isolated or end_isolated):
                    disconnected += 1
                if sample_limit > 0:
                    reason_parts = []
                    if not start_in:
                        reason_parts.append("start_missing")
                    if not end_in:
                        reason_parts.append("end_missing")
                    if start_in and len(graph.get(start, [])) == 0:
                        reason_parts.append("start_isolated")
                    if end_in and len(graph.get(end, [])) == 0:
                        reason_parts.append("end_isolated")
                    if not reason_parts:
                        reason_parts.append("disconnected")
                    print(
                        f"[DEBUG] Empty path: businessId={business_id}, "
                        f"start={start}, end={end}, reason={','.join(reason_parts)}"
                    )
                    sample_limit -= 1

            if empty_count > 0:
                print(
                    f"[DEBUG] Empty path summary: total={empty_count}, "
                    f"missing_start={missing_start}, missing_end={missing_end}, "
                    f"both_missing={both_missing}, isolated_start={isolated_start}, "
                    f"isolated_end={isolated_end}, both_isolated={both_isolated}, "
                    f"disconnected={disconnected}"
                )

            allocation_result = [
                {"businessId": business_id, "path": path}
                for business_id, path in routing_table.items()
            ]
            output_json = json.dumps({"allocationResult": allocation_result}, indent=4)

            if sendjson(output_json):
                print("Result sent to NS3")
            else:
                print("Failed to send result")
        except json.JSONDecodeError as e:
            print(f"JSON parse failed: {e}")
    except Exception as e:
        print(f"Client handling error: {e}")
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
        input_data.Businesses.append(
            BusinessSimple(
                BusinessID=int(b["BusinessID"]),
                SourceUserID=int(b["SourceUserID"]),
                DestinationUserID=int(b["DestinationUserID"]),
            )
        )

    input_data.CurrentTime = int(json_data.get("CurrentTime", 0))
    return input_data


if __name__ == "__main__":
    start_server(HOST, PORT)
