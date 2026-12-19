#!/bin/sh
# Emulator-only replacement for /opt/pss (the real binary is overlaid as /opt/pss.real).
# rcd330-fw preloads libhal_gpio_shim.so into every process; its open() wrapper costs a
# few hundred bytes of stack, and pss opens its block files from a thread with a 12 KB
# stack that is already almost full, so pss dies with SIGSEGV in the stack guard page
# about a second after start (re-notes/emulator-harness.md, "Cause of the real-VIP mode stall"). pss needs
# nothing the shim provides, so start it without the shim.
unset LD_PRELOAD
exec /opt/pss.real "$@"
