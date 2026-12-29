'use strict';
// The names of networks and the output of the shell come from outside:
// always use textContent, never innerHTML.
const $ = id => document.getElementById(id);
const pages = [...document.querySelectorAll('section')];
const links = [...document.querySelectorAll('nav a')];
const el = (tag, props, ...children) => {
  const e = Object.assign(document.createElement(tag), props);
  e.append(...children);
  return e;
};
const sleep = ms => new Promise(done => setTimeout(done, ms));
const number = n => n.toLocaleString('en-US');
const kb = n => (n / 1024).toLocaleString('en-US', {maximumFractionDigits: 1}) + ' KB';
async function call(path, method = 'GET', timeout = 5000) {
  const r = await fetch('/api/' + path, {method, cache: 'no-store', signal: AbortSignal.timeout(timeout)});
  if (!r.ok) throw Object.assign(new Error('HTTP ' + r.status), {status: r.status});
  return r.status === 200 ? r.json() : null;
}

/* Navigation */
let page = '';
function openPage() {
  const name = location.hash.slice(1);
  page = (links.find(a => !a.hidden && a.hash === '#' + name) || links.find(a => !a.hidden) || links[0]).hash.slice(1);
  pages.forEach(p => p.classList.toggle('visible', p.dataset.page === page));
  links.forEach(a =>
    a.hash === '#' + page ? a.setAttribute('aria-current', 'page') : a.removeAttribute('aria-current'));
  scrollTo(0, 0);
  if (page === 'shell' && online) openShell();
}

/* State of the board.  It says what it has, and the page hides the rest */
let online = null, last = '';
function setAlert(text) {
  if ($('alert').textContent === text) return;
  $('alert').textContent = text;
  $('alert').hidden = !text;
}
function setOnline(ok) {
  if (ok) last = new Date().toLocaleTimeString('en-GB');
  if (ok === online) return;
  online = ok;
  setAlert(ok ? '' : last
    ? `The board stopped responding. The data below is from ${last}. Trying again.`
    : 'The board did not respond. Check its power and that this device is on the same network.');
  document.querySelectorAll('main button').forEach(b => { b.disabled = !ok; });
}
// An HTTP error is also an answer: the board is there
function setError(e) {
  if (!online || !e.status) return setOnline(false);
  if (page === 'files') $('upload').disabled = true;
  setAlert(page === 'files' ? 'The board cannot read the files. Check that their file system is mounted.'
    : `The board answered with an error: HTTP ${e.status}. Trying again.`);
}
function showStatus(s) {
  links.forEach(a => { a.hidden = !s[a.hash.slice(1)]; });
  $('wifi').hidden = !s.scan;
  $('reboot').hidden = !s.reboot;
  document.title = `NuttX on ${s.board}`;
}

/* Network: a field that the board does not send is not shown */
const fields = {interface: 'Interface', ssid: 'Wi-Fi network', ip: 'IP address', netmask: 'Netmask',
  gateway: 'Gateway', dns: 'DNS', mac: 'MAC address'};
let ssid, scanning = false, uploading = false;
function showNetwork(net) {
  ssid = net.ssid;
  $('no-ip').hidden = !!net.ip;
  $('net').replaceChildren(...Object.keys(fields).filter(k => net[k] != null).map(k =>
    el('div', {}, el('dt', {textContent: fields[k]}), el('dd', {textContent: net[k]}))));
}
$('scan').onclick = async () => {
  $('scan').disabled = scanning = true;
  $('scan-note').textContent = 'Scanning\u2026';
  try {
    let nets = await call('scan', 'PUT', 15000);
    for (let i = 0; !nets && i < 20; i++) {
      nets = await call('scan');
      if (!nets) await sleep(500);
    }
    nets.sort((a, b) => b.rssi - a.rssi);
    $('nets').replaceChildren(...nets.map(n => {
      const current = n.ssid !== '' && n.ssid === ssid;
      return el('li', {className: current ? 'current' : ''},
        el('span', {textContent: (n.ssid || '(hidden network)') + (current ? ', in use' : '')}),
        el('span', {textContent: n.secure ? 'Secured' : 'Open'}),
        el('span', {className: 'n', textContent: n.rssi + ' dBm'}));
    }));
    $('scan-note').textContent = nets.length
      ? `Networks found: ${nets.length}. The closer to zero, the stronger the signal.`
      : 'No networks found. Move the board closer to the access point and scan again.';
  } catch {
    $('scan-note').textContent = 'The scan failed. Scan again.';
  }
  scanning = false;
  $('scan').disabled = !online;
};
function ask(question, action, run) {
  $('question').textContent = question;
  $('yes').textContent = action;
  $('confirm').returnValue = '';
  $('confirm').onclose = () => { if ($('confirm').returnValue === 'yes') run(); };
  $('confirm').showModal();
}
$('restart').onclick = () => ask('Restart the board now? The page comes back by itself when the network reconnects.',
  'Restart', () => call('reboot', 'PUT').catch(() => {}));

