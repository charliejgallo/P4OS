/*
 * P4OS - the USB analyser's page in the portal.
 *
 * Two things, from what is already there:
 *   - what is on the board's USB host right now (GET /api/usb, "devices"),
 *     every three seconds;
 *   - the reports the app saved on the card (<card>/analizador_usb/*.json,
 *     with a .txt beside each one): one opened shows the device's summary,
 *     its descriptors as a tree with every field and what it means, its
 *     strings in each language and its HID report descriptors, and can be
 *     downloaded or deleted.
 * Saving a report is the app's (the save button on a device's screen).
 */
const P = window.P4OS;
const tr = P.tr || ((s, ...a) => { let i = 0; return s.replace(/%[sd]/g, () => a[i++]); });
const APP_ID = 'aos.analizador_usb';
const DIR = '/analizador_usb';
const h = P.h;

const CSS = `
.uagrid{display:grid;grid-template-columns:repeat(auto-fill,minmax(300px,1fr));gap:12px}
.uadev{background:var(--card2);border-radius:14px;padding:12px 14px;line-height:1.45}
.uadev b{font-size:1.05em}
.uaid{color:var(--accent);font-family:ui-monospace,Menlo,monospace}
.uasys{color:var(--orange)}
.uafree{color:var(--green)}
.uaref{border:2px solid var(--orange)}
.uahub{border:2px solid var(--accent)}
.uaref b{color:var(--orange)}
.uarep{display:flex;align-items:center;gap:10px;padding:10px 0;border-top:1px solid var(--line);cursor:pointer}
.uarep:first-child{border-top:none}
.uarep:hover .grow{color:var(--accent)}
.uasum td{padding:3px 14px 3px 0;vertical-align:top}
.uasum td:first-child{color:var(--dim);white-space:nowrap}
.uatree details{margin:4px 0;border-radius:10px;background:var(--card2)}
.uatree details details{background:var(--card)}
.uatree summary{cursor:pointer;padding:8px 10px;font-weight:600}
.uatree .uabody{padding:0 10px 10px 22px}
.uaf{display:grid;grid-template-columns:minmax(150px,220px) minmax(90px,140px) 1fr;gap:2px 12px;font-size:.92em}
.uaf .n{color:var(--accent);font-family:ui-monospace,Menlo,monospace}
.uaf .v{font-family:ui-monospace,Menlo,monospace}
.uaf .m{color:var(--dim)}
.uaraw{font-family:ui-monospace,Menlo,monospace;color:var(--dim);font-size:.85em;word-break:break-all;margin-top:6px}
.uapre{font-family:ui-monospace,Menlo,monospace;font-size:.85em;white-space:pre-wrap;background:var(--card2);border-radius:10px;padding:10px;overflow-x:auto}
@media (max-width:600px){.uaf{grid-template-columns:1fr 1fr}.uaf .m{grid-column:1/3;margin-bottom:6px}}
`;

function css() {
  if (document.getElementById('css-analizador_usb')) return;
  const s = document.createElement('style');
  s.id = 'css-analizador_usb';
  s.textContent = CSS;
  document.head.appendChild(s);
}

const SPEED = { low: 'Low Speed', full: 'Full Speed', high: 'High Speed' };

/* a hub (the host lists them, class 9): the portal's list says neither its
 * ports nor its supply, the app on the board does */
function hubCard(d) {
  const where = d.hub_port ? tr('pines %s, puerto %d de otro hub', d.pins, d.hub_port) : tr('pines %s, directo', d.pins);
  return h('div', { class: 'uadev uahub' },
    h('b', {}, d.product || tr('Hub')), h('br'),
    h('span', { class: 'uaid' }, d.id.toUpperCase()), ' · ', d.vendor || '', h('br'),
    h('span', { class: 'muted small' }, tr('Hub USB') + ' · ' + (SPEED[d.speed] || d.speed) + ' · ' + where));
}

