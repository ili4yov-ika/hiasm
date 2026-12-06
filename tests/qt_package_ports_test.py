"""Exercise the new package sections through scheme compilation and execution."""

import http.server
import os
from pathlib import Path
import shutil
import socket
import socketserver
import sqlite3
import ssl
import subprocess
import sys
import threading
from tempfile import TemporaryDirectory
import wave


PORTS = {
    "System": "Clipboard",
    "Media": "MediaPlayer PlaySound",
    "BASS": "BASS_Init BASS_Device BASS_Volume BASS_Version BASS_CPU BASS_StreamCreateFile "
            "BASS_ChannelPlay BASS_ChannelPause BASS_ChannelStop BASS_ChannelPosition BASS_ChannelAttribute",
    "Internet": "Host HTTP_Get HTTPS_Get FTPS_Client NetInterfaces HTTP_PostBuilder URLBuilder",
    "DataBase": "SQLite_DB SQLite_Query SQLite_Exec SQLite_QueryScalar DS_SQLite DS_ODBC DS_MySQL DSC_Query DSC_Exec DSC_QueryScalar",
    "Strings": "Position MultiBlockFind RE_Search RE_Check RE_Replace",
    "Files": "DirectoryChanges FileStream MemoryStream DataToFile StreamCopy",
    "Logical": "Random MathParse FastMathParse",
    "Arrays": "Matrix MatrixRW",
    "Tools": "Rect EnvVars",
    "Helpers": "Version",
    "Special": "COM COMEX EnumCOM",
}


class Scheme:
    def __init__(self):
        self.nodes = ["Make(cpp)"]

    def add(self, kind, id, *fields):
        self.nodes.extend([f"Add({kind},{id},{20 + id * 45},30)", "{", *(" " + item for item in fields), "}"])

    @staticmethod
    def link(source, target, point):
        return f"link({source},{target}:{point},[])"

    def hub(self, id, *endpoints):
        self.add("Hub", id, f"OutCount={len(endpoints)}",
                 *(self.link(f"onEvent{i}", target, point) for i, (target, point) in enumerate(endpoints, 1)))

    def text(self):
        return "\n".join(self.nodes) + "\n"


class HTTPSHandler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = b"hiasm secure download\n"
        self.send_response(200)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *_):
        pass


class FTPHandler(socketserver.BaseRequestHandler):
    def handle(self):
        channel = self.request
        channel.settimeout(8)
        reader = channel.makefile("rb")
        passive = None
        encrypted = False
        protected = False
        try:
            channel.sendall(b"220 HiAsm test FTP\r\n")
            while line := reader.readline():
                command, _, value = line.strip().partition(b" ")
                command = command.upper()
                if command == b"AUTH" and self.server.tls:
                    channel.sendall(b"234 Start TLS\r\n")
                    reader.close()
                    channel = self.server.tls.wrap_socket(channel, server_side=True)
                    reader = channel.makefile("rb")
                    encrypted = True
                    continue
                if command == b"USER":
                    self.server.credentials_received = True
                    answer = b"331 Password required" if encrypted else b"530 TLS required"
                elif command == b"PASS":
                    answer = b"230 Logged in" if value == b"secret" else b"530 Bad password"
                elif command == b"PBSZ":
                    answer = b"200 PBSZ accepted"
                elif command == b"PROT":
                    protected = value == b"P"
                    answer = b"200 Protection enabled" if protected else b"534 TLS required"
                elif command == b"PWD":
                    answer = b'257 "/" is current directory'
                elif command in (b"TYPE", b"CWD"):
                    answer = b"200 Okay"
                elif command == b"EPSV":
                    passive = socket.socket()
                    passive.bind(("127.0.0.1", 0))
                    passive.settimeout(8)
                    passive.listen()
                    answer = b"229 Entering Extended Passive Mode (|||" + str(passive.getsockname()[1]).encode() + b"|)"
                elif command == b"NLST" and passive and protected:
                    channel.sendall(b"150 Opening encrypted data connection\r\n")
                    data, _ = passive.accept()
                    with self.server.tls.wrap_socket(data, server_side=True) as tls_data:
                        tls_data.sendall(b"hiasm.txt\r\n")
                        tls_data.unwrap().close()
                    answer = b"226 Transfer complete"
                elif command == b"QUIT":
                    channel.sendall(b"221 Goodbye\r\n")
                    return
                else:
                    answer = b"502 Unsupported command"
                channel.sendall(answer + b"\r\n")
        finally:
            if passive:
                passive.close()
            reader.close()
            channel.close()


