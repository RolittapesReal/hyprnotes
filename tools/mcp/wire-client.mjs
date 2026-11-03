import { randomBytes } from 'node:crypto';
import { constants as fsConstants } from 'node:fs';
import { lstat, open, realpath } from 'node:fs/promises';
import { connect } from 'node:net';
import path from 'node:path';
import { TextDecoder } from 'node:util';

export const MAX_REQUEST_BYTES = 64 * 1024;
export const MAX_RESPONSE_BYTES = 8 * 1024 * 1024;
export const CLIENT_DEADLINE_MS = 5000;
const MAX_DESCRIPTOR_BYTES = 8192;
const utf8 = new TextDecoder('utf-8', { fatal: true });

export class ReadServiceError extends Error {
  constructor(code, message) {
    super(message);
    this.name = 'ReadServiceError';
    this.code = code;
  }
}

const unavailable = () => new ReadServiceError('app_unavailable', 'The private app read service is unavailable.');

function descriptorPath() {
  if (process.env.HN_READ_DESCRIPTOR !== undefined) {
    if (!process.env.HN_READ_DESCRIPTOR || !path.isAbsolute(process.env.HN_READ_DESCRIPTOR)) throw unavailable();
    return process.env.HN_READ_DESCRIPTOR;
  }
  const runtime = process.env.XDG_RUNTIME_DIR;
  const display = process.env.WAYLAND_DISPLAY;
  if (!runtime || !display || !path.isAbsolute(runtime) || !/^[A-Za-z0-9_.-]{1,48}$/.test(display)) {
    throw unavailable();
  }
  const uid = typeof process.getuid === 'function' ? process.getuid() : undefined;
  if (uid === undefined) throw unavailable();
  return path.join(runtime, `hyprnotes-read-${display}-${uid}`, 'connection.json');
}

async function readDescriptor() {
  const descriptorFile = descriptorPath();
  try {
    const parentInput = path.dirname(descriptorFile);
    const parentStat = await lstat(parentInput);
    const uid = typeof process.getuid === 'function' ? process.getuid() : parentStat.uid;
    if (!parentStat.isDirectory() || parentStat.isSymbolicLink() || parentStat.uid !== uid || (parentStat.mode & 0o777) !== 0o700) {
      throw unavailable();
    }
    const canonicalParent = await realpath(parentInput);
    if (canonicalParent !== parentInput) throw unavailable();
    const handle = await open(descriptorFile, fsConstants.O_RDONLY | (fsConstants.O_NOFOLLOW ?? 0));
    let contents;
    try {
      const stat = await handle.stat();
      if (!stat.isFile() || stat.uid !== uid || (stat.mode & 0o777) !== 0o600 || stat.size > MAX_DESCRIPTOR_BYTES) throw unavailable();
      contents = await handle.readFile();
      if (contents.length > MAX_DESCRIPTOR_BYTES) throw unavailable();
    } finally {
      await handle.close();
    }
    const descriptor = JSON.parse(utf8.decode(contents));
    if (!descriptor || typeof descriptor !== 'object' || Array.isArray(descriptor) ||
        Object.keys(descriptor).sort().join(',') !== 'capability,endpoint,pid,version' ||
        descriptor.version !== 1 || !Number.isSafeInteger(descriptor.pid) || descriptor.pid <= 0 ||
        typeof descriptor.endpoint !== 'string' || !path.isAbsolute(descriptor.endpoint) ||
        typeof descriptor.capability !== 'string' || !/^[0-9a-f]{64}$/.test(descriptor.capability)) {
      throw unavailable();
    }
    if (path.dirname(descriptor.endpoint) !== canonicalParent || path.basename(descriptor.endpoint) === '.' || path.basename(descriptor.endpoint) === '..') throw unavailable();
    const socket = await lstat(descriptor.endpoint);
    if (!socket.isSocket() || socket.isSymbolicLink() || socket.uid !== uid || (socket.mode & 0o777) !== 0o600) throw unavailable();
    return { endpoint: descriptor.endpoint, capability: descriptor.capability };
  } catch (error) {
    if (error instanceof ReadServiceError) throw error;
    throw unavailable();
  }
}

function parseResponse(buffer, expectedId) {
  if (buffer.length < 4) throw new ReadServiceError('malformed_response', 'The app read service returned an incomplete response.');
  const length = buffer.readUInt32BE(0);
  if (length === 0 || length > MAX_RESPONSE_BYTES || buffer.length !== length + 4) throw new ReadServiceError('malformed_response', 'The app read service returned an invalid response frame.');
  let response;
  try { response = JSON.parse(utf8.decode(buffer.subarray(4))); }
  catch { throw new ReadServiceError('malformed_response', 'The app read service returned invalid UTF-8 JSON.'); }
  if (!response || typeof response !== 'object' || Array.isArray(response) || response.version !== 1 || response.id !== expectedId || typeof response.ok !== 'boolean') {
    throw new ReadServiceError('malformed_response', 'The app read service returned an invalid response envelope.');
  }
  if (response.ok) {
    if (Object.keys(response).length !== 4 || !response.result || typeof response.result !== 'object' || Array.isArray(response.result)) throw new ReadServiceError('malformed_response', 'The app read service returned an invalid success response.');
    return response.result;
  }
  if (Object.keys(response).length !== 4 || !response.error || typeof response.error !== 'object' || typeof response.error.code !== 'string' || typeof response.error.message !== 'string') throw new ReadServiceError('malformed_response', 'The app read service returned an invalid error response.');
  throw new ReadServiceError(response.error.code, response.error.message);
}

export async function requestReadService(operation, args = {}) {
  const { endpoint, capability } = await readDescriptor();
  const id = randomBytes(12).toString('hex');
  const payload = Buffer.from(JSON.stringify({ version: 1, id, capability, operation, arguments: args }), 'utf8');
  if (payload.length > MAX_REQUEST_BYTES) throw new ReadServiceError('oversized_request', 'The request exceeds the configured limit.');
  const frame = Buffer.allocUnsafe(payload.length + 4);
  frame.writeUInt32BE(payload.length);
  payload.copy(frame, 4);
  return new Promise((resolve, reject) => {
    const socket = connect({ path: endpoint });
    let received = Buffer.alloc(0);
    let settled = false;
    const finish = (error, value) => {
      if (settled) return;
      settled = true;
      clearTimeout(timer);
      socket.destroy();
      error ? reject(error) : resolve(value);
    };
    const timer = setTimeout(() => finish(new ReadServiceError('timeout', 'The app read service did not respond in time.')), CLIENT_DEADLINE_MS);
    socket.on('connect', () => socket.write(frame));
    socket.on('data', (chunk) => {
      if (received.length + chunk.length > MAX_RESPONSE_BYTES + 4) return finish(new ReadServiceError('oversized_response', 'The app read service response exceeds the configured limit.'));
      received = Buffer.concat([received, chunk]);
      if (received.length >= 4 && received.readUInt32BE(0) > MAX_RESPONSE_BYTES) finish(new ReadServiceError('oversized_response', 'The app read service response exceeds the configured limit.'));
    });
    socket.on('end', () => { try { finish(null, parseResponse(received, id)); } catch (error) { finish(error); } });
    socket.on('error', () => finish(unavailable()));
  });
}
