import { McpServer } from '@modelcontextprotocol/server';
import { serveStdio } from '@modelcontextprotocol/server/stdio';
import * as z from 'zod/v4';
import { ReadServiceError, requestReadService } from './wire-client.mjs';

function toolError(error) {
  const code = error instanceof ReadServiceError ? error.code : 'internal_error';
  const message = error instanceof ReadServiceError ? error.message : 'The app read request could not be completed.';
  return { isError: true, content: [{ type: 'text', text: JSON.stringify({ code, message }) }] };
}

function result(value) { return { content: [{ type: 'text', text: JSON.stringify(value) }] }; }

serveStdio(() => {
  const server = new McpServer({ name: 'hyprnotes', version: '0.4.0' });
  server.registerTool('get_status', {
    title: 'Get Hyprnotes read status',
    description: 'Returns status from the currently running Hyprnotes app read service.',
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
  return server;
});
