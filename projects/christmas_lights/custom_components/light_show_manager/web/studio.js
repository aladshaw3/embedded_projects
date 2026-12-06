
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