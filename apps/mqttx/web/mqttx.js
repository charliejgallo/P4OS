/*
 * P4OS - Central MQTT's page in the portal (#mqtt-central).
 *
 * Four tabs over the app on the board:
 *   Árbol     the explorer's topics, a level at a time or searched, and a
 *             topic's value (JSON put in lines), last values and chart
 *   Publicar  a topic, a message, QoS and retain; the saved publications
 *   Broker    the board's broker and its clients, the bridge and its state
 *   Ajustes   mqttx.txt: the broker, the bridge and its rules, where the
 *             explorer looks; passwords go straight to the board's
 *             preferences and are never shown back
 *
 * Live data (/api/live?app=aos.mqttx): the app puts "state" every second,
 * "tree" (the level asked with "ls <path>" or the search "find <text>") and
 * "topic" (the one asked with "sel <topic>") while the page looks. The
 * settings are the file the app follows by its date.
 */
const P = window.P4OS;
const { h, put, toast } = P;
const tr = P.tr || ((s, ...a) => { let i = 0; return s.replace(/%[sd]/g, () => a[i++]); });
const APP = 'aos.mqttx';
const CFG = '/data/mqttx.txt';
const ACC = '#a78bfa';

const CSS = `
.mxtabs{display:flex;gap:6px;flex-wrap:wrap;margin:4px 0 14px}
.mxtabs button{border:0;border-radius:18px;padding:8px 16px;background:var(--card2);color:inherit;cursor:pointer;font:inherit}
.mxtabs button.on{background:${ACC};color:#1c1c1e}
.mxgrid{display:grid;grid-template-columns:minmax(0,1fr) minmax(0,1fr);gap:14px}
@media (max-width:820px){.mxgrid{grid-template-columns:minmax(0,1fr)}}
.mxrow{display:flex;align-items:center;gap:10px;padding:9px 12px;border-radius:12px;cursor:pointer;border-bottom:1px solid var(--line)}
.mxrow:hover{background:var(--card2)}
.mxrow.sel{background:var(--card2);outline:2px solid ${ACC}}
.mxrow .nm{font-weight:600;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.mxrow .pv{color:var(--dim);font-size:.85em;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.mxrow .ag{color:var(--dim);font-size:.8em;white-space:nowrap;margin-left:auto}
.mxdot{width:10px;height:10px;border-radius:50%;flex:none}
.mxflash{animation:mxf .9s ease-out}
@keyframes mxf{from{background:rgba(124,58,237,.45)}to{background:transparent}}
.mxcrumb{display:flex;flex-wrap:wrap;gap:4px;align-items:center;margin-bottom:8px}
.mxcrumb a{color:${ACC};cursor:pointer;text-decoration:none}
.mxpre{white-space:pre-wrap;word-break:break-all;background:var(--card2);border-radius:10px;padding:10px;margin:8px 0;max-height:420px;overflow:auto;font-family:ui-monospace,Menlo,monospace;font-size:.85em}
.mxchips{display:flex;flex-wrap:wrap;gap:6px;margin:6px 0}
.mxchip{border-radius:14px;padding:3px 10px;background:var(--card2);font-size:.85em}
.mxchip.btnish{cursor:pointer}
.mxchip.on{background:${ACC};color:#1c1c1e}
.mxtbl{width:100%;border-collapse:collapse;font-size:.9em}
.mxtbl td,.mxtbl th{padding:6px 8px;border-bottom:1px solid var(--line);text-align:left;vertical-align:top}
.mxtbl input,.mxtbl select{width:100%;min-width:70px;box-sizing:border-box}
.mxform{display:grid;grid-template-columns:repeat(auto-fill,minmax(180px,1fr));gap:10px}
.mxform label{display:flex;flex-direction:column;gap:4px;font-size:.85em;color:var(--dim)}
.mxform input,.mxform select,.mxform textarea{font:inherit;color:inherit;background:var(--card2);border:1px solid var(--line);border-radius:8px;padding:7px}
.mxwide{grid-column:1/-1}
.mxcards>.card{margin-bottom:14px}
.mxsvg{width:100%;height:150px;display:block}
.mxsmall{font-size:.85em;color:var(--dim)}
`;

/* ---- helpers ----------------------------------------------------------------------------- */

async function send(line) {
  const r = await fetch('/api/live?app=' + APP, { method: 'POST', body: line });
  if (!r.ok) throw new Error(tr('La placa no tomó la orden (%d)', r.status));
}

async function live(key) {
  const r = await fetch(`/api/live?app=${APP}&key=${key}`, { cache: 'no-store' });
  if (r.status === 404) return null;
  if (!r.ok) throw new Error('HTTP ' + r.status);
  return { seq: r.headers.get('X-Live-Seq'), data: await r.json() };
}