/* Files */
const api = name => 'files/' + encodeURIComponent(name);
const problems = {400: 'the board does not accept this name', 404: 'it is not there anymore',
  414: 'the name is too long', 503: 'the board is receiving another file', 507: 'there is no space for it'};
const reason = status => problems[status] || (status ? 'HTTP error ' + status : 'the connection was lost');
let drawn = '';
function showFiles(data) {
  $('upload').disabled = false;
  $('space').textContent = data.total == null ? '' : `${kb(data.free)} free of ${kb(data.total)}`;
  // The same list again would take the focus from a button
  if (JSON.stringify(data.files) === drawn) return;
  drawn = JSON.stringify(data.files);
  data.files.sort((a, b) => a.name.localeCompare(b.name));
  $('list').replaceChildren(...data.files.map(({name, size}) => el('li', {},
    el('a', {href: '/' + api(name), download: name, textContent: name}),
    el('span', {className: 'n', textContent: size < 1024 ? size + ' bytes' : kb(size)}),
    el('button', {className: 'danger', textContent: 'Delete', ariaLabel: 'Delete ' + name, onclick: () =>
      ask(`Delete ${name}?`, 'Delete', async () => {
        const r = await fetch('/api/' + api(name), {method: 'DELETE'}).catch(() => ({}));
        $('files-note').textContent = r.ok ? `${name} deleted.` : `${name} was not deleted: ${reason(r.status)}.`;
        refresh();
      })}))));
  if (!data.files.length) $('list').append(el('li', {className: 'note', textContent: 'No files yet.'}));
}
// fetch() does not tell how much was sent
const put = file => new Promise(done => {
  const x = new XMLHttpRequest();
  x.upload.onprogress = ev => {
    $('files-note').textContent = `Uploading ${file.name}: ${Math.floor(100 * ev.loaded / ev.total)}%`;
  };
  x.onloadend = () => done(x.status);
  x.open('PUT', '/api/' + api(file.name));
  x.send(file);
});
$('upload').onclick = () => $('choose').click();
$('choose').onchange = async () => {
  const files = [...$('choose').files], failed = [];
  $('choose').value = '';
  $('upload').disabled = uploading = true;
  for (const file of files) {
    const status = await put(file);
    if (status !== 204) failed.push(`${file.name} was not uploaded: ${reason(status)}.`);
  }
  $('files-note').textContent = failed.join(' ') || `Files uploaded: ${files.length}.`;
  uploading = false;
  $('upload').disabled = !online;
  refresh();
};

/* Tasks: "used" and "cpu" depend on the configuration of NuttX */
const states = {'Assigned': 'Ready', 'Waiting,MQ empty': 'Waiting message', 'Waiting,MQ full': 'Queue full',
  'Waiting,Paging fill': 'Waiting page fill'};
const state = t => states[t.state] || t.state.replace(/,(.*)/, (_, what) => ' ' + what.toLowerCase());
const usage = t => 100 * t.used / t.stack;
const columns = [
  ['PID', t => t.pid, 'n'],
  ['Task', t => t.name, 'name'],
  ['State', state, 'state'],
  ['Priority', t => t.priority, 'n'],
  ['Scheduler', t => t.policy, ''],
  ['Stack', t => t.stack, 'n', number],
  ['Used', t => t.used, 'n', number],
  ['Stack usage', t => t.used == null ? null : usage(t), 'pct'],
  ['CPU', t => t.cpu, 'n', v => v.toLocaleString('en-US', {minimumFractionDigits: 1}) + '%']];
let order = 0, direction = 1, tasks = [];
$('columns').append(...columns.map(([name,, style], i) => el('th', {className: style === 'n' ? 'n' : ''},
  el('button', {textContent: name, onclick: () => {
    direction = i === order ? -direction : i > 2 && i !== 4 ? -1 : 1;
    order = i;
    drawTasks();
  }}))));
