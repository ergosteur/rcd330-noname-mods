#!/usr/bin/env python3
"""Run a shell command inside the emulated unit (EMU_VIP=real only) and print its output.

    guest_exec.py <cmd.sock> '<shell command>' [timeout_s]

Uses the UART2 (/dev/ttymxc1) shell that rcd330-fw's rootfs provides; capture.sh exposes
it as $OUT/cmd.sock. Same framing as rcd330-fw tools/hmi_qemu.py exec_guest().
"""
import re, secrets, socket, sys, time

def main():
    path, cmd = sys.argv[1], sys.argv[2]
    timeout = float(sys.argv[3]) if len(sys.argv) > 3 else 30.0
    nonce = secrets.token_hex(6)
    payload = ("(\n%s\n) 2>&1; printf '\\n__RCD330_RC__:%%d:%s\\n' $?\n" % (cmd, nonce)).encode()
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.connect(path)
    for off in range(0, len(payload), 8):          # pace: the guest UART FIFO is 32 bytes
        s.sendall(payload[off:off + 8]); time.sleep(0.01)
    buf = b""; end = time.monotonic() + timeout
    pat = re.compile(rb"__RCD330_RC__:(-?\d+):" + nonce.encode() + rb"\r?\n")
    s.settimeout(1.0)
    while time.monotonic() < end:
        try:
            chunk = s.recv(4096)
        except socket.timeout:
            continue
        if not chunk:
            break
        buf += chunk
        m = pat.search(buf)
        if m:
            sys.stdout.write(buf[:m.start()].decode("utf-8", "replace").replace("\r\n", "\n"))
            sys.exit(int(m.group(1)) & 0xff)
    sys.stdout.write(buf.decode("utf-8", "replace"))
    sys.exit("guest_exec: no completion marker within %ss" % timeout)

if __name__ == "__main__":
    main()
