"""TEMPORARY: the whole start test with OpenRGB under gdb, to catch the crash on closing."""
import os, signal, subprocess, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import start_test as t
kind = next(c for c in vars(t).values() if isinstance(c, type) and hasattr(c, "quit_without_plugin"))
plain = kind.command
GDB = ["gdb", "-batch", "-ex", "set pagination off", "-ex", "set debuginfod enabled off",
       "-ex", "handle SIGTERM nostop noprint pass", "-ex", "handle SIGPIPE nostop noprint pass",
       "-ex", "set print thread-events off", "-ex", "run", "-ex", "echo ==CRASH==\\n", "-ex", "bt 40",
       "-ex", "info sharedlibrary Spatial", "-ex", "info proc mappings", "-ex", "thread apply all bt 14", "--args"]
kind.command = lambda self, config: GDB + plain(self, config)
kind.quit_without_plugin = lambda self: None
real = os.killpg
def killpg(pid, sig):
    if sig == signal.SIGTERM: subprocess.call(["pkill", "-TERM", "-x", "openrgb"])
    else: real(pid, sig)
os.killpg = killpg
t.main()