function devCard(d) {
  const where = d.hub_port ? tr('pines %s, puerto %d del hub', d.pins, d.hub_port) : tr('pines %s, directo', d.pins);
  /* the app's own mark ("analyzer", maybe cut short at the end of the field) is not a use */
  const uses = (d.uses || '').split(',').map(t => t.trim()).filter(t => t && !'analyzer'.startsWith(t));
  const sys = uses.length > 0;
  return h('div', { class: 'uadev' },
    h('b', {}, d.product || d.id), h('br'),
    h('span', { class: 'uaid' }, d.id.toUpperCase()), ' · ', d.vendor || '', h('br'),
    h('span', { class: 'muted small' }, (SPEED[d.speed] || d.speed) + ' · ' + where), h('br'),
    sys ? h('span', { class: 'uasys small' }, tr('Lo usa: %s', uses.join(', '))) : h('span', { class: 'uafree small' }, tr('Libre')));
}

/* a device a hub has and the host could not take (/api/usb "refused") */
function refusedCard(r) {
  const speed = r.speed === 'low' || r.speed === 0 ? 'Low Speed' : 'Full Speed';
  return h('div', { class: 'uadev uaref' },
    h('b', {}, tr('No anda acá: puerto %d del hub', r.hub_port)), h('br'),
    h('span', {}, tr('Un dispositivo %s en un hub de los pines %s, que la placa rechaza.', speed, r.pins)), h('br'),
    r.why === 'tt' ? h('span', { class: 'muted small' },
      tr('Detrás de un hub de alta velocidad, un dispositivo lento necesita un traductor (TT) que la placa no tiene. Pasá el hub a los pines 21/23 o enchufalo directo.')) : null);
}

function fieldsGrid(fields) {
  const g = h('div', { class: 'uaf' });
  for (const f of fields || []) g.append(h('div', { class: 'n' }, f.name), h('div', { class: 'v' }, f.value), h('div', { class: 'm' }, f.meaning));
  return g;
}

/* the flat list of nodes (each with its depth) as nested <details> */
function tree(nodes, open) {
  const root = h('div', { class: 'uatree' });
  const stack = [{ depth: -1, el: root }];
  for (const n of nodes) {
    while (stack.length > 1 && stack[stack.length - 1].depth >= n.depth) stack.pop();
    const body = h('div', { class: 'uabody' }, fieldsGrid(n.fields), h('div', { class: 'uaraw' }, n.raw));
    const d = h('details', {}, h('summary', {}, n.title), body);
    if (open || n.depth <= 1) d.open = true;
    stack[stack.length - 1].el.append(d);
    stack.push({ depth: n.depth, el: body });
  }
  return root;
}

function showReport(box, name, onGone) {
  const path = DIR + '/' + name;
  P.put(box, h('p', { class: 'muted' }, tr('Cargando…')));
  P.fsText(path).then(txt => {
    if (txt === null) throw new Error(tr('El archivo no está'));
    const r = JSON.parse(txt);
    const dev = r.device || {};
    let open = false;
    const treeBox = h('div');
    const drawTree = () => P.put(treeBox, tree(r.tree || [], open));
    drawTree();
    const txtName = name.replace(/\.json$/, '.txt');
    const del = () => {
      if (!confirm(tr('¿Borrar el informe %s?', name))) return;
      Promise.all([P.fsDelete(path), P.fsDelete(DIR + '/' + txtName).catch(() => {})])
        .then(() => { P.toast(tr('Borrado')); onGone(); })
        .catch(e => P.toast(e.message, true));
    };
    const strings = r.strings || [];
    const langs = {};
    for (const l of r.languages || []) langs[l.id] = l.name;
    P.put(box,
      h('div', { class: 'card pad' },
        h('h2', {}, dev.product || name),
        h('p', { class: 'muted small' }, r.date ? tr('Guardado el %s', r.date) : ''),
        h('table', { class: 'uasum' }, ...(dev.summary || []).map(([k, v]) => h('tr', {}, h('td', {}, k), h('td', {}, v)))),
        h('div', { class: 'btns' },
          h('a', { class: 'btn', href: P.fsUrl(path, true) }, tr('Bajar JSON')),
          h('a', { class: 'btn', href: P.fsUrl(DIR + '/' + txtName, true) }, tr('Bajar texto')),
          h('button', { class: 'btn red', onclick: del }, tr('Borrar')))),
      h('div', { class: 'card pad' },
        h('div', { class: 'row', style: 'padding:0' }, h('h3', { class: 'grow' }, tr('Descriptores')),
          h('button', { class: 'btn', onclick: () => { open = !open; drawTree(); } }, tr('Abrir o cerrar todo'))),
        treeBox),
      strings.length ? h('div', { class: 'card pad' }, h('h3', {}, tr('Textos')),
        h('table', { class: 'uasum' }, ...strings.map(s => h('tr', {}, h('td', {}, String(s.index)), h('td', {}, langs[s.lang] || s.lang), h('td', {}, s.text))))) : null,
      ...(r.hid || []).map(x => h('div', { class: 'card pad' },
        h('h3', {}, tr('HID, interfaz %d', x.interface) + (x.usage ? ' · ' + x.usage : '')),
        h('h4', {}, tr('Campos')), h('div', { class: 'uapre' }, x.fields),
        h('h4', {}, tr('Descriptor de reporte')), h('div', { class: 'uapre' }, x.items))));
  }).catch(e => P.put(box, h('p', { class: 'note' }, tr('No se pudo leer el informe: %s', e.message))));
}

