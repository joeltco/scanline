"""Exercise the prior updater with actual signed assets on loopback only."""
from http.server import HTTPServer, BaseHTTPRequestHandler
from pathlib import Path
from tempfile import TemporaryDirectory
from threading import Thread
from zipfile import ZipFile
import ssl
import subprocess

root = Path.cwd()
assets = Path("dist")
prefix = "/fixture/scanline/releases/"
routes = {prefix+"latest/download/scanline.sig": "scanline.sig",
          prefix+"download/v2.5.0/scanline.dol": "scanline.dol"}


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def do_GET(self):
        if self.path in routes:
            self.send_response(302)
            self.send_header("Content-Security-Policy", "x"*8192)
            self.send_header("Location", "https://localhost/assets/"+routes[self.path])
            self.send_header("Content-Length", "0")
            self.end_headers()
        elif self.path in ("/assets/scanline.sig", "/assets/scanline.dol"):
            data = (assets / Path(self.path).name).read_bytes()
            self.send_response(200)
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
        else:
            self.send_error(404)


with TemporaryDirectory() as tmp:
    work = Path(tmp)
    app = work/"sd:/apps/menu240"
    app.mkdir(parents=True)
    (app/"github.txt").write_text("fixture/scanline\n")
    with ZipFile(assets/"Scanline-2.4.7-SD.zip") as old:
        for name in ("factory.sig", "factory.dol"):
            (app/name).write_bytes(old.read("apps/menu240/"+name))
    with ZipFile(assets/"Scanline-2.4.7-source.zip") as old:
        for name in ("update.c", "update.h"):
            (work/name).write_bytes(old.read("scanline/source/"+name))
    def run(*cmd):
        subprocess.run(cmd, cwd=work, check=True, timeout=45)
    run("openssl","req","-x509","-newkey","ec","-pkeyopt","ec_paramgen_curve:P-256",
        "-nodes","-keyout","key.pem","-out","ISRG_Root_fixture.pem","-days","1",
        "-subj","/CN=localhost","-addext","subjectAltName=DNS:localhost")
    tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    tls.load_cert_chain(work/"ISRG_Root_fixture.pem",work/"key.pem")
    with HTTPServer(("127.0.0.1",0),Handler) as server:
        server.socket = tls.wrap_socket(server.socket, server_side=True)
        # Isolate the fixture trust store and network addresses in the temp build.
        gen = Path("scripts/anchors.py").read_text().replace("/etc/ssl/certs",".")
        (work/"anchors.py").write_text(gen)
        (work/"anchors.h").write_bytes(subprocess.check_output(["python3","anchors.py"],cwd=work))
        client = Path("source/github.c").read_text().replace("github.com","localhost")
        (work/"github.c").write_text(client.replace("htons(443)",f"htons({server.server_port})"))
        (work/"test.c").write_bytes(Path("tests/endpoint.c").read_bytes())
        bear = root/"deps/bearssl-0.6"
        # Expose github_fetch_bg declaration for the v2.4.0 update.h header under test.
        uh = (work/"update.h").read_text()
        if "github_fetch_bg" not in uh:
            uh += "\nint github_fetch_bg(const char *, void *, size_t, int, int (*)(unsigned));\n"
            (work/"update.h").write_text(uh)
        run("cc","-O2","-I"+str(work),"-I"+str(root/"tests/net"),"-I"+str(root/"source"),
            "-I"+str(bear/"inc"),"test.c","update.c","github.c",bear/"build/libbearssl.a","-o","test")
        thread = Thread(target=server.serve_forever)
        thread.start()
        try:
            run("./test")
            assert (app/"slot1.dol").read_bytes() == (assets/"scanline.dol").read_bytes()
        finally:
            server.shutdown()
            thread.join()
