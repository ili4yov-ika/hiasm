"""Compile the native Internet palette and exercise its protocols on loopback."""

import base64
import os
from pathlib import Path
import shutil
import socketserver
import sqlite3
import ssl
import subprocess
import sys
from tempfile import TemporaryDirectory

from qt_package_ports_test import Scheme, start_server


PORTS = (
    "Ping Host TCPStat TimeOnHost HTTP_Get HTTPS_Get SMTP POP3 POP3_Parse TCP_Server TCP_Client "
    "TCP_ServerEx DynDNS UDP ModemDial WinFTP Proxy NetworkLocator NetInterfaces NetInterfaceInfo "
    "HTTP_PostBuilder URLBuilder HTTP_FileUpload JB_Base JB_XMLConsole JB_RosterList JB_Messages "
    "JB_Subscribe FTP_Client FTPC_DirAction FTPC_FileSearch FTPC_ReadWrite FTPC_Rename FTPC_DeleteFile FTPS_Client"
).split()


def verify_catalog(root):
    with sqlite3.connect(":memory:") as catalog:
        catalog.executescript((root / "packs/cpp/elements.sql").read_text(encoding="utf-8-sig"))
        rows = [name for name, in catalog.execute(
            "SELECT e.name FROM elements e JOIN groups g ON e.tab=g.id WHERE g.name='Internet' ORDER BY e.pos"
        )]
        assert [name for name in rows if not name.startswith("*")] == PORTS, rows
        assert [name for name in rows if name.startswith("*")] == [
            "*Internet_\u0424\u043e\u0440\u043c\u0430\u0442\u044b", "*Internet_Jabber", "*Internet_FTP_Client"
        ], rows
        count, = catalog.execute(
            "SELECT count(*) FROM planned_elements WHERE group_name='Internet' AND name GLOB 'MRA_*'"
        ).fetchone()
        assert count == 13, count


def exchange(build, work):
    scheme = Scheme()
    add, link, hub = scheme.add, scheme.link, scheme.hub
    tcp, udp, multipart = (work / name for name in ("tcp.txt", "udp.txt", "multipart.txt"))
    upload = work / "upload.txt"
    upload.write_bytes(b"fixture file contents")
    add("MainForm", 1)
    add("Timer", 2, "Interval=30", "AutoStop=1", link("onTimer", 3, "doOpen"))
    add("Timer", 19, "Interval=8000", "AutoStop=1", link("onTimer", 1, "doClose"))
    add("TCP_ServerEx", 3, 'BindAddress="127.0.0.1"', "ServerPort=0", "Point(ListenPort)",
        link("onServerConnect", 4, "doOpen"), link("onRead", 6, "doData"))
    add("TCP_Client", 4, 'IP="127.0.0.1"', link("Port", 3, "ListenPort"),
        link("onConnect", 5, "doData"), link("onRead", 7, "doEvent1"))
    add("DoData", 5, "Data=String(request)", link("onEventData", 4, "doSend"))
    add("DoData", 6, "Data=String(tcp reply)", link("onEventData", 3, "doSend"))
    hub(7, (8, "doAdd"), (8, "doSave"), (9, "doEvent1"))
    add("Memo", 8, f'FileName="{tcp.as_posix()}"')
    hub(9, (10, "doOpen"), (12, "doData"))
    add("UDP", 10, 'LocalIP="127.0.0.1"', "LocalPort=0", "Point(BoundPort)", link("onReceive", 13, "doEvent1"))
    add("UDP", 11, 'RemoteIP="127.0.0.1"', link("RemotePort", 10, "BoundPort"))
    add("DoData", 12, "Data=String(udp data)", link("onEventData", 11, "doSend"))
    hub(13, (14, "doAdd"), (14, "doSave"), (18, "doData"))
    add("Memo", 14, f'FileName="{udp.as_posix()}"')
    add("DoData", 18, f"Data=String({upload.as_posix()})", link("onEventData", 15, "doBuild"))
    add("HTTP_FileUpload", 15, 'URL="/form"', 'Host="localhost"',
        'Name="sample"', link("onBuild", 16, "doEvent1"))
    hub(16, (17, "doAdd"), (17, "doSave"), (1, "doClose"))
    add("Memo", 17, f'FileName="{multipart.as_posix()}"')
    for index, name in enumerate(PORTS, 30):
        if name not in ("TCP_ServerEx", "TCP_Client", "UDP", "HTTP_FileUpload"):
            add(name, index)
    build("internet", scheme)
    assert tcp.read_text(encoding="utf-8-sig").strip() == "tcp reply"
    assert udp.read_text(encoding="utf-8-sig").strip() == "udp data"
    request = multipart.read_bytes()
    assert b"multipart/form-data; boundary=" in request and b"fixture file contents" in request, request



