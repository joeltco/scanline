"""Exercise real Wii GitHub + Libretro buildbot HTTPS downloader over isolated loopback TLS."""
from http.server import HTTPServer, BaseHTTPRequestHandler
from pathlib import Path
from tempfile import TemporaryDirectory
from threading import Thread
from hashlib import sha256
import io, ssl, struct, sys, subprocess, zipfile

sys.path.insert(0, 'scripts')
from engines import rows, PORTS, BUILDBOT_CORES, buildbot_core, generate

root = Path.cwd()
assert generate() == Path('source/engine_list.inc').read_text()


def make_valid_dol(seed_bytes, total_size=131072):
    """Build a synthetic Wii DOL with a valid 256-byte big-endian DOL header."""
    assert total_size >= 512
    body_size = total_size - 256
    hdr = bytearray(256)
    # Text section 0: offset=256, addr=0x80004000, size=body_size
    struct.pack_into('>I', hdr, 0x00, 256)
    struct.pack_into('>I', hdr, 0x48, 0x80004000)
    struct.pack_into('>I', hdr, 0x90, body_size)
    # BSS + entry point inside text section 0
    struct.pack_into('>I', hdr, 0xD8, 0x80100000)
    struct.pack_into('>I', hdr, 0xDC, 4096)
    struct.pack_into('>I', hdr, 0xE0, 0x80004000)
    rep = (seed_bytes * ((body_size // len(seed_bytes)) + 1))[:body_size]
    return bytes(hdr) + rep


def make_zip(entries):
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, 'w', zipfile.ZIP_DEFLATED) as z:
        for name, data in entries:
            z.writestr(name, data)
    return buf.getvalue()


# Build deterministic synthetic payloads:
# - GitHub engines: 131072-byte valid DOL keyed by SHA-256
# - Buildbot engines: 131072-byte valid DOL packaged inside <core>.zip
by_path = {}
by_sha = {}
by_core_dol = {}
by_core_zip = {}
assert generate().count(", NULL},") == 31
manifest = generate(zip_fixture=True)
for p, name, orig_size in rows:
    core = buildbot_core(p)
    dol = make_valid_dol(bytes.fromhex(PORTS[p]), 131072)
    h = sha256(dol).hexdigest()
    by_path[p] = dol
    if core:
        by_core_dol[core] = dol
        by_core_zip[core] = make_zip([(core, dol)])
    else:
        by_sha[h] = dol
    manifest = manifest.replace(PORTS[p], h).replace(str(orig_size) + ', ', str(len(dol)) + ', ')

# GitHub fault schedule matching tests/engines.c steps 1-5:
gh_faults = iter([
    '404',
    'short', 'corrupt', None,
    'corrupt', 'corrupt', 'corrupt',
    'length', 'short', '500',
    'cancel',
])

# Buildbot fault schedule matching tests/engines.c step 6 (STELLA2014):
bb_faults = iter([
    '404',
    'badzip', 'badzip', 'badzip',
    'traversal', 'traversal', 'traversal',
    'wrongname', 'wrongname', 'wrongname',
    'baddol', 'baddol', 'baddol',
    'oversize_bss', 'oversize_bss', 'oversize_bss',
])

bb_downloads = 0


class Handler(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, fmt, *args):
        pass

    def do_GET(self):
        global bb_downloads
        gh_prefix = '/joeltco/scanline/releases/download/v2.5.1/'
        bb_prefix = '/nightly/nintendo/wii/latest/'

        if self.path.startswith(gh_prefix) and self.path.endswith('.dol'):
            asset = self.path[len(gh_prefix):]
            digest = asset[:-4]
            assert digest in by_sha, f'unexpected github asset {asset}'
            fault = next(gh_faults, None)
            if fault == '404':
                self.send_error(404)
                return
            if fault == '500':
                self.send_error(500)
                return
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

        if self.path.startswith(bb_prefix) and self.path.endswith('.dol.zip'):
            core = self.path[len(bb_prefix):-4]
            assert core in BUILDBOT_CORES and core in by_core_zip, f'unexpected buildbot core {core}'
            fault = next(bb_faults, None)
            if fault == '404':
                self.send_error(404)
                return
            if fault == 'badzip':
                payload = b'PK\x03\x04not-a-valid-zip-archive' * 4
            elif fault == 'traversal':
                payload = make_zip([('../evil.dol', by_core_dol[core])])
            elif fault == 'wrongname':
                payload = make_zip([('other_libretro_wii.dol', by_core_dol[core])])
            elif fault == 'oversize_bss':
                bad = bytearray(by_core_dol[core])
                # Observed in the Wii Genesis Plus GX nightly. BSS ends beyond MEM1.
                struct.pack_into('>II', bad, 0xD8, 0x80c50b40, 0x013a5b80)
                payload = make_zip([(core, bytes(bad))])
            elif fault == 'baddol':
                bad = bytearray(by_core_dol[core])
                # Zero out DOL entry point -> must be rejected!
                struct.pack_into('>I', bad, 0xE0, 0)
                payload = make_zip([(core, bytes(bad))])
            else:
                payload = by_core_zip[core]
                bb_downloads += 1
            self.send_response(200)
            self.send_header('Content-Length', str(len(payload)))
            self.end_headers()
            self.wfile.write(payload)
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
    # Map just the EDuke32 legacy pair onto two synthetic fixture payloads.
    implementation = Path('source/engines.c').read_text()
    path = rows[1][0]
    assert rows[1][1] == 'EDUKE32'
    implementation = implementation.replace(PORTS[path], sha256(by_path[path]).hexdigest())
    implementation = implementation.replace(
        '55aca4c8648f0fc8d8c8542fdee36f1ef2e8d3faf346e5fe2c9b4134917258ae',
        sha256(b'old-engine').hexdigest())
    (work / 'engines.c').write_text(implementation)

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
        client = (Path('source/github.c').read_text()
                  .replace('github.com', 'localhost')
                  .replace('buildbot.libretro.com', 'localhost'))
        (work / 'github.c').write_text(client.replace('htons(443)', f'htons({server.server_port})'))
        (work / 'test.c').write_bytes(Path('tests/engines.c').read_bytes())
        bear = root / 'deps/bearssl-0.6'
        run('cc', '-O2', '-Wall', '-Werror',
            '-I' + str(root / 'tests/net'), '-I' + str(root / 'source'),
            '-I' + str(bear / 'inc'), 'test.c', 'engines.c', '-Wl,--wrap=statvfs',
            'github.c', str(bear / 'build/libbearssl.a'), '-lz', '-o', 'test')
        thread = Thread(target=server.serve_forever)
        thread.start()
        try:
            run('./test')
            assert next(gh_faults, 'DONE') == 'DONE'
            assert next(bb_faults, 'DONE') == 'DONE'
            # Every buildbot destination downloaded once during loop (step 7 installs without
            # UI sibling propagation, then step 8 removes 6 siblings and copies all 6 offline
            # with zero extra HTTP requests -> total == 3 buildbot downloads: STELLA2014, MSX, MSX2).
            assert bb_downloads == 3, f'expected 3 buildbot fetches (0 during offline peer copy), got {bb_downloads}'
            for p, expected in by_path.items():
                assert (sd / p).read_bytes() == expected, p
            assert all((sd / p).read_bytes() == b'user-protected-data' for p in protected)
            assert {str(p.relative_to(sd)) for p in sd.rglob('*') if p.is_file()} == set(by_path) | set(protected)
            print('GitHub + Libretro buildbot HTTPS, ZIP extraction, traversal/DOL checks, sibling copy and no-overwrite passed')
        finally:
            server.shutdown()
            thread.join()

    # Verify production source/anchors.h against live buildbot.libretro.com TLS 1.2 cert chain!
    probe = r'''
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <netdb.h>
#include <sys/socket.h>
#include <bearssl.h>
#include "anchors.h"
static int sock_fd;
static int rcb(void *ctx, unsigned char *b, size_t n) {
    (void)ctx;
    ssize_t r = read(sock_fd, b, n);
    return r > 0 ? (int)r : -1;
}
static int wcb(void *ctx, const unsigned char *b, size_t n) {
    (void)ctx;
    ssize_t r = write(sock_fd, b, n);
    return r > 0 ? (int)r : -1;
}
int main(void) {
    struct addrinfo hints = {0}, *res = NULL;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo("buildbot.libretro.com", "443", &hints, &res)) return 2;
    sock_fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (connect(sock_fd, res->ai_addr, res->ai_addrlen)) { freeaddrinfo(res); return 2; }
    freeaddrinfo(res);
    static br_ssl_client_context sc;
    static br_x509_minimal_context xc;
    static unsigned char iobuf[BR_SSL_BUFSIZE_BIDI];
    br_ssl_client_init_full(&sc, &xc, roots, sizeof roots / sizeof *roots);
    time_t t = time(NULL);
    br_x509_minimal_set_time(&xc, 719528 + t / 86400, t % 86400);
    br_ssl_engine_set_versions(&sc.eng, BR_TLS12, BR_TLS12);
    br_ssl_engine_set_buffer(&sc.eng, iobuf, sizeof iobuf, 1);
    if (!br_ssl_client_reset(&sc, "buildbot.libretro.com", 0)) return 1;
    br_sslio_context io;
    br_sslio_init(&io, &sc.eng, rcb, NULL, wcb, NULL);
    const char *req = "HEAD /nightly/nintendo/wii/latest/stella2014_libretro_wii.dol.zip HTTP/1.1\r\n"
                      "Host: buildbot.libretro.com\r\nUser-Agent: Scanline/2.5.1\r\n"
                      "Accept-Encoding: identity\r\nConnection: close\r\n\r\n";
    if (br_sslio_write_all(&io, req, strlen(req)) < 0 || br_sslio_flush(&io) < 0) {
        fprintf(stderr, "BearSSL TLS error: %d\n", br_ssl_engine_last_error(&sc.eng));
        return 1;
    }
    char buf[64];
    int n = br_sslio_read(&io, buf, sizeof buf - 1);
    close(sock_fd);
    if (n <= 0) {
        fprintf(stderr, "BearSSL read error: %d\n", br_ssl_engine_last_error(&sc.eng));
        return 1;
    }
    buf[n] = 0;
    if (strncmp(buf, "HTTP/1.1 200 ", 13)) {
        fprintf(stderr, "Unexpected status: %.32s\n", buf);
        return 1;
    }
    puts("BearSSL anchors.h verified live buildbot.libretro.com TLS 1.2 cert chain");
    return 0;
}
'''
    probe_dir = work / 'probe'
    probe_dir.mkdir()
    (probe_dir / 'tls_probe.c').write_text(probe)
    bear = root / 'deps/bearssl-0.6'
    subprocess.run(['cc', '-O2', '-Wall', '-Werror', '-I' + str(root / 'source'),
                    '-I' + str(bear / 'inc'), str(probe_dir / 'tls_probe.c'),
                    str(bear / 'build/libbearssl.a'), '-o', str(probe_dir / 'tls_probe')],
                   check=True)
    subprocess.run([str(probe_dir / 'tls_probe')], check=True, timeout=30)