def verify_catalog(pack):
    with sqlite3.connect(":memory:") as catalog:
        catalog.executescript((pack / "elements.sql").read_text(encoding="utf-8-sig"))
        for section, ports in PORTS.items():
            active = {name for name, in catalog.execute(
                "SELECT e.name FROM elements e JOIN groups g ON e.tab=g.id WHERE g.name=?", (section,)
            )}
            assert active.issuperset(ports.split()), (section, active)


def exercise_utility_ports(build, work, multimedia, serial):
    scheme = Scheme()
    add, link, hub = scheme.add, scheme.link, scheme.hub
    db = (work / "records.sqlite").as_posix()
    result = work / "results.txt"
    watched = work / "watched"
    watched.mkdir()
    add("MainForm", 1)
    add("Timer", 2, "Interval=25", "AutoStop=1", link("onTimer", 3, "doEvent1"))
    hub(3, (5, "doOpen"), (6, "doExec"), (7, "doExec"), (8, "doQuery"),
        (11, "doReplace"), (19, "doCalc"), (20, "doCalc"), (48, "doData"),
        (47, "doPosition"), (47, "doGet"), (23, "doRandomWithoutRepeats"),
        (50, "doIPByHost"), (25, "doOpen"), (62, "doData"),
        (61, "doData"), (14, "doWrite"), (14, "doRead"), (14, "doClear"), (14, "doRead"), (58, "doBuild"),
        (63, "doMultiBlockFind"), (49, "doStartWatch"), (59, "doSave"))
    add("SQLite_DB", 5, f'FileName="{db}"')
    add("SQLite_Exec", 6, 'SQL="CREATE TABLE ports (name TEXT)"', link("dbHandle", 5, "dbHandle"))
    add("SQLite_Exec", 7, 'SQL="INSERT INTO ports VALUES (\'SQLite Qt\')"', link("dbHandle", 5, "dbHandle"))
    add("SQLite_QueryScalar", 8, 'SQL="SELECT name FROM ports"', link("dbHandle", 5, "dbHandle"),
        link("onQuery", 10, "doAdd"))
    add("Memo", 10, f'FileName="{result.as_posix()}"')
    add("RE_Replace", 11, 'Expression="(Qt)"', 'ReplaceStr="[$1]"', link("SourceStr", 12, "Value"),
        link("onReplace", 10, "doAdd"))
    add("Memory", 12, "Default=String(HiAsm Qt)")
    add("Matrix", 13)
    add("MatrixRW", 14, "X=1", "Y=1", "Value=Integer(17)", "Point(doSize)", "Point(doClear)", link("Matrix", 13, "Matrix"),
        link("onRead", 10, "doAdd"))
    add("FileStream", 15)
    add("MemoryStream", 16)
    add("Clipboard", 17)
    if serial:
        add("EnumCOM", 18)
        add("COM", 52, link("onWrite", 10, "doAdd"))
        add("COMEX", 53, link("onRead", 10, "doAdd"))
    add("MathParse", 19, 'MathStr="2+5*3"', link("onResult", 10, "doAdd"))
    add("FastMathParse", 20, 'MathStr="sin(90)+4"', "AngleMode=1", link("onResult", 10, "doAdd"))
    add("Rect", 21)
    add("Version", 22)
    add("Random", 23, "Min=3", "Max=3", "Point(doRandomWithoutRepeats)", link("onRandom", 10, "doAdd"))
    add("EnvVars", 24)
    add("DS_SQLite", 25, 'Name="primary"', f'FileName="{db}"')
    add("DSC_Query", 26, 'DSManager="primary"')
    add("DSC_Exec", 27, 'DSManager="primary"')
    add("DSC_QueryScalar", 28, 'DSManager="primary"', link("onQuery", 10, "doAdd"))
    add("DS_MySQL", 29)
    add("DS_ODBC", 30)
    add("RE_Search", 31)
    add("RE_Check", 32)
    add("Position", 33)
    add("StreamCopy", 34)
    add("SQLite_Query", 35)
    add("BASS_Init", 36)
    add("BASS_Version", 37)
    add("BASS_CPU", 38)
    add("BASS_StreamCreateFile", 39, 'Name="stream"')
    for id, name in enumerate(("BASS_ChannelPlay", "BASS_ChannelPause", "BASS_ChannelStop"), 40):
        add(name, id, 'Channel="stream"')
    if multimedia:
        add("MediaPlayer", 43)
        add("PlaySound", 44)
    add("BASS_ChannelPosition", 45, 'Channel="stream"')
    add("BASS_ChannelAttribute", 46, 'Channel="stream"')
    add("DataToFile", 47, link("Stream", 16, "Stream"), "Type=3", "Point(doPosition)", link("onGet", 10, "doAdd"))
    add("DoData", 48, "Data=Integer(250)", link("onEventData", 47, "doPut"))
    add("DirectoryChanges", 49, f'DirName="{watched.as_posix()}"', "Flags=1",
        link("onChange", 60, "doEvent1"), link("onError", 60, "doEvent1"))
    add("Host", 50, link("onIPByHost", 10, "doAdd"))
    add("BASS_Device", 54)
    add("BASS_Volume", 55)
    add("NetInterfaces", 56)
    add("HTTP_PostBuilder", 57)
    add("URLBuilder", 58, "Args=#5:query|", link("query", 12, "Value"), link("onBuild", 10, "doAdd"))
    add("Memo", 59, f'FileName="{(watched / "created.txt").as_posix()}"')
    hub(60, (10, "doAdd"), (10, "doSave"), (1, "doClose"))
    add("DoData", 61, f"Data=Integer({2 + (2 << 16)})", link("onEventData", 14, "doSize"))
    add("DoData", 62, "Data=String(SELECT name FROM ports)", link("onEventData", 28, "doQuery"))
    add("MultiBlockFind", 63, 'TagList="{**s}<a>{**x}</a>{**n}[{**i}]{**e}"',
        link("Text", 64, "Value"), link("onResult1", 10, "doAdd"))
    add("Memory", 64, "Default=String(<a>[chain]</a>)")
    build("utilities", scheme)
    lines = result.read_text(encoding="utf-8-sig").splitlines()
    assert lines == ["SQLite Qt", "HiAsm [Qt]", "17", "5", "250", "3", "127.0.0.1", "SQLite Qt",
                     "17", "0", "query=HiAsm%20Qt", "[chain]", "1"], lines