function drawTasks() {
  const value = columns[order][1];
  tasks.sort((a, b) => {
    const x = value(a), y = value(b);
    return direction * (typeof x === 'string' ? x.localeCompare(y) : x - y) || a.pid - b.pid;
  });
  const used = columns.map(c => tasks.some(t => c[1](t) != null));
  [...$('columns').children].forEach((th, i) => {
    th.hidden = !used[i];
    i === order ? th.setAttribute('aria-sort', direction > 0 ? 'ascending' : 'descending') : th.removeAttribute('aria-sort');
  });
  $('rows').replaceChildren(...tasks.map(t => el('tr', {className: usage(t) > 80 ? 'full' : ''},
    ...columns.flatMap(([name, read, style, format = String], i) => {
      if (!used[i]) return [];
      const v = read(t), td = el('td', {className: style});
      td.dataset.r = name;
      if (style === 'pct' && v != null) {
        const bar = el('i');
        bar.style.width = v + '%';
        td.append(el('span', {className: 'usage'}, bar), Math.round(v) + '%' + (v > 80 ? ', nearly full' : ''));
      } else td.textContent = v == null ? '\u2013' : format(v);
      if (style === 'state' && t.state === 'Running') td.classList.add('running');
      return td;
    }))));
}
const samples = [];
function showTasks({heap, tasks: list}) {
  tasks = list;
  drawTasks();
  $('summary').replaceChildren(`${list.length} tasks. Refreshes every 2 seconds. `,
    el('span', {textContent: 'Click a column title to sort.'}));
  $('free').textContent = kb(heap.free) + ' free';
  $('total').textContent = `of ${kb(heap.total)}`;
  $('heap-note').textContent =
    `Largest free block: ${kb(heap.largest)}. Peak use since boot: ${kb(heap.peak)}.`;
  const now = Date.now();
  samples.push([now, heap.total - heap.free]);
  while (now - samples[0][0] > 120000) samples.shift();
  const p = samples.map(([t, u]) =>
    `${(300 - (now - t) / 400).toFixed(1)},${(80 - 80 * u / heap.total).toFixed(1)}`);
  $('line').setAttribute('d', 'M' + p.join('L'));
  $('area').setAttribute('d', `M${p[0].split(',')[0]},80L${p.join('L')}L300,80Z`);
}

/* LED and button */
function showIo({led, button}) {
  $('led').hidden = led == null;
  $('led').setAttribute('aria-checked', !!led);
  $('led').lastChild.textContent = led ? 'On' : 'Off';
  $('button').hidden = !button;
  if (!button) return;
  $('button').classList.toggle('pressed', button.pressed);
  $('button').firstChild.textContent = button.pressed ? 'Pressed' : 'Released';
  $('button').lastChild.textContent = `${button.presses} ${button.presses === 1 ? 'press' : 'presses'}`;
}
$('led').onclick = async () => {
  try {
    showIo(await call('io?led=' + ($('led').getAttribute('aria-checked') === 'true' ? 0 : 1), 'PUT'));
  } catch (e) { setError(e); }
};

/* Shell: a serial terminal.  Each key goes as it is to the board; the echo
   and the editing of the line are done by NSH */