class LegacyFtpHandler(socketserver.StreamRequestHandler):
    def handle(self):
        self.request.settimeout(8)
        passive = None
        self.wfile.write(b"220 loopback FTP\r\n")
        try:
            for line in self.rfile:
                command, _, value = line.strip().partition(b" ")
                self.server.commands.append((command, value))
                if command == b"USER":
                    reply = b"331 Password required"
                elif command == b"PASS":
                    reply = b"230 Logged in"
                elif command == b"PWD":
                    reply = b'257 "/" is current directory'
                elif command == b"EPSV":
                    passive = socketserver.TCPServer(("127.0.0.1", 0), socketserver.BaseRequestHandler)
                    passive.socket.settimeout(8)
                    reply = b"229 Entering Extended Passive Mode (|||" + str(passive.server_address[1]).encode() + b"|)"
                elif command == b"SIZE":
                    reply = b"213 9"
                elif command in (b"LIST", b"RETR", b"STOR") and passive:
                    self.wfile.write(b"150 Opening data connection\r\n")
                    data, _ = passive.get_request()
                    with data:
                        data.settimeout(8)
                        if command == b"STOR":
                            with data.makefile("rb") as remote:
                                self.server.uploaded = remote.read()
                        elif command == b"LIST":
                            data.sendall(b"-rw-r--r-- 1 owner group 9 Dec 03 2025 fixture.txt\r\n")
                        else:
                            data.sendall(b"ftp bytes")
                    passive.server_close()
                    passive = None
                    reply = b"226 Transfer complete"
                elif command == b"RNFR":
                    reply = b"350 Rename destination required"
                elif command in (b"TYPE", b"CWD", b"RNTO", b"DELE", b"MKD", b"RMD", b"REST"):
                    reply = b"250 Okay"
                elif command == b"QUIT":
                    self.wfile.write(b"221 Goodbye\r\n")
                    return
                else:
                    reply = b"502 Unsupported command"
                self.wfile.write(reply + b"\r\n")
        finally:
            if passive:
                passive.server_close()


def ftp_exchange(build, work):
    if not shutil.which("curl"):
        print("Skipping loopback FTP because curl is unavailable.")
        return
    server = socketserver.ThreadingTCPServer(("127.0.0.1", 0), LegacyFtpHandler)
    server.commands = []
    server.uploaded = None
    start_server(server)
    try:
        scheme = Scheme()
        add, link, hub = scheme.add, scheme.link, scheme.hub
        listed, download = work / "listing.txt", work / "received FTP.txt"
        ftp = 'FTP_Client="fixtures"'
        add("MainForm", 1)
        add("Timer", 2, "Interval=30", "AutoStop=1", link("onTimer", 3, "doOpen"))
        add("Timer", 20, "Interval=16000", "AutoStop=1", link("onTimer", 1, "doClose"))
        add("FTP_Client", 3, 'Name="fixtures"', 'Host="127.0.0.1"', f"Port={server.server_address[1]}",
            'Username="demo"', 'Password="test"', link("onConnect", 4, "doDirAction"))
        add("FTPC_DirAction", 4, ftp, "Action=2", link("Directory", 5, "Text"),
            link("onDirAction", 6, "doSearch"))
        add("Edit", 5, 'Text="/fixture"')
        add("FTPC_FileSearch", 6, ftp, link("Mask", 16, "Text"),
            link("onSearch", 7, "doAdd"), link("onEndSearch", 8, "doEvent1"))
        add("Edit", 16, 'Text="*"')
        add("Memo", 7, f'FileName="{listed.as_posix()}"')
        hub(8, (7, "doSave"), (9, "doFileOperation"))
        add("FTPC_ReadWrite", 9, ftp, 'RemoteName="/fixture.txt"', link("LocalName", 10, "Text"),
            link("onFileOperation", 11, "doFileOperation"))
        add("Edit", 10, f'Text="{download.as_posix()}"')
        add("FTPC_ReadWrite", 11, ftp, "Mode=1", 'RemoteName="/uploaded.txt"',
            link("LocalName", 10, "Text"), link("onFileOperation", 12, "doRename"))
        add("FTPC_Rename", 12, ftp, 'NewRemoteName="/renamed.txt"', link("RemoteName", 13, "Text"),
            link("onRename", 14, "doDeleteFile"))
        add("Edit", 13, 'Text="/uploaded.txt"')
        add("FTPC_DeleteFile", 14, ftp, 'RemoteName="/renamed.txt"', link("onDeleteFile", 15, "doDirAction"))
        add("FTPC_DirAction", 15, ftp, "Action=3", link("Directory", 5, "Text"), link("onDirAction", 1, "doClose"))
        build("ftp", scheme)
        for command in [(b"MKD", b"/fixture"), (b"RNFR", b"/uploaded.txt"), (b"RNTO", b"/renamed.txt"),
                        (b"DELE", b"/renamed.txt"), (b"RMD", b"/fixture")]:
            assert command in server.commands, server.commands
        assert listed.read_text(encoding="utf-8-sig").strip() == "fixture.txt"
        assert download.read_bytes() == server.uploaded == b"ftp bytes"
    finally:
        server.shutdown()
        server.server_close()


