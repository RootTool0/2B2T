#!/usr/bin/env python3
# --==:: N Language. ::==--
# Module: N -> Tests -> E2E -> check_web

"""Run the stdlib web test against temporary loopback servers."""

import base64
import hashlib
import os
import socket
import socketserver
import ssl
import subprocess
import sys
import tempfile
from contextlib import ExitStack
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
from threading import Event, Thread


class HTTP(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def answer(self, status, body):
        self.send_response(status)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        key = self.headers.get("Sec-WebSocket-Key")
        if key is None:
            self.answer(200, b"hello")
            return
        accept = hashlib.sha1((key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode()).digest()
        self.send_response(101)
        self.close_connection = True
        self.send_header("Upgrade", "websocket")
        self.send_header("Connection", "Upgrade")
        self.send_header("Sec-WebSocket-Accept", base64.b64encode(accept).decode())
        self.end_headers()
        self.connection.settimeout(4)
        self.expect_frame(0x81, b"ping")
        # A complete message, a fragmented message and a normal Close (1000).
        self.wfile.write(b"\x81\x01p\x01\x02ab\x80\x01c\x88\x02\x03\xe8")
        self.expect_frame(0x88, b"\x03\xe8")
        self.server.ws_closed.set()

    def expect_frame(self, first_byte, payload):
        if self.rfile.read(2) != bytes([first_byte, 0x80 | len(payload)]):
            raise AssertionError("Expected a masked client frame")
        mask = self.rfile.read(4)
        data = self.rfile.read(len(payload))
        if bytes(value ^ mask[i % 4] for i, value in enumerate(data)) != payload:
            raise AssertionError("Unexpected WebSocket payload")

    def do_POST(self):
        self.answer(201, self.rfile.read(int(self.headers["Content-Length"])))


class FTP(socketserver.BaseRequestHandler):
    def handle(self):
        connection = self.request
        connection.settimeout(4)
        control = connection.makefile("rb")
        tls = self.server.tls
        protected = False
        data = None
        try:
            connection.sendall(b"220 test\r\n")
            while True:
                line = control.readline()
                if not line:
                    break
                fields = line.strip().upper().split()
                if not fields:
                    continue
                command = fields[0]
                if fields == [b"AUTH", b"TLS"] and tls is not None:
                    connection.sendall(b"234 Start TLS\r\n")
                    control.close()
                    connection = tls.wrap_socket(connection, server_side=True)
                    control = connection.makefile("rb")
                elif tls is not None and connection is self.request:
                    connection.sendall(b"534 Use AUTH TLS\r\n")
                elif fields == [b"PBSZ", b"0"]:
                    connection.sendall(b"200 Zero buffer\r\n")
                elif fields == [b"PROT", b"P"]:
                    protected = True
                    connection.sendall(b"200 Protected data\r\n")
                elif command == b"EPSV":
                    data = socket.create_server(("127.0.0.1", 0))
                    data.settimeout(4)
                    connection.sendall(f"229 Entering Extended Passive Mode (|||{data.getsockname()[1]}|)\r\n".encode())
                elif command == b"RETR":
                    if tls is not None and not protected:
                        connection.sendall(b"534 Use PROT P\r\n")
                        continue
                    connection.sendall(b"150 Opening connection\r\n")
                    assert data is not None
                    with data.accept()[0] as channel:
                        if tls is None:
                            channel.sendall(b"ftp!!")
                        else:
                            with tls.wrap_socket(channel, server_side=True) as secured:
                                secured.sendall(b"ftps!")
                                secured.unwrap().close()
                    connection.sendall(b"226 Done\r\n")
                else:
                    responses = {
                        b"USER": b"230 Logged in",
                        b"PWD": b'257 "/"',
                        b"TYPE": b"200 Type set",
                        b"SIZE": b"213 5",
                        b"QUIT": b"221 Bye",
                    }
                    connection.sendall(responses.get(command, b"502 Unsupported") + b"\r\n")
                    if command == b"QUIT":
                        break
        finally:
            control.close()
            connection.close()
            if data is not None:
                data.close()


def tls_context(openssl, path):
    cert = path / "localhost.pem"
    key = path / "localhost.key"
    subprocess.run(
        [
            openssl,
            "req",
            "-x509",
            "-newkey",
            "rsa:2048",
            "-nodes",
            "-days",
            "1",
            "-subj",
            "/CN=127.0.0.1",
            "-addext",
            "subjectAltName=IP:127.0.0.1",
            "-out",
            cert,
            "-keyout",
            key,
        ],
        check=True,
        capture_output=True,
    )
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(cert, key)
    return context, cert


def main():
    nlang, source, openssl = sys.argv[1:]
    with ExitStack() as stack:
        path = Path(stack.enter_context(tempfile.TemporaryDirectory()))
        binary = path / "web.exe"
        subprocess.run([nlang, "--no-color", "-o", binary, source], check=True)
        tls, certificate = tls_context(openssl, path)

        http = stack.enter_context(HTTPServer(("127.0.0.1", 0), HTTP))
        https = stack.enter_context(HTTPServer(("127.0.0.1", 0), HTTP))
        https.socket = tls.wrap_socket(https.socket, server_side=True)
        http.ws_closed = Event()
        https.ws_closed = Event()

        ftp = stack.enter_context(socketserver.TCPServer(("127.0.0.1", 0), FTP))
        ftp.tls = None
        ftps = stack.enter_context(socketserver.TCPServer(("127.0.0.1", 0), FTP))
        ftps.tls = tls
        for server in (http, https, ftp, ftps):
            Thread(target=server.serve_forever, daemon=True).start()
            stack.callback(server.shutdown)

        udp = stack.enter_context(socket.socket(socket.AF_INET, socket.SOCK_DGRAM))
        udp.bind(("127.0.0.1", 0))
        udp.settimeout(6)

        def echo():
            data, remote = udp.recvfrom(32)
            if data == b"ping":
                udp.sendto(b"pong", remote)

        Thread(target=echo, daemon=True).start()

        env = dict(os.environ, NO_PROXY="127.0.0.1", no_proxy="127.0.0.1")
        env.update(
            NLANG_TEST_HTTP_URL=f"http://127.0.0.1:{http.server_port}/test",
            NLANG_TEST_HTTPS_URL=f"https://127.0.0.1:{https.server_port}/test",
            NLANG_TEST_FTP_URL=f"ftp://127.0.0.1:{ftp.server_address[1]}/test",
            NLANG_TEST_FTPS_URL=f"ftp://127.0.0.1:{ftps.server_address[1]}/test",
            NLANG_TEST_CA_FILE=str(certificate),
            NLANG_TEST_WS_URL=f"ws://127.0.0.1:{http.server_port}/test",
            NLANG_TEST_WSS_URL=f"wss://127.0.0.1:{https.server_port}/test",
            NLANG_TEST_UDP_PORT=str(udp.getsockname()[1]),
        )
        subprocess.run([binary], env=env, check=True, timeout=10)
        for server in (http, https):
            if not server.ws_closed.wait(2):
                raise AssertionError("Missing WebSocket Close reply")


if __name__ == "__main__":
    main()
