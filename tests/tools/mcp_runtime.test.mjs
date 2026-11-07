import assert from 'node:assert/strict';
import { chmod, mkdir, mkdtemp, rm, writeFile } from 'node:fs/promises';
import net from 'node:net';
import os from 'node:os';
import path from 'node:path';
import { test } from 'node:test';
import { MAX_RESPONSE_BYTES, requestReadService, ReadServiceError } from '../../tools/mcp/wire-client.mjs';

const uid = typeof process.getuid === 'function' ? process.getuid() : 0;

async function fixture(t, derive = false, oversizedResponse = false) {
  const savedEnv = Object.fromEntries(['HN_READ_DESCRIPTOR', 'HN_READ_ENDPOINT', 'HN_READ_CAPABILITY', 'XDG_RUNTIME_DIR', 'WAYLAND_DISPLAY'].map((key) => [key, process.env[key]]));
  const root = await mkdtemp(path.join(os.tmpdir(), 'hn-mcp-runtime-'));
  await chmod(root, 0o700);
  const directory = derive ? path.join(root, `hyprnotes-read-wayland-0-${uid}`) : root;
  if (derive) await mkdir(directory, { mode: 0o700 });
  const endpoint = path.join(directory, 'read.sock');
  const capability = 'a'.repeat(64);
  const descriptor = path.join(directory, 'connection.json');
  const server = net.createServer((socket) => {
    let data = Buffer.alloc(0);
    socket.on('data', (chunk) => {
      data = Buffer.concat([data, chunk]);
      if (data.length < 4 || data.length < data.readUInt32BE(0) + 4) return;
      if (oversizedResponse) {
        const header = Buffer.alloc(4);
        header.writeUInt32BE(MAX_RESPONSE_BYTES + 1);
        // The declared length alone must trigger rejection, before allocating a body.
        socket.end(header);
        return;
      }
      const request = JSON.parse(data.subarray(4).toString('utf8'));
      const body = Buffer.from(JSON.stringify({ version: 1, id: request.id, ok: true,
        result: { status: 'ready', accessMode: 'read_only' } }));
      const frame = Buffer.alloc(body.length + 4);
      frame.writeUInt32BE(body.length);
      body.copy(frame, 4);
      socket.end(frame);
    });
  });
  await new Promise((resolve, reject) => server.listen(endpoint, resolve).once('error', reject));
  await chmod(endpoint, 0o600);
  async function publish(cap = capability) {
    await writeFile(descriptor, JSON.stringify({ version: 1, pid: process.pid, endpoint, capability: cap }));
    await chmod(descriptor, 0o600);
  }
  await publish();
  t.after(async () => {
    await new Promise((resolve) => server.close(resolve));
    await rm(root, { recursive: true, force: true });
    for (const [key, value] of Object.entries(savedEnv)) {
      if (value === undefined) delete process.env[key];
      else process.env[key] = value;
    }
  });
  return { root, endpoint, descriptor, capability, publish };
}

test('discovers the per-Wayland per-UID descriptor and sends framed readonly requests', async (t) => {
  const f = await fixture(t, true);
  process.env.XDG_RUNTIME_DIR = f.root;
  process.env.WAYLAND_DISPLAY = 'wayland-0';
  delete process.env.HN_READ_DESCRIPTOR;
  delete process.env.HN_READ_ENDPOINT;
  delete process.env.HN_READ_CAPABILITY;
  assert.deepEqual(await requestReadService('get_status'), { status: 'ready', accessMode: 'read_only' });
});

test('re-reads the descriptor for each call so a rotated capability is used', async (t) => {
  const f = await fixture(t);
  process.env.HN_READ_DESCRIPTOR = f.descriptor;
  await requestReadService('get_status');
  await f.publish('b'.repeat(64));
  await requestReadService('get_status');
});

for (const display of ['bad/name', 'two words', '', 'x'.repeat(49)]) {
  test(`rejects unsafe Wayland display value ${JSON.stringify(display)}`, async (t) => {
    const f = await fixture(t);
    process.env.XDG_RUNTIME_DIR = f.root;
    process.env.WAYLAND_DISPLAY = display;
    delete process.env.HN_READ_DESCRIPTOR;
    process.env.HN_READ_ENDPOINT = f.endpoint;
    process.env.HN_READ_CAPABILITY = f.capability;
    await assert.rejects(requestReadService('get_status'), (error) => error.code === 'app_unavailable');
  });
}

for (const [label, alter] of [
  ['symlink descriptor', async (f) => { await rm(f.descriptor); await writeFile(path.join(f.root, 'actual'), '{}'); await chmod(path.join(f.root, 'actual'), 0o600); await (await import('node:fs/promises')).symlink('actual', f.descriptor); }],
  ['wrong descriptor owner shape', async (f) => { await writeFile(f.descriptor, JSON.stringify({ version: 1, pid: -1, endpoint: f.endpoint, capability: f.capability })); await chmod(f.descriptor, 0o600); }],
  ['unsafe parent permissions', async (f) => { await chmod(f.root, 0o755); }],
]) {
  test(`rejects ${label} as app_unavailable`, async (t) => {
    const f = await fixture(t);
    await alter(f);
    process.env.HN_READ_DESCRIPTOR = f.descriptor;
    await assert.rejects(requestReadService('get_status'), (error) =>
      error instanceof ReadServiceError && error.code === 'app_unavailable');
  });
}

test('limits service request and response frames to the documented bounds', async (t) => {
  const f = await fixture(t);
  process.env.HN_READ_DESCRIPTOR = f.descriptor;
  await assert.rejects(requestReadService('read_note', { path: 'x'.repeat(70_000) }),
    (error) => error.code === 'oversized_request');
  await assert.rejects(requestReadService('create_note', {
    title: 'x', content: '\ud800'.repeat(11_000), operationId: '0'.repeat(36), writeEpoch: '1'.repeat(36),
  }), (error) => error.code === 'oversized_request', 'JSON surrogate escapes and the full envelope count toward 64 KiB');
});

test('rejects a native response frame larger than 8 MiB', async (t) => {
  const f = await fixture(t, false, true);
  process.env.HN_READ_DESCRIPTOR = f.descriptor;
  await assert.rejects(requestReadService('get_status'), (error) => error.code === 'oversized_response');
});

for (const override of ['', 'relative/connection.json']) {
  test(`rejects explicit invalid descriptor override ${JSON.stringify(override)}`, async (t) => {
    const f = await fixture(t);
    process.env.XDG_RUNTIME_DIR = f.root;
    process.env.WAYLAND_DISPLAY = 'wayland-0';
    process.env.HN_READ_DESCRIPTOR = override;
    await assert.rejects(requestReadService('get_status'), (error) => error.code === 'app_unavailable');
  });
}
