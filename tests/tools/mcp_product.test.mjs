import assert from 'node:assert/strict';
import { chmod, mkdtemp, mkdir, readFile, rm, writeFile } from 'node:fs/promises';
import { existsSync } from 'node:fs';
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { createInterface } from 'node:readline';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { test } from 'node:test';

const REPO = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const HARNESS = process.env.HN_READ_HARNESS ?? path.join(REPO, 'build-stress/src/app/app_read_bridge_harness');
const CLOSED = '# Closed bridge note\n\nSaved marker: disk-only.\n';
const DRAFT_DISK = '# Draft on disk\n\nOriginal disk body.\n';
const DRAFT_BUFFER = '# Open draft\n\nUnsaved marker: buffer-only.\n';

function lineReader(stream) {
  const lines = createInterface({ input: stream });
  const waiting = [];
  const queued = [];
  lines.on('line', (line) => {
    const next = waiting.shift();
    if (next) next.resolve(line);
    else queued.push(line);
  });
  lines.on('close', () => { while (waiting.length) waiting.shift().reject(new Error('child stdout closed')); });
  return {
    next: () => queued.length ? Promise.resolve(queued.shift()) : new Promise((resolve, reject) => waiting.push({ resolve, reject })),
    close: () => lines.close(),
  };
}

class McpPeer {
  constructor(child) {
    this.child = child;
    this.lines = lineReader(child.stdout);
    this.id = 0;
  }
  async call(method, params = {}) {
    const id = ++this.id;
    this.child.stdin.write(`${JSON.stringify({ jsonrpc: '2.0', id, method, params })}\n`);
    let timer;
    let line;
    try {
      line = await Promise.race([
        this.lines.next(), new Promise((_, reject) => { timer = setTimeout(() => reject(new Error(`timeout waiting for ${method}`)), 7000); }),
      ]);
    } finally { clearTimeout(timer); }
    const message = JSON.parse(line);
    assert.equal(message.id, id, `unexpected MCP response for ${method}`);
    if (message.error) throw new Error(`${method} failed with RPC code ${message.error.code}`);
    return message.result;
  }
  notify(method) { this.child.stdin.write(`${JSON.stringify({ jsonrpc: '2.0', method })}\n`); }
  async close() {
    this.lines.close();
    this.child.kill('SIGTERM');
    await Promise.race([once(this.child, 'exit'), new Promise((resolve) => setTimeout(resolve, 1500))]);
    if (this.child.exitCode === null) this.child.kill('SIGKILL');
  }
}

function toolValue(reply) {
  if (reply.isError) {
    const text = reply.content.find((item) => item.type === 'text')?.text ?? '{}';
    return { error: JSON.parse(text) };
  }
  return JSON.parse(reply.content.find((item) => item.type === 'text').text);
}

async function startPeer(env) {
  const executable = process.env.HN_MCP_EXECUTABLE;
  const child = spawn(executable ?? process.execPath,
    executable ? [] : [path.join(REPO, 'tools/mcp/server.mjs')], {
    cwd: REPO, env, stdio: ['pipe', 'pipe', 'ignore'],
  });
  const peer = new McpPeer(child);
  const initialized = await peer.call('initialize', {
    protocolVersion: '2025-11-25', capabilities: {}, clientInfo: { name: 'hyprnotes-product-test', version: '1' },
  });
  assert.ok(initialized.protocolVersion);
  peer.notify('notifications/initialized');
  return peer;
}

async function harnessCommand(harness, lines, id, command) {
  harness.stdin.write(`${JSON.stringify({ id, command })}\n`);
  const reply = JSON.parse(await Promise.race([
    lines.next(), new Promise((_, reject) => setTimeout(() => reject(new Error(`timeout waiting for harness ${command}`)), 5000)),
  ]));
  assert.equal(reply.id, id);
  assert.equal(reply.ok, true, `harness rejected ${command}`);
  return reply;
}

async function waitForExit(child) {
  if (child.exitCode !== null) return;
  await once(child, 'exit');
}