function ago(ms) {
  const s = Math.floor(ms / 1000);
  if (s < 1) return tr('recién');
  if (s < 60) return tr('hace %s', s + ' s');
  if (s < 3600) return tr('hace %s', Math.floor(s / 60) + ' min');
  if (s < 86400) return tr('hace %s', Math.floor(s / 3600) + ' h');
  return tr('hace %s', Math.floor(s / 86400) + ' d');
}

function dur(s) {
  if (s < 60) return s + ' s';
  if (s < 3600) return Math.floor(s / 60) + ' min';
  if (s < 86400) return Math.floor(s / 3600) + ' h ' + Math.floor(s % 3600 / 60) + ' min';
  return Math.floor(s / 86400) + ' d ' + Math.floor(s % 86400 / 3600) + ' h';
}

function bytes(n) {
  if (n < 1024) return n + ' B';
  if (n < 1048576) return (n / 1024).toFixed(1) + ' KB';
  return (n / 1048576).toFixed(1) + ' MB';
}

const KIND_T = { number: N_('Número'), json: 'JSON', binary: N_('Binario'), text: N_('Texto'), empty: N_('Vacío') };
const KIND = { number: '#bf5af2', json: '#40c8e0', binary: '#ff9f0a', text: '#8e8e93', empty: '#8e8e93' };
const STATE = [N_('Apagado'), N_('Esperando la red'), N_('Conectando'), N_('Conectado'), N_('Rechazado'), N_('Sin conexión')];
const STATE_C = ['#8e8e93', '#ffd60a', '#ffd60a', '#30d158', '#ff453a', '#ff453a'];
function N_(s) { return s; }

function pretty(s) {
  const t = (s || '').trim();
  if (t[0] === '{' || t[0] === '[') {
    try { return JSON.stringify(JSON.parse(t), null, 2); } catch (e) { /* cut short or not JSON */ }
  }
  return s;
}

const SVGNS = 'http://www.w3.org/2000/svg';
function svg(tag, attrs, ...kids) {
  const e = document.createElementNS(SVGNS, tag);
  for (const [k, v] of Object.entries(attrs || {})) e.setAttribute(k, v);
  for (const k of kids) if (k) e.appendChild(k);
  return e;
}

/* a line over the values (null is a hole), oldest left */
function chart(vals, color) {
  const W = 600, H = 150, pad = 8;
  const nums = vals.filter(v => v !== null && v !== undefined);
  const el = svg('svg', { viewBox: `0 0 ${W} ${H}`, class: 'mxsvg', preserveAspectRatio: 'none' });
  if (nums.length < 1) return el;
  let lo = Math.min(...nums), hi = Math.max(...nums);
  if (hi - lo < 1e-9) { lo -= 1; hi += 1; }
  const x = i => pad + (W - 2 * pad) * (vals.length > 1 ? i / (vals.length - 1) : 0.5);
  const y = v => H - pad - (H - 2 * pad) * (v - lo) / (hi - lo);
  for (let g = 0; g <= 2; g++) {
    const gy = pad + (H - 2 * pad) * g / 2;
    el.appendChild(svg('line', { x1: 0, x2: W, y1: gy, y2: gy, stroke: 'currentColor', 'stroke-opacity': 0.12 }));
  }
  let d = '', pen = false;
  vals.forEach((v, i) => {
    if (v === null || v === undefined) { pen = false; return; }
    d += (pen ? 'L' : 'M') + x(i).toFixed(1) + ' ' + y(v).toFixed(1) + ' ';
    pen = true;
  });
  el.appendChild(svg('path', { d, fill: 'none', stroke: color, 'stroke-width': 2.5, 'vector-effect': 'non-scaling-stroke' }));
  if (nums.length < 12) vals.forEach((v, i) => { if (v !== null) el.appendChild(svg('circle', { cx: x(i), cy: y(v), r: 4, fill: color })); });
  return el;
}

/* ---- mqttx.txt: kept as lines, the keys edited in place ---------------------------------- */

function parseCfg(text) {
  const lines = text.split('\n');
  const get = k => { for (const l of lines) { const m = l.match(/^\s*([a-z_]+)\s*=\s*(.*?)\s*$/); if (m && m[1] === k) return m[2]; } return ''; };
  const rules = [];
  for (const l of lines) {
    const m = l.match(/^\s*rule\s*=\s*(.*)$/);
    if (!m) continue;
    const tok = [...m[1].matchAll(/"([^"]*)"|(\S+)/g)].map(x => x[1] !== undefined ? x[1] : x[2]);
    rules.push({ pat: tok[0] || '', dir: tok[1] || 'both', qos: tok[2] || '0', lpre: tok[3] || '', rpre: tok[4] || '' });
  }
  const norules = /^\s*norules\s*=\s*1/m.test(text);
  return { lines, get, rules: rules.length || norules ? rules : [{ pat: '#', dir: 'both', qos: '0', lpre: '', rpre: '' }] };
}

