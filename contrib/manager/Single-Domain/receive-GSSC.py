import socket
import struct
import json
import time
import threading
import logging
from typing import Dict, Any, List, Tuple
from dataclasses import dataclass, field
from enum import Enum

# from BFS import *
# from dijkstra import *

from GSSC_interface import generate_GSSC_routing_table

HOST = '127.0.0.1'
PORT = 9090

# keep track of last time we actually processed a request
last_processed_time = 0.0
process_lock = threading.Lock()
PROCESS_WINDOW = 10.0  # seconds

# 配置日志
logging.basicConfig(
    level=logging.INFO,
    format='%(asctime)s - %(name)s - %(levelname)s - %(message)s',
    handlers=[
        logging.FileHandler('app.log'),
        logging.StreamHandler()
    ]
)
logger = logging.getLogger('NRM_Server')

@dataclass
class BusinessSimple:
    BusinessID: int
    SourceUserID: int
    DestinationUserID: int
    BusinessWeight: int
    BusinessBandwidth: int

@dataclass
class AlgorithmInputData:
    Graph: Dict[int, List[Tuple[int, float]]]
    Businesses: List[BusinessSimple]
    CurrentTime: int

input_data = AlgorithmInputData(Graph={}, Businesses=[], CurrentTime=0)

def sendjson(output_json: str, host: str = '127.0.0.1', port: int = 9091):
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as sock:
            logger.info(f"Connecting to {host}:{port} ...")
            sock.connect((host, port))
            logger.info(f"Connected to {host}:{port}, sending result...")
            data = output_json.encode('utf-8')
            length_prefix = struct.pack('!I', len(data))
            sock.sendall(length_prefix + data)
            logger.info(f"Sent {len(data) + 4} bytes successfully")
        return True
    except socket.error as e:
        logger.error(f"Failed to send data: {e}", exc_info=True)
        return False

def start_server(host, port):
    server_socket = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    server_socket.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    try:
        server_socket.bind((host, port))
        server_socket.listen(5)
        logger.info(f"NRM Server started and listening on {host}:{port}")
        while True:
            client_socket, addr = server_socket.accept()
            logger.info(f"New client connected from {addr}")
            threading.Thread(target=handle_client, args=(client_socket,)).start()
    except KeyboardInterrupt:
        logger.info("Server shutting down due to keyboard interrupt")
    except Exception as e:
        logger.error(f"Server error: {e}", exc_info=True)
    finally:
        server_socket.close()
        logger.info("Server socket closed")

def handle_client(client_socket: socket.socket):
    global last_processed_time
    client_addr = client_socket.getpeername()
    try:
        # # decide whether to drop this request
        # with process_lock:
        #     now = time.time()
        #     if now - last_processed_time < PROCESS_WINDOW:
        #         logger.warning(f"Dropping request from {client_addr}: only one processing allowed every {PROCESS_WINDOW}s")
        #         client_socket.close()
        #         return
        #     # mark this one as the one we're going to process
        #     last_processed_time = now
        
        logger.info(f"Receiving data from {client_addr}")
        raw_len = client_socket.recv(4)
        if len(raw_len) < 4:
            logger.error(f"Failed to receive length prefix from {client_addr}")
            return
        data_len = struct.unpack("!I", raw_len)[0]
        logger.info(f"Expecting {data_len} bytes of JSON data from {client_addr}")
        
        data = b''
        while len(data) < data_len:
            chunk = client_socket.recv(data_len - len(data))
            if not chunk:
                logger.warning(f"Client {client_addr} closed connection prematurely")
                return
            data += chunk
            logger.debug(f"Received {len(data)}/{data_len} bytes from {client_addr}")
        
        logger.info(f"Successfully received {len(data)} bytes from {client_addr}")
        json_str = data.decode('utf-8')
        
        try:
            json_data = json.loads(json_str)
            logger.debug(f"Parsing JSON data: {json.dumps(json_data, indent=2)}")
            
            logger.info("Processing received JSON data")
            input_data = process_json_data(json_data)
            logger.info(f"Processed {len(input_data.Businesses)} businesses and graph with {len(input_data.Graph)} nodes")
            
            logger.info("Generating LBBD routing table")
            start_time = time.time()
            routing_table = generate_GSSC_routing_table(
                input_data.Graph,
                [(b.BusinessID, b.SourceUserID, b.DestinationUserID, b.BusinessWeight, b.BusinessBandwidth) for b in input_data.Businesses],
                input_data.CurrentTime
            )
            end_time = time.time()
            logger.info(f"LBBD routing table generated in {end_time - start_time:.4f} seconds")
            
            allocation_result = [
                {"businessId": business_id, "path": path}
                for business_id, path in routing_table.items()
            ]
            output_json = json.dumps({"allocationResult": allocation_result}, indent=4)
            
            if sendjson(output_json):
                logger.info("Result successfully sent to client")
            else:
                logger.error("Failed to send result to client")
        except json.JSONDecodeError as e:
            logger.error(f"JSON parsing failed: {e}", exc_info=True)
        except Exception as e:
            logger.error(f"Error processing request: {e}", exc_info=True)
    except Exception as e:
        logger.error(f"Client handling error: {e}", exc_info=True)
    finally:
        client_socket.close()
        logger.info(f"Connection with {client_addr} closed")

def process_json_data(json_data: Dict[str, Any]) -> AlgorithmInputData:
    global input_data
    logger.info("Processing JSON data...")
    
    input_data.Graph.clear()
    for graph_entry in json_data["Graph"]:
        node_id = int(graph_entry[0])
        neighbors_raw = graph_entry[1]
        neighbors = [(int(n[0]), float(n[1])) for n in neighbors_raw]
        input_data.Graph[node_id] = neighbors
    logger.debug(f"Graph processed with {len(input_data.Graph)} nodes")
    
    input_data.Businesses.clear()
    for b in json_data["Businesses"]:
        input_data.Businesses.append(BusinessSimple(
            BusinessID=int(b["BusinessID"]),
            SourceUserID=int(b["SourceUserID"]),
            DestinationUserID=int(b["DestinationUserID"]),
            BusinessWeight=int(b["BusinessWeight"]),
            BusinessBandwidth=int(b["BusinessBandwidth"])
        ))
    logger.debug(f"Processed {len(input_data.Businesses)} businesses")
    
    input_data.CurrentTime = int(json_data["CurrentTime"])
    logger.info(f"Current time set to {input_data.CurrentTime}")
    return input_data

if __name__ == "__main__":
    start_server(HOST, PORT)

