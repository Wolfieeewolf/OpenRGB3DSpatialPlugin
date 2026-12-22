import os, signal, subprocess, sys, tempfile, time
sys.path.insert(0, os.path.dirname(__file__))
import start_test as t
def go(name, plugins, tab):
    c = tempfile.mkdtemp(); t.write_config(c, plugins)
    print("=====", name, flush=True)
    p = subprocess.Popen(["gdb", "-batch", "-ex", "set pagination off", "-ex", "set debuginfod enabled off",
        "-ex", "handle SIGTERM nostop noprint pass", "-ex", "handle SIGPIPE nostop noprint pass", "-ex", "set print thread-events off",
        "-ex", "run", "-ex", "bt 40", "-ex", "info sharedlibrary Spatial", "-ex", "thread apply all bt 12", "--args",
        "openrgb", "--config", c, "--gui", "--server", "--noautoconnect", "--loglevel", "2"], start_new_session=True)
    time.sleep(25)
    if tab: subprocess.call(os.environ["TAB"], shell=True); time.sleep(4)
    subprocess.call(["pkill", "-TERM", "-x", "openrgb"])
    try: p.wait(60)
    except subprocess.TimeoutExpired: os.killpg(p.pid, signal.SIGKILL); print("TIMEOUT")
so = os.path.abspath("built/libOpenRGB3DSpatialPlugin.so")
go("no plugin", [], False); go("plugin, tab never shown", [so], False); go("plugin, tab shown", [so], True)
