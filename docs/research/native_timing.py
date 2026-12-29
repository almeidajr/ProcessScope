"""Run with standard-user x64 CPython on Windows. Prints only controlled child data."""
import ctypes as c
import os
import platform
import struct
import subprocess
import sys
import time
import winreg
from contextlib import ExitStack

kernel = c.WinDLL("kernel32", use_last_error=True)
query = c.windll.ntdll.NtQuerySystemInformation
workloads = ("sleep", "user", "kernel")


def child(mode):
    # Keep different amounts of touched private memory resident.
    pages = bytearray((workloads.index(mode) + 1) * 8 * 1024**2)
    for i in range(0, len(pages), 4096):
        pages[i] = 1
    print(os.getpid(), flush=True)
    end = time.monotonic() + 30
    while time.monotonic() < end:
        if mode == "sleep":
            time.sleep(1)
        elif mode == "user":
            sum(range(100_000))
        else:
            os.stat(__file__)


def reference(process):
    handle = c.c_void_p(int(process._handle))  # Original CPython CreateProcess handle
    memory = (c.c_uint64 * 10)()  # x64 PROCESS_MEMORY_COUNTERS_EX
    memory[0] = c.sizeof(memory)
    if not kernel.K32GetProcessMemoryInfo(handle, memory, c.sizeof(memory)):
        raise c.WinError(c.get_last_error())
    creation, exit_time, system, user = (c.c_uint64() for _ in range(4))
    if not kernel.GetProcessTimes(handle, c.byref(creation), c.byref(exit_time),
                                  c.byref(system), c.byref(user)):
        raise c.WinError(c.get_last_error())
    if exit_time.value:
        raise RuntimeError("child exited")
    return creation.value, user.value, system.value, memory[2], memory[9]


def capture(pids, buffer):
    used = c.c_ulong()
    status = query(5, buffer, len(buffer), c.byref(used))
    if status or used.value > len(buffer):
        raise RuntimeError(f"SystemProcessInformation {status:#x}, size {used.value}")
    rows = {}
    pos = 0
    while pos + 256 <= used.value:
        step, = struct.unpack_from("<I", buffer, pos)
        if step and (step < 256 or step % 8 or pos + step > used.value):
            raise ValueError("invalid step")
        pid, = struct.unpack_from("<Q", buffer, pos + 80)
        if pid in pids:
            if pid in rows:
                raise ValueError("duplicate child")
            times = struct.unpack_from("<qqq", buffer, pos + 32)
            memory = struct.unpack_from("<Q48xQ", buffer, pos + 144)
            rows[pid] = times + memory
        if not step:
            if rows.keys() != pids:
                raise ValueError("missing child")
            return rows
        pos += step
    raise ValueError("truncated header")


def probe():
    if platform.machine() != "AMD64" or c.sizeof(c.c_void_p) != 8 or c.windll.shell32.IsUserAnAdmin():
        raise RuntimeError("requires non-elevated x64 Windows")
    with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE,
                        r"SOFTWARE\Microsoft\Windows NT\CurrentVersion") as key:
        print(platform.machine(), platform.version(), "UBR", winreg.QueryValueEx(key, "UBR")[0],
              "CPython", platform.python_version())
    buffer = c.create_string_buffer(16 * 1024**2)
    samples = {mode: [] for mode in workloads}
    with ExitStack() as stack:
        children = {}
        for mode in workloads:
            p = stack.enter_context(subprocess.Popen([os.path.join(sys.base_prefix, "python.exe"), __file__, mode],
                                                     stdout=subprocess.PIPE))
            stack.callback(p.kill)
            if p.stdout.readline().strip() != str(p.pid).encode():
                raise RuntimeError("child startup failed")
            children[p.pid] = (mode, p)
        time.sleep(0.5)
        for _ in range(200):
            before = {pid: reference(p) for pid, (_, p) in children.items()}
            rows = capture(children.keys(), buffer)
            for pid, (mode, p) in children.items():
                samples[mode].append((before[pid], rows[pid], reference(p)))
            time.sleep(0.025)

    failed = False
    for mode, triples in samples.items():
        print("first native WS and private bytes", triples[0][1][3:])
        delta = [triples[-1][2][i] - triples[0][0][i] for i in (1, 2)]
        print(mode, len(triples), "reference delta (user, kernel)", delta)
        for i, name in enumerate(("creation", "user", "kernel", "working_set", "private")):
            changes = errors = 0
            for n, (a, b, d) in enumerate(triples):
                if i >= 3 and a[i] != d[i]:
                    changes += 1
                    continue
                valid = a[i] <= b[i] <= d[i] and b[i] >= 0
                if i == 0:
                    valid = a[i] == b[i] == d[i] and b[i] > 0
                if not valid:
                    if errors < 3:
                        print("sample", n, name, a[i], b[i], d[i])
                    errors += 1
            print(name, "checked", len(triples) - changes, "errors", errors, "excluded", changes)
            failed |= errors > 0 or changes == len(triples)
        if mode != "sleep" and delta[workloads.index(mode) - 1] <= 0:
            print("target counter did not advance")
            failed = True
    return int(failed)


if __name__ == "__main__":
    if len(sys.argv) == 1:
        sys.exit(probe())
    child(sys.argv[1])
