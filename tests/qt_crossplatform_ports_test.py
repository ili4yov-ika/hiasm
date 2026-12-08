"""Exercise platform branches, platform containers and the serial terminal."""

import os
from pathlib import Path
import sqlite3
import subprocess
import sys
from tempfile import TemporaryDirectory

from qt_package_ports_test import Scheme

FLAGS = ("Win32Flag", "POSIXFlag", "LinuxFlag", "MacOSFlag", "OtherOSFlag")


def verify_catalog(root):
    with sqlite3.connect(":memory:") as db:
        db.executescript((root / "packs/cpp/elements.sql").read_text(encoding="utf-8-sig"))
        rows = db.execute("SELECT e.name FROM elements e JOIN groups g ON e.tab=g.id "
                          "WHERE g.name='CrossPlatform' ORDER BY e.pos").fetchall()
        ports = db.execute("SELECT g.name,e.pos FROM elements e JOIN groups g ON e.tab=g.id "
                           "WHERE e.name='SerialPort'").fetchall()
    assert rows == [(name,) for name in ("PlatformInfo", *FLAGS, *(flag + "Container" for flag in FLAGS))], rows
    assert ports == [("Special", 13)], ports


def welcome(build, run, sample):
    program = build("PlatformWelcome", sample)
    lines = run(program, timeout=15).stdout.decode("ascii").splitlines()
    expected_art = {
        "win32": ("HiAsm on Windows!", "+-----+-----+"),
        "linux": ("HiAsm on Linux!", "   |o_o |"),
        "darwin": ("HiAsm on macOS!", " .---.---."),
    }
    greeting, art = expected_art.get(sys.platform, ("HiAsm on another OS!", " / HiAsm /|"))
    assert greeting in lines and art in lines, lines
    expected_header = {"win32": "Terminal: cmd", "posix": "Terminal: Bash/zsh"}
    header = expected_header.get("win32" if sys.platform == "win32" else os.name)
    if header:
        assert lines[0] == header, lines
    assert sum(line.startswith("HiAsm on ") for line in lines) == 1, lines


def platform_flags(build, run):
    inactive = "LinuxFlagContainer" if sys.platform == "win32" else "Win32FlagContainer"
    expected = (sys.platform == "win32", os.name == "posix", sys.platform.startswith("linux"),
                sys.platform == "darwin", sys.platform not in ("win32", "linux", "darwin"))
    scheme = Scheme()
    scheme.add("Entry", 1, scheme.link("onStart", 2, "doEvent1"))
    bases = [10 + index * 6 for index in range(len(FLAGS))]
    scheme.hub(2, (3, "doWork1"), *((base, "doData") for base in bases),
               *((base + 4, "doWrite") for base in bases))
    scheme.add(inactive, 3)
    scheme.nodes.extend(["BEGIN_SDK", "Add(PlatformFlagFrame,4,0,0)", "{",
                         " link(doWork1,5:doWork1,[])", "}",
                         "Add(MultiElement,5,0,0)", "{", "}", "BEGIN_SDK",
                         "Add(EditMulti,6,0,0)", "{", " WorkCount=1", " link(doWork1,7:doRun,[])", "}",
                         "Add(UnknownPlatformDependency,7,0,0)", "{", "}", "END_SDK", "END_SDK"])
    output = []
    for base, flag, is_match in zip(bases, FLAGS, expected):
        scheme.add("DoData", base, f"Data=String({flag})", scheme.link("onEventData", base + 1, "doCheck"))
        scheme.add(flag, base + 1, scheme.link("onTrue", base + 3, "doWrite"),
                   scheme.link("onFalse", base + 2, "doData"))
        scheme.add("DoData", base + 2, f"Data=String(not {flag})", scheme.link("onEventData", base + 3, "doWrite"))
        scheme.add("Write", base + 3)
        scheme.add("Write", base + 4, scheme.link("Data", base + 1, "Match"))
        output.append(flag if is_match else f"not {flag}")
    program = build("PlatformFlags", scheme.text())
    lines = run(program, timeout=15).stdout.decode("ascii").splitlines()
    assert lines == output + [str(int(match)) for match in expected], lines