const MAX_LINES = 1000;
let lines = [''], row = 0, col = 0, esc = null, ws = null;
function sequence(params, cmd) {
  const n = parseInt(params) || 0, l = lines[row];
  if (cmd === 'K') lines[row] = n === 2 ? '' : n === 1 ? ' '.repeat(col) + l.slice(col) : l.slice(0, col);
  else if (cmd === 'D') col = Math.max(0, col - (n || 1));
  else if (cmd === 'C') col += n || 1;
  else if (cmd === 'J' && n >= 2) { lines = ['']; row = col = 0; }
  else if (cmd === 'H' && !n) row = col = 0;
  // Colors and the others are ignored
}
function receive(text) {
  for (const ch of text) {
    if (esc !== null) {
      esc += ch;
      if (esc === '[' || (esc[0] === '[' && ch < '@' && esc.length < 16)) continue;
      if (esc[0] === '[') sequence(esc.slice(1, -1), ch);
      esc = null;
    } else if (ch === '\x1b') esc = '';
    else if (ch === '\r') col = 0;
    else if (ch === '\n') {
      col = 0;
      if (++row === lines.length) lines.push('');
      if (lines.length > MAX_LINES) { lines.shift(); row--; }
    } else if (ch === '\b') col = Math.max(0, col - 1);
    else if (ch === '\t') col = (col + 8) & ~7;
    else if (ch >= ' ') {
      const l = lines[row].padEnd(col);
      lines[row] = l.slice(0, col) + ch + l.slice(col + 1);
      col++;
    }
  }
  const t = $('terminal'), atEnd = t.scrollHeight - t.scrollTop - t.clientHeight < 40, l = lines[row].padEnd(col);
  $('out').replaceChildren(lines.slice(0, row).map(x => x + '\n').join('') + l.slice(0, col),
    el('span', {id: 'cursor', textContent: l[col] || ' '}),
    l.slice(col + 1) + lines.slice(row + 1).map(x => '\n' + x).join(''));
  if (atEnd) t.scrollTop = t.scrollHeight;
}
let failed = false;
function connect() {
  if (ws || page !== 'shell') return;
  const text = new TextDecoder();
  let opened = false;
  ws = new WebSocket(location.origin.replace(/^http/, 'ws') + '/api/shell');
  ws.binaryType = 'arraybuffer';
  ws.onopen = () => { opened = true; failed = false; };
  ws.onmessage = ev => receive(text.decode(ev.data, {stream: true}));
  ws.onclose = ev => {
    if (opened) receive(ev.code === 1000 ? '\r\n[The shell ended. Starting another.]\r\n' : '\r\n[Connection lost. Trying again.]\r\n');
    else if (!failed) receive('\r\n[No connection. The shell may be open in another page. Trying again.]\r\n');
    failed = !opened;
    ws = null;
    setTimeout(connect, 2000);
  };
}
// The terminal of the board holds 256 bytes, so a long text goes in parts
let queue = new Uint8Array(0), sending = false;
async function send(text) {
  if (ws?.readyState !== 1) return;
  queue = new Uint8Array([...queue, ...new TextEncoder().encode(text)]);
  $('terminal').scrollTop = $('terminal').scrollHeight;
  if (sending) return;
  sending = true;
  while (queue.length) {
    if (ws?.readyState === 1) ws.send(queue.slice(0, 64));
    queue = queue.slice(64);
    if (queue.length) await sleep(50);
  }
  sending = false;
}
const codes = {Enter: '\r', Backspace: '\x7f', Tab: '\t', Escape: '\x1b', Delete: '\x1b[3~',
  ArrowUp: '\x1b[A', ArrowDown: '\x1b[B', ArrowRight: '\x1b[C', ArrowLeft: '\x1b[D', Home: '\x1b[H', End: '\x1b[F'};
const keys = $('keys');
// The fixed "_" gives the keyboard of a phone something to delete
keys.value = '_';
keys.onkeydown = ev => {
  if (ev.isComposing || (ev.key === 'Tab' && ev.shiftKey)) return;
  let t = codes[ev.key];
  if (ev.ctrlKey && !ev.altKey && !ev.shiftKey && !ev.metaKey && /^[a-z]$/i.test(ev.key)) {
    const k = ev.key.toLowerCase();
    if (k === 'v' || (k === 'c' && String(getSelection()))) return;
    t = String.fromCharCode(k.charCodeAt(0) & 31);
  }
  if (!t) return;
  ev.preventDefault();
  send(t);
};
keys.oninput = ev => {
  if (ev.isComposing) return;
  const v = keys.value;
  keys.value = '_';
  send(v ? v.replace(/^_/, '').replace(/\r?\n/g, '\r') : '\x7f');
};
keys.addEventListener('compositionend', () => keys.oninput({}));
$('terminal').onmouseup = () => { if (!String(getSelection())) keys.focus({preventScroll: true}); };
function openShell() {
  connect();
  receive('');
  keys.focus({preventScroll: true});
}

/* One request at a time, and only for what is in the page */
const show = {tasks: [showTasks, 2000], io: [showIo, 300], network: [showNetwork, 2000],
  files: [showFiles, 5000]};
let timer, busy = false;
async function refresh() {
  clearTimeout(timer);
  if (busy || scanning || uploading) {
    timer = setTimeout(refresh, 300);
    return;
  }
  if (!document.hidden) {
    busy = true;
    try {
      if (!online) {
        showStatus(await call('status'));
        setOnline(true);
        openPage();
      }
      const draw = show[page]?.[0], data = await call(draw ? page : 'status');
      draw?.(data);
      setOnline(true);
      setAlert('');
    } catch (e) {
      console.warn(e);
      setError(e);
    }
    busy = false;
  }
  timer = setTimeout(refresh, online ? show[page]?.[1] || 2000 : 1000);
}
addEventListener('hashchange', () => { openPage(); refresh(); });
openPage();
refresh();
