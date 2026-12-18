const { spawn, execFileSync } = require('node:child_process');
const path = require('node:path');
const fs = require('node:fs');
const root = __dirname;
const cli = 'C:/Users/OCEANCAT/.pi/agent/install/releases/1.10.0/node_modules/@earendil-works/pi-coding-agent/dist/bundle/cli.js';
const agentDir = path.join(root, 'data', 'agent');
const sessions = path.join(root, 'data', 'sessions');
const workspace = path.join(root, 'data', 'workspace');
let env = { ...process.env };
if (!env.DEEPSEEK_API_KEY) {
  try {
    const out = execFileSync('reg', ['query', 'HKCU\\Environment', '/v', 'DEEPSEEK_API_KEY'], { encoding: 'utf8', windowsHide: true });
    const m = out.match(/DEEPSEEK_API_KEY\s+REG_(?:SZ|EXPAND_SZ)\s+([^\r\n]+)/);
    if (m) env.DEEPSEEK_API_KEY = m[1].trim();
  } catch (e) { console.error('reg fail', e.message); }
}
const child = spawn(process.execPath, [cli, '--mode', 'rpc', '--agent-dir', agentDir, '--session-dir', sessions, '--continue'], { cwd: workspace, env, stdio: ['pipe','pipe','pipe'], windowsHide: true });
let buf = '';
let settled = false;
child.stdout.on('data', d => {
  buf += d.toString('utf8');
  let i;
  while ((i = buf.indexOf('\n')) >= 0) {
    const line = buf.slice(0, i).replace(/\r$/, ''); buf = buf.slice(i + 1);
    if (!line.trim()) continue;
    let ev; try { ev = JSON.parse(line); } catch { console.log('BADLINE', line.slice(0,120)); continue; }
    if (ev.type === 'message_update' && ev.assistantMessageEvent && ev.assistantMessageEvent.type === 'text_delta') process.stdout.write(ev.assistantMessageEvent.delta);
    else if (ev.type === 'response' || ev.type === 'agent_settled' || ev.type === 'agent_end' || ev.type === 'tool_execution_start' || ev.type === 'error' || ev.type === 'auto_retry_end') { console.log('\n[' + ev.type + '] ' + JSON.stringify(ev).slice(0, 600)); }
    if (ev.type === 'response' && ev.command === 'get_state' && ev.success) {
      child.stdin.write(JSON.stringify({ id: 'p1', type: 'prompt', message: 'Reply with exactly one word: OK' }) + '\n');
    }
    if (ev.type === 'agent_settled') { settled = true; child.stdin.end(); setTimeout(() => child.kill(), 1500); }
  }
});
child.stderr.on('data', d => process.stderr.write('[stderr] ' + d.toString().slice(0, 800)));
child.on('exit', (code, sig) => { console.log('\n[exit]', code, sig, 'settled=', settled); process.exit(0); });
setTimeout(() => { child.stdin.write(JSON.stringify({ id: 's1', type: 'get_state' }) + '\n'); }, 4000);
setTimeout(() => { console.log('\n[TIMEOUT]'); child.kill(); process.exit(2); }, 60000);