def serial_scheme(sample, work, device, timeout):
    report = work / "terminal.txt"
    scheme = Scheme()
    scheme.add("Timer", 101, "Interval=30", "AutoStop=1", scheme.link("onTimer", 102, "doEvent1"))
    scheme.hub(102, (103, "doData"), (12, "doToggle"), (104, "doData"), (12, "doSendText"))
    scheme.add("DoData", 103, f"Data=String({device})", scheme.link("onEventData", 3, "doEditText"))
    scheme.add("DoData", 104, "Data=String(пинг)", scheme.link("onEventData", 8, "doText"))
    scheme.add("Timer", 107, f"Interval={timeout}", "AutoStop=1", scheme.link("onTimer", 108, "doEvent1"))
    scheme.hub(108, (12, "doClose"), (7, "doSave"), (1, "doClose"))
    return (sample.replace(" Point(doSelect)", " Point(doSelect)\n Point(doEditText)")
            .replace(" Point(doAppend)", f' FileName="{report.as_posix()}"\n Point(doAppend)')
            + scheme.text().split("\n", 1)[1]), report


def serial(build, run, sample, work, env):
    if not sys.platform.startswith("linux"):
        text, report = serial_scheme(sample, work, "__hiasm_test_missing_serial_port__", 200)
        program = build("SerialTerminal", text)
        run(program, environment=env, timeout=15)
        assert "The serial port is closed." in report.read_text(encoding="utf-8-sig")
        return

    import pty
    import select
    import time

    master, slave = pty.openpty()
    try:
        text, report = serial_scheme(sample, work, os.ttyname(slave), 2500)
        program = build("SerialTerminal", text)
        with subprocess.Popen([program], env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as client:
            try:
                sent = bytearray()
                deadline = time.monotonic() + 2
                while not sent.endswith(b"\r\n"):
                    ready, _, _ = select.select([master], [], [], max(0, deadline - time.monotonic()))
                    assert ready, f"Timed out receiving serial data: {sent!r}"
                    sent.extend(os.read(master, 4096))
                assert sent == "пинг\r\n".encode(), sent
                reply = "ответ".encode()
                os.write(master, reply[:1])
                time.sleep(0.06)
                os.write(master, reply[1:])
                stdout, stderr = client.communicate(timeout=10)
                assert client.returncode == 0, (stdout, stderr)
            finally:
                if client.poll() is None:
                    client.kill()
                    client.wait()
        assert report.read_text(encoding="utf-8-sig").strip() == "ответ"
    finally:
        os.close(slave)
        os.close(master)


def main():
    app, root = (Path(arg).resolve() for arg in sys.argv[1:3])
    verify_catalog(root)
    examples = root / "packs/cpp/example/CrossPlatform"
    env = dict(os.environ, QT_QPA_PLATFORM="offscreen")
    env["PATH"] = str(app.parent) + os.pathsep + env.get("PATH", "")

    def run(*command, environment=env, timeout):
        result = subprocess.run(command, env=environment, timeout=timeout, capture_output=True)
        if result.returncode:
            raise RuntimeError(f"{command}: {result.returncode}\n" +
                               (result.stdout + result.stderr).decode("utf-8", "replace"))
        return result

    with TemporaryDirectory(prefix="hiasm-crossplatform-") as directory:
        work = Path(directory)

        def build(name, contents):
            source = work / (name + ".sha")
            source.write_text(contents, encoding="utf-8")
            program = work / (name + (".exe" if os.name == "nt" else ""))
            run(app, "--build", source, program, timeout=150)
            return program

        welcome(build, run, (examples / "PlatformWelcome.sha").read_text(encoding="utf-8"))
        platform_flags(build, run)
        if sys.argv[3] == "1":
            serial(build, run, (examples / "SerialTerminal.sha").read_text(encoding="utf-8"), work, env)


if __name__ == "__main__":
    main()
