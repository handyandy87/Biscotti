#!/usr/bin/env python3
"""Checks that OpenSSL doesn't hide data from select(). A TLS server sends several records in one
send, the way a chat server's login reply can arrive, and 48000 bytes in three full records. A
client that reads once per select() wakeup, as the engine's stream thread did before its drain
loop, still gets all of it, and so does one that reads until it would block. If a library ever held
records back where select() can't see them, the first two checks fail and the drain loop in
CurlStream::tryToReceive is what keeps a login reply from waiting for the next packet.

  python3 tls-record-drain-test.py     exit 1 on a failed check
"""
import os
import select
import socket
import ssl
import subprocess
import sys
import tempfile
import threading

LOGIN = [b"CAP ACK\r\n", b":tmi.twitch.tv 001 justinfan1 :Welcome, GLHF!\r\n", b":tmi.twitch.tv 376 justinfan1 :>\r\n"]
FULL = [b"a" * 16000, b"b" * 16000, b"c" * 16000]
failed = 0


def check(label, ok, detail=""):
    global failed
    print(("PASS " if ok else "FAIL ") + label + ("" if ok or not detail else "  " + detail))
    if not ok:
        failed += 1


def make_cert(folder):
    cert, key = os.path.join(folder, "cert.pem"), os.path.join(folder, "key.pem")
    subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", key, "-out", cert,
                    "-days", "1", "-subj", "/CN=localhost"], check=True, capture_output=True)
    return cert, key


def serve(listener, context, records):
    """Accepts one client, finishes the handshake, then writes the records into one send."""
    sock, _ = listener.accept()
    incoming, outgoing = ssl.MemoryBIO(), ssl.MemoryBIO()
    tls = context.wrap_bio(incoming, outgoing, server_side=True)
    while True:
        try:
            tls.do_handshake()
            break
        except ssl.SSLWantReadError:
            data = outgoing.read()
            if data:
                sock.sendall(data)
            incoming.write(sock.recv(65536))
    data = outgoing.read()
    if data:
        sock.sendall(data)
    while True:  # the client's go-ahead, so its first select() is already waiting
        try:
            tls.read(2)
            break
        except ssl.SSLWantReadError:
            incoming.write(sock.recv(65536))
    for record in records:
        tls.write(record)  # one record each
    sock.sendall(outgoing.read())  # all of them in one segment
    try:
        sock.recv(65536)  # until the client closes
    except OSError:
        pass
    sock.close()


def connect(port, cafile):
    context = ssl.create_default_context(cafile=cafile)
    raw = socket.create_connection(("localhost", port))
    tls = context.wrap_socket(raw, server_hostname="localhost")
    tls.setblocking(False)
    tls.send(b"go")
    return tls


def read_all(tls, drain, seconds):
    """What a stream thread gets in `seconds` of select() wakeups. drain reads until it would block."""
    got = b""
    end = threading.Event()
    timer = threading.Timer(seconds, end.set)
    timer.start()
    while not end.is_set():
        ready, _, _ = select.select([tls], [], [], 0.05)
        if not ready:
            continue
        while True:
            try:
                chunk = tls.recv(16384)
            except (ssl.SSLWantReadError, BlockingIOError):
                break
            if not chunk:
                timer.cancel()
                return got
            got += chunk
            if not drain:
                break
    timer.cancel()
    return got


def trial(cafile, context, records, drain):
    listener = socket.socket()
    listener.bind(("localhost", 0))
    listener.listen(1)
    thread = threading.Thread(target=serve, args=(listener, context, records), daemon=True)
    thread.start()
    tls = connect(listener.getsockname()[1], cafile)
    got = read_all(tls, drain, 1.0)
    tls.close()
    thread.join(2)
    listener.close()
    return got


def main():
    with tempfile.TemporaryDirectory() as folder:
        cert, key = make_cert(folder)
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(cert, key)
        for label, records in (("three login lines", LOGIN), ("48000 bytes in three records", FULL)):
            want = b"".join(records)
            once = trial(cert, context, records, drain=False)
            check(label + " in one segment: one read per wakeup gets all of it", once == want, "%d of %d bytes" % (len(once), len(want)))
            drained = trial(cert, context, records, drain=True)
            check(label + " in one segment: reading until it would block gets all of it", drained == want, "%d of %d bytes" % (len(drained), len(want)))
    print("all passed" if not failed else "%d failed" % failed)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
