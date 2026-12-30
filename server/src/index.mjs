import { createScanlineServer } from "./server.mjs";

const server = createScanlineServer();

async function main() {
  const addr = await server.start();
  console.log(
    `[scanline-online] listening HTTP=${addr.scheme}://${addr.httpHost}:${addr.httpPort} UDP=${addr.udpHost}:${addr.udpPort} (relay_public=${server.config.relayPublicHost})`
  );
}

let shuttingDown = false;
async function shutdown(signal) {
  if (shuttingDown) return;
  shuttingDown = true;
  console.log(`[scanline-online] received ${signal}, shutting down...`);
  try {
    await server.close();
  } finally {
    process.exit(0);
  }
}

process.on("SIGINT", () => shutdown("SIGINT"));
process.on("SIGTERM", () => shutdown("SIGTERM"));

main().catch((err) => {
  console.error("[scanline-online] fatal startup error:", err);
  process.exit(1);
});