test('published SDK companion reads saved notes and unsaved drafts through the app descriptor', {
  skip: !existsSync(HARNESS) && 'build app_read_bridge_harness or set HN_READ_HARNESS',
  timeout: 45_000,
}, async (t) => {
  const profile = await mkdtemp(path.join(os.tmpdir(), 'hn-mcp-product-'));
  await chmod(profile, 0o700);
  const notes = path.join(profile, 'notes');
  const runtime = path.join(profile, 'xdg-runtime');
  await mkdir(notes, { mode: 0o700 });
  await mkdir(runtime, { mode: 0o700 });
  await writeFile(path.join(profile, '.hyprnotes-read-probe'), 'private-read-probe-v1\n', { mode: 0o600 });
  await writeFile(path.join(notes, 'closed.md'), CLOSED, { mode: 0o600 });
  await writeFile(path.join(notes, 'draft.md'), DRAFT_DISK, { mode: 0o600 });
  const env = {
    PATH: process.env.PATH ?? '/usr/bin', LANG: process.env.LANG ?? 'C.UTF-8',
    QT_QPA_PLATFORM: 'offscreen', HOME: profile, TMPDIR: profile,
    XDG_RUNTIME_DIR: runtime, XDG_CONFIG_HOME: path.join(profile, 'config'),
    XDG_DATA_HOME: path.join(profile, 'data'), XDG_STATE_HOME: path.join(profile, 'state'),
    XDG_CACHE_HOME: path.join(profile, 'cache'), WAYLAND_DISPLAY: 'wayland-0',
  };
  for (const key of ['HN_READ_DESCRIPTOR', 'HN_READ_ENDPOINT', 'HN_READ_CAPABILITY']) delete env[key];
  const harness = spawn(HARNESS, ['--profile', profile], { env, stdio: ['pipe', 'pipe', 'ignore'] });
  const harnessLines = lineReader(harness.stdout);
  let peer;
  t.after(async () => {
    if (peer) await peer.close();
    if (harness.exitCode === null) {
      harness.stdin.write('{"id":90,"command":"quit"}\n');
      await Promise.race([waitForExit(harness), new Promise((resolve) => setTimeout(resolve, 2000))]);
      if (harness.exitCode === null) harness.kill('SIGKILL');
    }
    harnessLines.close();
    assert.equal(await readFile(path.join(notes, 'closed.md'), 'utf8'), CLOSED);
    assert.equal(await readFile(path.join(notes, 'draft.md'), 'utf8'), DRAFT_DISK);
    await rm(profile, { recursive: true, force: true });
  });

  const ready = JSON.parse(await Promise.race([
    harnessLines.next(), new Promise((_, reject) => setTimeout(() => reject(new Error('app harness did not become ready')), 8000)),
  ]));
  assert.equal(ready.event, 'ready');
  assert.ok(ready.endpoint && /^[0-9a-f]{64}$/.test(ready.capability));
  peer = await startPeer(env);
  const listed = await peer.call('tools/list');
  assert.deepEqual(new Set(listed.tools.map((tool) => tool.name)), new Set(['get_status', 'read_note', 'search_notes']));
  for (const tool of listed.tools) assert.equal(tool.annotations.readOnlyHint, true);

  const status = toolValue(await peer.call('tools/call', { name: 'get_status', arguments: {} }));
  assert.equal(status.realAppConnected, true);
  const closed = toolValue(await peer.call('tools/call', { name: 'read_note', arguments: { path: 'closed.md' } }));
  assert.equal(closed.markdown, CLOSED);
  assert.equal(closed.source, 'disk');
  const draft = toolValue(await peer.call('tools/call', { name: 'read_note', arguments: { path: 'draft.md' } }));
  assert.equal(draft.markdown, DRAFT_BUFFER);
  assert.equal(draft.source, 'open_session');

  const search = toolValue(await peer.call('tools/call', { name: 'search_notes', arguments: { text: 'buffer-only', limit: 10 } }));
  assert.match(JSON.stringify(search).toLowerCase(), /buffer-only/);

  await harnessCommand(harness, harnessLines, 1, 'revoke_ui');
  const revokedStatus = toolValue(await peer.call('tools/call', { name: 'get_status', arguments: {} }));
  assert.equal(revokedStatus.error?.code, 'app_unavailable', 'a fresh status after the checkbox revoke must fail');
  const revoked = toolValue(await peer.call('tools/call', { name: 'read_note', arguments: { path: 'draft.md' } }));
  assert.ok(revoked.error, 'revoked descriptor must produce an explicit tool error');
  const reenabled = await harnessCommand(harness, harnessLines, 2, 'enable');
  assert.notEqual(reenabled.capability, ready.capability);
  const afterRotate = toolValue(await peer.call('tools/call', { name: 'read_note', arguments: { path: 'draft.md' } }));
  assert.equal(afterRotate.markdown, DRAFT_BUFFER);

  await harnessCommand(harness, harnessLines, 3, 'quit');
  await waitForExit(harness);
  const unavailable = toolValue(await peer.call('tools/call', { name: 'get_status', arguments: {} }));
  assert.equal(unavailable.error.code, 'app_unavailable');
});
