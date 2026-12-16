#!/usr/bin/env python3
import socket, json, sys, time

def send(sock, obj):
    sock.sendall((json.dumps(obj) + "\n").encode())

def recv_lines(sock, n=1, timeout=3):
    sock.settimeout(timeout)
    buf = b""
    results = []
    try:
        while len(results) < n:
            chunk = sock.recv(65536)
            if not chunk:
                break
            buf += chunk
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                if line.strip():
                    results.append(json.loads(line))
    except socket.timeout:
        pass
    return results

def main():
    host, port = "127.0.0.1", 4445
    s = socket.create_connection((host, port), timeout=5)
    greeting = recv_lines(s, 1)
    send(s, {"execute": "qmp_capabilities"})
    recv_lines(s, 1)

    cmd = sys.argv[1]
    if cmd == "screendump":
        path = sys.argv[2]
        send(s, {"execute": "screendump", "arguments": {"filename": path}})
        print(recv_lines(s, 1))
    elif cmd == "tap":
        # args: x y (pixel coords in 800x480)
        x, y = int(sys.argv[2]), int(sys.argv[3])
        qx = int(x / 800 * 32767)
        qy = int(y / 480 * 32767)
        events_down = [
            {"type": "abs", "data": {"axis": "x", "value": qx}},
            {"type": "abs", "data": {"axis": "y", "value": qy}},
            {"type": "btn", "data": {"down": True, "button": "left"}},
        ]
        send(s, {"execute": "input-send-event", "arguments": {"events": events_down}})
        print(recv_lines(s, 1))
        time.sleep(0.15)
        events_up = [
            {"type": "btn", "data": {"down": False, "button": "left"}},
        ]
        send(s, {"execute": "input-send-event", "arguments": {"events": events_up}})
        print(recv_lines(s, 1))
    elif cmd == "drag":
        # args: x0 y0 x1 y1 [steps] (pixel coords in 800x480): press, move, release
        x0, y0, x1, y1 = (int(a) for a in sys.argv[2:6])
        steps = int(sys.argv[6]) if len(sys.argv) > 6 else 12
        def absev(x, y):
            return [{"type": "abs", "data": {"axis": "x", "value": int(x / 800 * 32767)}},
                    {"type": "abs", "data": {"axis": "y", "value": int(y / 480 * 32767)}}]
        send(s, {"execute": "input-send-event", "arguments": {"events": absev(x0, y0) + [
            {"type": "btn", "data": {"down": True, "button": "left"}}]}})
        recv_lines(s, 1)
        for i in range(1, steps + 1):
            time.sleep(0.06)
            send(s, {"execute": "input-send-event", "arguments": {"events": absev(
                x0 + (x1 - x0) * i / steps, y0 + (y1 - y0) * i / steps)}})
            recv_lines(s, 1)
        time.sleep(0.15)
        send(s, {"execute": "input-send-event", "arguments": {"events": [
            {"type": "btn", "data": {"down": False, "button": "left"}}]}})
        print(recv_lines(s, 1))
    else:
        print("unknown command", cmd)
        sys.exit(1)
    s.close()

if __name__ == "__main__":
    main()
