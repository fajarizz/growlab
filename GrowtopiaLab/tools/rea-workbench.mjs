import { spawn } from 'node:child_process';
import { createInterface } from 'node:readline';
import { mkdir, writeFile } from 'node:fs/promises';
import path from 'node:path';

// A persistent stdio MCP client. Tool replies are retained verbatim before display.
const options = Object.fromEntries(process.argv.slice(2).reduce((pairs, value, index, all) => {
  if (value.startsWith('--')) pairs.push([value.slice(2), all[index + 1]]);
  return pairs;
}, []));
for (const required of ['rea', 'ghidra', 'java-home', 'out']) {
  if (!options[required]) throw new Error(`Missing --${required}`);
}
const output = path.resolve(options.out);
await mkdir(output, { recursive: true });
const child = spawn(process.execPath, [path.resolve(options.rea), 'mcp'], {
  windowsHide: true,
  env: { ...process.env, GHIDRA_INSTALL_DIR: path.resolve(options.ghidra),
    JAVA_HOME: path.resolve(options['java-home']), REA_ANALYSIS_PROVIDER: 'ghidra',
    ...(options['disabled-analyzers'] ? {REA_GHIDRA_DISABLED_ANALYZERS: options['disabled-analyzers']} : {}),
    REA_GHIDRA_STARTUP_TIMEOUT_MS: '900000' },
  stdio: ['pipe', 'pipe', 'pipe'],
});
let sequence = 0;
let record = 0;
const pending = new Map();
child.stderr.on('data', data => process.stderr.write(data));
child.on('error', error => { console.error(error.message); process.exitCode = 1; });
const reader = createInterface({ input: child.stdout });
reader.on('line', line => {
  let message;
  try { message = JSON.parse(line); } catch { process.stderr.write(line + '\n'); return; }
  if (message.id !== undefined) {
    const waiter = pending.get(message.id);
    pending.delete(message.id);
    if (waiter) message.error ? waiter.reject(new Error(JSON.stringify(message.error))) : waiter.resolve(message.result);
  } else if (message.method === 'notifications/progress') {
    process.stderr.write(JSON.stringify(message.params) + '\n');
  }
});
child.on('exit', (code, signal) => {
  for (const waiter of pending.values()) waiter.reject(new Error(`REA exited: ${code ?? signal}`));
  pending.clear();
});
function request(method, params) {
  const id = ++sequence;
  return new Promise((resolve, reject) => {
    pending.set(id, { resolve, reject });
    child.stdin.write(JSON.stringify({ jsonrpc: '2.0', id, method, params }) + '\n');
  });
}
await request('initialize', { protocolVersion: '2025-06-18',
  capabilities: {}, clientInfo: { name: 'growtopia-lab-workbench', version: '0.1.0' } });
child.stdin.write(JSON.stringify({ jsonrpc: '2.0', method: 'notifications/initialized' }) + '\n');
console.log('REA MCP ready. Send one JSON line: {"name":"open_binary","arguments":{"path":"C:\\\\path\\\\app.exe"}}');
let serial = Promise.resolve();
const input = createInterface({ input: process.stdin });
input.on('line', line => {
  if (!line.trim()) return;
  try {
    if (JSON.parse(line).cancel === true) {
      const requestId = [...pending.keys()].at(-1);
      if (requestId !== undefined) child.stdin.write(JSON.stringify({jsonrpc: '2.0',
        method: 'notifications/cancelled', params: {requestId, reason: 'Analyst selected a focused target.'}}) + '\n');
      return;
    }
  } catch {}
  serial = serial.then(async () => {
    try {
      const command = JSON.parse(line);
      const result = await request('tools/call', { name: command.name, arguments: command.arguments ?? {} });
      const filename = `${String(++record).padStart(3, '0')}-${command.name.replace(/[^a-z0-9_-]/gi, '_')}.json`;
      await writeFile(path.join(output, filename), JSON.stringify(result, null, 2), {flag: 'wx'});
      let decoded = result;
      const textBlock = result.content?.find(block => block.type === 'text');
      if (textBlock) { try { decoded = JSON.parse(textBlock.text); } catch {} }
      console.log(JSON.stringify({ saved: filename, isError: result.isError ?? false,
        result: decoded }).slice(0, 20000));
      if (command.name === 'close_binary') { child.stdin.end(); input.close(); }
    } catch (error) { console.error(error.message); }
  });
});
input.on('close', () => { serial.finally(() => child.stdin.end()); });
process.on('SIGINT', () => {
  serial = serial.then(async () => {
    try { await request('tools/call', { name: 'close_binary', arguments: {} }); } finally { child.stdin.end(); input.close(); }
  });
});
