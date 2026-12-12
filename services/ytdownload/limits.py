"""Anonymous browser identity, founding visitor slots and rolling quotas."""

import hashlib
import hmac
from http.cookies import CookieError, SimpleCookie
from ipaddress import ip_address, ip_network
import re
import secrets
import sqlite3
from threading import Lock
import time

# (Visitor limit, network limit, global limit) per rolling hour.
QUOTAS = {
    "formats": ((20, 25, 240), (120, 120, 240)),
    "download": ((4, 6, 80), (40, 40, 80)),
}
COOKIE = "kalwer_visitor"


class Access:
    def __init__(self, path, shared_proxies=()):
        self.db = sqlite3.connect(path, check_same_thread=False, isolation_level="IMMEDIATE")
        self.db.executescript("""
            CREATE TABLE IF NOT EXISTS key (id INTEGER PRIMARY KEY CHECK(id=1), value BLOB);
            CREATE TABLE IF NOT EXISTS founders (visitor TEXT PRIMARY KEY, network TEXT NOT NULL UNIQUE);
            CREATE TABLE IF NOT EXISTS usage (scope TEXT, kind TEXT, at INTEGER);
            CREATE INDEX IF NOT EXISTS usage_lookup ON usage(scope, kind, at);
            CREATE INDEX IF NOT EXISTS usage_expiry ON usage(at);
        """)
        with self.db:
            self.db.execute("INSERT OR IGNORE INTO key VALUES (1, ?)", (secrets.token_bytes(32),))
        self.key = self.db.execute("SELECT value FROM key WHERE id=1").fetchone()[0]
        self.lock = Lock()
        self.shared_proxies = {ip_address(address) for address in shared_proxies}

    def digest(self, namespace, value):
        return hmac.new(self.key, (namespace + ":" + value).encode(), hashlib.sha256).hexdigest()

    def browser(self, header):
        cookies = SimpleCookie()
        try:
            cookies.load(header or "")
        except CookieError:
            return None
        if entry := cookies.get(COOKIE):
            if match := re.fullmatch(r"([0-9a-f]{32})\.([0-9a-f]{64})", entry.value):
                visitor, signature = match.groups()
                if hmac.compare_digest(self.digest("cookie", visitor), signature):
                    return visitor
        return None

    def cookie(self, visitor):
        return (f"{COOKIE}={visitor}.{self.digest('cookie', visitor)}; Path=/; Max-Age=31536000; "
                "Secure; HttpOnly; SameSite=Lax")

    def network(self, address, visitor):
        ip = ip_address(address)
        if ip.version == 6 and ip.ipv4_mapped:
            ip = ip.ipv4_mapped
        if ip in self.shared_proxies:
            return self.digest("shared-route", visitor)
        prefix = str(ip) if ip.version == 4 else str(ip_network((ip, 64), strict=False).network_address)
        return self.digest("network", prefix)

    def enroll(self, visitor, network):
        # The atomic limit also prevents simultaneous first visits from exceeding 20.
        with self.lock, self.db:
            self.db.execute("""
                INSERT OR IGNORE INTO founders (visitor, network)
                SELECT ?, ? WHERE (SELECT COUNT(*) FROM founders) < 20
            """, (visitor, network))

    def admit(self, kind, visitor, network, now=None):
        now = int(time.time()) if now is None else now
        with self.lock, self.db:
            self.db.execute("DELETE FROM usage WHERE at <= ?", (now - 3600,))
            founder = bool(self.db.execute("SELECT 1 FROM founders WHERE visitor = ?", (visitor,)).fetchone())
            scopes = (visitor, network, "*")
            wait = 0
            for scope, limit in zip(scopes, QUOTAS[kind][founder]):
                row = self.db.execute("""
                    SELECT at FROM usage WHERE scope=? AND kind=?
                    ORDER BY at DESC LIMIT 1 OFFSET ?
                """, (scope, kind, limit - 1)).fetchone()
                if row:
                    wait = max(wait, row[0] + 3600 - now)
            if not wait:
                self.db.executemany("INSERT INTO usage VALUES (?, ?, ?)",
                                    ((scope, kind, now) for scope in scopes))
            return wait
