"""Recording TCP relay for the D1 validation (docs/d/D1-BASELINE.md).

Usage: python3 d1_proxy.py --listen HOST:PORT --to HOST:PORT OUTDIR

Accepts connections on --listen, opens one to --to for each, and relays both directions
unchanged, writing what passed into OUTDIR/connN.c2s and OUTDIR/connN.s2c (N from 1, in
the order of acceptance). tests/d1_verify.py reads them. The relay neither parses nor
changes the bytes, so the client and the server see each other exactly as without it.
It stops on SIGINT or SIGTERM. OUTDIR is created if needed; it should be a scratch
directory (the recordings hold the pages' images and the client's HELLO).
"""
import argparse
import signal
import socket
import sys
import threading
from pathlib import Path


def hostport(s):
    h, _, p = s.rpartition(":")
    return h, int(p)


def pump(src, dst, f):
    try:
        while True:
            b = src.recv(65536)
            if not b:
                break
            f.write(b)
            f.flush()
            dst.sendall(b)
    except OSError:
        pass
    finally:
        try:
            dst.shutdown(socket.SHUT_WR)
        except OSError:
            pass


def serve(conn, n, to, out):
    try:
        up = socket.create_connection(to, timeout=10)
        up.settimeout(None)
    except OSError as e:
        print(f"conn{n}: cannot reach the server: {e}", flush=True)
        conn.close()
        return
    with open(out / f"conn{n}.c2s", "wb") as fc, open(out / f"conn{n}.s2c", "wb") as fs:
        t = threading.Thread(target=pump, args=(conn, up, fc), daemon=True)
        t.start()
        pump(up, conn, fs)
        t.join()
    conn.close()
    up.close()
    print(f"conn{n}: closed", flush=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--listen", required=True)
    ap.add_argument("--to", required=True)
    ap.add_argument("outdir")
    a = ap.parse_args()
    out = Path(a.outdir)
    out.mkdir(parents=True, exist_ok=True)
    ls = socket.socket()
    ls.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    ls.bind(hostport(a.listen))
    ls.listen(4)
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
    print(f"relay {a.listen} -> {a.to}, recordings in {out}", flush=True)
    n = 0
    try:
        while True:
            c, _ = ls.accept()
            n += 1
            threading.Thread(target=serve, args=(c, n, hostport(a.to), out), daemon=True).start()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
