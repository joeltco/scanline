"""Exercise real Wii public GitHub HTTPS downloader over isolated loopback TLS."""
from http.server import HTTPServer, BaseHTTPRequestHandler
from pathlib import Path
from tempfile import TemporaryDirectory
from threading import Thread
from hashlib import sha256
import ssl, sys, subprocess

sys.path.insert(0, 'scripts')
from engines import rows, PORTS, generate

root = Path.cwd()
assert generate() == Path('source/engine_list.inc').read_text()

# Build deterministic synthetic payloads (131072 bytes each) keyed by SHA-256.
by_path = {}
by_sha = {}
manifest = generate()
for p, name, orig_size in rows:
    data = bytes.fromhex(PORTS[p]) * 4096
    h = sha256(data).hexdigest()
    by_path[p] = data
    by_sha[h] = data
    manifest = manifest.replace(PORTS[p], h).replace(str(orig_size) + '}', str(len(data)) + '}')

# Fault schedule matching tests/engines.c:
#   1) 404 (immediate NOT PUBLISHED, 1 request)
#   2) short, corrupt, ok (recovers on 3rd attempt!)
#   3) corrupt, corrupt, corrupt (exhausts 3 retries -> BAD FILE OR HASH)
#   4) length, short, 500 (exhausts 3 retries -> TRANSFER FAILED)
#   5) cancel (1 request -> immediate CANCELLED)
#   6+) all ok via GitHub 302 redirect -> release-assets host
faults = iter([
    '404',
    'short', 'corrupt', None,
    'corrupt', 'corrupt', 'corrupt',
    'length', 'short', '500',
    'cancel',
])

class Handler(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    def log_message(self, fmt, *args):
        pass
    def do_GET(self):
        prefix = '/joeltco/scanline/releases/download/v2.3.7/'
        if self.path.startswith(prefix) and self.path.endswith('.dol'):
            asset = self.path[len(prefix):]
            digest = asset[:-4]
            assert digest in by_sha, f'unexpected asset {asset}'
            fault = next(faults, None)
            if fault == '404':
                self.send_error(404)
                return
            if fault == '500':
                self.send_error(500)
                return
            # Simulate GitHub's 302 redirect to release-assets host.
            loc = f'https://localhost/assets/{asset}'
            if fault:
                loc += f'?fault={fault}'
            self.send_response(302)
            self.send_header('Location', loc)
            self.send_header('Content-Length', '0')
            self.end_headers()
            return
        if self.path.startswith('/assets/'):
            rest = self.path[len('/assets/'):]
            fault = None
            if '?fault=' in rest:
                rest, fault = rest.split('?fault=', 1)
            assert rest.endswith('.dol')
            digest = rest[:-4]
            data = by_sha[digest]
            self.send_response(200)
            self.send_header('Content-Length', str(len(data) + (1 if fault == 'length' else 0)))
            self.end_headers()
            if fault == 'corrupt':
                data = b'X' * len(data)
            elif fault == 'short':
                data = data[:512]
            try:
                self.wfile.write(data)
            except (BrokenPipeError, ConnectionResetError, ssl.SSLError):
                assert fault in ('length', 'cancel')
            return
        self.send_error(404)

with TemporaryDirectory() as tmp:
    work = Path(tmp)
    sd = work / 'sd:'
    protected = [
        'apps/retroarch-pcfps/.sl00000.tmp',
        'apps/retroarch-pcfps/retroarch.cfg',
        'apps/retroarch-arcade-tate/retroarch.cfg',
        'menu240/saves/x',
        'roms/game',
        'bios/x',
    ]
    for name in protected:
        (sd / name).parent.mkdir(parents=True, exist_ok=True)
        (sd / name).write_bytes(b'user-protected-data')
    (work / 'engine_list.inc').write_text(manifest)
    (work / 'engines.c').write_bytes(Path('source/engines.c').read_bytes())

    def run(*cmd):
        subprocess.run(cmd, cwd=work, check=True, timeout=150)

    run('openssl', 'req', '-x509', '-newkey', 'ec', '-pkeyopt', 'ec_paramgen_curve:P-256',
        '-nodes', '-keyout', 'key.pem', '-out', 'ISRG_Root_fixture.pem', '-days', '1',
        '-subj', '/CN=localhost', '-addext', 'subjectAltName=DNS:localhost')
    tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    tls.load_cert_chain(work / 'ISRG_Root_fixture.pem', work / 'key.pem')
    with HTTPServer(('127.0.0.1', 0), Handler) as server:
        server.socket = tls.wrap_socket(server.socket, server_side=True)
        gen = Path('scripts/anchors.py').read_text().replace('/etc/ssl/certs', '.')
        (work / 'anchors.py').write_text(gen)
        (work / 'anchors.h').write_bytes(subprocess.check_output(['python3', 'anchors.py'], cwd=work))
        client = Path('source/github.c').read_text().replace('github.com', 'localhost')
        (work / 'github.c').write_text(client.replace('htons(443)', f'htons({server.server_port})'))
        (work / 'test.c').write_bytes(Path('tests/engines.c').read_bytes())
        bear = root / 'deps/bearssl-0.6'
        run('cc', '-O2', '-Wall', '-Werror',
            '-I' + str(root / 'tests/net'), '-I' + str(root / 'source'),
            '-I' + str(bear / 'inc'), 'test.c', 'engines.c', '-Wl,--wrap=statvfs',
            'github.c', str(bear / 'build/libbearssl.a'), '-o', 'test')
        thread = Thread(target=server.serve_forever)
        thread.start()
        try:
            run('./test')
            assert next(faults, 'DONE') == 'DONE'
            for p, expected in by_path.items():
                assert (sd / p).read_bytes() == expected, p
            assert all((sd / p).read_bytes() == b'user-protected-data' for p in protected)
            assert {str(p.relative_to(sd)) for p in sd.rglob('*') if p.is_file()} == set(by_path) | set(protected)
            print('Public GitHub HTTPS redirect, retry, rollback, exact readback and no-overwrite passed')
        finally:
            server.shutdown()
            thread.join()
