"""gdb helper: log which recompiled functions write a game address.

Run the game under gdb with this script, then send the devtools command
`trap 0x80XXXXXX` (WPJ2_CMD_FILE). Each trap arms a hardware write
watchpoint on that RDRAM word; every write is logged with the writing
function and its caller chain (recompiled functions are named func_<vram>),
the game stack pointer (ctx->r29) and the new value, then the game continues.

  gdb -batch -x scripts/dev/gdb_watch.py --args ./build/wpj2-jp

Environment: WPJ2_GDB_WATCH_LIMIT (default 40 logged hits per watchpoint).
"""
import os
import struct

import gdb

LIMIT = int(os.environ.get("WPJ2_GDB_WATCH_LIMIT", "40"))

gdb.execute("set pagination off")
gdb.execute("set confirm off")
gdb.execute("set debuginfod enabled off")
for sig in ("SIGPIPE", "SIGUSR1", "SIGUSR2", "SIG32", "SIG33", "SIG34", "SIG35"):
    try:
        gdb.execute(f"handle {sig} nostop noprint pass")
    except gdb.error:
        pass


def frame_chain(depth=6):
    names = []
    frame = gdb.newest_frame()
    while frame is not None and len(names) < depth:
        names.append(frame.name() or "??")
        frame = frame.older()
    return names


def game_sp():
    # Walk up to the first frame that has a recomp_context* named ctx.
    frame = gdb.newest_frame()
    while frame is not None:
        try:
            value = frame.read_var("ctx")
            return int(value["r29"]) & 0xFFFFFFFF
        except (ValueError, gdb.error, RuntimeError):
            frame = frame.older()
    return None


class WordWatch(gdb.Breakpoint):
    def __init__(self, vaddr, host):
        super().__init__(f"*(unsigned int*){host:#x}", gdb.BP_WATCHPOINT, gdb.WP_WRITE, internal=True)
        self.vaddr = vaddr
        self.host = host
        self.hits = 0

    def stop(self):
        self.hits += 1
        if self.hits > LIMIT:
            if self.hits == LIMIT + 1:
                print(f"[gdb_watch] 0x{self.vaddr:08X}: limit reached, deleting watchpoint", flush=True)
                gdb.post_event(self.delete)
            return False
        raw = int(gdb.parse_and_eval(f"*(unsigned int*){self.host:#x}")) & 0xFFFFFFFF
        as_float = struct.unpack("<f", struct.pack("<I", raw))[0]
        sp = game_sp()
        sp_text = f"0x{sp:08X}" if sp is not None else "?"
        print(f"[gdb_watch] 0x{self.vaddr:08X} write #{self.hits} value=0x{raw:08X} ({as_float:.4f}) "
              f"sp={sp_text} chain={' <- '.join(frame_chain())}", flush=True)
        return False


class Trap(gdb.Breakpoint):
    def stop(self):
        vaddr = int(gdb.parse_and_eval("vaddr")) & 0xFFFFFFFF
        host = int(gdb.parse_and_eval("host"))
        if host == 0:
            print(f"[gdb_watch] 0x{vaddr:08X}: no host address", flush=True)
            return False
        print(f"[gdb_watch] arming watchpoint on 0x{vaddr:08X} (host 0x{host:x})", flush=True)
        WordWatch(vaddr, host)
        return False


Trap("wpj2_devtools_trap", internal=True)
gdb.execute("run")