P.registerPage({
  id: 'analizador_usb',
  name: tr('Analizador USB'),
  icon: '⌁',
  render(main) {
    css();
    const live = h('div', { class: 'uagrid' }, h('p', { class: 'muted' }, tr('Cargando…')));
    const liveNote = h('p', { class: 'muted small' });
    const reports = h('div');
    const view = h('div');
    let gone = false;

    const poll = () => P.api('usb').then(u => {
      if (gone) return;
      const all = u.devices || [];
      const ds = all.filter(d => d.class !== 9);
      const hubs = all.filter(d => d.class === 9);
      const rf = u.refused || [];
      liveNote.textContent = u.host_on === false ? tr('El host USB está apagado: se prende en Ajustes, USB.')
        : (ds.length === 1 ? tr('%d dispositivo.', 1) : tr('%d dispositivos.', ds.length))
          + (rf.length === 1 ? ' ' + tr('%d rechazado detrás de un hub.', 1) : rf.length ? ' ' + tr('%d rechazados detrás de un hub.', rf.length) : '')
          + (hubs.length === 1 ? ' ' + tr('%d hub.', 1) : hubs.length ? ' ' + tr('%d hubs.', hubs.length) : '');
      /* by pins; on each, the hubs first, then the devices, then the refused ones */
      const order = (x) => (x.pins === '21/23' ? 0 : 1000) + (x.why ? 900 : x.class === 9 ? 0 : 100) + (x.hub_port || 0);
      const cards = all.concat(rf).sort((a, b) => order(a) - order(b))
        .map(x => x.why ? refusedCard(x) : x.class === 9 ? hubCard(x) : devCard(x));
      P.put(live, ...(cards.length ? cards : [h('p', { class: 'muted' }, tr('No hay nada enchufado.'))]));
    }).catch(e => P.put(live, h('p', { class: 'note' }, e.message)));

    const list = () => P.fsList(DIR).then(fl => {
      const js = fl.filter(f => !f.dir && /\.json$/.test(f.name) && !f.name.startsWith('.')).sort((a, b) => b.mtime - a.mtime);
      if (!js.length) {
        P.put(reports, h('p', { class: 'muted' }, tr('Todavía no hay informes. En la placa, en un dispositivo, tocá el botón de guardar.')));
        return;
      }
      P.put(reports, ...js.map(f => h('div', { class: 'uarep', onclick: () => showReport(view, f.name, () => { P.put(view); list(); }) },
        h('div', { class: 'grow' }, f.name.replace(/\.json$/, '')),
        h('span', { class: 'muted small' }, P.fmtDate(f.mtime) + ' · ' + P.fmtBytes(f.size)))));
    }).catch(e => P.toast(e.message, true));

    P.put(main,
      h('h1', {}, tr('Analizador USB')),
      h('div', { class: 'card pad' },
        h('div', { class: 'row', style: 'padding:0' }, h('h3', { class: 'grow' }, tr('En el host ahora')),
          h('button', { class: 'btn', onclick: () => P.openApp(APP_ID).then(() => P.toast(tr('Abierta en la placa'))).catch(e => P.toast(e.message, true)) },
            tr('Abrir en la placa'))),
        liveNote, live),
      h('div', { class: 'card pad' }, h('h3', {}, tr('Informes guardados')), reports),
      view);
    poll();
    list();
    const t = setInterval(poll, 3000);
    return () => { gone = true; clearInterval(t); };
  },
});