function writeCfg(cfg, vals, rules) {
  const out = [];
  const done = new Set();
  let rulesAt = -1;
  for (const l of cfg.lines) {
    const m = l.match(/^\s*([a-z_]+)\s*=/);
    if (m && (m[1] === 'rule' || m[1] === 'norules')) { if (rulesAt < 0) rulesAt = out.length; continue; }
    if (m && m[1] in vals) { out.push(`${m[1]} = ${vals[m[1]]}`); done.add(m[1]); continue; }
    if (l !== '' || out.length) out.push(l);
  }
  while (out.length && out[out.length - 1] === '') out.pop();
  for (const k of Object.keys(vals)) if (!done.has(k)) out.push(`${k} = ${vals[k]}`);
  const q = s => (s === '' ? '""' : /\s/.test(s) ? `"${s}"` : s);
  const rl = rules.length ? rules.map(r => `rule = ${q(r.pat)} ${r.dir} ${r.qos} "${r.lpre}" "${r.rpre}"`) : ['norules = 1'];
  if (rulesAt < 0) rulesAt = out.length;
  out.splice(rulesAt, 0, ...rl);
  return out.join('\n') + '\n';
}

/* ---- the page ---------------------------------------------------------------------------- */

P.registerPage({
  id: 'mqtt-central',
  name: tr('Central MQTT'),
  icon: '⇄',
  render(main) {
    if (!document.getElementById('css-mqttx')) document.head.appendChild(h('style', { id: 'css-mqttx' }, CSS));
    let gone = false, timer = null, tab = 'tree';
    let state = null, tree = null, topic = null, treeSeq = null, topicSeq = null;
    let path = '', find = '', sel = '', serI = 0;

    const status = h('div', { class: 'note' });
    const tabsEl = h('div', { class: 'mxtabs' });
    const body = h('div', {});
    put(main, h('h1', {}, tr('Central MQTT')), status, tabsEl, body);

    const TABS = [['tree', tr('Árbol')], ['pub', tr('Publicar')], ['broker', tr('Broker')], ['cfg', tr('Ajustes')]];
    const drawTabs = () => put(tabsEl, ...TABS.map(([k, n]) =>
      h('button', { class: tab === k ? 'on' : '', onclick: () => { tab = k; drawTabs(); draw(true); } }, n)));

    const order = (line) => send(line).catch(e => toast(e.message, true));

    /* -- Árbol -- */
    const treeBox = h('div', {}), detBox = h('div', {});
    const search = h('input', { type: 'search', placeholder: tr('Buscar un tópico'), style: 'width:100%;box-sizing:border-box;margin-bottom:8px',
      oninput: () => { find = search.value; order('find ' + find); } });
    const goPath = p => { path = p; find = ''; search.value = ''; listKeys = null; order('ls ' + p); drawTree(); };

    /* the rows stay the same elements while their topic or folder is there: a
       click between pressing and letting go must not land on a row made again */
    const rowEls = new Map();
    const listEl = h('div', {});
    let listKeys = '';
    const rowFor = (key, n) => {
      let r = rowEls.get(key);
      if (!r) {
        const nm = h('div', { class: 'nm' }), pv = h('div', { class: 'pv' }), ag = h('span', { class: 'ag' });
        const lead = n.folder ? h('span', {}, '📁') : h('span', { class: 'mxdot' });
        const el = h('div', { class: 'mxrow' }, lead, h('div', { style: 'min-width:0' }, nm, pv), ag);
        r = { el, nm, pv, ag, lead, msgs: n.msgs, n };
        el.onclick = () => {
          const m = r.n;
          if (m.folder) goPath(path ? path + '/' + m.name : m.name);
          else { sel = m.topic; serI = 0; topic = null; topicSeq = null; order('sel ' + sel); drawTree(); drawDetail(); }
        };
        rowEls.set(key, r);
      }
      r.n = n;
      return r;
    };

    const crumbEl = h('div', { class: 'mxcrumb' });
    let crumbFor = null;
    const drawTree = () => {
      const crumb = crumbEl;
      if (crumbFor !== path + '|' + find) {
      crumbFor = path + '|' + find;
      put(crumb);
      if (!find) {
        const parts = path ? path.split('/') : [];
        crumb.appendChild(h('a', { onclick: () => goPath('') }, tr('Todo')));
        parts.forEach((p, i) => {
          crumb.appendChild(h('span', { class: 'muted' }, ' / '));
          crumb.appendChild(h('a', { onclick: () => goPath(parts.slice(0, i + 1).join('/')) }, p || '(/)'));
        });
      } else crumb.appendChild(h('span', { class: 'muted' }, tr('Buscando "%s"', find)));
      }
      const nodes = tree && tree.data && (find ? tree.data.find === find : tree.data.path === path && !tree.data.find)
        ? tree.data.nodes : [];
      const keys = [], rows = [];
      for (const n of nodes) {
        const key = (find ? 's:' : path + '|') + (n.folder ? 'f:' + n.name : 't:' + n.topic);
        const r = rowFor(key, n);
        keys.push(key);
        rows.push(r.el);
        r.nm.textContent = n.folder ? (n.name || '(/)') : (find ? n.topic : n.name);
        r.pv.textContent = n.folder ? (n.topics === 1 ? tr('%s tópico · %s mensajes', n.topics, n.msgs) : tr('%s tópicos · %s mensajes', n.topics, n.msgs)) : (n.pv || tr('(vacío)'));
        r.ag.textContent = (n.retained ? '📌 ' : '') + ago(n.age);
        if (!n.folder) r.lead.style.background = KIND[n.kind] || '#8e8e93';
        r.el.classList.toggle('sel', !n.folder && n.topic === sel);
        if (r.msgs !== n.msgs) {
          r.el.classList.remove('mxflash');
          void r.el.offsetWidth;          /* restart the animation */
          r.el.classList.add('mxflash');
          r.msgs = n.msgs;
        }
      }
      for (const k of [...rowEls.keys()]) if (!keys.includes(k)) rowEls.delete(k);
      const joined = keys.join('\n');
      if (joined !== listKeys) {
        listKeys = joined;
        put(listEl, ...(rows.length ? rows : [h('p', { class: 'muted' },
          state && state.topics ? tr('Nada acá.') : tr('Todavía no llegó ningún mensaje.'))]));
      }
      if (treeBox.firstChild !== crumb) put(treeBox, crumb, search, listEl);
      if (document.activeElement !== search) search.value = find;
    };

    const drawDetail = () => {
      if (!sel) { put(detBox, h('p', { class: 'muted' }, tr('Elegí un tópico para ver su valor, su historia y su gráfico.'))); return; }
      const d = topic && topic.data;
      if (!d || d.topic !== sel) { put(detBox, h('p', { class: 'muted' }, tr('Cargando…'))); return; }
      if (d.gone) { put(detBox, h('p', { class: 'muted' }, tr('Ese tópico ya no está en la tabla.'))); return; }
      const chips = h('div', { class: 'mxchips' },
        h('span', { class: 'mxchip', style: `background:${KIND[d.kind]};color:#fff` }, tr(KIND_T[d.kind] || d.kind)),
        h('span', { class: 'mxchip' }, 'QoS ' + d.qos),
        d.retained ? h('span', { class: 'mxchip' }, tr('Retenido')) : null,
        h('span', { class: 'mxchip' }, d.count === 1 ? tr('%s mensaje', d.count) : tr('%s mensajes', d.count)),
        h('span', { class: 'mxchip' }, ago(d.age)),
        h('span', { class: 'mxchip' }, bytes(d.len)));
      let ch = null;
      if (d.series && d.series.length) {
        if (serI >= d.series.length) serI = 0;
        const s = d.series[serI];
        const vals = s.pts.map(p => p[1]);
        const nums = vals.filter(v => v !== null);
        ch = h('div', {},
          d.series.length > 1 || d.series[0].name ? h('div', { class: 'mxchips' }, ...d.series.map((x, i) =>
            h('span', { class: 'mxchip btnish' + (i === serI ? ' on' : ''), onclick: () => { serI = i; drawDetail(); } }, x.name || tr('valor')))) : null,
          h('div', { class: 'mxsmall' }, nums.length ? tr('mín %s · máx %s · último %s', Math.min(...nums), Math.max(...nums), nums[nums.length - 1]) : ''),
          chart(vals, ACC));
      }
      const hist = d.hist && d.hist.length > 1 ? h('table', { class: 'mxtbl' },
        ...d.hist.map(x => h('tr', {}, h('td', { class: 'muted', style: 'white-space:nowrap' }, ago(x.age)), h('td', { class: 'mono' }, x.v)))) : null;
      put(detBox,
        h('div', { style: 'font-weight:600;word-break:break-all' }, d.topic), chips, ch,
        h('div', { class: 'mxpre' }, d.kind === 'json' ? pretty(d.pay) : (d.pay || tr('(vacío)'))),
        d.len > d.pay.length && d.kind !== 'binary' ? h('div', { class: 'mxsmall' }, tr('Se guarda el principio: el mensaje tiene %s.', bytes(d.len))) : null,
        hist ? h('h3', {}, tr('Últimos valores')) : null, hist,
        h('div', { class: 'btns' },
          h('button', { class: 'btn pri', onclick: () => { pubTopic.value = d.topic; pubPay.value = d.kind === 'binary' ? '' : d.pay; pubQos.value = String(Math.min(d.qos, 1)); pubRet.checked = d.retained; tab = 'pub'; drawTabs(); draw(true); } }, tr('Publicar acá')),
          d.retained ? h('button', { class: 'btn red', onclick: () => order('pub 1 1 ' + d.topic + '\n').then(() => toast(tr('Retenido borrado'))) }, tr('Borrar retenido')) : null));
    };

    /* -- Publicar -- */
    const pubTopic = h('input', { placeholder: 'home/light/set' });
    const pubPay = h('textarea', { rows: 6, placeholder: '{"state":"ON"}', class: 'mono' });
    const pubQos = h('select', {}, h('option', { value: '0' }, 'QoS 0'), h('option', { value: '1' }, 'QoS 1'), h('option', { value: '2' }, 'QoS 2'));
    const pubRet = h('input', { type: 'checkbox' });
    const pubLine = (verb) => `${verb} ${pubQos.value} ${pubRet.checked ? 1 : 0} ${pubTopic.value.trim()}\n${pubPay.value}`;
    const pubOk = () => {
      const t = pubTopic.value.trim();
      if (!t || /[+#]/.test(t)) { toast(tr('El tópico no puede estar vacío ni llevar + o #'), true); return false; }
      if (new Blob([pubLine('pub')]).size > 1000) { toast(tr('Desde el portal, hasta 1 KB por mensaje'), true); return false; }
      return true;
    };
    const savedBox = h('div', {});
    const drawPub = () => {
      const saved = state ? state.saved : [];
      put(savedBox, saved.length ? h('table', { class: 'mxtbl' },
        h('tr', {}, h('th', {}, tr('Tópico')), h('th', {}, tr('Mensaje')), h('th', {}, ''), h('th', {}, '')),
        ...saved.map((s, i) => h('tr', {},
          h('td', { class: 'mono', style: 'word-break:break-all' }, s.topic),
          h('td', { class: 'mono', style: 'word-break:break-all' }, (s.pay.length > 80 ? s.pay.slice(0, 80) + '…' : s.pay) + `  (QoS ${s.qos}${s.retain ? ', retain' : ''})`),
          h('td', {}, h('button', { class: 'btn pri', onclick: () => order(`pub ${s.qos} ${s.retain ? 1 : 0} ${s.topic}\n${s.pay}`).then(() => toast(tr('Publicado'))) }, tr('Mandar'))),
          h('td', {}, h('button', { class: 'btn', onclick: () => { pubTopic.value = s.topic; pubPay.value = s.pay; pubQos.value = String(s.qos); pubRet.checked = s.retain; } }, tr('Cargar')),
            ' ', h('button', { class: 'btn red', onclick: () => order('unsave ' + i) }, '✕')))))
        : h('p', { class: 'muted' }, tr('Ninguna guardada todavía.')));
    };
    const pubCard = h('div', { class: 'card pad' },
      h('div', { class: 'mxform' },
        h('label', { class: 'mxwide' }, tr('Tópico'), pubTopic),
        h('label', { class: 'mxwide' }, tr('Mensaje'), pubPay),
        h('label', {}, 'QoS', pubQos),
        h('label', { style: 'flex-direction:row;align-items:center;gap:8px;margin-top:18px' }, pubRet, tr('Retener (retain)'))),
      h('div', { class: 'btns', style: 'margin-top:12px' },
        h('button', { class: 'btn pri', onclick: () => pubOk() && order(pubLine('pub')).then(() => toast(tr('Publicado'))) }, tr('Publicar')),
        h('button', { class: 'btn', onclick: () => pubOk() && order(pubLine('save')).then(() => toast(tr('Guardada'))) }, tr('Guardar'))));

    /* -- Broker -- */
    const brokerBox = h('div', {});
    const drawBroker = () => {
      if (!state) return put(brokerBox);
      const b = state.broker, br = state.bridge;
      const bState = !b.on ? tr('Apagado') : !b.listening ? (b.ecode === 2 ? tr('Sin sockets libres') : tr('El puerto está ocupado'))
        : tr('Escuchando en %s:%s', b.ip || '0.0.0.0', b.port);
      const bc = h('div', { class: 'card pad' },
        h('div', { class: 'row' }, h('h2', { class: 'grow', style: 'margin:0' }, tr('Broker en la placa')),
          h('button', { class: 'btn ' + (b.want ? 'red' : 'pri'), onclick: () => order('broker ' + (b.want ? 0 : 1)) }, b.want ? tr('Apagar') : tr('Prender'))),
        h('p', {}, h('span', { class: 'mxdot', style: `display:inline-block;margin-right:8px;background:${b.on && b.listening ? '#30d158' : b.on ? '#ff453a' : '#8e8e93'}` }), bState),
        h('div', { class: 'mxchips' },
          h('span', { class: 'mxchip' }, tr('%s de %s clientes', b.clients, b.max)),
          h('span', { class: 'mxchip' }, tr('%s retenidos (%s)', b.retained, bytes(b.retained_bytes))),
          h('span', { class: 'mxchip' }, tr('%s msg/s entran', b.rx_s.toFixed(1))),
          h('span', { class: 'mxchip' }, tr('%s msg/s salen', b.tx_s.toFixed(1))),
          b.sessions ? h('span', { class: 'mxchip' }, tr('%s sesiones guardadas', b.sessions)) : null,
          b.refused ? h('span', { class: 'mxchip' }, tr('%s rechazados', b.refused)) : null,
          b.user ? h('span', { class: 'mxchip' }, tr('con usuario')) : h('span', { class: 'mxchip' }, tr('sin usuario'))),
        h('div', { class: 'mxsmall' }, tr('Mensajes por segundo, el último minuto')),
        chart(b.rate, ACC));
      const brState = !br.want ? tr('Apagado') : !b.on ? tr('Espera al broker') : tr(STATE[br.state] || '') + (br.host ? ' · ' + br.host : '');
      const brc = h('div', { class: 'card pad' },
        h('div', { class: 'row' }, h('h2', { class: 'grow', style: 'margin:0' }, tr('Puente')),
          h('button', { class: 'btn ' + (br.want ? 'red' : 'pri'), onclick: () => order('bridge ' + (br.want ? 0 : 1)) }, br.want ? tr('Apagar') : tr('Prender'))),
        h('p', {}, h('span', { class: 'mxdot', style: `display:inline-block;margin-right:8px;background:${br.want && b.on ? STATE_C[br.state] : '#8e8e93'}` }), brState),
        br.err && br.want ? h('p', { style: 'color:var(--red)' }, br.err) : null,
        h('div', { class: 'mxchips' },
          h('span', { class: 'mxchip' }, br.to === 'system' ? tr('al MQTT de la placa') : tr('a otro broker')),
          h('span', { class: 'mxchip' }, tr('%s salieron', br.out)),
          h('span', { class: 'mxchip' }, tr('%s entraron', br.in)),
          h('span', { class: 'mxchip' }, tr('%s ecos descartados', br.echo)),
          h('span', { class: 'mxchip' }, tr('Reglas: %s', br.rules)),
          br.up_s ? h('span', { class: 'mxchip' }, tr('conectado hace %s', dur(br.up_s))) : null,
          br.drops ? h('span', { class: 'mxchip' }, tr('%s cortes', br.drops)) : null));
      const cl = b.list.length ? h('table', { class: 'mxtbl' },
        h('tr', {}, h('th', {}, tr('Cliente')), h('th', {}, tr('Desde')), h('th', {}, tr('Suscripciones')), h('th', {}, tr('Mensajes'))),
        ...b.list.map(c => h('tr', {},
          h('td', {}, h('b', {}, c.id), h('div', { class: 'mxsmall' }, c.peer + (c.user ? ' · ' + c.user : '') + (c.will ? ' · will' : '') + (c.persistent ? ' · ' + tr('persistente') : ''))),
          h('td', {}, dur(c.up_s), h('div', { class: 'mxsmall' }, 'keepalive ' + c.ka + ' s')),
          h('td', { class: 'mono', style: 'word-break:break-all' }, c.subs || '-'),
          h('td', {}, '↓' + c.rx + ' ↑' + c.tx))))
        : h('p', { class: 'muted' }, b.on ? tr('Nadie conectado todavía.') : tr('El broker está apagado.'));
      put(brokerBox, h('div', { class: 'mxgrid' }, bc, brc), h('h2', {}, tr('Clientes conectados')), cl);
    };

    /* -- Ajustes -- */
    const cfgBox = h('div', {});
    let cfg = null;
    const loadCfg = () => P.fsText(CFG).then(t => { cfg = parseCfg(t); if (tab === 'cfg') drawCfg(); })
      .catch(() => { cfg = parseCfg(''); if (tab === 'cfg') drawCfg(); });
    const drawCfg = () => {
      if (!cfg) { put(cfgBox, h('p', { class: 'muted' }, tr('Cargando…'))); return; }
      const g = cfg.get;
      const inp = (k, ph, type) => h('input', { value: g(k), placeholder: ph || '', type: type || 'text', 'data-k': k });
      const sel2 = (k, opts) => h('select', { 'data-k': k }, ...opts.map(([v, n]) => h('option', { value: v, selected: g(k) === v || undefined }, n)));
      const pass = (who) => h('input', { type: 'password', placeholder: tr('(sin cambiar)'), 'data-secret': who, autocomplete: 'new-password' });
      const server = (pre, who) => [
        h('label', {}, tr('Servidor'), inp(pre + 'host', 'broker.local')),
        h('label', {}, tr('Puerto'), inp(pre + 'port', '1883', 'number')),
        h('label', {}, 'TLS', sel2(pre + 'tls', [['0', tr('No')], ['1', tr('Sí')]])),
        h('label', {}, tr('Versión'), sel2(pre + 'ver', [['4', '3.1.1'], ['5', '5']])),
        h('label', {}, tr('Usuario'), inp(pre + 'user')),
        h('label', {}, tr('Contraseña'), pass(who)),
        h('label', {}, tr('ID de cliente'), inp(pre + 'client', tr('(uno propio)'))),
        h('label', {}, tr('Keepalive (s)'), inp(pre + 'ka', '30', 'number')),
        h('label', { class: 'mxwide' }, tr('Certificado propio (PEM en la tarjeta)'), inp(pre + 'ca', '/sdcard/ca.pem'))];
      const rules = cfg.rules.map(r => ({ ...r }));
      const rulesTbl = h('table', { class: 'mxtbl' });
      const drawRules = () => put(rulesTbl,
        h('tr', {}, h('th', {}, tr('Tópicos')), h('th', {}, tr('Dirección')), h('th', {}, 'QoS'), h('th', {}, tr('Prefijo acá')), h('th', {}, tr('Prefijo allá')), h('th', {}, '')),
        ...rules.map((r, i) => h('tr', {},
          h('td', {}, h('input', { value: r.pat, oninput: e => { r.pat = e.target.value; } })),
          h('td', {}, h('select', { onchange: e => { r.dir = e.target.value; } }, ...[['out', tr('Sale')], ['in', tr('Entra')], ['both', tr('Los dos')]].map(([v, n]) => h('option', { value: v, selected: r.dir === v || undefined }, n)))),
          h('td', {}, h('select', { onchange: e => { r.qos = e.target.value; } }, ...['0', '1'].map(v => h('option', { value: v, selected: r.qos === v || undefined }, v)))),
          h('td', {}, h('input', { value: r.lpre, oninput: e => { r.lpre = e.target.value; } })),
          h('td', {}, h('input', { value: r.rpre, oninput: e => { r.rpre = e.target.value; } })),
          h('td', {}, h('button', { class: 'btn red', onclick: () => { rules.splice(i, 1); drawRules(); } }, '✕')))),
        h('tr', {}, h('td', { colspan: 6 }, h('button', { class: 'btn', onclick: () => { rules.push({ pat: '#', dir: 'both', qos: '0', lpre: '', rpre: '' }); drawRules(); } }, tr('Agregar una regla')))));
      drawRules();
      const bridgeTo = sel2('bridge_to', [['system', tr('El MQTT del sistema (la app MQTT)')], ['custom', tr('Otro broker')]]);
      const brCustom = h('div', { class: 'mxform' }, ...server('br_', 'br'));
      const syncTo = () => { brCustom.style.display = bridgeTo.value === 'custom' ? '' : 'none'; };
      bridgeTo.onchange = syncTo;
      const src = sel2('src', [['board', tr('El broker de la placa')], ['system', tr('El MQTT del sistema')], ['custom', tr('Otro broker')]]);
      const exCustom = h('div', { class: 'mxform' }, ...server('ex_', 'ex'));
      const syncSrc = () => { exCustom.style.display = src.value === 'custom' ? '' : 'none'; };
      src.onchange = syncSrc;
      const form = h('div', { class: 'mxcards' },
        h('div', { class: 'card pad' }, h('h2', {}, tr('Broker en la placa')),
          h('div', { class: 'mxform' },
            h('label', {}, tr('Prendido'), sel2('broker', [['0', tr('No')], ['1', tr('Sí')]])),
            h('label', {}, tr('Puerto'), inp('broker_port', '1883', 'number')),
            h('label', {}, tr('Clientes a la vez'), inp('broker_max', '8', 'number')),
            h('label', {}, tr('Usuario'), inp('broker_user', tr('(cualquiera puede conectarse)'))),
            h('label', {}, tr('Contraseña'), pass('bk'))),
          h('p', { class: 'mxsmall' }, tr('Cada aparato conectado usa una de las 10 conexiones TCP que la placa comparte entre todas las apps; el broker usa otra para escuchar.'))),
        h('div', { class: 'card pad' }, h('h2', {}, tr('Puente')),
          h('div', { class: 'mxform' },
            h('label', {}, tr('Prendido'), sel2('bridge', [['0', tr('No')], ['1', tr('Sí')]])),
            h('label', { class: 'mxwide' }, tr('Hacia'), bridgeTo)),
          brCustom,
          h('h3', {}, tr('Reglas')),
          h('p', { class: 'mxsmall' }, tr('Como el puente de mosquitto: sale lo publicado acá en prefijo-acá + tópico, que allá llega como prefijo-allá + tópico; entra al revés. Los tópicos son un filtro MQTT, con + y #.')),
          h('div', { style: 'overflow-x:auto' }, rulesTbl)),
        h('div', { class: 'card pad' }, h('h2', {}, tr('El explorador')),
          h('div', { class: 'mxform' },
            h('label', { class: 'mxwide' }, tr('Ver los tópicos de'), src)),
          exCustom,
          h('div', { class: 'mxform', style: 'margin-top:10px' },
            h('label', { class: 'mxwide' }, tr('Suscribirse a (filtros separados por comas)'), inp('ex_sub', '#')))),
        h('div', { class: 'btns' }, h('button', { class: 'btn pri', onclick: () => saveCfg(form, rules) }, tr('Guardar'))));
      put(cfgBox, form);
      syncTo();
      syncSrc();
    };
    const saveCfg = async (form, rules) => {
      const vals = {};
      form.querySelectorAll('[data-k]').forEach(e => { vals[e.dataset.k] = e.value.trim(); });
      for (const r of rules) {
        if (r.pat && !/^(([^+#/]*|\+)(\/([^+#/]*|\+))*(\/#)?|#)$/.test(r.pat)) { toast(tr('Esa regla no sirve: %s', r.pat), true); return; }
        if (/[+#\s]/.test(r.lpre + r.rpre)) { toast(tr('Los prefijos no llevan comodines ni espacios'), true); return; }
      }
      try {
        await P.fsPut(CFG, new Blob([writeCfg(cfg, vals, rules.filter(r => r.pat || r.lpre || r.rpre))]));
        for (const e of form.querySelectorAll('[data-secret]')) if (e.value) await send('secret ' + e.dataset.secret + ' ' + e.value);
        await send('reload').catch(() => {});
        toast(tr('Guardado: la placa lo toma en un par de segundos'));
        loadCfg();
      } catch (e) { toast(e.message, true); }
    };

    /* -- drawing and polling -- */
    const draw = (full) => {
      if (tab === 'tree') {
        if (full) { listKeys = null; put(body, h('div', { class: 'mxgrid' }, h('div', { class: 'card pad' }, treeBox), h('div', { class: 'card pad' }, detBox))); }
        drawTree();
        drawDetail();
      } else if (tab === 'pub') {
        if (full) put(body, pubCard, h('h2', {}, tr('Guardadas')), savedBox);
        drawPub();
      } else if (tab === 'broker') {
        if (full) put(body, brokerBox);
        drawBroker();
      } else if (full) {
        put(body, cfgBox);
        loadCfg();
        drawCfg();
      }
    };

    const drawStatus = () => {
      if (!state) return;
      put(status, h('span', { class: 'mxdot', style: `display:inline-block;margin-right:8px;background:${STATE_C[state.state] || '#8e8e93'}` }),
        tr(STATE[state.state] || ''), ' · ', state.where, state.err ? ' · ' + state.err : '',
        ' · ', tr('%s tópicos · %s msg/s', state.topics, state.rate.toFixed(1)));
    };

    const poll = async () => {
      if (gone) return;
      try {
        const s = await live('state');
        if (!s) {
          state = null;
          put(status, tr('La app Central MQTT no está abierta en la placa. '),
            h('button', { class: 'btn', onclick: () => P.openApp(APP).catch(e => toast(e.message, true)) }, tr('Abrirla')));
        } else {
          const first = !state;
          state = s.data;
          drawStatus();
          if (first) order(find ? 'find ' + find : 'ls ' + path);
          if (tab === 'tree') {
            const t = await live('tree');
            if (t && t.seq !== treeSeq) { treeSeq = t.seq; tree = t; drawTree(); }
            if (sel) {
              const d = await live('topic');
              if (d && d.seq !== topicSeq) { topicSeq = d.seq; topic = d; drawDetail(); }
            }
          } else if (tab === 'pub') drawPub();
          else if (tab === 'broker') drawBroker();
        }
      } catch (e) {
        put(status, tr('No se puede leer el estado: %s', e.message));
      }
      timer = setTimeout(poll, 1000);
    };

    drawTabs();
    draw(true);
    poll();
    return () => { gone = true; clearTimeout(timer); };
  },
});
