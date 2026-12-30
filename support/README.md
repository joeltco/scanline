# Scanline update and crash support

Local signed 2.3.5 candidate based on published 2.3.4. Keep published
assets immutable and retain the matching private crash symbols.

## Release hosting

Keep the existing public P-256 key and publish the 160-byte signed manifest
as scanline.sig on the stable GitHub release. Keep scanline.dol on its
matching vMAJOR.MINOR.PATCH tag. No signing credential belongs on the Wii,
report host or repository. The new client defaults to joeltco/scanline.
A preexisting valid github.txt can override the repository but cannot
change the trusted signing key. No network check runs automatically.

The published SD ZIP lacks github.txt and its 4096-byte header buffer is
too small for GitHub's current redirect response. Adding github.txt alone
cannot reliably bootstrap that version. An owner-approved future signed
SD installation with the fix is needed for affected consoles. Never
overwrite a working card. The new parser bounds header lines at 16 KiB
and still limits redirects to HTTPS on the existing allowlist. Only the
signed size, SHA-256 and version can authorize a newer trial. The loader
consumes the trial before launch. A restart before title confirmation
selects the prior good slot or signed factory copy.

## Crash reports

The default build is preview-only. Only the latest menu240 text log is
read, at most 128 lines of 95 printable characters plus LF. A valid final
CRC32 line is required as a completeness marker. This does not authenticate
the log. Treat all reports as untrusted. Only the software build label,
numeric exception, PC, LR and three return addresses are encoded. Zero
means absent or outside aligned MEM1. The report contains no client
identifier, timestamp, input, files, register dump, stack contents, game
information or free text. Raw logs stay on SD. The host necessarily sees
the source IP during transport. Disable request, IP and body logging at
every layer and exclude this service from analytics and backups.

The user reviews the exact fields and destination and presses Right to
enable once. Left disables again. Only a fresh confirm sends the snapshot.
Cancel, failure, success or restart leaves reporting off. No queue,
automatic retry or redirect exists. A lost acknowledgment can mean a
successful write. Retrying the same body is idempotent.

### Hosting prerequisites for a future approved release

* Use a dedicated, patched single-user Linux host with Python 3.11+,
  SQLite, encrypted local storage and Joel's SSH public key as the only
  operator login. Disable password login. Restrict SSH at the firewall.
  Use a private directory outside any served tree. Do not expose 8787.
* Run the bundled backend under the dedicated unprivileged account with
  umask 077, service memory and CPU limits and supervision. Supply only
  exact build labels with archived matching symbols. For example, from
  the project root, the following command accepts the published build.

      python3 support/intake.py serve ~/.scanline-reports scanline-1798589943886632304

* Put a hardened HTTPS reverse proxy on port 443 in front of loopback
  127.0.0.1 port 8787. Require a public IPv4 DNS name, TLS 1.2, a chain
  trusted by source/anchors.h and a correct console clock. Allow only
  POST /v1/crash with text/plain and at most 128 bytes. Reject query
  strings, ambiguous framing and other routes. Buffer requests, limit
  connections, enforce a five-second request timeout and rate-limit
  by source at the edge using short-lived in-memory counters. Forward
  HTTP/1.1 with a single Content-Length and preserve 204 on success.
  No redirects, CDN challenges or access logs.
* The write route is anonymous. Build names are public, never credentials.
  Assume forged submissions are possible. The backend validates the
  entire body, allows 60 POST attempts per minute globally, deduplicates,
  caps storage at 4096 reports and expires rows after 14 UTC day boundaries
  during service or on the next read/start. There is no HTTP read route.
* Set REPORT_HOST in source/report.h to that reviewed lowercase DNS name
  (maximum 31 characters, no URL or port) before building. Verify with
  synthetic reports on isolated infrastructure first. Never enable this
  by editing SD configuration. To stop collection, close the proxy route.

### Joel-only retrieval and symbolization

Over Joel's key-authenticated SSH session, run the local command below.
The reader enforces owner-only directory and database permissions. It
emits one line per distinct report without server metadata.

    python3 support/intake.py read ~/.scanline-reports

Use the matching private ELF locally. Pass the PC unchanged and subtract
four from nonzero PPC return addresses for the calling instruction.
For example, this synthetic PC resolves to main in the 2.3.4 release.

    powerpc-eabi-addr2line -f -C -e crash-symbols/scanline-1798589943886632304.elf 8000402c

## Verification

After building, run bash tests/run.sh. It includes synthetic SD logs,
modal inputs, temporary loopback TLS, owner retrieval and disposable
signing keys. Run python3 tests/endpoint.py with the local signed
2.3.5 assets and prior 2.3.4 archives in dist for redirect and rollback
coverage. The optional read-only feed check below expects the verified
published 2.3.4 files in baseline/dist and latest still pointing to
that release. Its version check uses the original 2.3.4 updater code.
The 2.3.5 client rejects the older manifest as a downgrade.

    unzip -jo dist/Scanline-2.3.4-source.zip 'scanline/source/update.[ch]' -d baseline
    cc -O2 -Itests/net -Ibaseline -Isource -Ideps/bearssl-0.6/inc tests/feed.c source/github.c baseline/update.c deps/bearssl-0.6/build/libbearssl.a -o baseline/feed
    (cd baseline && timeout 60 ./feed)

These are host-adapter tests. Physical Wii networking, the console clock,
controller timing, CRT overscan and power-loss behavior still need a
separate hardware pass before distribution.