class MailHandler(socketserver.BaseRequestHandler):
    def handle(self):
        with self.server.tls.wrap_socket(self.request, server_side=True) as channel:
            channel.settimeout(8)
            with channel.makefile("rb") as reader:
                self.exchange(channel, reader)

    def exchange(self, channel, reader):
        smtp = self.server.smtp
        channel.sendall(b"220 loopback SMTP\r\n" if smtp else b"+OK loopback POP3\r\n")
        for line in reader:
            command = line.strip()
            self.server.commands.append(command)
            if command == b"QUIT":
                return
            if smtp:
                if command.startswith(b"AUTH PLAIN "):
                    assert base64.b64decode(command.split()[-1]) == b"\0fixture\0secret"
                    channel.sendall(b"235 authenticated\r\n")
                elif command == b"DATA":
                    channel.sendall(b"354 end with a dot\r\n")
                    message = bytearray()
                    for data in reader:
                        if data == b".\r\n":
                            break
                        message += data
                    self.server.message = bytes(message)
                    channel.sendall(b"250 delivered\r\n")
                else:
                    channel.sendall(b"250 okay\r\n")
            elif command == b"STAT":
                channel.sendall(b"+OK 1 200\r\n")
            elif command == b"RETR 1":
                channel.sendall(b"+OK message\r\nSubject: =?UTF-8?B?0KLQtdGB0YI=?=\r\n"
                                b"Content-Type: text/plain; charset=UTF-8\r\n"
                                b"Content-Transfer-Encoding: quoted-printable\r\n"
                                b"\r\nfixture=20reception\r\n.\r\n")
            else:
                channel.sendall(b"+OK\r\n")


class JabberHandler(socketserver.BaseRequestHandler):
    stream = b'<stream:stream xmlns="jabber:client" xmlns:stream="http://etherx.jabber.org/streams">'

    @staticmethod
    def read_until(channel, end):
        # Consume only through the specified tag before switching the transport to TLS.
        data = bytearray()
        while not data.endswith(end) and len(data) < 65536:
            char = channel.recv(1)
            if not char:
                break
            data += char
        assert data.endswith(end), data
        return bytes(data)

    def handle(self):
        raw = self.request
        raw.settimeout(8)
        self.read_until(raw, b">")
        raw.sendall(self.stream + b'<stream:features><starttls xmlns="urn:ietf:params:xml:ns:xmpp-tls"/>'
                    b'</stream:features>')
        self.read_until(raw, b"/>")
        raw.sendall(b'<proceed xmlns="urn:ietf:params:xml:ns:xmpp-tls"/>')
        with self.server.tls.wrap_socket(raw, server_side=True) as channel:
            self.read_until(channel, b">")
            channel.sendall(self.stream + b'<stream:features><mechanisms xmlns="urn:ietf:params:xml:ns:xmpp-sasl">'
                            b'<mechanism>PLAIN</mechanism></mechanisms></stream:features>')
            assert b"AGZpeHR1cmUAc2VjcmV0" in self.read_until(channel, b"</auth>")
            channel.sendall(b'<success xmlns="urn:ietf:params:xml:ns:xmpp-sasl"/>')
            self.read_until(channel, b">")
            channel.sendall(self.stream + b'<stream:features><bind xmlns="urn:ietf:params:xml:ns:xmpp-bind"/>'
                            b'</stream:features>')
            self.read_until(channel, b"</iq>")
            channel.sendall(b'<iq type="result" id="bind"/><message from="remote@localhost" type="chat">'
                            b'<body>hello</body></message>')