def start_server(server):
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server


def exercise_bass(build, work):
    audio = work / "silence.wav"
    with wave.open(str(audio), "wb") as wav:
        wav.setparams((1, 2, 44100, 0, "NONE", "not compressed"))
        wav.writeframes(bytes(44100 * 2))
    result = work / "bass-results.txt"
    scheme = Scheme()
    add, link, hub = scheme.add, scheme.link, scheme.hub
    add("MainForm", 1)
    add("Timer", 2, "Interval=25", "AutoStop=1", link("onTimer", 3, "doCheck"))
    add("BASS_Version", 3, link("onCheckOk", 4, "doInit"), link("onCheckFailed", 8, "doEvent1"))
    add("BASS_Init", 4, "Device=0", link("onInit", 5, "doCreate"), link("onError", 8, "doEvent1"))
    add("BASS_StreamCreateFile", 5, 'Name="stream"', f'FileName="{audio.as_posix()}"', "Flags=512",
        link("onCreate", 6, "doData"), link("onError", 8, "doEvent1"))
    add("DoData", 6, link("Data", 7, "Length"), link("onEventData", 8, "doEvent1"))
    add("BASS_ChannelPosition", 7, 'Channel="stream"', "Mode=2")
    hub(8, (9, "doAdd"), (9, "doSave"), (1, "doClose"))
    add("Memo", 9, f'FileName="{result.as_posix()}"')
    build("bass", scheme)
    assert result.read_text(encoding="utf-8-sig").splitlines() == ["1"], result.read_bytes()


