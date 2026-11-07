import assert from 'node:assert/strict';
import { chmod, mkdtemp, mkdir, readFile, rm, writeFile } from 'node:fs/promises';
import { existsSync } from 'node:fs';
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { randomUUID } from 'node:crypto';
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

const uuid = () => randomUUID();
async function callTool(peer, name, args) {
  return toolValue(await peer.call('tools/call', { name, arguments: args }));
}
async function assertToolRejected(peer, name, args, message) {
  let rejected = false;
  try { rejected = (await peer.call('tools/call', { name, arguments: args })).isError === true; }
  catch { rejected = true; }
  assert.ok(rejected, message);
}
async function waitForSaved(peer, operationId, writeEpoch) {
  for (let attempt = 0; attempt < 100; attempt++) {
    const status = await callTool(peer, 'get_operation_status', { operationId, writeEpoch });
    if (status.state === 'saved') return status;
    assert.equal(status.state, 'accepted', `operation ended as ${status.state}`);
    await new Promise((resolve) => setTimeout(resolve, 25));
  }
  assert.fail(`operation ${operationId} did not reach saved state`);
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
    assert.ok([DRAFT_DISK, DRAFT_BUFFER, '# Assistant draft\n'].includes(await readFile(path.join(notes, 'draft.md'), 'utf8')),
      'the disposable open note may persist the applied buffer or its undo state through normal autosave');
    await rm(profile, { recursive: true, force: true });
  });

  const ready = JSON.parse(await Promise.race([
    harnessLines.next(), new Promise((_, reject) => setTimeout(() => reject(new Error('app harness did not become ready')), 8000)),
  ]));
  assert.equal(ready.event, 'ready');
  assert.ok(ready.endpoint && /^[0-9a-f]{64}$/.test(ready.capability));
  peer = await startPeer(env);
  const listed = await peer.call('tools/list');
  assert.deepEqual(new Set(listed.tools.map((tool) => tool.name)), new Set([
    'get_status', 'read_note', 'search_notes', 'create_note', 'append_note', 'update_note', 'get_operation_status',
  ]));
  for (const name of ['get_status', 'read_note', 'search_notes', 'get_operation_status'])
    assert.equal(listed.tools.find((tool) => tool.name === name).annotations.readOnlyHint, true);
  for (const name of ['create_note', 'append_note', 'update_note'])
    assert.equal(listed.tools.find((tool) => tool.name === name).annotations.readOnlyHint, false);

  const status = toolValue(await peer.call('tools/call', { name: 'get_status', arguments: {} }));
  assert.equal(status.realAppConnected, true);
  assert.equal(status.accessMode, 'read_only');
  assert.equal(status.writeEpoch, undefined, 'disabled writes must not expose an active epoch');
  const closed = toolValue(await peer.call('tools/call', { name: 'read_note', arguments: { path: 'closed.md' } }));
  assert.equal(closed.markdown, CLOSED);
  assert.equal(closed.source, 'disk');
  const draft = toolValue(await peer.call('tools/call', { name: 'read_note', arguments: { path: 'draft.md' } }));
  assert.equal(draft.markdown, DRAFT_BUFFER);
  assert.equal(draft.source, 'open_session');
  assert.equal(draft.writeRevision, undefined, 'read access alone must not issue write authority');

  const search = toolValue(await peer.call('tools/call', { name: 'search_notes', arguments: { text: 'buffer-only', limit: 10 } }));
  assert.match(JSON.stringify(search).toLowerCase(), /buffer-only/);

  const noGrant = await callTool(peer, 'create_note', {
    title: 'must-not-exist', content: 'blocked', operationId: uuid(), writeEpoch: uuid(),
  });
  assert.equal(noGrant.error?.code, 'editing_disabled');
  assert.equal(existsSync(path.join(notes, 'must-not-exist.md')), false);

  const writeGrant = await harnessCommand(harness, harnessLines, 4, 'enable_writes');
  assert.equal(writeGrant.ok, true);
  const writeStatus = await callTool(peer, 'get_status', {});
  assert.equal(writeStatus.accessMode, 'read_write');
  assert.match(writeStatus.writeEpoch, /^[0-9a-f-]{36}$/);
  const epoch = writeStatus.writeEpoch;
  const createId = uuid();
  const created = await callTool(peer, 'create_note', {
    title: 'MCP created', folder: '', content: 'created bytes\n', operationId: createId, writeEpoch: epoch,
  });
  assert.equal(created.state, 'accepted');
  assert.equal(created.path, undefined, 'the accepted create has no actual path until exclusive creation completes');
  const createdSaved = await waitForSaved(peer, createId, epoch);
  const createdPath = createdSaved.path;
  assert.match(createdPath, /^MCP created(?: \(\d+\))?\.md$/);
  assert.equal(await readFile(path.join(notes, createdPath), 'utf8'), 'created bytes\n');
  const replay = await callTool(peer, 'create_note', {
    title: 'MCP created', folder: '', content: 'created bytes\n', operationId: createId, writeEpoch: epoch,
  });
  assert.equal(replay.path, createdPath, 'same key and payload returns the original result');
  const reused = await callTool(peer, 'create_note', {
    title: 'different', folder: '', content: 'different', operationId: createId, writeEpoch: epoch,
  });
  assert.equal(reused.error?.code, 'operation_id_reused');
  assert.equal(existsSync(path.join(notes, 'different.md')), false);

  const createdRead = await callTool(peer, 'read_note', { path: createdPath });
  assert.match(createdRead.writeRevision, /^[0-9a-f]{64}$/);
  const appended = await callTool(peer, 'append_note', {
    path: createdPath, content: 'tail', writeRevision: createdRead.writeRevision,
    operationId: uuid(), writeEpoch: epoch,
  });
  assert.equal(appended.state, 'accepted');
  await waitForSaved(peer, appended.operationId, epoch);
  assert.equal(await readFile(path.join(notes, createdPath), 'utf8'), 'created bytes\ntail');
  const latest = await callTool(peer, 'read_note', { path: createdPath });
  const updated = await callTool(peer, 'update_note', {
    path: createdPath, content: 'replacement\n', writeRevision: latest.writeRevision,
    operationId: uuid(), writeEpoch: epoch,
  });
  assert.equal(updated.state, 'accepted');
  await waitForSaved(peer, updated.operationId, epoch);
  assert.equal(await readFile(path.join(notes, createdPath), 'utf8'), 'replacement\n');
  const appliedStatus = await callTool(peer, 'get_operation_status', { operationId: updated.operationId, writeEpoch: epoch });
  assert.equal(appliedStatus.state, 'saved');

  const openDraft = await callTool(peer, 'read_note', { path: 'draft.md' });
  const openUpdate = await callTool(peer, 'update_note', {
    path: 'draft.md', content: '# Assistant draft\n', writeRevision: openDraft.writeRevision,
    operationId: uuid(), writeEpoch: epoch,
  });
  assert.equal(openUpdate.state, 'applied', 'an open editor change is not reported as saved');
  const openStatus = await callTool(peer, 'get_operation_status', {
    operationId: openUpdate.operationId, writeEpoch: epoch,
  });
  assert.ok(['applied', 'saved'].includes(openStatus.state));
  assert.equal(openStatus.terminal, openStatus.state === 'saved');
  assert.equal((await harnessCommand(harness, harnessLines, 5, 'undo_draft')).ok, true);
  assert.equal((await callTool(peer, 'read_note', { path: 'draft.md' })).markdown, DRAFT_BUFFER,
    'the assistant replacement remains one ordinary undoable editor action');

  const stale = await callTool(peer, 'append_note', {
    path: createdPath, content: 'must-not-land', writeRevision: latest.writeRevision,
    operationId: uuid(), writeEpoch: epoch,
  });
  assert.equal(stale.error?.code, 'stale_revision');
  assert.equal(await readFile(path.join(notes, createdPath), 'utf8'), 'replacement\n');
  const expired = await callTool(peer, 'get_operation_status', { operationId: uuid(), writeEpoch: uuid() });
  assert.equal(expired.error?.code, 'operation_epoch_expired');

  await assertToolRejected(peer, 'create_note', {
    title: 'bad', content: 'x', operationId: 'not-a-uuid', writeEpoch: epoch,
  }, 'operation ids must be UUIDs');
  const badUtf16 = await callTool(peer, 'create_note', {
    title: '\ud800', content: 'x', operationId: uuid(), writeEpoch: epoch,
  });
  assert.equal(badUtf16.error?.code, 'invalid_utf16');
  const badContent = await callTool(peer, 'create_note', {
    title: 'bad-content', content: '\ud800', operationId: uuid(), writeEpoch: epoch,
  });
  assert.equal(badContent.error?.code, 'invalid_utf16');
  const badFolder = await callTool(peer, 'create_note', {
    title: 'bad-path', folder: '../outside', content: 'x', operationId: uuid(), writeEpoch: epoch,
  });
  assert.equal(badFolder.error?.code, 'invalid_request');
  const badPath = await callTool(peer, 'append_note', {
    path: '../outside.md', content: 'x', writeRevision: '0'.repeat(64), operationId: uuid(), writeEpoch: epoch,
  });
  assert.equal(badPath.error?.code, 'invalid_request');
  await assertToolRejected(peer, 'append_note', {
    path: createdPath, content: 'missing revision', operationId: uuid(), writeEpoch: epoch,
  }, 'required protocol fields must be enforced by the strict SDK schema');
  await assertToolRejected(peer, 'update_note', {
    path: createdPath, content: 'extra field', writeRevision: latest.writeRevision,
    operationId: uuid(), writeEpoch: epoch, unexpected: true,
  }, 'unknown protocol fields must be rejected');
  assert.equal((await (await import('node:fs/promises')).readdir(notes)).length, 3,
    'malformed calls must leave only the two fixtures and the one created note');

  const disconnectedId = uuid();
  const disconnectedCreate = await callTool(peer, 'create_note', {
    title: 'disconnect accepted', content: 'one intent\n', operationId: disconnectedId, writeEpoch: epoch,
  });
  assert.ok(['accepted', 'saved'].includes(disconnectedCreate.state));
  await peer.close();
  peer = await startPeer(env);
  const afterReconnect = await callTool(peer, 'get_operation_status', {
    operationId: disconnectedId, writeEpoch: epoch,
  });
  assert.ok(['accepted', 'saved'].includes(afterReconnect.state));
  const recovered = await waitForSaved(peer, disconnectedId, epoch);
  const sameIntent = await callTool(peer, 'create_note', {
    title: 'disconnect accepted', content: 'one intent\n', operationId: disconnectedId, writeEpoch: epoch,
  });
  assert.equal(sameIntent.path, recovered.path, 'reconnect retry returns the accepted operation without replay');

  await harnessCommand(harness, harnessLines, 6, 'revoke_writes');
  const deniedWriteOnly = await callTool(peer, 'create_note', {
    title: 'write-revoked', content: 'blocked', operationId: uuid(), writeEpoch: epoch,
  });
  assert.equal(deniedWriteOnly.error?.code, 'editing_disabled');
  assert.equal(existsSync(path.join(notes, 'write-revoked.md')), false);
  await harnessCommand(harness, harnessLines, 7, 'enable_writes');

  await harnessCommand(harness, harnessLines, 1, 'revoke_ui');
  const revokedStatus = toolValue(await peer.call('tools/call', { name: 'get_status', arguments: {} }));
  assert.equal(revokedStatus.error?.code, 'app_unavailable', 'a fresh status after the checkbox revoke must fail');
  const revoked = toolValue(await peer.call('tools/call', { name: 'read_note', arguments: { path: 'draft.md' } }));
  assert.ok(revoked.error, 'revoked descriptor must produce an explicit tool error');
  const deniedAfterReadRevoke = await callTool(peer, 'create_note', {
    title: 'revoked-write', content: 'blocked', operationId: uuid(), writeEpoch: epoch,
  });
  assert.equal(deniedAfterReadRevoke.error?.code, 'app_unavailable');
  assert.equal(existsSync(path.join(notes, 'revoked-write.md')), false);
  const reenabled = await harnessCommand(harness, harnessLines, 2, 'enable');
  assert.notEqual(reenabled.capability, ready.capability);
  const afterRotate = toolValue(await peer.call('tools/call', { name: 'read_note', arguments: { path: 'draft.md' } }));
  assert.equal(afterRotate.markdown, DRAFT_BUFFER);

  await harnessCommand(harness, harnessLines, 3, 'quit');
  await waitForExit(harness);
  const unavailable = toolValue(await peer.call('tools/call', { name: 'get_status', arguments: {} }));
  assert.equal(unavailable.error.code, 'app_unavailable');
});