def tls_exchange(build, work):
    openssl = shutil.which("openssl")
    if not openssl and os.name == "nt" and (git := shutil.which("git")):
        bundled = Path(git).parent.parent / "usr/bin/openssl.exe"
        if bundled.is_file():
            openssl = str(bundled)
    if not openssl:
        print("Skipping loopback TLS mail and XMPP transfers because openssl is unavailable.")
        return
    cert, key = work / "mail.pem", work / "mail.key"
    subprocess.run([openssl, "req", "-x509", "-nodes", "-newkey", "rsa:2048", "-keyout", key, "-out", cert,
                    "-subj", "/CN=localhost", "-addext", "subjectAltName=DNS:localhost,IP:127.0.0.1",
                    "-days", "1"], check=True, capture_output=True, timeout=30)
    tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    tls.load_cert_chain(cert, key)
    smtp, pop, jabber = servers = [
        socketserver.ThreadingTCPServer(("127.0.0.1", 0), handler)
        for handler in (MailHandler, MailHandler, JabberHandler)
    ]
    smtp.smtp, pop.smtp = True, False
    smtp.commands, pop.commands = [], []
    smtp.message = b""
    for server in servers:
        server.tls = tls
        start_server(server)
    try:
        scheme = Scheme()
        add, link, hub = scheme.add, scheme.link, scheme.hub
        received, chat = work / "mail.txt", work / "chat.txt"
        ca = f'CAFile="{cert.as_posix()}"'
        add("MainForm", 1)
        add("Timer", 2, "Interval=30", "AutoStop=1", link("onTimer", 3, "doData"))
        add("Timer", 14, "Interval=16000", "AutoStop=1", link("onTimer", 1, "doClose"))
        add("DoData", 3, "Data=String(fixture send)", link("onEventData", 4, "doSend"))
        add("SMTP", 4, 'Server="127.0.0.1"', f"Port={smtp.server_address[1]}", "Transport=1", ca,
            'From="sender@localhost"', 'To="receiver@localhost"', 'Subject="fixture"', 'Login="fixture"',
            'Password="secret"', "AuthType=1", link("onSend", 5, "doConnect"))
        add("POP3", 5, 'Server="127.0.0.1"', f"Port={pop.server_address[1]}", "Transport=1", ca,
            'Login="fixture"', 'Password="secret"', link("onConnect", 6, "doData"), "Point(onError)",
            link("onRead", 7, "doParse"))
        add("POP3_Parse", 7, link("onParse", 8, "doData"))
        add("DoData", 8, link("Data", 7, "Text"), link("onEventData", 9, "doEvent1"))
        hub(9, (10, "doAdd"), (10, "doSave"), (5, "doClose"), (11, "doConnect"))
        add("Memo", 10, f'FileName="{received.as_posix()}"')
        add("JB_Base", 11, 'Name="loopback"', 'IP="127.0.0.1"', f"Port={jabber.server_address[1]}",
            'JID="fixture@localhost/test"', 'Password="secret"', ca)
        add("JB_Messages", 12, 'Jabber="loopback"', link("onReceive", 13, "doEvent1"))
        hub(13, (15, "doAdd"), (15, "doSave"), (1, "doClose"))
        add("Memo", 15, f'FileName="{chat.as_posix()}"')
        add("DoData", 6, "Data=Integer(1)", link("onEventData", 5, "doRead"))
        build("mail", scheme)
        assert base64.b64encode(b"fixture send") in smtp.message, smtp.commands
        assert b"USER fixture" in pop.commands and b"RETR 1" in pop.commands, pop.commands
        assert received.read_text(encoding="utf-8-sig").strip() == "fixture reception"
        assert "remote@localhost" in chat.read_text(encoding="utf-8-sig")
    finally:
        for server in servers:
            server.shutdown()
            server.server_close()


def main():
    app, root = map(Path, sys.argv[1:3])
    verify_catalog(root)
    env = dict(os.environ, QT_QPA_PLATFORM="offscreen")
    env["PATH"] = str(app.parent) + os.pathsep + env.get("PATH", "")

    with TemporaryDirectory(prefix="hiasm-internet-") as temp:
        work = Path(temp)

        def run(*command, timeout):
            result = subprocess.run(command, env=env, capture_output=True, timeout=timeout)
            if result.returncode:
                raise RuntimeError(f"{command}: exit code {result.returncode}\n" +
                                   (result.stdout + result.stderr).decode("utf-8", "replace"))

        def build(name, scheme):
            source = work / (name + ".sha")
            program = work / (name + (".exe" if os.name == "nt" else ""))
            source.write_text(scheme.text(), encoding="utf-8")
            run(app, "--build", source, program, timeout=120)
            run(program, timeout=35)

        exchange(build, work)
        ftp_exchange(build, work)
        tls_exchange(build, work)


if __name__ == "__main__":
    main()
