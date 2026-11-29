#!/usr/bin/env python3
"""An HTTPS host and an HTTP proxy on 127.0.0.1 for proxy-date-test, each answering with its own
Date: header. The certificate is made with openssl for localhost under OUTDIR.

    proxy-date-servers.py OUTDIR

Prints "PROXY port ORIGIN port CA path" once both listen, then serves until stdin closes or 30 s
pass.
"""
import os
import select
import socket
import ssl
import subprocess
import sys
import threading

PROXY_DATE = "Mon, 01 Jan 2001 00:00:00 GMT"
ORIGIN_DATE = "Tue, 02 Jan 2024 03:04:05 GMT"


def certificate(outdir):
    os.makedirs(outdir, exist_ok=True)
    cert = os.path.join(outdir, "proxy-date-host.pem")
    key = os.path.join(outdir, "proxy-date-host.key")
    subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "2", "-subj", "/CN=localhost",
        "-addext", "subjectAltName=DNS:localhost", "-keyout", key, "-out", cert],
        check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return cert, key


def read_head(conn):
    data = b""
    while b"\r\n\r\n" not in data:
        chunk = conn.recv(4096)
        if not chunk:
            break
        data += chunk
    return data


def origin(listener, context):
    while True:
        conn, _ = listener.accept()
        try:
            tls = context.wrap_socket(conn, server_side=True)
            read_head(tls)
            body = b"ok"
            tls.sendall(b"HTTP/1.1 200 OK\r\nDate: " + ORIGIN_DATE.encode() + b"\r\nContent-Length: 2\r\nConnection: close\r\n\r\n" + body)
            tls.close()
        except (OSError, ssl.SSLError):
            conn.close()


def pipe(a, b):
    sockets = [a, b]
    while True:
        ready, _, _ = select.select(sockets, [], [], 10)
        if not ready:
            return
        for sock in ready:
            data = sock.recv(65536)
            if not data:
                return
            (b if sock is a else a).sendall(data)


def tunnel(conn):
    try:
        head = read_head(conn).decode("latin-1")
        target = head.split(" ")[1]
        host, port = target.rsplit(":", 1)
        upstream = socket.create_connection(("127.0.0.1", int(port)))
        conn.sendall(b"HTTP/1.1 200 Connection established\r\nDate: " + PROXY_DATE.encode() + b"\r\n\r\n")
        pipe(conn, upstream)
        upstream.close()
    except (OSError, IndexError, ValueError):
        pass
    conn.close()


def proxy(listener):
    while True:
        conn, _ = listener.accept()
        threading.Thread(target=tunnel, args=(conn,), daemon=True).start()


def main():
    cert, key = certificate(sys.argv[1])
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(cert, key)
    listeners = []
    for _ in range(2):
        listener = socket.socket()
        listener.bind(("127.0.0.1", 0))
        listener.listen(8)
        listeners.append(listener)
    threading.Thread(target=origin, args=(listeners[0], context), daemon=True).start()
    threading.Thread(target=proxy, args=(listeners[1],), daemon=True).start()
    print("PROXY %d ORIGIN %d CA %s" % (listeners[1].getsockname()[1], listeners[0].getsockname()[1], cert), flush=True)
    select.select([sys.stdin], [], [], 30)


if __name__ == "__main__":
    main()
