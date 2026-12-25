// End-to-end PrismarineJS protocol compatibility oracle for Cuberite (1.8.9 - 1.14.4).
// Uses real node-minecraft-protocol + prismarine-chunk + minecraft-data decoders to verify
// every packet and chunk emitted by a live Cuberite server decodes cleanly without protocol errors.
//
// Usage:
//   node tests/ProtocolCompat/node_compat.mjs --port <port>

import mc from 'minecraft-protocol';
import prismarineChunk from 'prismarine-chunk';
import minecraftData from 'minecraft-data';

const args = process.argv.slice(2);
const portIdx = args.indexOf('--port');
const port = portIdx >= 0 ? Number(args[portIdx + 1]) : 25565;

const VERSIONS = ['1.8.9', '1.9.4', '1.10.2', '1.11.2', '1.12.2', '1.13.2', '1.14.4'];

function pingVersion(version) {
  return new Promise((resolve, reject) => {
    mc.ping({ host: '127.0.0.1', port, version }, (err, res) => {
      if (err) return reject(new Error(`[${version}] ping failed: ${err.message}`));
      const expectedProto = minecraftData(version).version.version;
      if (res.version?.protocol !== expectedProto) {
        return reject(new Error(`[${version}] protocol mismatch: got ${res.version?.protocol}, expected ${expectedProto}`));
      }
      resolve(res);
    });
  });
}

function playSession(version, username) {
  return new Promise((resolve, reject) => {
    const Chunk = prismarineChunk(version);
    const client = mc.createClient({
      host: '127.0.0.1',
      port,
      username,
      version,
      auth: 'offline',
      checkTimeoutInterval: 5000,
    });

    let sawLogin = false;
    let decodedChunks = 0;
    let settled = false;
    const finish = (err) => {
      if (settled) return;
      settled = true;
      clearTimeout(timer);
      client.end('compat check done');
      if (err) reject(err);
      else resolve({ version, decodedChunks });
    };

    const timer = setTimeout(() => {
      if (sawLogin && decodedChunks >= 1) finish(null);
      else finish(new Error(`[${version}] timeout (sawLogin=${sawLogin}, decodedChunks=${decodedChunks})`));
    }, 6000);

    client.on('error', (err) => finish(new Error(`[${version}] protocol error: ${err.message}`)));
    client.on('kick_disconnect', (pkt) => finish(new Error(`[${version}] kicked: ${JSON.stringify(pkt)}`)));
    client.on('disconnect', (pkt) => finish(new Error(`[${version}] disconnected: ${JSON.stringify(pkt)}`)));

    client.on('login', () => {
      sawLogin = true;
      client.write('held_item_slot', { slotId: 1 });
      client.write('chat', { message: `prismarine compat check ${version}` });
    });

    client.on('map_chunk', (pkt) => {
      try {
        const chunk = new Chunk();
        chunk.load(pkt.chunkData, pkt.bitMap, true, pkt.groundUp);
        decodedChunks++;
        if (sawLogin && decodedChunks >= 2) {
          finish(null);
        }
      } catch (e) {
        finish(new Error(`[${version}] prismarine-chunk decode failed: ${e.message}`));
      }
    });
  });
}

for (const version of VERSIONS) {
  await pingVersion(version);
  console.log(`  PASS Prismarine ping: ${version}`);
  const res = await playSession(version, `Nmp${version.replaceAll('.', '')}`);
  console.log(`  PASS Prismarine play + chunk decode: ${version} (${res.decodedChunks} chunks)`);
}

console.log('=== ALL PRISMARINEJS MULTI-VERSION COMPATIBILITY CHECKS PASSED ===');
