#!/usr/bin/env python3
"""Headless regression check for the Markers/Locking Q/W actions.

The old GTKWave 3 implementation called g_error() from lock_marker_left/right,
so a bare Q or W aborted the viewer.  This smoke test launches the real GTK4
binary on a private Xvnc display, creates two named markers through WCP,
activates the actions from both the keyboard and the Markers menu, and checks
the primary/named marker positions written by Ctrl+S.

It is intentionally not part of `meson test`: it needs Xvnc, dbus-daemon and
the real GUI process.  Usage:

    tools/named-marker-lock-smoke.py --binary build/src/gtkwave

The display and ports default to values in the private-Xvnc range; override
them when running several instances in parallel.
"""

import argparse
import ctypes
import json
import os
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

C_VOID_P = ctypes.c_void_p
C_INT = ctypes.c_int
C_UINT = ctypes.c_uint
C_ULONG = ctypes.c_ulong

X11 = ctypes.CDLL("libX11.so.6")
XTST = ctypes.CDLL("libXtst.so.6")
X11.XOpenDisplay.restype = C_VOID_P
X11.XOpenDisplay.argtypes = [ctypes.c_char_p]
X11.XFlush.argtypes = [C_VOID_P]
X11.XStringToKeysym.restype = C_ULONG
X11.XStringToKeysym.argtypes = [ctypes.c_char_p]
X11.XKeysymToKeycode.restype = ctypes.c_ubyte
X11.XKeysymToKeycode.argtypes = [C_VOID_P, C_ULONG]
XTST.XTestFakeMotionEvent.argtypes = [C_VOID_P, C_INT, C_INT, C_INT, C_ULONG]
XTST.XTestFakeButtonEvent.argtypes = [C_VOID_P, C_UINT, C_INT, C_ULONG]
XTST.XTestFakeKeyEvent.argtypes = [C_VOID_P, C_UINT, C_INT, C_ULONG]


class XTest:
    def __init__(self, display):
        self.display = X11.XOpenDisplay(display.encode())
        if not self.display:
            raise RuntimeError(f"cannot open {display}")

    def flush(self):
        X11.XFlush(self.display)

    def move(self, x, y):
        XTST.XTestFakeMotionEvent(self.display, -1, int(x), int(y), 0)
        self.flush()
        time.sleep(0.02)

    def click(self, x, y):
        self.move(x, y)
        XTST.XTestFakeButtonEvent(self.display, 1, 1, 0)
        XTST.XTestFakeButtonEvent(self.display, 1, 0, 0)
        self.flush()
        time.sleep(0.1)

    def key(self, name, modifiers=()):
        mods = [X11.XKeysymToKeycode(self.display, X11.XStringToKeysym(m.encode()))
                for m in modifiers]
        key = X11.XKeysymToKeycode(self.display, X11.XStringToKeysym(name.encode()))
        for mod in mods:
            XTST.XTestFakeKeyEvent(self.display, mod, 1, 0)
        XTST.XTestFakeKeyEvent(self.display, key, 1, 0)
        self.flush()
        time.sleep(0.08)
        XTST.XTestFakeKeyEvent(self.display, key, 0, 0)
        for mod in reversed(mods):
            XTST.XTestFakeKeyEvent(self.display, mod, 0, 0)
        self.flush()
        time.sleep(0.15)


