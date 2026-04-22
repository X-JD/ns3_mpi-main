import socket
import json

# === 设置监听的 IP 和端口 ===
LISTEN_IP = "0.0.0.0"        # 监听所有本地 IP
LISTEN_PORT = 5000           # 要和发送端一致

# === 接收后保存的文件名 ===
SAVE_FILE = "received_config.json"

# === 创建 TCP socket 并监听 ===
with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as server_socket:
    server_socket.bind((LISTEN_IP, LISTEN_PORT))
    server_socket.listen(1)  # 最多允许1个客户端连接
    print(f"服务器已启动，监听 {LISTEN_IP}:{LISTEN_PORT} ...")

    conn, addr = server_socket.accept()
    with conn:
        print(f"接收到来自 {addr} 的连接。")
        data = b""
        while True:
            packet = conn.recv(4096)
            if not packet:
                break
            data += packet

        # === 解码并保存到文件 ===
        try:
            json_data = json.loads(data.decode("utf-8"))
            with open(SAVE_FILE, "w") as f:
                json.dump(json_data, f, indent=2)
            print(f"数据已成功保存到 {SAVE_FILE}")
        except Exception as e:
            print("解析或保存失败:", e)
