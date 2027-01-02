import fs from "node:fs";
import http from "node:http";
import https from "node:https";
import { loadConfig } from "./config.mjs";
import { createHttpHandler } from "./http_api.mjs";
import { LobbyManager } from "./lobby.mjs";
import { LoungeManager } from "./lounge.mjs";
import { Store } from "./store.mjs";
import { UdpRelay } from "./udp_relay.mjs";

export function createScanlineServer(overrides = {}) {
  const config = loadConfig(overrides);
  const store = new Store(config.dbPath);

  let lobby = null;
  let lounge = null;
  const relay = new UdpRelay({
    config,
    store,
    onSessionPaired: (session) => {
      if (lobby) lobby.handleSessionPaired(session);
    },
    onSessionClosed: (session, reason) => {
      if (lobby) lobby.handleSessionClosed(session, reason);
    },
  });

  lobby = new LobbyManager({
    config,
    store,
    relay,
    onRoomCreated: (room, hostPlayer) => {
      if (lounge) lounge.handleRoomCreated(room, hostPlayer);
    },
    onRoomClosed: (roomId) => {
      if (lounge) lounge.handleRoomClosed(roomId);
    },
  });
  lounge = new LoungeManager({ config, store, lobby });
  const httpHandler = createHttpHandler({ config, store, lobby, relay, lounge });

  let httpServer = null;
  let cleanupTimer = null;
  let started = false;

  async function start() {
    if (started) return getAddresses();

    await relay.start();

    if (config.tlsCertPath && config.tlsKeyPath) {
      const tlsOpts = {
        cert: fs.readFileSync(config.tlsCertPath),
        key: fs.readFileSync(config.tlsKeyPath),
        minVersion: "TLSv1.2",
      };
      httpServer = https.createServer(tlsOpts, httpHandler);
    } else {
      httpServer = http.createServer(httpHandler);
    }

    httpServer.keepAliveTimeout = 5000;
    httpServer.headersTimeout = 10000;

    await new Promise((resolve, reject) => {
      httpServer.once("error", reject);
      httpServer.listen(config.httpPort, config.httpHost, () => {
        httpServer.removeListener("error", reject);
        resolve();
      });
    });

    cleanupTimer = setInterval(() => {
      const now = Date.now();
      relay.pruneExpired(now);
      lobby.pruneExpired(now);
      lounge.pruneExpired(now);
      store.pruneExpired(now);
      httpHandler.pruneRateLimiters(now);
    }, config.cleanupIntervalMs);
    cleanupTimer.unref();

    started = true;
    return getAddresses();
  }

  function getAddresses() {
    const httpAddr = httpServer ? httpServer.address() : null;
    const scheme = config.tlsCertPath && config.tlsKeyPath ? "https" : "http";
    const httpPort = httpAddr && typeof httpAddr === "object" ? httpAddr.port : config.httpPort;
    return {
      scheme,
      httpHost: config.httpHost,
      httpPort,
      httpUrl: `${scheme}://127.0.0.1:${httpPort}`,
      udpHost: config.udpHost,
      udpPort: relay.getPort(),
    };
  }

  async function close() {
    if (cleanupTimer) {
      clearInterval(cleanupTimer);
      cleanupTimer = null;
    }
    const srv = httpServer;
    httpServer = null;
    started = false;
    if (srv) {
      await new Promise((resolve) => {
        if (typeof srv.closeAllConnections === "function") {
          srv.closeAllConnections();
        }
        srv.close(() => resolve());
      });
    }
    await relay.close();
    store.close();
  }

  return {
    config,
    store,
    lobby,
    lounge,
    relay,
    start,
    close,
    getAddresses,
  };
}
