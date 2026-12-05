#pragma once

namespace esphome {
namespace lua_web {

static const char LUA_WEB_UI_HTML[] = R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESPHome Lua Studio</title>
<style>
:root{--bg:#121417;--panel:#1b1f24;--border:#2d333b;--text:#e6edf3;--accent:#2f81f7;--danger:#da3633}
body{font-family:system-ui,-apple-system,sans-serif;background:var(--bg);color:var(--text);margin:0;padding:1.5rem}
.wrap{max-width:960px;margin:0 auto}
h2{margin:0 0 1rem;font-weight:600}
.bar{display:flex;flex-wrap:wrap;gap:.5rem;align-items:center;background:var(--panel);padding:.75rem;border:1px solid var(--border);border-radius:8px;margin-bottom:.75rem}
select,input,button{background:#0d1117;color:var(--text);border:1px solid var(--border);border-radius:6px;padding:.45rem .75rem;font-size:.9rem}
button{cursor:pointer;font-weight:500}
button.primary{background:var(--accent);border-color:var(--accent);color:#fff}
button.danger{border-color:var(--danger);color:#ff7b72}
textarea{width:100%;height:340px;box-sizing:border-box;background:#0d1117;color:#c9d1d9;border:1px solid var(--border);border-radius:8px;padding:1rem;font-family:ui-monospace,SFMono-Regular,Consolas,monospace;font-size:14px;line-height:1.45;tab-size:2;resize:vertical}
.strip-box{background:var(--panel);border:1px solid var(--border);border-radius:8px;padding:.75rem;margin-bottom:.75rem}
.strip-hdr{display:flex;justify-content:space-between;font-size:.85rem;margin-bottom:.5rem;color:#c9d1d9}
canvas.led-grid{width:100%;display:block;background:#090b0e;border-radius:4px;image-rendering:pixelated}
pre#logs{background:#0d1117;color:#7ee787;border:1px solid var(--border);border-radius:8px;padding:.75rem;height:160px;overflow-y:auto;font-family:ui-monospace,SFMono-Regular,Consolas,monospace;font-size:12.5px;margin:0;white-space:pre-wrap;word-break:break-word}
#logs .log-info{color:#7ee787}
#logs .log-warn{color:#e3b341}
#logs .log-err{color:#f85149}
.status{margin:.6rem 0;font-size:.85rem;color:#8b949e;min-height:1.2em}
.hidden{display:none!important}
</style>
</head>
<body>
<div class="wrap">
  <h2>ESPHome Lua 5.5 Studio</h2>
  <div id="sd-bar" class="bar hidden">
    <select id="file-list" onchange="loadSelected()"></select>
    <button onclick="switchScript()">Activate Selected</button>
    <button class="danger" onclick="deleteScript()">Delete</button>
  </div>
  <div class="bar">
    <input id="filename" type="text" value="main.lua" placeholder="script_name.lua">
    <button class="primary" onclick="uploadScript()">Save &amp; Run</button>
    <span id="mode-badge" style="margin-left:auto;font-size:.8rem;color:#8b949e"></span>
  </div>
  <textarea id="editor" spellcheck="false" placeholder="-- Write Lua 5.5 code here..."></textarea>
  <div id="status" class="status">Ready.</div>

  <div class="bar" style="margin-top:.75rem;justify-content:space-between">
    <span style="font-size:.85rem;font-weight:600">Live LED Grids</span>
    <div style="display:flex;gap:.5rem;align-items:center">
      <label for="vram-hz" style="font-size:.8rem;color:#8b949e">Refresh Rate:</label>
      <select id="vram-hz" onchange="setVramRate()">
        <option value="0">Off</option>
        <option value="1">1 Hz (1s)</option>
        <option value="2">2 Hz (500ms)</option>
        <option value="5" selected>5 Hz (200ms)</option>
        <option value="10">10 Hz (100ms)</option>
        <option value="20">20 Hz (50ms)</option>
      </select>
    </div>
  </div>
  <div id="grids-container"></div>

  <div class="bar" style="margin-top:.75rem;justify-content:space-between">
    <span style="font-size:.85rem;font-weight:600">Live Lua Console</span>
    <button onclick="clearConsole()">Clear Console</button>
  </div>
  <pre id="logs"></pre>
</div>
<script>
let sdEnabled = false;
let lastSeq = -1;
let vramTimer = null;
let vramInFlight = false;
const stripCanvases = {};
const setStatus = (msg) => document.getElementById('status').innerText = msg;

function escapeHtml(str) {
  return String(str)
    .replace(/&/g, '&amp;')
    .replace(/</g, '&lt;')
    .replace(/>/g, '&gt;')
    .replace(/"/g, '&quot;');
}

function getLogLevelClass(line) {
  if (/\[E\]|\berror\b|attempt to /i.test(line)) return 'log-err';
  if (/\[W\]|\bwarn(?:ing)?\b/i.test(line)) return 'log-warn';
  return 'log-info';
}

async function refreshFiles() {
  try {
    const res = await fetch('/lua/files');
    if (!res.ok) throw new Error('HTTP ' + res.status);
    const data = await res.json();
    sdEnabled = !!data.sd_enabled;
    const sdBar = document.getElementById('sd-bar');
    const fnameInput = document.getElementById('filename');
    const badge = document.getElementById('mode-badge');

    if (sdEnabled) {
      sdBar.classList.remove('hidden');
      fnameInput.classList.remove('hidden');
      badge.innerText = 'SD Storage Active';
      const sel = document.getElementById('file-list');
      sel.innerHTML = '';
      (data.files || []).forEach(f => {
        const opt = document.createElement('option');
        opt.value = f;
        opt.textContent = f === data.active ? f + ' (active)' : f;
        if (f === data.active) opt.selected = true;
        sel.appendChild(opt);
      });
      if (data.active) {
        fnameInput.value = data.active;
        await loadFileContent(data.active);
      }
    } else {
      sdBar.classList.add('hidden');
      fnameInput.classList.add('hidden');
      badge.innerText = 'RAM-Only Mode';
    }
  } catch (e) {
    console.error('refreshFiles failed:', e);
    setStatus('Error fetching file list: ' + e);
  }
}

async function loadFileContent(name) {
  const res = await fetch('/lua/read?name=' + encodeURIComponent(name));
  if (res.ok) {
    document.getElementById('editor').value = await res.text();
    setStatus('Loaded ' + name);
  }
}

async function loadSelected() {
  const name = document.getElementById('file-list').value;
  if (!name) return;
  document.getElementById('filename').value = name;
  await loadFileContent(name);
}

async function uploadScript() {
  const code = document.getElementById('editor').value;
  let name = document.getElementById('filename').value.trim() || 'main.lua';
  if (!name.endsWith('.lua')) name += '.lua';
  const url = sdEnabled ? '/lua/upload?name=' + encodeURIComponent(name) : '/lua/upload';
  setStatus('Uploading...');
  const res = await fetch(url, { method: 'POST', body: code });
  setStatus(await res.text());
  if (sdEnabled && res.ok) await refreshFiles();
  pollLogs();
  pollVram();
}

async function switchScript() {
  const name = document.getElementById('file-list').value;
  if (!name) return;
  const res = await fetch('/lua/select?name=' + encodeURIComponent(name), { method: 'POST' });
  setStatus(await res.text());
  if (res.ok) await refreshFiles();
  pollLogs();
  pollVram();
}

async function deleteScript() {
  const name = document.getElementById('file-list').value;
  if (!name || !confirm('Delete ' + name + '?')) return;
  const res = await fetch('/lua/delete?name=' + encodeURIComponent(name), { method: 'DELETE' });
  setStatus(await res.text());
  if (res.ok) await refreshFiles();
}

function getOrCreateStripView(name, count, hasWhite) {
  const modeLabel = hasWhite ? 'RGBW' : 'RGB';
  const key = name + ':' + modeLabel;
  if (stripCanvases[name] && stripCanvases[name].count === count && stripCanvases[name].hasWhite === hasWhite) {
    return stripCanvases[name];
  }
  const container = document.getElementById('grids-container');
  if (stripCanvases[name]) stripCanvases[name].box.remove();

  const box = document.createElement('div');
  box.className = 'strip-box';

  const hdr = document.createElement('div');
  hdr.className = 'strip-hdr';
  const title = document.createElement('span');
  title.innerHTML = '<strong>' + escapeHtml(name) + '</strong> (' + count + ' LEDs · ' + modeLabel + ')';
  const hoverInfo = document.createElement('span');
  hoverInfo.style.color = '#8b949e';
  hoverInfo.innerText = 'Hover pixel to inspect';
  hdr.appendChild(title);
  hdr.appendChild(hoverInfo);

  const cols = count <= 100 ? count : 100;
  const rows = Math.ceil(count / cols);
  const cell = 9;
  const gap = 1;

  const canvas = document.createElement('canvas');
  canvas.className = 'led-grid';
  canvas.width = cols * (cell + gap) + gap;
  canvas.height = rows * (cell + gap) + gap;

  const entry = { box, canvas, ctx: canvas.getContext('2d'), count, hasWhite, cols, cell, gap, lastRgb: null, lastWhite: null };

  canvas.addEventListener('mousemove', (e) => {
    const rect = canvas.getBoundingClientRect();
    const scaleX = canvas.width / rect.width;
    const scaleY = canvas.height / rect.height;
    const cx = Math.floor(((e.clientX - rect.left) * scaleX) / (cell + gap));
    const cy = Math.floor(((e.clientY - rect.top) * scaleY) / (cell + gap));
    const idx = cy * cols + cx;
    if (idx >= 0 && idx < count && entry.lastRgb) {
      const o = idx * 3;
      const baseText = '#' + idx + ' RGB(' + entry.lastRgb[o] + ', ' + entry.lastRgb[o + 1] + ', ' + entry.lastRgb[o + 2] + ')';
      hoverInfo.innerText = entry.hasWhite && entry.lastWhite
        ? baseText + ' W=' + entry.lastWhite[idx]
        : baseText;
    }
  });

  box.appendChild(hdr);
  box.appendChild(canvas);
  container.appendChild(box);
  stripCanvases[name] = entry;
  void key;
  return entry;
}

async function pollVram() {
  if (vramInFlight) return;
  vramInFlight = true;
  try {
    const res = await fetch('/lua/vram');
    if (!res.ok) return;
    const buf = await res.arrayBuffer();
    const view = new DataView(buf);
    const bytes = new Uint8Array(buf);
    let pos = 0;
    if (pos >= bytes.length) return;
    const stripCount = view.getUint8(pos++);

    for (let s = 0; s < stripCount; s++) {
      if (pos >= bytes.length) break;
      const nlen = view.getUint8(pos++);
      const name = new TextDecoder().decode(bytes.subarray(pos, pos + nlen));
      pos += nlen;

      const count = view.getUint16(pos, true);
      pos += 2;

      const flags = view.getUint8(pos++);
      const hasWhite = (flags & 0x01) !== 0;
      const stride = hasWhite ? 4 : 3;
      const pixelBytes = count * stride;
      const raw = bytes.subarray(pos, pos + pixelBytes);
      pos += pixelBytes;

      const previewRgb = new Uint8Array(count * 3);
      const whiteCh = hasWhite ? new Uint8Array(count) : null;

      for (let i = 0; i < count; i++) {
        const src = i * stride;
        const dst = i * 3;
        const r = raw[src] || 0;
        const g = raw[src + 1] || 0;
        const b = raw[src + 2] || 0;
        const w = hasWhite ? (raw[src + 3] || 0) : 0;
        if (whiteCh) whiteCh[i] = w;
        previewRgb[dst] = Math.min(255, r + w);
        previewRgb[dst + 1] = Math.min(255, g + w);
        previewRgb[dst + 2] = Math.min(255, b + w);
      }

      const entry = getOrCreateStripView(name, count, hasWhite);
      entry.lastRgb = previewRgb;
      entry.lastWhite = whiteCh;
      const { ctx, cols, cell, gap, canvas } = entry;
      ctx.fillStyle = '#090b0e';
      ctx.fillRect(0, 0, canvas.width, canvas.height);

      for (let i = 0; i < count; i++) {
        const o = i * 3;
        const r = previewRgb[o], g = previewRgb[o + 1], b = previewRgb[o + 2];
        ctx.fillStyle = (r === 0 && g === 0 && b === 0) ? '#161b22' : 'rgb(' + r + ',' + g + ',' + b + ')';
        const col = i % cols;
        const row = Math.floor(i / cols);
        ctx.fillRect(gap + col * (cell + gap), gap + row * (cell + gap), cell, cell);
      }
    }
  } catch (e) {
    console.error('pollVram failed:', e);
  } finally {
    vramInFlight = false;
  }
}

function setVramRate() {
  if (vramTimer) {
    clearInterval(vramTimer);
    vramTimer = null;
  }
  const hz = parseInt(document.getElementById('vram-hz').value, 10);
  if (hz > 0) {
    pollVram();
    vramTimer = setInterval(pollVram, Math.round(1000 / hz));
  }
}

async function pollLogs() {
  try {
    const res = await fetch('/lua/logs');
    if (!res.ok) return;
    const data = await res.json();
    if (data.seq !== lastSeq) {
      lastSeq = data.seq;
      const el = document.getElementById('logs');
      const atBottom = el.scrollHeight - el.scrollTop <= el.clientHeight + 25;
      const lines = data.lines || [];
      el.innerHTML = lines.map((line, idx) => {
        const cls = getLogLevelClass(line);
        const suffix = idx < lines.length - 1 ? '\n' : '';
        return '<span class="' + cls + '">' + escapeHtml(line) + '</span>' + suffix;
      }).join('');
      if (atBottom) el.scrollTop = el.scrollHeight;
    }
  } catch (e) {
    console.error('pollLogs failed:', e);
  }
}

function clearConsole() {
  document.getElementById('logs').innerHTML = '';
}

document.getElementById('editor').addEventListener('keydown', function(e) {
  if (e.key === 'Tab') {
    e.preventDefault();
    const s = this.selectionStart, end = this.selectionEnd;
    this.value = this.value.substring(0, s) + '  ' + this.value.substring(end);
    this.selectionStart = this.selectionEnd = s + 2;
  }
});

refreshFiles();
setVramRate();
setInterval(pollLogs, 1000);
pollLogs();
</script>
</body>
</html>
)HTML";

}  // namespace lua_web
}  // namespace esphome
