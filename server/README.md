# Scanline Online — Lobby & UDP Relay Server (Stage 1)

Zero-dependency Node.js (`>=22`, tested on Node 26) lobby and low-latency UDP packet relay for Scanline Online, starting with **NES via FCEUGX**.

## Run Locally

```bash
npm start
```

Default ports:
- HTTP Lobby API: `0.0.0.0:8080`
- UDP Relay: `0.0.0.0:4242`
- SQLite state DB: `./data/scanline-online.db` (profiles, friends, blocks, bans only — zero ROMs)

## Run Automated Tests

```bash
npm test
```

## Key Environment Variables ($5 VPS Deployment)

| Variable | Default | Purpose |
|---|---|---|
| `HTTP_HOST` / `HTTP_PORT` | `0.0.0.0` / `8080` | Lobby HTTP(S) bind |
| `UDP_HOST` / `UDP_PORT` | `0.0.0.0` / `4242` | UDP packet relay bind |
| `RELAY_PUBLIC_HOST` | `127.0.0.1` | Public IPv4 handed to Wii clients in `launch` |
| `DB_PATH` | `./data/scanline-online.db` | SQLite database path |
| `TLS_CERT_PATH` / `TLS_KEY_PATH` | unset | Optional direct TLS 1.2+ certs (or front with Caddy/Nginx) |
| `ADMIN_KEY` | unset | Enables `/v1/admin/*` banlist & stats endpoints |
| `TRUST_PROXY` | `0` | Set `1` when behind a reverse proxy setting `X-Forwarded-For` |

See [`PROTOCOL.md`](./PROTOCOL.md) for the exact HTTP JSON and UDP binary wire specifications.
