'use strict';

const { contextBridge, ipcRenderer } = require('electron');

function subscribe(channel, cb) {
  const listener = (_event, payload) => cb(payload);
  ipcRenderer.on(channel, listener);
  return () => ipcRenderer.removeListener(channel, listener);
}

contextBridge.exposeInMainWorld('memo', {
  prompt: (text, queued) => ipcRenderer.invoke('memo:prompt', { text, queued: !!queued }),
  command: (type) => ipcRenderer.invoke('memo:command', { type }),
  hide: () => ipcRenderer.send('memo:hide'),
  resize: (height) => ipcRenderer.send('memo:resize', height),
  getConfig: () => ipcRenderer.invoke('memo:get-config'),
  onEvent: (cb) => subscribe('pi:event', cb),
  onCopied: (cb) => subscribe('app:copied', cb),
  onShown: (cb) => subscribe('window:shown', cb),
  onExit: (cb) => subscribe('pi:exit', cb),
  onNotice: (cb) => subscribe('app:notice', cb)
});
