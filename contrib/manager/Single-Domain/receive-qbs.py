#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
receive-qbs.py

适配 scratch/multi_mr_rsvp.cc 的 Python 路由计算接收端。

与 receive-xjd.py 的主要区别：
1. 仍默认监听 NS-3 SendToPython() 连接的 9090 端口；
2. 默认把计算结果回传到 NOCC Python 结果监听端口 9091；如工程改成 9001，可用 --reply-port 覆盖；
3. 不再使用 onofftime3.txt 过滤业务，因为 multi_mr_rsvp.cc 已经在 C++ 侧按周期任务模型安装和调度业务；
4. 对 TSN + DGM300 的多星座合并图直接做通用最短路，不再假设单星座 nodeId 必然落在 orbitNum * orbitSat 范围内；
5. 返回 JSON 格式保持 NoccManagerHelper 预期的 allocationResult/businessId/path。
"""

import argparse
import heapq
import json
import logging
import os
import socket
import struct
import threading
import time
from dataclasses import dataclass, field
from typing import Any, Dict, Iterable, List, Optional, Tuple

# 可通过环境变量或命令行覆盖。
HOST = os.environ.get("QBS_HOST", "127.0.0.1")
LISTEN_PORT = int(os.environ.get("QBS_LISTEN_PORT", "9090"))
# 多数 NoccManagerHelper 实现中：NS-3 -> Python 请求端口为 9090，
# Python -> NS-3 结果回传端口为 9091。
# 即使 C++ 中出现 ReceiveFromPythonMultiConstellation(9001, ...)，该参数也可能不是
# 结果监听端口，或只是调度/控制端口；若实际工程确认为 9001，可用 --reply-port 9001 覆盖。
REPLY_PORT = int(os.environ.get("QBS_REPLY_PORT", "9091"))
REPLY_HOST = os.environ.get("QBS_REPLY_HOST", "127.0.0.1")

# 是否对图补反向边。正常情况下 NS-3 传来的图应已包含双向邻接；
# 如果某些链路只给出单向邻接，可启动时加 --add-reverse-edges。
ADD_REVERSE_EDGES_DEFAULT = os.environ.get("QBS_ADD_REVERSE_EDGES", "0") in {"1", "true", "True", "yes"}

# 是否继续调用旧 FlowTrace LBBD 实现。多星座图下旧实现可能仍带单星座假设，默认关闭。
USE_LEGACY_LBBD_DEFAULT = os.environ.get("QBS_USE_LEGACY_LBBD", "0") in {"1", "true", "True", "yes"}

logging.basicConfig(
    level=logging.INFO,
    format="%(asctime)s - %(name)s - %(levelname)s - %(message)s",
    handlers=[
        logging.FileHandler("receive-qbs.log"),
        logging.StreamHandler(),
    ],
)
logger = logging.getLogger("QBS_Server")


@dataclass
class BusinessSimple:
    BusinessID: int
    SourceUserID: int
    DestinationUserID: int
    BusinessWeight: int = 1
    BusinessBandwidth: int = 0
    MajorType: int = 0
    FlowID: int = 0


@dataclass
class AlgorithmInputData:
    Graph: Dict[int, List[Tuple[int, float]]] = field(default_factory=dict)
    Businesses: List[BusinessSimple] = field(default_factory=list)
    CurrentTime: int = 0
    algo_type: str = "Dijkstra"
    orbitNum: int = 0
    orbitSat: int = 0
    phaseFactor: int = 0


class LengthPrefixedSocket:
    """处理 NS-3/Python 之间的 4 字节大端长度前缀 JSON 协议。"""

    @staticmethod
    def recv_exact(sock: socket.socket, size: int) -> bytes:
        buf = bytearray()
        while len(buf) < size:
            chunk = sock.recv(size - len(buf))
            if not chunk:
                raise ConnectionError(f"socket closed while receiving {size} bytes, got {len(buf)}")
            buf.extend(chunk)
        return bytes(buf)

    @classmethod
    def recv_json(cls, sock: socket.socket) -> Dict[str, Any]:
        raw_len = cls.recv_exact(sock, 4)
        data_len = struct.unpack("!I", raw_len)[0]
        if data_len <= 0:
            raise ValueError(f"invalid JSON payload length: {data_len}")
        payload = cls.recv_exact(sock, data_len)
        return json.loads(payload.decode("utf-8"))

    @staticmethod
    def send_json_payload(sock: socket.socket, output_json: str) -> None:
        data = output_json.encode("utf-8")
        length_prefix = struct.pack("!I", len(data))
        sock.sendall(length_prefix + data)

    @classmethod
    def send_json_text_to_existing_socket(cls, sock: socket.socket, output_json: str) -> bool:
        # Some NoccManagerHelper implementations expect the reply on the same
        # TCP connection used by SendToPython(), instead of opening a separate
        # callback listener. Try this first; if the C++ side already closed the
        # socket, the caller can still fall back to the legacy callback ports.
        try:
            cls.send_json_payload(sock, output_json)
            logger.info("Sent routing result back on the existing NS-3 request socket")
            return True
        except OSError as exc:
            logger.warning("Failed to send routing result on existing request socket: %s", exc)
            return False

    @staticmethod
    def send_json_text(output_json: str, host: str, port: int) -> bool:
        data = output_json.encode("utf-8")
        length_prefix = struct.pack("!I", len(data))

        # Legacy mode: NS-3 opens a separate callback listener and Python connects
        # back to that port. Try the configured port first, then common defaults.
        candidate_ports: List[int] = []
        for candidate in (port, 9091, 9001):
            if candidate not in candidate_ports:
                candidate_ports.append(candidate)

        last_exc: Optional[OSError] = None
        for candidate_port in candidate_ports:
            for attempt in range(1, 16):
                try:
                    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as sock:
                        sock.settimeout(2.0)
                        logger.info(
                            "Connecting to NS-3 reply endpoint %s:%s, attempt %d/15 ...",
                            host,
                            candidate_port,
                            attempt,
                        )
                        sock.connect((host, candidate_port))
                        sock.sendall(length_prefix + data)
                        logger.info(
                            "Sent %d bytes to NS-3 reply endpoint %s:%s",
                            len(data) + 4,
                            host,
                            candidate_port,
                        )
                    return True
                except OSError as exc:
                    last_exc = exc
                    if attempt == 1:
                        logger.warning(
                            "NS-3 reply endpoint %s:%s is not ready: %s",
                            host,
                            candidate_port,
                            exc,
                        )
                    time.sleep(0.2)

        logger.error(
            "Failed to send result to NS-3 on candidate ports %s: %s",
            candidate_ports,
            last_exc,
        )
        return False


def _as_int(value: Any, default: int = 0) -> int:
    try:
        return int(value)
    except (TypeError, ValueError):
        return default


def _as_float(value: Any, default: float = 1.0) -> float:
    try:
        return float(value)
    except (TypeError, ValueError):
        return default


def parse_graph(graph_raw: Any, add_reverse_edges: bool = False) -> Dict[int, List[Tuple[int, float]]]:
    """
    支持两类 Graph JSON：
    1. [[nodeId, [[nbr, weight], ...]], ...]
    2. {"nodeId": [[nbr, weight], ...], ...}
    """
    graph: Dict[int, List[Tuple[int, float]]] = {}

    if isinstance(graph_raw, dict):
        iterable: Iterable[Tuple[Any, Any]] = graph_raw.items()
    elif isinstance(graph_raw, list):
        iterable = []
        tmp: List[Tuple[Any, Any]] = []
        for entry in graph_raw:
            if isinstance(entry, (list, tuple)) and len(entry) >= 2:
                tmp.append((entry[0], entry[1]))
            else:
                logger.warning("Skip malformed graph entry: %r", entry)
        iterable = tmp
    else:
        raise ValueError(f"Unsupported Graph type: {type(graph_raw).__name__}")

    for node_raw, neighbors_raw in iterable:
        node_id = _as_int(node_raw)
        neighbors: List[Tuple[int, float]] = []
        if neighbors_raw is None:
            graph[node_id] = neighbors
            continue
        for item in neighbors_raw:
            if not isinstance(item, (list, tuple)) or len(item) < 1:
                logger.warning("Skip malformed neighbor item for node %s: %r", node_id, item)
                continue
            nbr = _as_int(item[0])
            weight = _as_float(item[1], 1.0) if len(item) >= 2 else 1.0
            # 防止 0 或负权破坏 Dijkstra；Min-Hop 会忽略权重。
            if weight <= 0:
                weight = 1.0
            neighbors.append((nbr, weight))
        graph[node_id] = neighbors

    if add_reverse_edges:
        existing = {(u, v) for u, ns in graph.items() for v, _ in ns}
        for u, ns in list(graph.items()):
            for v, w in ns:
                graph.setdefault(v, [])
                if (v, u) not in existing:
                    graph[v].append((u, w))
                    existing.add((v, u))

    return graph


def parse_businesses(businesses_raw: Any) -> List[BusinessSimple]:
    if not isinstance(businesses_raw, list):
        raise ValueError(f"Unsupported Businesses type: {type(businesses_raw).__name__}")

    businesses: List[BusinessSimple] = []
    for b in businesses_raw:
        if not isinstance(b, dict):
            logger.warning("Skip malformed business item: %r", b)
            continue
        businesses.append(
            BusinessSimple(
                BusinessID=_as_int(b.get("BusinessID", b.get("businessId", b.get("id", 0)))),
                SourceUserID=_as_int(b.get("SourceUserID", b.get("source", b.get("src", 0)))),
                DestinationUserID=_as_int(b.get("DestinationUserID", b.get("destination", b.get("dst", 0)))),
                BusinessWeight=_as_int(b.get("BusinessWeight", b.get("Weight", 1)), 1),
                BusinessBandwidth=_as_int(b.get("BusinessBandwidth", b.get("RequiredBandwidth", 0)), 0),
                MajorType=_as_int(b.get("MajorType", 0), 0),
                FlowID=_as_int(b.get("FlowID", 0), 0),
            )
        )
    return businesses


def process_json_data(json_data: Dict[str, Any], add_reverse_edges: bool = False) -> AlgorithmInputData:
    data = AlgorithmInputData()
    data.Graph = parse_graph(json_data.get("Graph", []), add_reverse_edges=add_reverse_edges)
    data.Businesses = parse_businesses(json_data.get("Businesses", []))
    data.CurrentTime = _as_int(json_data.get("CurrentTime", 0), 0)
    data.algo_type = str(json_data.get("Algo_Type", json_data.get("algo_type", "Dijkstra")))
    data.orbitNum = _as_int(json_data.get("orbitNum", json_data.get("OrbitNum", 0)), 0)
    data.orbitSat = _as_int(json_data.get("orbitSat", json_data.get("OrbitSat", 0)), 0)
    data.phaseFactor = _as_int(json_data.get("phaseFactor", json_data.get("PhaseFactor", 0)), 0)
    return data


def shortest_path_dijkstra(graph: Dict[int, List[Tuple[int, float]]], src: int, dst: int) -> List[int]:
    if src == dst:
        return [src]
    if src not in graph:
        return []

    dist: Dict[int, float] = {src: 0.0}
    prev: Dict[int, int] = {}
    pq: List[Tuple[float, int]] = [(0.0, src)]
    visited = set()

    while pq:
        d, u = heapq.heappop(pq)
        if u in visited:
            continue
        visited.add(u)
        if u == dst:
            break
        for v, w in graph.get(u, []):
            nd = d + max(float(w), 1e-9)
            if nd < dist.get(v, float("inf")):
                dist[v] = nd
                prev[v] = u
                heapq.heappush(pq, (nd, v))

    if dst not in dist:
        return []
    path = [dst]
    cur = dst
    while cur != src:
        cur = prev[cur]
        path.append(cur)
    path.reverse()
    return path


def shortest_path_bfs(graph: Dict[int, List[Tuple[int, float]]], src: int, dst: int) -> List[int]:
    if src == dst:
        return [src]
    if src not in graph:
        return []

    from collections import deque

    q = deque([src])
    prev: Dict[int, Optional[int]] = {src: None}
    while q:
        u = q.popleft()
        for v, _ in graph.get(u, []):
            if v in prev:
                continue
            prev[v] = u
            if v == dst:
                q.clear()
                break
            q.append(v)

    if dst not in prev:
        return []
    path = [dst]
    cur = dst
    while prev[cur] is not None:
        cur = prev[cur]  # type: ignore[index]
        path.append(cur)
    path.reverse()
    return path


def try_legacy_lbbd(input_data: AlgorithmInputData) -> Optional[Dict[int, List[int]]]:
    """
    兼容旧 LBBD/FlowTrace 算法。默认不使用，因为旧实现通常带单星座轨道编号假设；
    启动时加 --use-legacy-lbbd 或设置 QBS_USE_LEGACY_LBBD=1 才会调用。
    """
    try:
        from FlowTrace_interface import generate_FlowTrace_routing_table  # type: ignore
    except Exception as exc:
        logger.warning("Legacy FlowTrace_interface unavailable, fallback to built-in Dijkstra: %s", exc)
        return None

    try:
        return generate_FlowTrace_routing_table(
            input_data.Graph,
            [
                (b.BusinessID, b.SourceUserID, b.DestinationUserID, b.BusinessWeight, b.BusinessBandwidth)
                for b in input_data.Businesses
            ],
            input_data.CurrentTime,
            input_data.orbitNum,
            input_data.orbitSat,
        )
    except Exception as exc:
        logger.error("Legacy LBBD/FlowTrace failed, fallback to built-in Dijkstra: %s", exc, exc_info=True)
        return None


def generate_routing_table(input_data: AlgorithmInputData, use_legacy_lbbd: bool = False) -> Dict[int, List[int]]:
    algo = (input_data.algo_type or "Dijkstra").strip()
    algo_lower = algo.lower()

    # multi_mr_rsvp.cc 已在 C++ 侧按周期任务业务模型安排应用启停；
    # Python 侧必须给所有业务返回路径，不再使用 onofftime*.txt 二次过滤业务。
    if algo_lower == "lbbd" and use_legacy_lbbd:
        legacy_result = try_legacy_lbbd(input_data)
        if legacy_result is not None:
            return {int(k): [int(x) for x in v] for k, v in legacy_result.items()}

    use_hop_count = algo_lower in {"min-hop", "minhop", "bfs"}
    if algo_lower not in {"dijkstra", "min-hop", "minhop", "bfs", "lbbd", "gssc"}:
        logger.warning("Unsupported Algo_Type=%s, fallback to Dijkstra", algo)

    routing_table: Dict[int, List[int]] = {}
    missing_path_count = 0
    for b in input_data.Businesses:
        if use_hop_count:
            path = shortest_path_bfs(input_data.Graph, b.SourceUserID, b.DestinationUserID)
        else:
            path = shortest_path_dijkstra(input_data.Graph, b.SourceUserID, b.DestinationUserID)
        routing_table[b.BusinessID] = path
        if not path:
            missing_path_count += 1
            logger.warning(
                "No path for businessId=%s src=%s dst=%s at time=%s",
                b.BusinessID,
                b.SourceUserID,
                b.DestinationUserID,
                input_data.CurrentTime,
            )

    logger.info(
        "Generated routing table: algo=%s businesses=%d missingPaths=%d graphNodes=%d",
        algo,
        len(input_data.Businesses),
        missing_path_count,
        len(input_data.Graph),
    )
    return routing_table


def make_output_json(routing_table: Dict[int, List[int]]) -> str:
    allocation_result = [
        {"businessId": int(business_id), "path": [int(node_id) for node_id in path]}
        for business_id, path in sorted(routing_table.items(), key=lambda item: item[0])
    ]
    return json.dumps({"allocationResult": allocation_result}, ensure_ascii=False, indent=4)


def handle_client(
    client_socket: socket.socket,
    reply_host: str,
    reply_port: int,
    add_reverse_edges: bool,
    use_legacy_lbbd: bool,
) -> None:
    client_addr = client_socket.getpeername()
    start_time = time.time()
    try:
        logger.info("Receiving length-prefixed JSON from %s", client_addr)
        json_data = LengthPrefixedSocket.recv_json(client_socket)
        input_data = process_json_data(json_data, add_reverse_edges=add_reverse_edges)

        high_priority_count = sum(1 for b in input_data.Businesses if b.MajorType == 1)
        logger.info(
            "Request summary: time=%s algo=%s graphNodes=%d businesses=%d highPriority=%d orbitNum=%d orbitSat=%d",
            input_data.CurrentTime,
            input_data.algo_type,
            len(input_data.Graph),
            len(input_data.Businesses),
            high_priority_count,
            input_data.orbitNum,
            input_data.orbitSat,
        )

        routing_table = generate_routing_table(input_data, use_legacy_lbbd=use_legacy_lbbd)
        output_json = make_output_json(routing_table)
        elapsed = time.time() - start_time
        logger.info("Routing calculation finished in %.4f seconds", elapsed)

        # multi_mr_rsvp.cc 当前使用 ReceiveFromPythonMultiConstellation() +
        # WaitForDataReceived() 等待 Python 结果，因此这里强制使用 callback
        # 端口回传 allocationResult，不再优先走 same-socket 返回。
        # same-socket 返回虽然会让 Python 端显示发送成功，但如果 C++ 的
        # SendToPython() 不读取同一条 TCP 连接上的响应，C++ 仍会卡在
        # WaitForDataReceived()。
        if LengthPrefixedSocket.send_json_text(output_json, reply_host, reply_port):
            logger.info("Result successfully sent to NS-3 on callback port")
        else:
            logger.error("Failed to send result to NS-3")
    except Exception as exc:
        logger.error("Error handling client %s: %s", client_addr, exc, exc_info=True)
    finally:
        try:
            client_socket.close()
        finally:
            logger.info("Connection with %s closed", client_addr)


def start_server(
    host: str,
    listen_port: int,
    reply_host: str,
    reply_port: int,
    add_reverse_edges: bool,
    use_legacy_lbbd: bool,
) -> None:
    server_socket = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    server_socket.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    try:
        server_socket.bind((host, listen_port))
        server_socket.listen(8)
        logger.info(
            "QBS Server listening on %s:%s, preferred reply endpoint=%s:%s, fallback reply ports=[9091,9001], addReverseEdges=%s, useLegacyLBBD=%s",
            host,
            listen_port,
            reply_host,
            reply_port,
            add_reverse_edges,
            use_legacy_lbbd,
        )
        while True:
            client_socket, addr = server_socket.accept()
            logger.info("New NS-3 request connected from %s", addr)
            worker = threading.Thread(
                target=handle_client,
                args=(client_socket, reply_host, reply_port, add_reverse_edges, use_legacy_lbbd),
                daemon=True,
            )
            worker.start()
    except KeyboardInterrupt:
        logger.info("Server shutting down due to keyboard interrupt")
    finally:
        server_socket.close()
        logger.info("Server socket closed")


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="QBS routing server for scratch/multi_mr_rsvp.cc")
    parser.add_argument("--host", default=HOST, help="监听地址，默认 127.0.0.1")
    parser.add_argument("--listen-port", type=int, default=LISTEN_PORT, help="接收 NS-3 SendToPython 的端口，默认 9090")
    parser.add_argument("--reply-host", default=REPLY_HOST, help="NS-3 接收结果的地址，默认 127.0.0.1")
    parser.add_argument("--reply-port", type=int, default=REPLY_PORT, help="NS-3 结果回传监听端口，默认 9091；如确认工程监听9001，可传 --reply-port 9001")
    parser.add_argument("--add-reverse-edges", action="store_true", default=ADD_REVERSE_EDGES_DEFAULT, help="为输入图补反向边")
    parser.add_argument("--use-legacy-lbbd", action="store_true", default=USE_LEGACY_LBBD_DEFAULT, help="Algo_Type=LBBD 时调用旧 FlowTrace 实现；默认使用内置 Dijkstra")
    return parser.parse_args()


if __name__ == "__main__":
    args = parse_args()
    start_server(
        host=args.host,
        listen_port=args.listen_port,
        reply_host=args.reply_host,
        reply_port=args.reply_port,
        add_reverse_edges=args.add_reverse_edges,
        use_legacy_lbbd=args.use_legacy_lbbd,
    )