def exercise_network(build, work, env):
    openssl = shutil.which("openssl")
    if not openssl and os.name == "nt":
        git = shutil.which("git")
        candidate = Path(git).parent.parent / "usr/bin/openssl.exe" if git else None
        if candidate and candidate.is_file():
            openssl = str(candidate)
    if not openssl:
        print("Skipping loopback TLS transfers because openssl is unavailable.")
        return
    key, cert = work / "server.key", work / "server.pem"
    subprocess.run([openssl, "req", "-x509", "-nodes", "-newkey", "rsa:2048", "-keyout", key, "-out", cert,
                    "-subj", "/CN=localhost", "-addext", "subjectAltName=DNS:localhost,IP:127.0.0.1",
                    "-days", "1"], check=True, capture_output=True, timeout=30)
    tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    tls.load_cert_chain(cert, key)
    https = http.server.ThreadingHTTPServer(("127.0.0.1", 0), HTTPSHandler)
    https.socket = tls.wrap_socket(https.socket, server_side=True)
    secure = socketserver.ThreadingTCPServer(("127.0.0.1", 0), FTPHandler)
    plain = socketserver.ThreadingTCPServer(("127.0.0.1", 0), FTPHandler)
    secure.tls, plain.tls = tls, None
    secure.credentials_received = plain.credentials_received = False
    servers = [start_server(server) for server in (https, secure, plain)]
    try:
        url = f"https://127.0.0.1:{https.server_port}/"
        downloaded, rejected = work / "trusted.txt", work / "untrusted.txt"
        listing, log = work / "listing.txt", work / "network-errors.txt"
        scheme = Scheme()
        add, link, hub = scheme.add, scheme.link, scheme.hub
        use_ftp = bool(shutil.which("curl", path=env["PATH"]))
        add("MainForm", 1)
        add("Timer", 2, "Interval=25", "AutoStop=1", link("onTimer", 3, "doDownload"))
        add("HTTPS_Get", 3, f'URL="{url}"', f'CAFile="{cert.as_posix()}"',
            f'FileName="{downloaded.as_posix()}"', link("onStop", 4, "doDownload"))
        add("HTTPS_Get", 4, f'URL="{url}"', f'FileName="{rejected.as_posix()}"', "Point(onError)",
            link("onError", 8, "doAdd"), link("onStop", 5 if use_ftp else 10, "doList" if use_ftp else "doEvent1"))
        if use_ftp:
            add("FTPS_Client", 5, 'Host="127.0.0.1"', f"Port={secure.server_address[1]}", 'Username="user"',
                'Password="secret"', f'CAFile="{cert.as_posix()}"', link("onList", 6, "doEvent1"),
                link("onError", 9, "doEvent1"))
            hub(6, (7, "doAdd"), (7, "doSave"), (11, "doList"))
            add("Memo", 7, f'FileName="{listing.as_posix()}"')
            hub(9, (8, "doAdd"), (10, "doEvent1"))
            add("FTPS_Client", 11, 'Host="127.0.0.1"', f"Port={plain.server_address[1]}", 'Username="user"',
                'Password="secret"', link("onError", 9, "doEvent1"), link("onList", 10, "doEvent1"))
        add("Memo", 8, f'FileName="{log.as_posix()}"')
        hub(10, (8, "doSave"), (1, "doClose"))
        build("network", scheme)
        assert downloaded.read_bytes() == b"hiasm secure download\n"
        assert not rejected.exists()
        errors = log.read_text(encoding="utf-8-sig").splitlines()
        assert len(errors) == (2 if use_ftp else 1), errors
        if use_ftp:
            assert listing.exists(), errors
            assert listing.read_text(encoding="utf-8-sig").splitlines() == ["hiasm.txt"]
            assert secure.credentials_received and not plain.credentials_received
    finally:
        for server in servers:
            server.shutdown()
            server.server_close()


def main():
    app, root = map(Path, sys.argv[1:3])
    multimedia, serial = (value == "1" for value in (sys.argv[3:] or ["1", "1"]))
    verify_catalog(root / "packs/cpp")
    env = dict(os.environ, QT_QPA_PLATFORM="offscreen")
    env["PATH"] = str(app.parent) + os.pathsep + env.get("PATH", "")
    with TemporaryDirectory(prefix="hiasm-package-ports-") as temp:
        work = Path(temp)

        def run(*command):
            result = subprocess.run(command, env=env, capture_output=True, timeout=120)
            if result.returncode:
                output = (result.stdout + result.stderr).decode("utf-8", "replace")
                raise RuntimeError(f"{command}: exit code {result.returncode}\n{output}")

        def build(name, scheme):
            source = work / (name + ".sha")
            program = work / (name + (".exe" if os.name == "nt" else ""))
            source.write_text(scheme.text(), encoding="utf-8")
            run(app, "--build", source, program)
            run(program)

        exercise_utility_ports(build, work, multimedia, serial)
        exercise_network(build, work, env)
        if env.get("HIASM_BASS_LIBRARY"):
            exercise_bass(build, work)


if __name__ == "__main__":
    main()
