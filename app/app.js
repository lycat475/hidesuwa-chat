'use strict';

const inputEl = document.getElementById('input');
const indicatorEl = document.getElementById('indicator');
const panelEl = document.getElementById('replyPanel');
const replyTextEl = document.getElementById('replyText');

const BASE_HEIGHT = 40; // 4 + 32 + 4
const DEFAULT_PLACEHOLDER = 'Type...';

let busy = false;
let state = 'idle'; // idle | working | copied | uncopied
let expanded = false;
let lastReplyText = '';
let errorText = '';
let placeholderTimer = null;

function requestHeight() {
  if (!expanded) {
    window.memo.resize(BASE_HEIGHT);
    return;
  }
  panelEl.hidden = false;
  const h = Math.ceil(panelEl.getBoundingClientRect().height);
  window.memo.resize(BASE_HEIGHT + h + 4);
}

function setState(next) {
  state = next;
  if (state === 'working') {
    indicatorEl.textContent = '...';
    indicatorEl.className = '';
    indicatorEl.title = 'Working';
  } else if (state === 'copied') {
    indicatorEl.textContent = '.';
    indicatorEl.className = '';
    indicatorEl.title = 'Copied to clipboard';
  } else if (state === 'uncopied') {
    indicatorEl.textContent = '*';
    indicatorEl.className = 'clickable';
    indicatorEl.title = 'Not copied - click to show reply';
  } else {
    indicatorEl.textContent = '';
    indicatorEl.className = '';
    indicatorEl.title = '';
  }
}

function setExpanded(value) {
  const next = !!value && state === 'uncopied';
  expanded = next;
  if (expanded) {
    replyTextEl.textContent = lastReplyText || errorText || '';
    panelEl.hidden = false;
    panelEl.scrollTop = 0;
  } else {
    panelEl.hidden = true;
  }
  requestHeight();
}

function flashPlaceholder(text) {
  clearTimeout(placeholderTimer);
  inputEl.placeholder = text;
  placeholderTimer = setTimeout(() => { inputEl.placeholder = DEFAULT_PLACEHOLDER; }, 1200);
}

function resetForNewInput() {
  lastReplyText = '';
  errorText = '';
  if (expanded) setExpanded(false);
  else requestHeight();
}

async function send() {
  const text = inputEl.value.trim();
  if (!text) return;
  inputEl.value = '';
  if (/^\/new(?:\s|$)/i.test(text)) {
    newSession();
    return;
  }
  const queued = busy;
  if (!queued) busy = true;
  resetForNewInput();
  // Clear any previous result and show fresh working state.
  lastReplyText = '';
  errorText = '';
  setState('working');
  try {
    const res = await window.memo.prompt(text, queued);
    if (!res || !res.ok) {
      busy = false;
      errorText = 'Send failed';
      setState('uncopied');
      setExpanded(true);
    }
  } catch {
    busy = false;
    errorText = 'Send failed';
    setState('uncopied');
    setExpanded(true);
  }
  inputEl.focus();
}

function newSession() {
  lastReplyText = '';
  errorText = '';
  expanded = false;
  panelEl.hidden = true;
  busy = false;
  setState('idle');
  requestHeight();
  window.memo.command('new_session');
  flashPlaceholder('New chat');
  inputEl.focus();
}

function showError(text) {
  errorText = String(text || '');
  if (!errorText) return;
  setState('uncopied');
  if (expanded) setExpanded(true);
}

inputEl.addEventListener('keydown', (e) => {
  if (e.isComposing) return;
  if (e.key === 'Enter' && !e.shiftKey && !e.ctrlKey && !e.altKey && !e.metaKey) {
    e.preventDefault();
    send();
  }
});

indicatorEl.addEventListener('click', () => {
  if (state !== 'uncopied') return;
  setExpanded(!expanded);
});

document.addEventListener('keydown', (e) => {
  if (e.key === 'Escape') {
    e.preventDefault();
    window.memo.hide();
  } else if ((e.ctrlKey || e.metaKey) && !e.shiftKey && !e.altKey && e.key.toLowerCase() === 'n') {
    e.preventDefault();
    newSession();
  }
});

window.memo.onEvent((ev) => {
  if (!ev || typeof ev !== 'object') return;
  switch (ev.type) {
    case 'agent_start':
      busy = true;
      break;
    case 'message_end': {
      const m = ev.message;
      if (m && m.role === 'assistant' && m.stopReason === 'error') {
        errorText = m.errorMessage || 'Model returned an error';
      }
      break;
    }
    case 'agent_settled':
      busy = false;
      if (state === 'working') setState('idle');
      break;
    case 'extension_error':
      showError('Extension error: ' + (ev.error || ''));
      break;
    default:
      break;
  }
});

window.memo.onCopied((ev) => {
  const ok = !!(ev && ev.ok);
  if (ev && typeof ev.text === 'string') lastReplyText = ev.text;
  if (ok) {
    errorText = '';
    if (expanded) setExpanded(false);
    setState('copied');
    return;
  }
  if (lastReplyText || errorText) {
    setState('uncopied');
    if (expanded) setExpanded(true);
  } else {
    if (expanded) setExpanded(false);
    setState('idle');
  }
});

window.memo.onShown(() => {
  inputEl.focus();
});

window.memo.onExit(() => {
  busy = false;
  if (state === 'working') {
    errorText = 'Disconnected - will reconnect automatically on next send';
    setState('uncopied');
  }
});

window.memo.onNotice((n) => {
  if (n && n.text) showError(n.text);
});

window.memo.getConfig();
window.memo.command('get_state');
