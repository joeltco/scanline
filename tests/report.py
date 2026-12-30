"""Only synthetic data, temporary trust roots, no external network."""

from pathlib import Path
from tempfile import TemporaryDirectory
from threading import Thread
import http.client
import ssl
import subprocess
import sys

root = Path.cwd()
sys.path.insert(0, str(root / "support"))
from intake import Intake, database  # noqa: E402

build = b"scanline-1798589943886632304"
expected = build + b" 3 8000402c 80005004 80006004 80007004 80008004\n"
log = (
    b"APP menu240\nBUILD "
    + build
    + b"""
UNIX 12345678
TIMEBASE 1111111111111111
EXCEPTION 3 DSI
SRR0 8000402c
DAR deadbeef
LR 80005004
GPR0 bad0cafe
STACK 80011110 deadcafe
RETURN ffffffff
RETURN 80006004
RETURN 80007004
RETURN 80008004
RETURN 80009004
INPUT 88888888 0123456789abcdef
SECRET sd:/roms/private/ABC123
CRC32 12345678
"""
)

with TemporaryDirectory() as tmp:
    work = Path(tmp)
    path = work / "sd:/crashlogs/menu240-latest.txt"
    path.parent.mkdir(parents=True)
    store = work / "private"
    db = database(store)

    def run(*cmd):
        return subprocess.check_output(cmd, cwd=work, timeout=12)

    run(
        "openssl",
        "req",
        "-x509",
        "-newkey",
        "ec",
        "-pkeyopt",
        "ec_paramgen_curve:P-256",
        "-nodes",
        "-keyout",
        "key.pem",
        "-out",
        "ISRG_Root_fixture.pem",
        "-days",
        "1",
        "-subj",
        "/CN=localhost",
        "-addext",
        "subjectAltName=DNS:localhost",
    )
    tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    tls.load_cert_chain(work / "ISRG_Root_fixture.pem", work / "key.pem")
    client = ssl.create_default_context(cafile=str(work / "ISRG_Root_fixture.pem"))
    gen = Path("scripts/anchors.py").read_text().replace("/etc/ssl/certs", ".")
    (work / "anchors.py").write_text(gen)
    (work / "anchors.h").write_bytes(run("python3", "anchors.py"))
    with Intake(db, {build}) as server:
        port = server.server_port
        # Bind before the offline attempt, without accepting any connections.
        server.server_close()
        bear = root / "deps/bearssl-0.6"
        src = (
            Path("source/github.c").read_text().replace("htons(443)", f"htons({port})")
        )
        (work / "github.c").write_text(src)
        for target, host in [("off", ""), ("test", "localhost"), ("bad", "127.0.0.1")]:
            run(
                "cc",
                "-O2",
                "-Wall",
                "-Werror",
                f'-DREPORT_HOST="{host}"',
                "-I" + str(root / "tests/net"),
                "-I" + str(root / "source"),
                "-I" + str(bear / "inc"),
                root / "tests/report.c",
                root / "source/report.c",
                "github.c",
                bear / "build/libbearssl.a",
                "-o",
                target,
            )
        path.write_bytes(log)
        run("./off", "off")
        run("./test", "offline")
        assert path.read_bytes() == log
    with Intake(db, {build}, port) as server:
        server.socket = tls.wrap_socket(server.socket, server_side=True)
        thread = Thread(target=server.serve_forever)
        thread.start()
        try:
            for broken in [
                log[:-1],
                log.replace(build, b"sd:/secret"),
                log.replace(b"APP menu240", b"APP game"),
                log.replace(b"8000402c", b"8000402c\x00"),
                b"x" * 256,
            ]:
                path.write_bytes(broken)
                run("./test", "invalid")
            path.write_bytes(log)
            run("./test", "disable")
            run("./test", "cancel")
            run("./test", "both")
            run("./bad", "reject")
            assert server.count == 0
            run("./test", "send")
            run("./test", "send")
            assert path.read_bytes() == log and server.count == 2

            def check(data, code, method="POST"):
                c = http.client.HTTPSConnection(
                    "localhost", port, context=client, timeout=3
                )
                try:
                    c.request(method, "/v1/crash", data, {"Content-Type": "text/plain"})
                    response = c.getresponse()
                    assert response.status == code and not response.read()
                finally:
                    c.close()

            check(b"", 501, "GET")
            check(log, 413)
            for bad in [
                expected + b"path",
                expected.replace(build, b"scanline-" + b"0" * 19),
                expected.replace(b"8000402c", b"deadbeef"),
                b"sd:/roms/ABC123",
            ]:
                check(bad, 400)
            server.count = 60
            check(expected, 429)
        finally:
            server.shutdown()
            thread.join()
    db.close()
    assert run("python3", root / "support/intake.py", "read", store) == expected
    assert (store / "reports.db").stat().st_mode & 0o077 == 0
    store.chmod(0o755)
    try:
        database(store)
    except PermissionError:
        pass
    else:
        raise AssertionError("unsafe storage accepted")
    print(
        "Crash preview, consent, disable, TLS rejection, offline retry, redaction, limits and private retrieval passed"
    )
