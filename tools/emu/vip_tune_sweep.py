#!/usr/bin/env python3
"""Turn the emulated tune knob N detents and log every tuner status the VIP sends.

  vip_tune_sweep.py <steps> [interval_s] [port]     (steps may be negative)

Uses rcd330-fw's VIP control port: "TUNER_TRACE 1" makes it print each IPCL tuner
frame as "EVT TUNER <hex>"; item 0x3d is [0x3d, freq_lo, freq_hi, ps[8], band, ...]
(re-notes/rds-pipeline.md). Prints one line per distinct (band, frequency) in order.
"""
import socket, sys, time

steps = int(sys.argv[1]); interval = float(sys.argv[2]) if len(sys.argv) > 2 else 0.4
port = int(sys.argv[3]) if len(sys.argv) > 3 else 4444
s = socket.create_connection(("127.0.0.1", port)); s.settimeout(0.05)
buf = b""; last = None

def pump(dur):
    global buf, last
    end = time.time() + dur
    while time.time() < end:
        try:
            d = s.recv(4096)
        except socket.timeout:
            continue
        if not d:
            return
        buf += d
        while b"\n" in buf:
            line, buf = buf.split(b"\n", 1)
            line = line.decode("latin-1").strip()
            if line.startswith("EVT TUNER ") and line[10:12].lower() == "3d":
                p = bytes.fromhex(line[10:])
                if len(p) >= 12:
                    cur = (p[11], p[1] | p[2] << 8)
                    if cur != last:
                        last = cur
                        print("band=%d freq=%d" % cur, flush=True)

s.sendall(b"TUNER_TRACE 1\n"); pump(1.0)
for _ in range(abs(steps)):
    s.sendall(b"ENC TUNE %+d\n" % (1 if steps > 0 else -1)); pump(interval)
pump(1.5)
