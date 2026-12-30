"""Loopback write-only backend. Read via the owner's local CLI over SSH."""

import argparse
from http.server import BaseHTTPRequestHandler, HTTPServer
import os
from pathlib import Path
import re
import sqlite3
import time

BUILD = re.compile(rb"scanline-[0-9]{19}")
BODY = re.compile(rb"(scanline-[0-9]{19}) ([1-9]|[12][0-9]|3[01])(?: [0-9a-f]{8}){5}\n")


def valid(data, builds):
    m = BODY.fullmatch(data)
    if not m or m[1] not in builds:
        return False
    addresses = [int(field, 16) for field in data.split()[2:]]
    return any(addresses) and all(
        a == 0 or (0x80004000 <= a < 0x81800000 and a % 4 == 0) for a in addresses
    )


def database(directory):
    directory.mkdir(mode=0o700, exist_ok=True)
    st = directory.lstat()
    if directory.is_symlink() or st.st_uid != os.geteuid() or st.st_mode & 0o077:
        raise PermissionError("Use a private owner-only directory")
    path = directory / "reports.db"
    fd = os.open(path, os.O_CREAT | os.O_RDWR | os.O_NOFOLLOW, 0o600)
    try:
        st = os.fstat(fd)
        if st.st_uid != os.geteuid() or st.st_mode & 0o077 or st.st_nlink != 1:
            raise PermissionError("Unsafe database permissions")
    finally:
        os.close(fd)
    db = sqlite3.connect(path, timeout=1, check_same_thread=False)
    db.execute("CREATE TABLE IF NOT EXISTS reports(body TEXT PRIMARY KEY, day INTEGER)")
    return db


def purge(db):
    db.execute("DELETE FROM reports WHERE day <= ?", (int(time.time() // 86400) - 14,))


class Intake(HTTPServer):
    def __init__(self, db, builds, port=0):
        if not builds or not all(BUILD.fullmatch(b) for b in builds):
            raise ValueError("Specify known symbol builds")
        self.db, self.builds = db, builds
        self.window, self.count = time.monotonic(), 0
        super().__init__(("127.0.0.1", port), Handler)

    def service_actions(self):
        if time.monotonic() - self.window >= 60:
            self.window, self.count = time.monotonic(), 0
            with self.db:
                purge(self.db)


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    timeout = 3

    def log_message(self, *args):
        pass

    def reply(self, code):
        self.close_connection = True
        self.send_response_only(code)
        self.send_header("Connection", "close")
        if code != 204:
            self.send_header("Content-Length", "0")
        self.end_headers()

    def send_error(self, code, *args):
        self.reply(code)

    def handle_expect_100(self):
        self.reply(417)
        return False

    def do_POST(self):
        server = self.server
        if self.path != "/v1/crash":
            return self.reply(404)
        server.count += 1
        if server.count > 60:
            return self.reply(429)
        lengths = self.headers.get_all("Content-Length", [])
        if (
            "Transfer-Encoding" in self.headers
            or "Content-Encoding" in self.headers
            or self.headers.get_all("Content-Type") != ["text/plain"]
            or len(lengths) != 1
            or not re.fullmatch("[1-9][0-9]{0,2}", lengths[0])
        ):
            return self.reply(400)
        size = int(lengths[0])
        if size > 128:
            return self.reply(413)
        body = self.rfile.read(size)
        if len(body) != size or not valid(body, server.builds):
            return self.reply(400)
        db = server.db
        try:
            with db:
                purge(db)
                if db.execute("SELECT count(*) FROM reports").fetchone()[0] >= 4096:
                    return self.reply(503)
                db.execute(
                    "INSERT OR IGNORE INTO reports VALUES (?,?)",
                    (body.decode("ascii"), int(time.time() // 86400)),
                )
        except sqlite3.Error:
            return self.reply(503)
        self.reply(204)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("action", choices=["serve", "read"])
    parser.add_argument("directory", type=Path)
    parser.add_argument("build", nargs="*")
    args = parser.parse_args()
    os.umask(0o077)
    db = database(args.directory)
    try:
        with db:
            purge(db)
        if args.action == "read":
            for row in db.execute("SELECT body FROM reports ORDER BY day DESC"):
                print(row[0], end="")
        else:
            with Intake(db, {s.encode("ascii") for s in args.build}, 8787) as server:
                server.serve_forever()
    finally:
        db.close()
