# The VMF wire protocol: a confirmed path for homebrew to read vehicle data

Confirmed 2026-12-22, from `opt/lib/libvmf_client.so` and the two unstripped vendor
debug tools shipped in the firmware at `opt/tools/vmf_send`/`opt/tools/vmf_rcv`. This
is the inter-process layer underneath everything described in
[`vehicle-data-bap-vgw.md`](vehicle-data-bap-vgw.md): `opt/hmi` and `opt/vgw` both
link `libvmf_client.so`, and `opt/vgw` is the process that actually talks to the
vehicle gateway MCU over SPI and republishes what it receives onto this bus.

## IDs: group and event

Every message carries a **group ID** and a **message (event) ID**, one byte each.
Clients subscribe by group.

Constants such as `0x500248f` in `opt/hmi` are the same IDs packed as a 4-byte header:
`8f 24 00 05` is group 143, event `0x24`, big-endian payload length 5. `FUN_0005ff4c`
takes that header plus payload; it is `VBaseProxy::SendVmfMsg` (named by its own error
log), which calls `PackMsg` and then `nw_vmf_send`.

**Correction (2026-12-22)**: an earlier version of this document called these constants
a separate, internal-only ID space that never goes over the wire. That was wrong.

## Client API (`opt/lib/libvmf_client.so`)

Confirmed exports relevant to a read-only listener (full export list: 70 functions,
only these matter here):

| Function | Confirmed from |
|---|---|
| `int nw_vmf_connect(const char *name, int, int, int queue_depth, int buf_size)` | `vmf_rcv`'s call: `nw_vmf_connect("test_receive", 0, 0, 100, 0x400)`. Returns a small positive handle on success; the tool retries every 1 s while the return is `< 1`. |
| `int nw_vmf_register_msg_group(int handle, uint16_t count, uint8_t *groups)` | Decompiled (`libvmf_client.so+0x5494`). Sends opcode `9` with a list of **group** IDs. The client rejects 251 or more, the broker 250 or more. |
| `int nw_vmf_register_spy(int handle)` | Decompiled (`libvmf_client.so+0x51e4`). Sends opcode `0xc` with no list. See "Broker behaviour" for why it is not used. |
| `int nw_vmf_receive(int handle, void *buf, int buf_size)` | `vmf_rcv`'s call: `nw_vmf_receive(handle, buf, 0x120)`. Blocks until a message arrives; returns the number of bytes written into `buf`, or `<= 0` on error. |
| `int nw_vmf_disconnect(int handle)` | Used by `vmf_send`; not decompiled this pass, assumed to be the inverse of `nw_vmf_connect`. |

## Broker behaviour (`opt/vmf`)

- **Groups support several subscribers.** The routing table (`FUN_00017d78`) keeps one
  12-byte entry per group and adds the client to that entry's client set.
- **The table holds 250 groups** (3000 bytes of entries). Subscribing to every ID can
  fill it, after which a registration for a new group fails with `-5`. A listener should
  use groups the stock software already uses.
- **There is one spy slot** (`spy_channel_handle`, `FUN_0000b268`). A new spy evicts the
  previous one. Spy traffic is queued in buffers of `0xfe0` bytes; the format of those
  buffers was not traced.

## Received-message envelope

| Offset | Field |
|---|---|
| `0x00` | message type: `2` basic, `1` MOST (different layout) |
| `0x01`-`0x13` | not decoded |
| `0x14` | group ID (`uint8_t`) |
| `0x15` | message ID (`uint8_t`) |
| `0x18` | payload length (`uint16_t`, little-endian) |
| `0x1a` | payload |

Confirmed in three places: the disassembly of `vmf_rcv`, the size check in
`nw_vmf_receive` (`*(short *)(buf + 0x18) + 0x1a`), and `PackMsg` in `opt/hmi`.

**Correction (2026-12-22)**: an earlier version gave the length as `0x16` and the
payload as `0x18`, from misread decompiler stack offsets.

## Groups used by `opt/hmi` and `opt/vgw`

`opt/hmi` makes one connection and subscribes to the union of its proxies' static lists
(19 calls to `FUN_0005fdd4`; one list is in `.bss` and was not resolved): 12, 13, 14, 31,
32, 38, 39, 42, 61, 63, 69, 110, 111, 112, 114, 115, 116, 123, 128, 129, 141, 161, 162,
190, 195, 196, 199, 200, 201, 210, 220. `VBAPProxy` subscribes to 112, 123 and 162, and
also handles group 12.

`opt/vgw` subscribes to 124, 141 and 143, so messages to those groups go toward the car.

The signals `VBAPProxy` receives are described in
[`vehicle-data-bap-vgw.md`](vehicle-data-bap-vgw.md).

## Feasibility for a homebrew listener

`nw_vmf_connect`, `nw_vmf_register_msg_group` and `nw_vmf_receive` is the sequence the
shipped `vmf_rcv` tool uses, and a homebrew client using it receives messages from the
unit's own broker in the project emulator, about 40 a second over ten groups. No homebrew
client has run on a real unit yet.

## Build note: this app cannot use the usual static-musl homebrew toolchain

Every other homebrew app in this project is built static ARMv7 musl soft-float
specifically to avoid depending on the unit's old glibc (see
`tools/homebrew/app-template/README.md`). `libvmf_client.so` is itself linked
against that same old glibc (confirmed from `vmf_rcv`/`vmf_send`'s own dynamic
imports: `libc.so.6`, `libpthread.so.0`, `librt.so.1`), so a listener app has no
choice but to link against it the normal, dynamic way: zig's
`arm-linux-gnueabi.2.13` cross-target (already set up on a project build host for
earlier old-glibc ARM32 shim work), not the project's usual
`arm-linux-musleabi -static` target. `docs/running-homebrew-apps.md`'s "Building"
section already documents a dynamically-linked app as a supported, if unusual,
case — the launcher's app loader only requires an ARM ELF named `app`.

`tools/vmfspy/` is an `hb_ui.h` homebrew app built on this. Its first page shows decoded
values (power mode, speed, engine speed, outside temperature, battery, doors, lights and
others; formats in [`vehicle-data-bap-vgw.md`](vehicle-data-bap-vgw.md)); a touch switches to
the raw messages. Messages that differ from the previous one of their kind are written in
full to `vmfspy.log` in its app directory. It was tested in the project emulator against the
unit's own broker, `pwr_agent` and `hmi`, not on a real unit.
