"""Exercise real Wii code over isolated TLS with synthetic or owned DOLs."""
from http.server import HTTPServer, BaseHTTPRequestHandler
from pathlib import Path
from tempfile import TemporaryDirectory
from threading import Thread
from hashlib import sha256
import ssl, sys, subprocess
sys.path.insert(0,'scripts')
from engines import rows, PORTS, generate, index
root = Path.cwd()
assert generate()==Path('source/engine_list.inc').read_text()
backup = Path(sys.argv[1]).resolve() if len(sys.argv)>1 else None
if backup:
    assert index(backup)=='1'*31
def payload(p):
    return (backup/p).read_bytes() if backup else bytes.fromhex(PORTS[p])*4096
allowed = {p for p,_,_ in rows}
faults = iter(['corrupt','short','length','404','cancel'])
queries = iter(['invalid','redirect'])
class Handler(BaseHTTPRequestHandler):
    protocol_version='HTTP/1.1'
    def do_GET(self):
        if self.path=='/scanline-v1.idx':
            fault=next(queries,None)
            data=b'1'*31 if fault!='invalid' else b'x'*31
            if fault=='redirect':
                self.send_response(302)
                self.send_header('Location','https://localhost/scanline-v1.idx')
                self.send_header('Content-Length','0')
                self.end_headers()
                return
        else:
            p=self.path[1:]
            assert p in allowed
            data=payload(p)
            fault=next(faults,None)
            if fault=='404':
                self.send_error(404)
                return
        self.send_response(200)
        self.send_header('Content-Length',str(len(data)+(fault=='length')))
        self.end_headers()
        if fault=='corrupt': data=b'X'*len(data)
        if fault=='short': data=data[:512]
        try:
            self.wfile.write(data)
        except (BrokenPipeError,ConnectionResetError,ssl.SSLError):
            assert fault in ('length','cancel')

with TemporaryDirectory() as tmp:
    work=Path(tmp)
    sd=work/'sd:'
    protected=['apps/menu240/engines.txt','apps/retroarch-pcfps/.sl00000.tmp',
               'apps/retroarch-pcfps/retroarch.cfg','menu240/saves/x','roms/game','bios/x']
    for name in protected:
        (sd/name).parent.mkdir(parents=True,exist_ok=True)
        (sd/name).write_bytes(b'bad/host')
    manifest=generate()
    if not backup:
        for p,_,n in rows:
            data=payload(p)
            manifest=manifest.replace(PORTS[p],sha256(data).hexdigest()).replace(str(n)+'}',str(len(data))+'}')
    (work/'engine_list.inc').write_text(manifest)
    (work/'engines.c').write_bytes(Path('source/engines.c').read_bytes())
    def run(*cmd):
        subprocess.run(cmd, cwd=work, check=True, timeout=150)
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
        (work/"test.c").write_bytes(Path("tests/engines.c").read_bytes())
        bear = root/"deps/bearssl-0.6"
        run("cc","-O2","-I"+str(root/"tests/net"),"-I"+str(root/"source"),
            "-I"+str(bear/"inc"),"test.c","engines.c","-Wl,--wrap=statvfs","github.c",bear/"build/libbearssl.a","-o","test")
        thread = Thread(target=server.serve_forever)
        thread.start()
        try:
            run("./test")
            for p in allowed:
                assert (sd/p).read_bytes()==payload(p)
            assert all((sd/p).read_bytes()==b'bad/host' for p in protected)
            assert {str(p.relative_to(sd)) for p in sd.rglob('*') if p.is_file()}==allowed|set(protected)
            print("Exact readback, stale partial, settings, saves, BIOS and game preservation passed")
        finally:
            server.shutdown()
            thread.join()
