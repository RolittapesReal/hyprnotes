import { McpServer } from '@modelcontextprotocol/server';
import { serveStdio } from '@modelcontextprotocol/server/stdio';
import * as z from 'zod/v4';
import { ReadServiceError, requestReadService } from './wire-client.mjs';

function toolError(error) {
  const code = error instanceof ReadServiceError ? error.code : 'internal_error';
  const message = error instanceof ReadServiceError ? error.message : 'The app request could not be completed.';
  return { isError: true, content: [{ type: 'text', text: JSON.stringify({ code, message }) }] };
}

function result(value) { return { content: [{ type: 'text', text: JSON.stringify(value) }] }; }

serveStdio(() => {
  const server = new McpServer({ name: 'hyprnotes', version: '0.6.0' });
  server.registerTool('get_status', {
    title: 'Get Hyprnotes status',
    description: 'Returns status from the currently running Hyprnotes app.',
    inputSchema: z.object({}).strict(),
    annotations: { readOnlyHint: true, destructiveHint: false, idempotentHint: true, openWorldHint: false },
  }, async () => {
    try { return result({ ...await requestReadService('get_status'), backend: 'app_owned_read_service', realAppConnected: true }); }
    catch (error) { return toolError(error); }
  });
  server.registerTool('read_note', {
    title: 'Read a Hyprnotes note',
    description: 'Reads a Markdown snapshot from the selected library, including the current unsaved editor buffer.',
    inputSchema: z.object({ path: z.string().min(1).max(4096) }).strict(),
    annotations: { readOnlyHint: true, destructiveHint: false, idempotentHint: true, openWorldHint: false },
  }, async ({ path }) => {
    try { return result(await requestReadService('read_note', { path })); }
    catch (error) { return toolError(error); }
  });
  server.registerTool('search_notes', {
    title: 'Search Hyprnotes',
    description: 'Searches the selected library and includes matching current open drafts.',
    inputSchema: z.object({
      text: z.string().max(4096),
      limit: z.number().int().min(1).max(50),
      cursor: z.string().max(4096).optional(),
      folder: z.string().max(4096).optional(),
      tag: z.string().max(256).optional(),
    }).strict(),
    annotations: { readOnlyHint: true, destructiveHint: false, idempotentHint: true, openWorldHint: false },
  }, async (args) => {
    try { return result(await requestReadService('search_notes', args)); }
    catch (error) { return toolError(error); }
  });
  const operationId = z.string().uuid();
  const writeEpoch = z.string().uuid();
  const content = z.string().max(65_536);
  server.registerTool('create_note', {
    title: 'Create a Hyprnotes note',
    description: 'Creates a uniquely named Markdown note in the selected library.',
    inputSchema: z.object({
      title: z.string().max(4096), folder: z.string().max(4096).optional(), content,
      operationId, writeEpoch,
    }).strict(),
    annotations: { readOnlyHint: false, destructiveHint: false, idempotentHint: true, openWorldHint: false },
  }, async (args) => {
    try { return result(await requestReadService('create_note', args)); }
    catch (error) { return toolError(error); }
  });
  const editNote = z.object({
    path: z.string().min(1).max(4096), content,
    writeRevision: z.string().regex(/^[0-9a-f]{64}$/), operationId, writeEpoch,
  }).strict();
  server.registerTool('append_note', {
    title: 'Append to a Hyprnotes note',
    description: 'Appends exact UTF-8 Markdown bytes to a note using its latest write revision.',
    inputSchema: editNote,
    annotations: { readOnlyHint: false, destructiveHint: false, idempotentHint: true, openWorldHint: false },
  }, async (args) => {
    try { return result(await requestReadService('append_note', args)); }
    catch (error) { return toolError(error); }
  });
  server.registerTool('update_note', {
    title: 'Replace a Hyprnotes note',
    description: 'Replaces a note using its latest write revision.',
    inputSchema: editNote,
    annotations: { readOnlyHint: false, destructiveHint: true, idempotentHint: true, openWorldHint: false },
  }, async (args) => {
    try { return result(await requestReadService('update_note', args)); }
    catch (error) { return toolError(error); }
  });
  server.registerTool('get_operation_status', {
    title: 'Get Hyprnotes operation status',
    description: 'Checks the current app and save state of a known write operation without replaying it.',
    inputSchema: z.object({ operationId, writeEpoch }).strict(),
    annotations: { readOnlyHint: true, destructiveHint: false, idempotentHint: true, openWorldHint: false },
  }, async (args) => {
    try { return result(await requestReadService('get_operation_status', args)); }
    catch (error) { return toolError(error); }
  });
  return server;
});