class Harness:
    def __init__(self, args):
        self.args = args
        self.tmp = Path(tempfile.mkdtemp(prefix="gtkwave-lock-smoke-"))
        self.xvnc = None
        self.app = None
        self.app_index = 0
        self.bus = None
        self.log = None

    def env(self):
        env = os.environ.copy()
        env.pop("WAYLAND_DISPLAY", None)
        env.pop("GDK_BACKEND", None)
        env["DISPLAY"] = self.args.display
        env["GDK_BACKEND"] = "x11"
        env["PATH"] = str(Path(self.args.binary).resolve().parent) + ":" + env.get("PATH", "")
        for name, sub in (("XDG_CONFIG_HOME", "config"), ("XDG_DATA_HOME", "data"),
                          ("XDG_CACHE_HOME", "cache"), ("XDG_RUNTIME_DIR", "runtime")):
            path = self.tmp / sub
            path.mkdir(exist_ok=True)
            env[name] = str(path)
        os.chmod(self.tmp / "runtime", 0o700)
        env["GSETTINGS_BACKEND"] = "memory"
        env["GTK_A11Y"] = "none"
        env["NO_AT_BRIDGE"] = "1"
        return env

    def wait(self, port, timeout=15):
        end = time.time() + timeout
        while time.time() < end:
            try:
                socket.create_connection(("127.0.0.1", port), timeout=0.5).close()
                return
            except OSError:
                time.sleep(0.1)
        raise RuntimeError(f"nothing listening on port {port}")

    def wcp(self, commands):
        with socket.create_connection(("127.0.0.1", self.args.wcp_port), timeout=5) as sock:
            sock.settimeout(0.4)
            data = b""
            try:
                while b'"type":"greeting"' not in data:
                    chunk = sock.recv(65536)
                    if not chunk:
                        break
                    data += chunk
            except socket.timeout:
                pass
            for command in commands:
                sock.sendall((json.dumps(command) + "\n").encode())
            end = time.time() + 3.0
            while time.time() < end:
                try:
                    chunk = sock.recv(65536)
                    if not chunk:
                        break
                    data += chunk
                except socket.timeout:
                    if data:
                        break
            return data.decode(errors="replace")

    def start(self, add_markers=True, markers=None):
        if Path(f"/tmp/.X11-unix/X{self.args.display.lstrip(':')}").exists():
            raise RuntimeError(f"{self.args.display} is already in use; pick a private display")
        log = self.tmp / "xvnc.log"
        self.xvnc = subprocess.Popen(
            ["Xvnc", self.args.display, "-geometry", "1400x900", "-depth", "24",
             "-SecurityTypes", "None", "-rfbport", str(self.args.vnc_port),
             "-localhost", "-nolisten", "tcp", "-AlwaysShared"],
            stdout=log.open("wb"), stderr=subprocess.STDOUT, start_new_session=True)
        time.sleep(1.2)
        self.start_app(add_markers=add_markers, markers=markers)

    def start_app(self, add_markers=True, markers=None, seed=None):
        self.app_index += 1
        state_path = self.tmp / "state.gtkw"
        if seed is not None:
            state_path.write_text(seed)
        else:
            try:
                state_path.unlink()
            except FileNotFoundError:
                pass
        env = self.env()
        bus = subprocess.run(["dbus-daemon", "--session", "--fork", "--print-address=1",
                              "--print-pid=1"], capture_output=True, text=True, check=True)
        address, pid = bus.stdout.strip().splitlines()
        env["DBUS_SESSION_BUS_ADDRESS"] = address
        self.bus = int(pid)
        self.log = (self.tmp / f"gtkwave-{self.app_index}.log").open("wb")
        self.app = subprocess.Popen(
            [self.args.binary, "--wcp", f"--wcp-port={self.args.wcp_port}",
             "-a", str(self.tmp / "state.gtkw"), self.args.waveform],
            env=env, stdout=self.log, stderr=subprocess.STDOUT,
            start_new_session=True)
        self.wait(self.args.wcp_port)
        time.sleep(2.0)

        app_env = Path(f"/proc/{self.app.pid}/environ").read_bytes().decode(errors="replace").split("\0")
        assert "GDK_BACKEND=x11" in app_env
        assert not any(item.startswith("WAYLAND_DISPLAY=") for item in app_env)
        for fd in os.listdir(f"/proc/{self.app.pid}/fd"):
            try:
                target = os.readlink(f"/proc/{self.app.pid}/fd/{fd}")
            except OSError:
                continue
            assert "wayland-cursor" not in target

        self.x = XTest(self.args.display)
        if add_markers:
            if markers is None:
                markers = [{"time": 100, "name": "A"}, {"time": 400, "name": "B"}]
            response = self.wcp([{"type": "command", "command": "add_markers", "markers": [
                {"time": marker["time"], "name": marker["name"],
                 "move_focus": marker.get("move_focus", False)}
                for marker in markers
            ]}])
            assert '"command":"add_markers"' in response, response
        self.x.click(700, 400)  # focus the wave pane / main window

    def stop_app(self):
        if self.app:
            try:
                os.killpg(self.app.pid, signal.SIGTERM)
                self.app.wait(timeout=5)
            except (ProcessLookupError, subprocess.TimeoutExpired):
                try:
                    os.killpg(self.app.pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
            self.app = None
        if self.bus:
            try:
                os.kill(self.bus, signal.SIGTERM)
            except ProcessLookupError:
                pass
            self.bus = None
        if self.log:
            self.log.close()
            self.log = None
        time.sleep(0.3)

    def stop(self):
        self.stop_app()
        if self.xvnc:
            try:
                os.killpg(self.xvnc.pid, signal.SIGTERM)
                self.xvnc.wait(timeout=5)
            except (ProcessLookupError, subprocess.TimeoutExpired):
                pass
        shutil.rmtree(self.tmp, ignore_errors=True)

    def save(self):
        path = self.tmp / "state.gtkw"
        try:
            path.unlink()
        except FileNotFoundError:
            pass
        self.x.key("s", ("Control_L",))
        end = time.time() + 8
        while time.time() < end:
            if path.exists() and "[dumpfile]" in path.read_text(errors="replace"):
                for line in path.read_text(errors="replace").splitlines():
                    if line.startswith("*"):
                        return line.split()
            time.sleep(0.15)
        raise RuntimeError("Ctrl+S did not write the expected save file")

    def state_text(self):
        return (self.tmp / "state.gtkw").read_text(errors="replace")

    def marker_ids_by_name(self):
        """Return {display-name: WCP marker id} for the enabled named markers.

        Both requests share one connection: the WCP server only accepts a
        single client at a time and notices a disconnect asynchronously.
        """
        def read_message(stream):
            line = stream.readline()
            if not line:
                raise RuntimeError("WCP closed the connection")
            return json.loads(line)

        with socket.create_connection(("127.0.0.1", self.args.wcp_port), timeout=5) as sock:
            sock.settimeout(5)
            stream = sock.makefile("rwb")
            read_message(stream)  # greeting

            stream.write((json.dumps({"type": "command", "command": "get_item_list"}) +
                          "\n").encode())
            stream.flush()
            response = read_message(stream)
            while response.get("type") == "event":
                response = read_message(stream)
            ids = response.get("ids", [])
            assert ids, response

            stream.write((json.dumps({"type": "command", "command": "get_item_info",
                                      "ids": ids}) + "\n").encode())
            stream.flush()
            response = read_message(stream)
            while response.get("type") == "event":
                response = read_message(stream)

            names = {}
            for result in response.get("results", []):
                if result.get("type") == "marker":
                    names[result["name"]] = result["id"]
            return names

    def menu(self, item_y):
        self.x.key("Escape")
        time.sleep(0.3)
        self.x.click(233, 66)      # Markers
        time.sleep(0.5)
        self.x.move(248, 415)      # Locking submenu
        time.sleep(0.7)
        self.x.click(650, item_y)  # Lesser=424, Greater=452
        time.sleep(1.0)

    def check_alive(self):
        assert self.app.poll() is None, "viewer exited"
        text = Path(self.log.name).read_text(errors="replace")
        assert "ERROR **" not in text, text


def main():
    repo = Path(__file__).resolve().parent.parent
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", default=str(repo / "build/src/gtkwave"))
    parser.add_argument("--waveform", default=str(repo / "examples/des.fst"))
    parser.add_argument("--display", default=":199")
    parser.add_argument("--vnc-port", type=int, default=6199)
    parser.add_argument("--wcp-port", type=int, default=8999)
    args = parser.parse_args()
    if not Path(args.binary).is_file() or not Path(args.waveform).is_file():
        parser.error("binary or waveform fixture not found")

    harness = Harness(args)
    try:
        harness.start()

        # Bare W cycles A(100) then B(400); bare Q cycles back to A.
        harness.x.key("w")
        assert int(harness.save()[1]) == 100
        harness.x.key("w")
        assert int(harness.save()[1]) == 400
        harness.x.key("q")
        assert int(harness.save()[1]) == 100

        # Lock to B, then move the primary marker through WCP.  B must follow
        # and A must stay put.
        harness.x.key("w")
        response = harness.wcp([{"type": "command", "command": "add_markers",
                                 "markers": [{"time": 700, "name": "C",
                                              "move_focus": True}]}])
        assert '"command":"add_markers"' in response, response
        time.sleep(0.3)
        fields = harness.save()
        assert (int(fields[1]), int(fields[2]), int(fields[3]), int(fields[4])) == (700, 100, 700, 700)
        harness.check_alive()

        # Restart on the same private display so the menu cycles start from an
        # unlocked project, then exercise the same actions through the Markers
        # menu: Greater (A), Greater (B), Lesser (A).
        harness.stop_app()
        harness.start_app()
        harness.menu(452)
        assert int(harness.save()[1]) == 100
        harness.menu(452)
        assert int(harness.save()[1]) == 400
        harness.menu(424)
        assert int(harness.save()[1]) == 100
        harness.check_alive()

        # The original crash also happened before any named marker existed.
        # Press bare Q/W on a fresh trace and make sure the viewer survives.
        harness.stop_app()
        harness.start_app(add_markers=False)
        harness.x.key("q")
        harness.x.key("w")
        harness.check_alive()

        # Save/reopen: disabled named-marker slots must stay disabled and
        # aliases must survive the write/read round trip.  B is disabled by
        # Collect Named Marker (Shift+Alt+N) after being made primary, which
        # leaves a stale 400 position in memory: the old writer serialized that
        # position and re-enabled B on the next load.
        harness.stop_app()
        harness.start_app(markers=[
            {"time": 100, "name": "alpha"},
            {"time": 400, "name": "beta"},
            {"time": 700, "name": "gamma"},
        ])
        harness.x.key("w")
        harness.x.key("w")  # lock to beta (slot B)
        assert int(harness.save()[1]) == 400
        harness.x.key("n", ("Shift_L", "Alt_L"))
        time.sleep(0.4)
        fields = harness.save()
        assert int(fields[1]) == 400, fields
        assert int(fields[2]) == 100, fields
        assert int(fields[3]) == -1, fields
        assert int(fields[4]) == 700, fields
        assert all(int(value) == -1 for value in fields[5:]), fields
        text = harness.state_text()
        assert "[markername] Aalpha" in text, text
        assert "[markername] Cgamma" in text, text
        assert not any(line.startswith("[markername] B") for line in text.splitlines()), text
        harness.check_alive()

        # Reopen the just-written save file and save again: the disabled slot
        # and aliases must survive a real load, not just the in-memory write.
        harness.stop_app()
        harness.start_app(add_markers=False, seed=text)
        fields = harness.save()
        assert (int(fields[2]), int(fields[3]), int(fields[4])) == (100, -1, 700), fields
        text = harness.state_text()
        assert "[markername] Aalpha" in text, text
        assert "[markername] Cgamma" in text, text
        assert not any(line.startswith("[markername] B") for line in text.splitlines()), text

        # Q/W must skip the inactive B slot, and O must release the lock so a
        # later primary-marker move does not drag the formerly locked marker.
        ids = harness.marker_ids_by_name()
        assert set(ids) == {"alpha", "gamma"}, ids
        harness.x.key("w")
        assert int(harness.save()[1]) == 100
        harness.x.key("w")
        assert int(harness.save()[1]) == 700
        harness.x.key("q")
        assert int(harness.save()[1]) == 100
        harness.x.key("w")
        assert int(harness.save()[1]) == 700
        harness.x.key("o")
        response = harness.wcp([{"type": "command", "command": "focus_item",
                                 "id": ids["alpha"]}])
        assert '"command":"ack"' in response, response
        time.sleep(0.4)
        fields = harness.save()
        assert int(fields[1]) == 100, fields
        assert int(fields[2]) == 100, fields
        assert int(fields[3]) == -1, fields
        assert int(fields[4]) == 700, fields
        harness.check_alive()
        print("named marker lock smoke: PASS")
    finally:
        harness.stop()


if __name__ == "__main__":
    main()
