'use strict';

const { app, BrowserWindow, Tray, Menu, globalShortcut, ipcMain, clipboard, nativeImage, screen } = require('electron');
const path = require('node:path');
const fs = require('node:fs');
const os = require('node:os');
const { spawn, execFileSync } = require('node:child_process');

// Keep every byte this app touches inside one portable data folder.
const isPortable = app.isPackaged;
const dataRoot = process.env.MEMO_DATA_DIR || (isPortable ? path.join(path.dirname(process.execPath), 'data') : path.join(__dirname, 'data'));
try {
  const runtimeDir = path.join(dataRoot, 'runtime');
  fs.mkdirSync(path.join(runtimeDir, 'Crashpad'), { recursive: true });
  app.setPath('userData', runtimeDir);
  app.setPath('sessionData', runtimeDir);
  app.setPath('crashDumps', path.join(runtimeDir, 'Crashpad'));
} catch { /* ignore */ }

app.setName('Memo');
if (process.platform === 'win32') app.setAppUserModelId('Memo');

if (!app.requestSingleInstanceLock()) {
  app.quit();
} else {
  start();
}

function start() {
  const agentDir = path.join(dataRoot, 'agent');
  const sessionsDir = path.join(dataRoot, 'sessions');
  const workspaceDir = path.join(dataRoot, 'workspace');
  const configPath = path.join(dataRoot, 'config.json');

  for (const dir of [dataRoot, agentDir, sessionsDir, workspaceDir]) {
    fs.mkdirSync(dir, { recursive: true });
  }

  // Isolated pi configuration. Nothing here touches ~/.pi/agent.
  const settingsPath = path.join(agentDir, 'settings.json');
  if (!fs.existsSync(settingsPath)) {
    fs.writeFileSync(settingsPath, JSON.stringify({
      defaultProvider: 'deepseek',
      defaultModel: 'deepseek-flash',
      theme: 'dark',
      compaction: { enabled: false }
    }, null, 2));
  }

  let config = loadConfig();
  let win = null;
  let tray = null;
  let quitting = false;
  let pi = null;
  let piBuf = '';
  let stderrTail = '';
  let reqSeq = 0;
  let lastAssistantText = '';
  let lastAssistantOk = false;
  let copySeq = 0;
  let saveTimer = null;
  let hideTimer = null;
  let ignoreBlurUntil = 0;

  const iconPath = path.join(__dirname, 'app', 'assets', 'icon.ico');

  function loadConfig() {
    const defaults = {
      hotkey: 'Control+Shift+Space',
      hideOnBlur: true,
      autoCopy: true,
      showOnStart: false,
      contentProtection: true,
      window: null
    };
    try {
      return Object.assign(defaults, JSON.parse(fs.readFileSync(configPath, 'utf8')));
    } catch {
      return defaults;
    }
  }

  function saveConfig() {
    try {
      fs.writeFileSync(configPath, JSON.stringify(config, null, 2));
    } catch { /* ignore */ }
  }

  function userEnv(name) {
    if (process.env[name]) return process.env[name];
    if (process.platform !== 'win32') return '';
    try {
      const out = execFileSync('reg', ['query', 'HKCU\\Environment', '/v', name], { encoding: 'utf8', windowsHide: true });
      const m = out.match(new RegExp(name + '\\s+REG_(?:SZ|EXPAND_SZ)\\s+([^\\r\\n]+)'));
      return m ? m[1].trim() : '';
    } catch {
      return '';
    }
  }

  function resolveNode() {
    if (process.env.MEMO_NODE && fs.existsSync(process.env.MEMO_NODE)) return process.env.MEMO_NODE;
    const dirs = String(process.env.PATH || '').split(path.delimiter).filter(Boolean);
    if (process.platform === 'win32') {
      dirs.push('C:\\Program Files\\nodejs', path.join(os.homedir(), 'AppData', 'Local', 'Programs', 'nodejs'));
      for (const dir of dirs) {
        const p = path.join(dir, 'node.exe');
        if (fs.existsSync(p)) return p;
      }
      return 'node';
    }
    for (const dir of dirs) {
      const p = path.join(dir, 'node');
      if (fs.existsSync(p)) return p;
    }
    return 'node';
  }

  function resolvePiCli() {
    const home = process.env.PI_HOME || path.join(os.homedir(), '.pi', 'agent');
    try {
      const version = fs.readFileSync(path.join(home, 'install', 'current-version'), 'utf8').trim();
      const cli = path.join(home, 'install', 'releases', version, 'node_modules', '@earendil-works', 'pi-coding-agent', 'dist', 'bundle', 'cli.js');
      if (fs.existsSync(cli)) return cli;
    } catch { /* ignore */ }
    return null;
  }

  function extractText(message) {
    if (!message) return '';
    const c = message.content;
    if (typeof c === 'string') return c;
    if (Array.isArray(c)) {
      return c
        .filter((b) => b && b.type === 'text' && typeof b.text === 'string')
        .map((b) => b.text)
        .join('\n')
        .trim();
    }
    return '';
  }

  function send(channel, payload) {
    if (win && !win.isDestroyed() && win.webContents) {
      try { win.webContents.send(channel, payload); } catch { /* ignore */ }
    }
  }

  function notice(text) {
    send('app:notice', { text: String(text || '') });
  }

  function ensurePi() {
    if (pi && pi.exitCode === null) return;
    const cli = resolvePiCli();
    if (!cli) {
      notice('pi not found. Make sure pi.dev CLI is installed');
      return;
    }
    const env = { ...process.env, PI_CODING_AGENT_DIR: agentDir };
    if (!env.DEEPSEEK_API_KEY) {
      const key = userEnv('DEEPSEEK_API_KEY');
      if (key) env.DEEPSEEK_API_KEY = key;
    }
    piBuf = '';
    stderrTail = '';
    lastAssistantText = '';
    lastAssistantOk = false;
    copySeq++;
    try {
      pi = spawn(resolveNode(), [
        cli, '--mode', 'rpc',
        '--agent-dir', agentDir,
        '--session-dir', sessionsDir,
        '--continue'
      ], {
        cwd: workspaceDir,
        env,
        windowsHide: true,
        stdio: ['pipe', 'pipe', 'pipe']
      });
    } catch (err) {
      pi = null;
      notice('Failed to start pi: ' + err.message);
      return;
    }
    pi.stdout.setEncoding('utf8');
    pi.stderr.setEncoding('utf8');
    pi.stdout.on('data', onStdout);
    pi.stderr.on('data', (chunk) => {
      stderrTail = (stderrTail + chunk).slice(-2000);
    });
    pi.on('error', (err) => {
      notice('pi process error: ' + err.message);
    });
    pi.on('exit', (code, signal) => {
      const proc = pi;
      pi = null;
      piBuf = '';
      if (!quitting && proc) {
        send('pi:exit', { code, signal, detail: stderrTail.slice(-300) });
      }
    });
  }

  function writePi(command) {
    ensurePi();
    if (!pi || !pi.stdin || pi.stdin.destroyed) return false;
    try {
      pi.stdin.write(JSON.stringify(command) + '\n');
      return true;
    } catch {
      return false;
    }
  }

  function onStdout(chunk) {
    piBuf += chunk;
    let idx;
    while ((idx = piBuf.indexOf('\n')) !== -1) {
      let line = piBuf.slice(0, idx);
      piBuf = piBuf.slice(idx + 1);
      if (line.endsWith('\r')) line = line.slice(0, -1);
      if (!line.trim()) continue;
      let ev;
      try { ev = JSON.parse(line); } catch { continue; }
      handlePiEvent(ev);
    }
  }

  function handlePiEvent(ev) {
    if (!ev || typeof ev !== 'object') return;

    if (ev.type === 'message_end' && ev.message && ev.message.role === 'assistant') {
      const text = extractText(ev.message);
      const bad = ev.message.stopReason === 'error' || ev.message.stopReason === 'aborted';
      if (text && !bad) {
        lastAssistantText = text;
        lastAssistantOk = true;
      } else if (bad) {
        lastAssistantOk = false;
      }
    } else if (ev.type === 'agent_start') {
      lastAssistantText = '';
      lastAssistantOk = false;
    } else if (ev.type === 'agent_settled') {
      const text = lastAssistantOk && !ev.aborted ? lastAssistantText : '';
      const seq = ++copySeq;
      (async () => {
        let ok = false;
        if (text.trim() && config.autoCopy) {
          try {
            await clipboard.writeText(text);
            const back = await clipboard.readText();
            ok = typeof back === 'string' && back === text;
          } catch { ok = false; }
        }
        if (seq !== copySeq) return;
        send('app:copied', { ok, text, length: text.length });
        send('pi:event', ev);
      })();
      return;
    }

    if (ev.type === 'response' && ev.success === false) {
      notice('Action failed: ' + (ev.error || ev.command || 'unknown error'));
    }

    send('pi:event', ev);
  }

  function createWindow() {
    const saved = config.window || {};
    win = new BrowserWindow({
      width: saved.width || 360,
      height: 40,
      x: typeof saved.x === 'number' ? saved.x : undefined,
      y: typeof saved.y === 'number' ? saved.y : undefined,
      show: false,
      frame: false,
      transparent: true,
      hasShadow: false,
      backgroundColor: '#00000000',
      resizable: false,
      maximizable: false,
      minimizable: false,
      fullscreenable: false,
      skipTaskbar: true,
      alwaysOnTop: true,
      title: 'Memo',
      icon: iconPath,
      webPreferences: {
        preload: path.join(__dirname, 'preload.js'),
        contextIsolation: true,
        nodeIntegration: false,
        sandbox: false,
        spellcheck: false
      }
    });

    win.setMenuBarVisibility(false);
    win.setSkipTaskbar(true);
    win.setAlwaysOnTop(true, 'screen-saver');
    if (config.contentProtection && process.env.MEMO_NO_PROTECT !== '1') {
      win.setContentProtection(true);
    }
    win.loadFile(path.join(__dirname, 'app', 'index.html'));

    win.once('ready-to-show', () => {
      placeWindow();
      if (config.showOnStart || process.argv.includes('--show')) showWindow();
    });
    win.on('blur', () => {
      if (!config.hideOnBlur) return;
      if (Date.now() < ignoreBlurUntil) {
        if (win && !win.isDestroyed()) win.focus();
        return;
      }
      clearTimeout(hideTimer);
      hideTimer = setTimeout(() => {
        if (win && !win.isDestroyed() && !win.webContents.isDevToolsOpened()) hideWindow();
      }, 80);
    });
    win.on('close', (e) => {
      if (!quitting) {
        e.preventDefault();
        hideWindow();
      }
    });
    win.on('moved', persistBoundsSoon);
    win.on('resized', persistBoundsSoon);
    win.on('show', () => {
      ignoreBlurUntil = Date.now() + 450;
      if (config.contentProtection && process.env.MEMO_NO_PROTECT !== '1') {
        win.setContentProtection(true);
      }
      win.setSkipTaskbar(true);
      send('window:shown');
    });
    win.webContents.on('before-input-event', (e, input) => {
      if (input.type === 'keyDown' && input.key === 'F12') e.preventDefault();
    });
  }

  function placeWindow() {
    if (!win) return;
    const b = win.getBounds();
    const displays = screen.getAllDisplays();
    const visible = displays.some((d) => {
      const a = d.workArea;
      return b.x + 80 > a.x && b.x + b.width - 80 < a.x + a.width && b.y + 10 >= a.y && b.y + 40 < a.y + a.height;
    });
    if (!config.window || !visible) {
      const d = screen.getDisplayNearestPoint(screen.getCursorScreenPoint());
      const a = d.workArea;
      const x = Math.round(a.x + a.width - b.width - 28);
      const y = Math.round(a.y + Math.max(24, (a.height - b.height) / 2 - 40));
      win.setPosition(x, y, false);
    }
  }

  function showWindow() {
    if (!win) return;
    placeWindow();
    if (config.contentProtection && process.env.MEMO_NO_PROTECT !== '1') {
      win.setContentProtection(true);
    }
    win.setSkipTaskbar(true);
    win.setAlwaysOnTop(true, 'screen-saver');
    win.show();
    win.focus();
  }

  function hideWindow() {
    if (!win || win.isDestroyed()) return;
    persistBounds();
    win.hide();
  }

  function toggleWindow() {
    if (!win) return;
    if (win.isVisible() && win.isFocused()) hideWindow();
    else showWindow();
  }

  function persistBounds() {
    if (!win || win.isDestroyed()) return;
    try {
      const b = win.getBounds();
      config.window = { x: b.x, y: b.y, width: b.width };
      saveConfig();
    } catch { /* ignore */ }
  }

  function persistBoundsSoon() {
    clearTimeout(saveTimer);
    saveTimer = setTimeout(persistBounds, 500);
  }

  function autoStartEnabled() {
    try { return app.getLoginItemSettings({ path: process.execPath }).openAtLogin; } catch { return false; }
  }

  function refreshTrayMenu() {
    if (!tray) return;
    const items = [
      { label: 'Show / Hide', click: () => toggleWindow() },
      { label: 'New chat', click: () => { writePi({ id: 'tray' + (++reqSeq), type: 'new_session' }); } }
    ];
    if (isPortable) {
      items.push({ type: 'separator' });
      items.push({
        label: 'Launch at startup',
        type: 'checkbox',
        checked: autoStartEnabled(),
        click: (item) => {
          try {
            app.setLoginItemSettings({ openAtLogin: item.checked, path: process.execPath, args: ['--hidden'] });
          } catch { /* ignore */ }
          refreshTrayMenu();
        }
      });
    }
    items.push({ type: 'separator' });
    items.push({ label: 'Quit', click: () => app.quit() });
    tray.setContextMenu(Menu.buildFromTemplate(items));
  }

  function createTray() {
    try {
      const img = nativeImage.createFromPath(iconPath);
      tray = new Tray(img.isEmpty() ? iconPath : img.resize({ width: 16, height: 16 }));
      tray.setToolTip('Memo');
      refreshTrayMenu();
      tray.on('click', () => toggleWindow());
    } catch { /* ignore */ }
  }

  function registerHotkey() {
    globalShortcut.unregisterAll();
    let ok = false;
    try { ok = globalShortcut.register(config.hotkey, toggleWindow); } catch { /* ignore */ }
    if (!ok) {
      const fallback = 'Control+Shift+Space';
      if (config.hotkey !== fallback) {
        try { ok = globalShortcut.register(fallback, toggleWindow); } catch { /* ignore */ }
      }
      if (ok) notice('Hotkey ' + config.hotkey + ' is unavailable; using ' + fallback);
      else notice('Hotkey registration failed: ' + config.hotkey);
    }
  }

  ipcMain.handle('memo:prompt', (_e, payload) => {
    const text = payload && typeof payload.text === 'string' ? payload.text : '';
    if (!text.trim()) return { ok: false, error: 'empty' };
    const id = 'p' + (++reqSeq);
    const cmd = { id, type: 'prompt', message: text };
    if (payload && payload.queued) cmd.streamingBehavior = 'followUp';
    const ok = writePi(cmd);
    return { ok, id };
  });

  ipcMain.handle('memo:command', (_e, payload) => {
    const allowed = new Set(['get_state', 'get_messages', 'new_session', 'abort', 'get_session_stats']);
    const type = payload && payload.type;
    if (!allowed.has(type)) return { ok: false, error: 'unsupported' };
    const { type: _t, ...rest } = payload;
    const id = 'c' + (++reqSeq);
    const ok = writePi({ id, type, ...rest });
    return { ok, id };
  });

  ipcMain.on('memo:hide', () => hideWindow());
  ipcMain.on('memo:resize', (_e, height) => {
    if (!win || win.isDestroyed()) return;
    const h = Math.max(40, Math.min(400, Math.round(Number(height) || 40)));
    const b = win.getBounds();
    if (b.height === h) return;
    let y = b.y;
    try {
      const wa = screen.getDisplayMatching(b).workArea;
      if (y + h > wa.y + wa.height - 4) y = Math.max(wa.y + 4, wa.y + wa.height - h - 4);
    } catch { /* ignore */ }
    win.setBounds({ x: b.x, y, width: b.width, height: h }, false);
  });
  ipcMain.handle('memo:get-config', () => ({
    autoCopy: !!config.autoCopy,
    hotkey: config.hotkey,
    hideOnBlur: !!config.hideOnBlur
  }));

  app.on('second-instance', () => showWindow());

  app.whenReady().then(() => {
    Menu.setApplicationMenu(Menu.buildFromTemplate([
      {
        label: 'Edit',
        submenu: [
          { role: 'undo' }, { role: 'redo' }, { type: 'separator' },
          { role: 'cut' }, { role: 'copy' }, { role: 'paste' }, { role: 'selectAll' }
        ]
      }
    ]));
    createWindow();
    createTray();
    registerHotkey();
    app.on('activate', () => showWindow());
    app.on('window-all-closed', () => { /* stay resident in tray */ });
    app.on('before-quit', (e) => {
      if (quitting) return;
      e.preventDefault();
      quitting = true;
      persistBounds();
      try { if (pi && pi.stdin) pi.stdin.end(); } catch { /* ignore */ }
      setTimeout(() => {
        try { if (pi) pi.kill(); } catch { /* ignore */ }
        app.quit();
      }, 400);
    });
    app.on('will-quit', () => {
      globalShortcut.unregisterAll();
    });
  });
}
