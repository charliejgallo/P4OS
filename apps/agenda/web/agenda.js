/*
 * P4OS - Agenda's page in the portal: the week, the month, tasks and
 * birthdays with a keyboard and a big screen.
 *
 * Everything that thinks is in the board (apps/agenda/main/agd_portal.c):
 * this asks "what happens between these two days" and draws it, and what
 * is written goes back as the editor's fields. Days are numbers (since
 * 1970) and times minutes of the board's clock, so the browser's own zone
 * never gets in the way.
 *
 * A subscription's address only goes to the board: nothing brings it back.
 */
const P = window.P4OS;
const { h, put, api, toast } = P;
const tr = P.tr || ((s, ...a) => { let i = 0; return s.replace(/%[sd]/g, () => a[i++]); });
const N_ = s => s;

const APP = 'aos.agenda';
const LIVE = 'live?app=' + APP;
const WEB = '/data/agenda/web';
const ONLY = 0, FOLLOWING = 1, ALL = 2;
const HH = 44;                          // an hour's height in the week

if (!document.getElementById('css-agenda')) {
  const st = document.createElement('style');
  st.id = 'css-agenda';
  st.textContent = `
.agout { container-type: inline-size; }
.agwrap { display: grid; grid-template-columns: 230px minmax(0, 1fr); gap: 14px; align-items: start; }
.agtop { display: flex; flex-wrap: wrap; gap: 6px; align-items: center; margin: 0 0 12px; }
.agtop h2 { margin: 0 8px; font-size: 18px; flex: 1; min-width: 200px; text-transform: none; color: inherit; letter-spacing: 0; }
.agform h2 { font-size: 20px; text-transform: none; color: inherit; letter-spacing: 0; }
.agtabs { display: flex; gap: 4px; background: var(--card2); border-radius: 12px; padding: 3px; }
.agtabs button { border: 0; background: none; color: inherit; font: inherit; padding: 6px 12px; border-radius: 9px; cursor: pointer; }
.agtabs button.on { background: var(--accent); color: #fff; }
.agcal { display: flex; align-items: center; gap: 8px; padding: 6px 4px; }
.agcal .agn { flex: 1; min-width: 0; cursor: pointer; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
.agcal small { display: block; color: var(--dim); font-size: 12px; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
.agcal small.bad { color: var(--orange); }
.agcal input { width: 17px; height: 17px; flex: none; }
.agside h3 { font-size: 13px; color: var(--dim); font-weight: 600; margin: 14px 0 4px; } .agside h3:first-child { margin-top: 0; }
.agside .btns { display: grid; gap: 6px; margin-top: 14px; }
.agmonth { display: grid; grid-template-columns: repeat(7, minmax(0, 1fr)); border-top: 1px solid var(--line); border-left: 1px solid var(--line); }
.agwd { color: var(--dim); font-size: 12px; text-align: center; padding: 6px 0; border-right: 1px solid var(--line); border-bottom: 1px solid var(--line); }
.agday { min-height: 104px; padding: 4px; border-right: 1px solid var(--line); border-bottom: 1px solid var(--line); cursor: pointer; }
.agday:hover { background: var(--card2); } .agday.out .agdn { opacity: .4; }
.agdn { font-size: 13px; display: inline-block; min-width: 22px; line-height: 22px; text-align: center; border-radius: 11px; }
.agtoday { background: var(--red); color: #fff; }
.agev { border-radius: 6px; color: #fff; font-size: 12px; line-height: 18px; padding: 0 6px; margin: 2px 0; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; cursor: pointer; }
.agev:hover { filter: brightness(1.15); } .agmore { font-size: 12px; color: var(--dim); padding: 0 6px; }
.agwhead, .agall { display: grid; grid-template-columns: 48px repeat(7, minmax(0, 1fr)); }
.agwhead div { text-align: center; padding: 4px 0; font-size: 13px; }
.agall > div { min-height: 24px; border-left: 1px solid var(--line); padding: 0 2px; cursor: pointer; } .agall > div:first-child { border: 0; }
.aghours { height: 66vh; overflow-y: auto; scrollbar-width: none; border-top: 1px solid var(--line); position: relative; }
.aggrid { position: relative; height: ${24 * HH}px; margin-left: 48px; background: repeating-linear-gradient(var(--line) 0 1px, transparent 1px ${HH}px); cursor: pointer; }
.aggrid .agcol { position: absolute; top: 0; bottom: 0; border-left: 1px solid var(--line); }
.aggrid .agev { position: absolute; margin: 0; white-space: normal; line-height: 15px; padding: 2px 5px; border: 1px solid var(--card); box-sizing: border-box; }
.aghn { position: absolute; left: 0; width: 40px; text-align: right; font-size: 11px; color: var(--dim); }
.agnow { position: absolute; height: 2px; background: var(--red); z-index: 3; pointer-events: none; }
.agt { display: flex; align-items: center; gap: 10px; padding: 9px 6px; border-bottom: 1px solid var(--line); }
.agt input[type=checkbox] { width: 20px; height: 20px; flex: none; }
.agt .agn { flex: 1; min-width: 0; cursor: pointer; } .agt small { color: var(--dim); display: block; } .agt small.late { color: var(--red); }
.agt.done .agn { color: var(--dim); text-decoration: line-through; } .agt .agp { color: var(--orange); font-weight: 700; }
.agsec { color: var(--dim); font-size: 13px; margin: 16px 0 2px; font-weight: 600; }
.agmodal { position: fixed; inset: 0; background: #0009; display: flex; align-items: flex-start; justify-content: center; z-index: 50; overflow: auto; padding: 4vh 12px; }
.agform { width: min(560px, 100%); box-sizing: border-box; }
.agform label { display: block; color: var(--dim); font-size: 13px; margin: 10px 0 4px; }
.agform input:not([type=checkbox]):not([type=color]), .agform select, .agform textarea, .agquick { width: 100%; box-sizing: border-box; padding: 8px 10px; border-radius: 10px; border: 1px solid var(--line); background: var(--card2); color: inherit; font: inherit; }
.agform textarea { min-height: 90px; } .agform .agr { display: flex; gap: 8px; align-items: center; flex-wrap: wrap; } .agform .agr > * { width: auto !important; flex: 0 1 auto; } .agform .agr > .grow { flex: 1; }
.agform .agchk { display: flex; gap: 8px; align-items: center; color: inherit; font-size: 15px; }
.agdots { display: flex; gap: 6px; flex-wrap: wrap; } .agdots button { width: 28px; height: 28px; border-radius: 14px; border: 2px solid transparent; cursor: pointer; padding: 0; } .agdots button.on { border-color: var(--accent); outline: 2px solid var(--card); outline-offset: -4px; }
.agwds button { min-width: 42px; } .agwds button.on { background: var(--accent); color: #fff; }
.agwarn { border-left: 3px solid var(--orange); padding: 6px 10px; margin: 0 0 12px; background: var(--card); border-radius: 8px; font-size: 14px; }
@container (max-width: 820px) {
  .agwrap { grid-template-columns: minmax(0, 1fr); } .agside { order: 2; }
  .agday { min-height: 64px; } .agday .agev { font-size: 10px; padding: 0 3px; }
}
`;
  document.head.append(st);
}

/* ---- days ------------------------------------------------------------------------------------------ */

const WD = [N_('lun'), N_('mar'), N_('mié'), N_('jue'), N_('vie'), N_('sáb'), N_('dom')];
const WDL = [N_('lunes'), N_('martes'), N_('miércoles'), N_('jueves'), N_('viernes'), N_('sábado'), N_('domingo')];
const MON = [N_('enero'), N_('febrero'), N_('marzo'), N_('abril'), N_('mayo'), N_('junio'), N_('julio'), N_('agosto'), N_('septiembre'), N_('octubre'), N_('noviembre'), N_('diciembre')];
const RWD = ['MO', 'TU', 'WE', 'TH', 'FR', 'SA', 'SU'];

const civil = d => { const x = new Date(d * 864e5); return [x.getUTCFullYear(), x.getUTCMonth() + 1, x.getUTCDate()]; };
const days = (y, m, d) => Math.round(Date.UTC(y, m - 1, d) / 864e5);
const wday = d => ((d % 7) + 10) % 7;           // 0 Monday; 1970-01-01 was a Thursday
const p2 = n => String(n).padStart(2, '0');
const hm = m => p2(Math.floor(m / 60)) + ':' + p2(m % 60);
const iso = d => civil(d).map((v, i) => String(v).padStart(i ? 2 : 4, '0')).join('-');
const uniso = s => { const [y, m, d] = s.split('-').map(Number); return days(y, m, d); };
const unhm = s => { const [a, b] = s.split(':').map(Number); return a * 60 + b; };
const cap = s => s.charAt(0).toUpperCase() + s.slice(1);
/* the order of the words is the language's */
const fill = (t, d) => { const [y, m, n] = civil(d); return t.replace('{D}', tr(WDL[wday(d)])).replace('{S}', tr(WD[wday(d)])).replace('{d}', n).replace('{m}', tr(MON[m - 1])).replace('{y}', y); };

/* ---- the board ------------------------------------------------------------------------------------- */

let seq = Math.floor(Math.random() * 1e6) * 100;
const nap = ms => new Promise(r => setTimeout(r, ms));

/* Says a line and waits for its answer: under 'key', or the word "ok" */
async function once(line, key, ms) {
  const n = ++seq;
  await api(LIVE, { method: 'POST', body: n + ' ' + line });
  const end = Date.now() + ms;
  let step = 60;
  while (Date.now() < end) {
    await nap(step);
    step = Math.min(step * 1.5, 500);
    if (key) {
      const v = await api(LIVE + '&key=' + key).catch(() => null);
      if (v && v.n === n) return v;
    }
    const v = (await api(LIVE + '&key=ack').catch(() => [])).find(x => x.n === n);
    if (v && !v.ok) throw new Error(v.why || tr('No se pudo'));
    if (v && !key) return v;
  }
  return null;
}

/* A question may be asked again (another page's answer can take its
 * place); what changes something, never */
async function ask(line, key, ms = 15000) {
  const v = await once(line, key, key && key !== 'export' ? Math.min(ms, 5000) : ms) || (key && key !== 'export' && ms > 5000 ? await once(line, key, ms) : null);
  if (!v) throw new Error(tr('La placa no contestó'));
  return v;
}

/* Asks one thing at a time: the answers share their place */
let turn = Promise.resolve();
const say = (...a) => { const r = turn.then(() => ask(...a)); turn = r.catch(() => {}); return r; };

P.registerPage({
  id: 'agenda', name: tr('Agenda'), icon: '▤', render(main) {
    let S = null, tab = 'week', day = 0, alive = true, drawn = '', scrolled = null, q = '', modal = null;
    const side = h('div', { class: 'card pad agside' });
    const body = h('div', { class: 'card pad' });
    const top = h('div', { class: 'agtop' });
    const warn = h('div');
    const wrap = h('div', { class: 'agwrap' }, side, body);
    put(main, h('div', { class: 'agout' }, h('h1', {}, tr('Agenda')), warn, top, wrap));

    const calOf = i => S.cals[i] || { color: '888888', name: '' };
    const color = e => '#' + (e.col || calOf(e.c).color);
    const paint = e => `background: color-mix(in srgb, ${color(e)} 72%, #000)`;
    const ok = async (line, msg) => {
      try { const v = await say(line); if (msg) toast(msg); await reload(); return v; } catch (e) { toast(e.message, true); return null; }
    };
    const refOf = e => `${e.w} ${e.x || 0} ${calOf(e.c).file} ${e.u}`;

    /* ---- the frame ---- */

    function drawTop() {
      const T = [['week', tr('Semana')], ['month', tr('Mes')], ['tasks', tr('Tareas')], ['bdays', tr('Cumpleaños')]];
      const dated = tab === 'week' || tab === 'month';
      let title = '';
      if (tab === 'week') {
        const a = day - (wday(day) - S.wkst + 7) % 7;
        title = civil(a)[1] === civil(a + 6)[1] ? fill(tr('{a} - {d} de {m} de {y}').replace('{a}', civil(a)[2]), a + 6) : fill(tr('{d} de {m}'), a) + ' - ' + fill(tr('{d} de {m} de {y}'), a + 6);
      } else if (tab === 'month') title = cap(fill(tr('{m} de {y}'), day));
      else if (tab === 'find') title = tr('Buscar');
      else title = T.find(t => t[0] === tab)[1];
      const step = n => {
        if (tab === 'week') day += 7 * n;
        else { let [y, m] = civil(day); m += n; if (m < 1) { m = 12; y--; } if (m > 12) { m = 1; y++; } day = days(y, m, 1); }
        reload();
      };
      const search = h('input', { type: 'search', class: 'agquick', placeholder: tr('Buscar'), value: q, style: 'width:120px' });
      search.addEventListener('change', () => { q = search.value.trim(); tab = q.length > 1 ? 'find' : 'week'; reload(); });
      put(top,
        h('div', { class: 'agtabs' }, ...T.map(([k, n]) => h('button', { class: k === tab ? 'on' : '', onclick: () => { tab = k; q = ''; reload(); } }, n))),
        dated ? h('button', { class: 'btn', onclick: () => step(-1) }, '‹') : null,
        dated ? h('button', { class: 'btn', onclick: () => { day = S.today; scrolled = null; reload(); } }, tr('Hoy')) : null,
        dated ? h('button', { class: 'btn', onclick: () => step(1) }, '›') : null,
        h('h2', {}, title), search,
        h('button', { class: 'btn pri', onclick: () => tab === 'tasks' ? edit({ task: true }) : tab === 'bdays' ? edit({ bday: true }) : edit({ d0: tab === 'find' ? S.today : day }) }, '+ ' + tr('Nuevo')));
      put(warn, ...S.mute.map(m => h('div', { class: 'agwarn' }, m)), S.nocard ? h('div', { class: 'agwarn' }, tr('No hay tarjeta: lo que agregues se pierde al cerrar.')) : null);
    }

    function drawSide() {
      const kids = [];
      const row = c => h('div', { class: 'agcal' },
        h('input', { type: 'checkbox', style: `accent-color:#${c.color}`, ...(c.visible ? { checked: '' } : {}), onchange: e => ok(`calset ${c.file} visible ${e.target.checked ? 1 : 0}`) }),
        h('div', { class: 'agn', title: tr('Cambiar'), onclick: () => editCal(c) }, c.name, c.sub ? h('small', { class: c.bad ? 'bad' : '' }, c.status) : null));
      const group = (name, list) => { if (list.length) kids.push(h('h3', {}, name), ...list.map(row)); };
      group(tr('Calendarios'), S.cals.filter(c => !c.sub && c.kind === 0));
      group(tr('Tareas'), S.cals.filter(c => !c.sub && c.kind === 1));
      group(tr('Cumpleaños'), S.cals.filter(c => !c.sub && c.kind === 2));
      group(tr('De afuera, sólo lectura'), S.cals.filter(c => c.sub));
      const pick = h('input', { type: 'file', accept: '.ics,.vcf,text/calendar,text/vcard', style: 'display:none' });
      pick.addEventListener('change', () => pick.files[0] && importFile(pick.files[0]));
      kids.push(h('div', { class: 'btns' }, pick,
        h('button', { class: 'btn', onclick: () => editCal(null) }, tr('Calendario o lista')),
        h('button', { class: 'btn', onclick: subscribe }, tr('Suscribirse')),
        h('button', { class: 'btn', onclick: () => pick.click() }, tr('Importar (.ics, .vcf)')),
        h('button', { class: 'btn', onclick: () => exportCal('-', 'agenda') }, tr('Exportar todo (.ics)'))));
      put(side, ...kids);
    }

    /* ---- the week ---- */

    /* Beside each other when they overlap, as the board does */
    function columns(l) {
      l.sort((x, y) => x.a - y.a || y.z - x.z);
      let group = [], end = -1;
      const close = () => { const n = Math.max(0, ...group.map(g => g.col)) + 1; group.forEach(g => { g.of = n; }); group = []; };
      for (const e of l) {
        if (e.a >= end) { close(); end = -1; }
        const used = new Set(group.filter(g => g.z > e.a).map(g => g.col));
        e.col = 0; while (used.has(e.col)) e.col++;
        group.push(e); end = Math.max(end, e.z);
      }
      close();
      return l;
    }

    const tip = e => (e.ad ? '' : hm(e.m0) + ' - ' + hm(e.m1) + '  ') + e.t + (e.p ? '\n' + e.p : '');
    const label = e => (e.t || tr('Sin título')) + (e.age > 0 ? ' (' + e.age + ')' : '');
    const long = e => e.ad || e.d1 > e.d0 + 1 || (e.d1 > e.d0 && e.m1 >= e.m0);

    async function drawWeek() {
      const a = day - (wday(day) - S.wkst + 7) % 7;
      const v = await say(`range ${a} ${a + 6}`, 'range');
      if (!alive) return;
      const head = h('div', { class: 'agwhead' }, h('div'), ...[...Array(7).keys()].map(i => h('div', {}, tr(WD[wday(a + i)]) + ' ', h('span', { class: 'agdn' + (a + i === S.today ? ' agtoday' : '') }, civil(a + i)[2]))));
      const all = h('div', { class: 'agall' }, h('div'));
      for (let i = 0; i < 7; i++) all.append(h('div', { onclick: ev => { if (ev.target === ev.currentTarget) edit({ d0: a + i, ad: true }); } },
        ...v.rows.filter(e => long(e) && e.d0 <= a + i && e.d1 >= a + i).map(e => h('div', { class: 'agev', style: paint(e), title: tip(e), onclick: () => openEv(e) }, label(e)))));
      const grid = h('div', { class: 'aggrid' });
      for (let i = 0; i < 7; i++) {
        grid.append(h('div', { class: 'agcol', style: `left:${i * 100 / 7}%;width:${100 / 7}%`, onclick: ev => edit({ d0: a + i, m0: Math.floor(ev.offsetY / HH * 2) * 30 }) }));
        const l = v.rows.filter(e => !long(e) && e.d0 <= a + i && e.d1 >= a + i).map(e => {
          const s = e.d0 < a + i ? 0 : e.m0, z = e.dz > a + i ? 1440 : e.m1;
          return { e, a: Math.min(s, 1410), z: Math.max(z, Math.min(s, 1410) + 26) };
        });
        for (const x of columns(l)) grid.append(h('div', { class: 'agev', title: tip(x.e), onclick: () => openEv(x.e),
          style: `${paint(x.e)};top:${x.a * HH / 60}px;height:${(x.z - x.a) * HH / 60 - 1}px;left:calc(${(i + x.col / x.of) * 100 / 7}% + 2px);width:calc(${100 / 7 / x.of}% - 3px)` }, h('b', {}, label(x.e)), ' ', x.e.p || ''));
      }
      if (S.today >= a && S.today < a + 7) grid.append(h('div', { class: 'agnow', style: `top:${S.min * HH / 60}px;left:${(S.today - a) * 100 / 7}%;width:${100 / 7}%` }));
      const hours = h('div', { class: 'aghours' }, grid, ...[...Array(23).keys()].map(i => h('div', { class: 'aghn', style: `top:${(i + 1) * HH - 8}px` }, p2(i + 1))));
      hours.addEventListener('scroll', () => { scrolled = hours.scrollTop; });
      put(body, head, all, hours);
      const first = Math.min(8 * 60, ...v.rows.filter(e => !long(e)).map(e => e.m0));
      hours.scrollTop = scrolled === null ? Math.max(0, first - 30) * HH / 60 : scrolled;
    }

    /* ---- the month ---- */

    async function drawMonth() {
      const [y, m] = civil(day), first = days(y, m, 1), a = first - (wday(first) - S.wkst + 7) % 7;
      const next = m === 12 ? days(y + 1, 1, 1) : days(y, m + 1, 1), n = Math.ceil((next - a) / 7) * 7;
      const v = await say(`range ${a} ${a + n - 1}`, 'range');
      if (!alive) return;
      const g = h('div', { class: 'agmonth' }, ...[...Array(7).keys()].map(i => h('div', { class: 'agwd' }, tr(WD[wday(a + i)]))));
      for (let d = a; d < a + n; d++) {
        const l = v.rows.filter(e => e.d0 <= d && e.d1 >= d), cut = l.length > 4 ? 3 : 4;
        g.append(h('div', { class: 'agday' + (d < first || d >= next ? ' out' : ''), onclick: () => edit({ d0: d }) },
          h('span', { class: 'agdn' + (d === S.today ? ' agtoday' : '') }, civil(d)[2]),
          ...l.slice(0, cut).map(e => h('div', { class: 'agev', style: paint(e), title: tip(e), onclick: ev => { ev.stopPropagation(); openEv(e); } }, (e.ad || e.d0 < d ? '' : hm(e.m0) + ' ') + label(e))),
          l.length > cut ? h('div', { class: 'agmore', onclick: ev => { ev.stopPropagation(); day = d; tab = 'week'; reload(); } }, tr('%d más', l.length - cut)) : null));
      }
      put(body, g, v.more ? h('div', { class: 'note' }, tr('Hay demasiados eventos: no entran todos.')) : null);
    }

    /* ---- lists ---- */

    const dayText = d => d === S.today ? tr('Hoy') : d === S.today + 1 ? tr('Mañana') : d === S.today - 1 ? tr('Ayer') : cap(fill(civil(d)[0] === civil(S.today)[0] ? tr('{D} {d} de {m}') : tr('{D} {d} de {m} de {y}'), d));

    async function drawTasks() {
      const v = await say('tasks', 'tasks');
      if (!alive) return;
      const vis = v.rows.filter(t => calOf(t.c).visible);
      const todo = vis.filter(t => !t.done), done = vis.filter(t => t.done).sort((x, y) => y.at - x.at);
      const D = t => t.d === undefined ? 1e9 : t.d;
      todo.sort((x, y) => D(x) - D(y) || (x.m ?? -1) - (y.m ?? -1) || (x.prio || 10) - (y.prio || 10));
      const quick = h('input', { class: 'agquick', placeholder: tr('Agregar una tarea') });
      quick.addEventListener('keydown', async e => {
        if (e.key !== 'Enter' || !quick.value.trim()) return;
        const t = quick.value.trim();
        quick.value = '';
        await send({ isnew: 1, task: 1, t });
        const again = body.querySelector('.agquick');
        if (again) again.focus();
      });
      const row = t => {
        const late = !t.done && t.d !== undefined && (t.d < S.today || (t.d === S.today && t.m >= 0 && t.m < S.min));
        return h('div', { class: 'agt' + (t.done ? ' done' : '') },
          h('input', { type: 'checkbox', style: `accent-color:${color(t)}`, ...(t.done ? { checked: '' } : {}), ...(calOf(t.c).sub ? { disabled: '' } : {}), onchange: () => ok(`done ${t.done ? 0 : 1} ${calOf(t.c).file} ${t.u}`) }),
          h('div', { class: 'agn', onclick: () => openEv(t) }, t.t || tr('Sin título'), t.d === undefined ? null : h('small', { class: late ? 'late' : '' }, dayText(t.d) + (t.m >= 0 ? ', ' + hm(t.m) : '') + (t.r ? ' ↻' : ''))),
          t.prio && !t.done ? h('span', { class: 'agp' }, t.prio < 5 ? '!!!' : t.prio === 5 ? '!!' : '!') : null);
      };
      const SEC = [tr('Atrasadas'), tr('Hoy'), tr('Esta semana'), tr('Más adelante'), tr('Sin fecha')];
      const kids = [quick];
      let sec = -1;
      for (const t of todo) {
        const d = D(t), s = d < S.today ? 0 : d === S.today ? 1 : d <= S.today + 7 ? 2 : d < 1e9 ? 3 : 4;
        if (s !== sec) kids.push(h('div', { class: 'agsec' }, SEC[sec = s]));
        kids.push(row(t));
      }
      if (!todo.length) kids.push(h('p', { class: 'muted' }, done.length ? tr('Está todo hecho.') : tr('No hay tareas.')));
      if (done.length) kids.push(h('details', {}, h('summary', { class: 'agsec', style: 'cursor:pointer' }, tr('Hechas (%d)', done.length)), ...done.slice(0, 100).map(row)));
      put(body, ...kids);
    }

    async function drawBdays() {
      const v = await say('bdays', 'bdays');
      if (!alive) return;
      v.rows.sort((x, y) => x.d - y.d || x.t.localeCompare(y.t));
      put(body, ...v.rows.map(b => h('div', { class: 'agt' }, h('div', { class: 'agn', onclick: () => openEv(b) }, b.t, h('small', {}, b.age > 0 ? tr('%s: cumple %d', dayText(b.d), b.age) : dayText(b.d))),
        h('span', { class: b.d - S.today < 8 ? 'agp' : 'muted' }, b.d === S.today ? tr('¡Hoy!') : b.d === S.today + 1 ? tr('Mañana') : tr('en %d días', b.d - S.today)))),
      v.rows.length ? null : h('p', { class: 'muted' }, tr('Agregá los cumpleaños de a uno, o importá un archivo de contactos (.vcf) exportado del teléfono.')));
    }

    async function drawFind() {
      const v = await say('find ' + q, 'find');
      if (!alive) return;
      const next = v.rows.filter(e => e.d1 >= S.today), past = v.rows.filter(e => e.d1 < S.today).reverse();
      const row = e => h('div', { class: 'agt' }, h('span', { style: `width:8px;height:32px;border-radius:4px;background:${color(e)}` }),
        h('div', { class: 'agn', onclick: () => openEv(e) }, label(e), h('small', {}, dayText(e.d0) + (e.ad ? '' : ', ' + hm(e.m0)) + (e.p ? ' · ' + e.p : ''))));
      put(body, ...next.slice(0, 100).map(row), past.length ? h('div', { class: 'agsec' }, tr('Ya pasaron')) : null, ...past.slice(0, 100).map(row), v.rows.length ? null : h('p', { class: 'muted' }, tr('Nada con ese texto.')));
    }

    /* ---- the forms ---- */

    function close() { if (modal) modal.remove(); modal = null; }
    function show(title, kids, btns) {
      close();
      modal = h('div', { class: 'agmodal', onmousedown: e => { if (e.target === modal && !modal.dirty) close(); } },
        h('div', { class: 'card pad agform' }, h('h2', { style: 'margin-top:0' }, title), ...kids, h('div', { class: 'btns', style: 'margin-top:16px' }, ...btns, h('button', { class: 'btn', onclick: close }, tr('Cancelar')))));
      modal.addEventListener('input', () => { modal.dirty = true; });
      modal.addEventListener('keydown', e => { if (e.key === 'Escape') close(); });
      main.append(modal);
      const f = modal.querySelector('input:not([type=checkbox])');
      if (f) f.focus();
    }

    /* What was written goes by a file: it can be longer than a message */
    async function send(o) {
      const path = `${WEB}/put-${++seq}.json`;
      try {
        await P.fsPut(path, JSON.stringify(o));
        await say('put ' + path);
        await reload();
        return true;
      } catch (e) { toast(e.message, true); return false; }
    }

    async function openEv(e) {
      try {
        const v = await say('get ' + refOf(e), 'event');
        if (v.ro) see(v); else edit(v);
      } catch (x) { toast(x.message, true); }
    }

    function see(v) {
      const c = S.cals.find(x => x.file === v.file) || {};
      const when = v.ad ? dayText(v.d0) + (v.d1 > v.d0 ? ' - ' + dayText(v.d1) : '') : `${dayText(v.d0)}, ${hm(v.m0)} - ${v.d1 > v.d0 ? dayText(v.d1) + ', ' : ''}${hm(v.m1)}`;
      show(v.t || tr('Sin título'), [h('p', {}, when), v.rule ? h('p', { class: 'muted' }, cap(v.rule.text)) : null, v.p ? h('p', {}, v.p) : null,
        /^https?:/.test(v.url) ? h('p', {}, h('a', { href: v.url, target: '_blank', rel: 'noopener noreferrer' }, v.url)) : null,
        v.notes ? h('p', { style: 'white-space:pre-wrap;overflow-wrap:anywhere' }, v.notes) : null, h('p', { class: 'muted' }, tr('%s, sólo lectura', c.name || ''))], []);
    }

    const dots = (now, none, cb) => {
      const box = h('div', { class: 'agdots' });
      const draw = () => put(box, ...(none ? [''] : []).concat(S.colors).map(c => h('button', { type: 'button', class: c === now ? 'on' : '', title: c ? '' : tr('El del calendario'),
        style: c ? `background:#${c}` : 'background:linear-gradient(135deg,var(--card2) 45%,var(--dim) 45% 55%,var(--card2) 55%)', onclick: () => { now = c; cb(c); draw(); } })));
      draw();
      return box;
    };

    /* One form for the three: an event, a task, a birthday */
    function edit(v) {
      const isnew = v.u === undefined;
      const task = !!v.task, bday = !!v.bday, ev = !task && !bday;
      if (isnew) {
        const m0 = v.m0 ?? (v.d0 === S.today ? Math.min(23, Math.floor(S.min / 60) + 1) * 60 : 540);
        v = { t: '', p: '', notes: '', al: [], x: 0, ad: false, dated: false, year: false, prio: 0, d0: S.today, m0, d1: v.d0 ?? S.today, m1: m0 + 60, ...v };
        if (v.m1 > 1439) { v.m1 -= 1440; v.d1++; }
        if (task) v.ad = true;
        else if (ev && S.def >= 0) v.al = [{ off: v.ad ? S.day_at * 60 : -S.def * 60 }];
      }
      const I = (type, val, extra = {}) => h('input', { type, value: val, ...extra });
      const chk = (text, on, cb) => { const i = h('input', { type: 'checkbox', ...(on ? { checked: '' } : {}), onchange: () => cb(i.checked) }); return h('label', { class: 'agchk' }, i, text); };
      const title = I('text', v.t, { placeholder: task ? tr('Qué hay que hacer') : bday ? tr('Nombre') : tr('Título'), maxlength: 190 });
      const place = I('text', v.p, { placeholder: tr('Lugar'), maxlength: 190 });
      const notes = h('textarea', { maxlength: 1900 });
      notes.value = v.notes;
      const d0 = I('date', iso(v.d0)), t0 = I('time', hm(v.m0)), d1 = I('date', iso(v.d1)), t1 = I('time', hm(v.m1));
      const mine = S.cals.filter(c => !c.sub && c.kind === (task ? 1 : bday ? 2 : 0));
      const cal = h('select', {}, ...mine.map(c => h('option', { value: c.file, ...(c.file === v.file ? { selected: '' } : {}) }, c.name)));
      const prio = h('select', {}, ...[[0, tr('Ninguna')], [9, tr('Baja')], [5, tr('Media')], [1, tr('Alta')]].map(([k, n]) => h('option', { value: k, ...((v.prio === 0 ? 0 : v.prio < 5 ? 1 : v.prio === 5 ? 5 : 9) === k ? { selected: '' } : {}) }, n)));
      let col = v.col || '';

      /* moving the start takes the end along */
      const at = (d, t) => uniso(d.value) * 1440 + unhm(t.value || '00:00');
      let len = at(d1, t1) - at(d0, t0);
      const follow = () => { if (!d0.value) return; const e = at(d0, t0) + len; d1.value = iso(Math.floor(e / 1440)); t1.value = hm(((e % 1440) + 1440) % 1440); rule.draw(); };
      d0.addEventListener('change', follow); t0.addEventListener('change', follow);
      const ends = () => { if (d1.value) len = Math.max(0, at(d1, t1) - at(d0, t0)); };
      d1.addEventListener('change', ends); t1.addEventListener('change', ends);

      /* the reminders */
      const alarms = v.al.slice();
      const BEFORE = [0, 5, 10, 15, 30, 60, 120, 1440, 2880, 10080];
      const alText = a => {
        if (a.text) return a.text;
        if (v.ad || bday) { const n = Math.round((S.day_at * 60 - a.off) / 86400); return n === 0 ? tr('El mismo día, %s', hm(S.day_at)) : n === 1 ? tr('El día anterior, %s', hm(S.day_at)) : tr('%d días antes, %s', n, hm(S.day_at)); }
        const m = -a.off / 60;
        return m === 0 ? tr('A la hora') : m < 60 ? tr('%d minutos antes', m) : m === 60 ? tr('1 hora antes') : m < 1440 ? tr('%d horas antes', m / 60) : m === 1440 ? tr('1 día antes') : tr('%d días antes', m / 1440);
      };
      const alBox = h('div');
      const drawAl = () => {
        const opts = (v.ad || bday ? [0, 1, 2, 3, 7].map(n => S.day_at * 60 - n * 86400) : BEFORE.map(m => -m * 60)).filter(o => !alarms.some(a => a.off === o));
        const add = h('select', { onchange: () => { if (add.value !== '') alarms.push({ off: +add.value }); drawAl(); } }, h('option', { value: '' }, tr('Agregar...')), ...opts.map(o => h('option', { value: o }, alText({ off: o }))));
        put(alBox, ...alarms.map((a, i) => h('div', { class: 'agr' }, h('span', { class: 'grow' }, alText(a)), h('button', { type: 'button', class: 'btn', onclick: () => { alarms.splice(i, 1); drawAl(); } }, '×'))), alarms.length < 6 ? add : null);
      };

      /* the repetition */
      const F = [0, 4, 5, 6, 7], NAME = { 4: 'DAILY', 5: 'WEEKLY', 6: 'MONTHLY', 7: 'YEARLY' };
      const R = v.rule ? { ...v.rule } : { freq: 0, every: 1, wd: 0, shape: 1, count: 0, until: 0 };
      const rule = { box: h('div'), dirty: false, draw() {
        const ch = f => { f(); rule.dirty = true; modal.dirty = true; rule.draw(); };
        if (v.x) { put(rule.box, h('p', { class: 'muted' }, tr('Cambiado sólo este día de una serie'))); return; }
        if (R.shape === 0 && !rule.dirty) {
          put(rule.box, h('p', {}, cap(R.text)), h('p', { class: 'muted' }, tr('Vino de otro calendario y acá no se puede editar: se conserva, salvo que elijas otra.')), h('button', { type: 'button', class: 'btn', onclick: () => ch(() => { R.freq = 0; R.shape = 1; }) }, tr('Cambiar')));
          return;
        }
        const T = [tr('No se repite'), tr('Por día'), tr('Por semana'), tr('Por mes'), tr('Por año')];
        const d = d0.value ? uniso(d0.value) : v.d0, dd = civil(d)[2], [y, m] = civil(d), nth = Math.floor((dd - 1) / 7) + 1;
        const last = civil((m === 12 ? days(y + 1, 1, 1) : days(y, m + 1, 1)) - 1)[2];
        const freq = h('select', { onchange: () => ch(() => { R.freq = +freq.value; R.wd = 1 << wday(d); R.shape = 1; }) }, ...F.map((f, i) => h('option', { value: f, ...(f === R.freq ? { selected: '' } : {}) }, T[i])));
        const kids = [h('div', { class: 'agr' }, freq)];
        if (R.freq) {
          const every = I('number', R.every, { min: 1, max: 99, style: 'width:70px', onchange: () => ch(() => { R.every = Math.max(1, Math.min(99, +every.value || 1)); }) });
          const unit = { 4: tr('días'), 5: tr('semanas'), 6: tr('meses'), 7: tr('años') }[R.freq];
          kids[0].append(tr('cada'), every, unit);
          if (R.freq === 5) kids.push(h('div', { class: 'agr agwds', style: 'margin-top:8px' }, ...[...Array(7).keys()].map(i => (S.wkst + i) % 7).map(i => h('button', { type: 'button', class: 'btn' + (R.wd >> i & 1 || (!R.wd && i === wday(d)) ? ' on' : ''), onclick: () => ch(() => { if (!R.wd) R.wd = 1 << wday(d); R.wd ^= 1 << i; }) }, tr(WD[i])))));
          if (R.freq === 6) {
            const ORD = [tr('El primer %s', tr(WDL[wday(d)])), tr('El segundo %s', tr(WDL[wday(d)])), tr('El tercer %s', tr(WDL[wday(d)])), tr('El cuarto %s', tr(WDL[wday(d)])), tr('El último %s', tr(WDL[wday(d)]))];
            const mode = h('select', { onchange: () => ch(() => { R.shape = +mode.value; }) }, h('option', { value: 1 }, tr('El día %d', dd)), h('option', { value: 2, ...(R.shape === 2 ? { selected: '' } : {}) }, ORD[nth - 1]), dd === last ? h('option', { value: 3, ...(R.shape === 3 ? { selected: '' } : {}) }, tr('El último día')) : null);
            kids.push(h('div', { class: 'agr', style: 'margin-top:8px' }, mode));
          }
          const how = R.count ? 2 : R.until ? 1 : 0;
          const end = h('select', { onchange: () => ch(() => { R.count = +end.value === 2 ? 10 : 0; R.until = +end.value === 1 ? d + 90 : 0; }) }, ...[tr('Sin fin'), tr('Hasta el'), tr('Esta cantidad de veces:')].map((n, i) => h('option', { value: i, ...(i === how ? { selected: '' } : {}) }, n)));
          const u = I('date', iso(R.until || d), { onchange: () => { if (u.value) ch(() => { R.until = Math.max(d, uniso(u.value)); }); } });
          const c = I('number', R.count, { min: 1, max: 999, style: 'width:80px', onchange: () => ch(() => { R.count = Math.max(1, Math.min(999, +c.value || 1)); }) });
          kids.push(h('div', { class: 'agr', style: 'margin-top:8px' }, end, how === 1 ? u : how === 2 ? c : null));
        }
        put(rule.box, ...kids);
      }, text() {
        if (v.x || (!isnew && !rule.dirty)) return '=';
        if (!R.freq) return '';
        const d = uniso(d0.value), dd = civil(d)[2], nth = Math.floor((dd - 1) / 7) + 1;
        let s = 'FREQ=' + NAME[R.freq] + ';INTERVAL=' + R.every;
        if (R.freq === 5) { const l = RWD.filter((_, i) => (R.wd || 1 << wday(d)) >> i & 1); s += ';BYDAY=' + l.join(',') + (S.wkst ? ';WKST=' + RWD[S.wkst] : ''); }
        if (R.freq === 6 && R.shape === 2) s += ';BYDAY=' + (nth === 5 ? -1 : nth) + RWD[wday(d)];
        if (R.freq === 6 && R.shape === 3) s += ';BYMONTHDAY=-1';
        if (R.count) s += ';COUNT=' + R.count;
        else if (R.until) s += ';UNTIL=' + iso(R.until).replaceAll('-', '');
        return s;
      } };

      const year = I('number', v.year ? civil(v.d0)[0] : '', { min: 1900, max: civil(S.today)[0], placeholder: tr('sin año'), style: 'width:110px' });
      const [, bm, bd] = civil(v.d0);
      const bdd = h('select', {}, ...[...Array(31).keys()].map(i => h('option', { value: i + 1, ...(i + 1 === bd ? { selected: '' } : {}) }, i + 1)));
      const bmm = h('select', {}, ...MON.map((n, i) => h('option', { value: i + 1, ...(i + 1 === bm ? { selected: '' } : {}) }, tr(n))));

      const when = h('div');
      const drawWhen = () => {
        if (bday) { put(when, h('label', {}, tr('Fecha')), h('div', { class: 'agr' }, bdd, bmm, year)); return; }
        const re = f => on => { f(on); drawWhen(); drawAl(); };
        if (task) {
          put(when, chk(tr('Con fecha'), v.dated, re(on => { v.dated = on; if (!on) alarms.length = 0; })),
            v.dated ? chk(tr('Con hora'), !v.ad, re(on => { v.ad = !on; alarms.splice(0, 9, ...(on ? [{ off: 0 }] : [])); })) : null,
            v.dated ? h('label', {}, tr('Vence')) : null, v.dated ? h('div', { class: 'agr' }, d0, v.ad ? null : t0) : null,
            v.dated ? h('label', {}, tr('Repetición')) : null, v.dated ? rule.box : null, v.dated ? h('label', {}, tr('Recordatorios')) : null, v.dated ? alBox : null);
          return;
        }
        put(when, chk(tr('Todo el día'), v.ad, re(on => { v.ad = on; alarms.splice(0, 9, ...(S.def >= 0 ? [{ off: on ? S.day_at * 60 : -S.def * 60 }] : [])); })),
          h('label', {}, tr('Empieza')), h('div', { class: 'agr' }, d0, v.ad ? null : t0), h('label', {}, tr('Termina')), h('div', { class: 'agr' }, d1, v.ad ? null : t1),
          h('label', {}, tr('Repetición')), rule.box);
      };

      const save = async scope => {
        if (!bday && (!d0.value || !d1.value || !t0.value || !t1.value)) { toast(tr('Falta la fecha'), true); return; }
        let day0 = bday ? 0 : uniso(d0.value);
        if (bday) {
          const y = +year.value || 0;
          day0 = days(y || 2000, +bmm.value, +bdd.value);
          if (civil(day0)[2] !== +bdd.value) { toast(tr('Ese mes no tiene ese día'), true); return; }
        }
        const o = { isnew: isnew ? 1 : 0, task: task ? 1 : 0, bday: bday ? 1 : 0, u: v.u || '', w: String(v.w || 0), x: v.x, from: v.file || '', file: cal.value || '', scope, t: title.value, p: place.value, notes: notes.value,
          ad: v.ad ? 1 : 0, dated: v.dated ? 1 : 0, year: bday && +year.value ? 1 : 0, d0: day0, d1: bday || task ? day0 : uniso(d1.value), m0: unhm(t0.value), m1: unhm(t1.value), prio: +prio.value, col: col || '0',
          alkeep: alarms.some(a => a.keep) ? 1 : 0, al: alarms.filter(a => !a.keep).map(a => a.off).join(','), rrule: bday ? '=' : rule.text() };
        if (await send(o)) { close(); toast(tr('Guardado')); }
      };
      const which = (text, cb, from) => show(text, [], [[ONLY, tr('Sólo este')], [FOLLOWING, tr('Este y los siguientes')], [ALL, tr('Todos')]].slice(from).map(([k, n]) => h('button', { class: 'btn', onclick: () => cb(k) }, n)));
      const series = !isnew && ev && v.series;
      const drop = async scope => { if (await ok(`del ${scope} ${v.w} ${v.x} ${v.file} ${v.u}`, tr('Borrado')) !== null) close(); };

      rule.draw(); drawAl(); drawWhen();
      show(isnew ? (task ? tr('Nueva tarea') : bday ? tr('Nuevo cumpleaños') : tr('Nuevo evento')) : task ? tr('Tarea') : bday ? tr('Cumpleaños') : tr('Evento'), [
        title, ev ? h('div', { style: 'margin-top:8px' }, place) : null, when,
        task ? h('label', {}, tr('Prioridad')) : null, task ? prio : null,
        mine.length > 1 ? h('label', {}, task ? tr('Lista') : tr('Calendario')) : null, mine.length > 1 ? cal : null,
        task ? null : h('label', {}, tr('Recordatorios')), task ? null : alBox,
        h('label', {}, tr('Notas')), notes, ev ? h('label', {}, tr('Color')) : null, ev ? dots(col, true, c => { col = c; modal.dirty = true; }) : null,
      ], [
        h('button', { class: 'btn pri', onclick: () => (series && !v.x && cal.value === v.file ? which(tr('Se repite. ¿Cuáles cambiar?'), save, rule.dirty ? 1 : 0) : save(v.x ? ONLY : ALL)) }, tr('Guardar')),
        isnew ? null : h('button', { class: 'btn red', onclick: () => { if (series) which(tr('Se repite. ¿Cuáles borrar?'), drop, 0); else if (confirm(tr('¿Borrar "%s"?', v.t))) drop(ALL); } }, tr('Borrar')),
      ]);
    }

    /* ---- the calendars ---- */

    function editCal(c) {
      let col = c ? c.color : S.colors[S.cals.length % 10];
      const name = h('input', { type: 'text', value: c ? c.name : '', maxlength: 60, placeholder: tr('Nombre') });
      const kind = h('select', {}, h('option', { value: 0 }, tr('Calendario')), h('option', { value: 1 }, tr('Lista de tareas')));
      const kids = [name, c ? null : h('label', {}, tr('Tipo')), c ? null : kind, h('label', {}, tr('Color')), dots(col, false, x => { col = x; modal.dirty = true; })];
      let quiet = null, every = null;
      if (c) {
        quiet = h('input', { type: 'checkbox', ...(c.quiet ? {} : { checked: '' }) });
        kids.push(h('label', { class: 'agchk' }, quiet, tr('Sus recordatorios suenan')));
      }
      if (c && c.sub) {
        every = h('select', {}, ...[[30, tr('Cada %d minutos', 30)], [60, tr('Cada hora')], [120, tr('Cada %d horas', 2)], [360, tr('Cada %d horas', 6)], [720, tr('Cada %d horas', 12)], [1440, tr('Una vez por día')]].map(([k, n]) => h('option', { value: k, ...(k === c.every ? { selected: '' } : {}) }, n)));
        kids.push(h('label', {}, tr('Actualizar')), every, h('p', { class: 'muted small' }, c.host + ' · ' + c.status));
      }
      const save = async () => {
        const n = name.value.trim();
        if (!n) { toast(tr('Falta el nombre'), true); return; }
        try {
          if (!c) await say(`calnew ${kind.value} ${col} ${n}`);
          else {
            if (n !== c.name) await say(`calset ${c.file} name ${n}`);
            if (col !== c.color) await say(`calset ${c.file} color ${col}`);
            if (quiet.checked === c.quiet) await say(`calset ${c.file} quiet ${quiet.checked ? 0 : 1}`);
            if (every && +every.value !== c.every) await say(`calset ${c.file} every ${every.value}`);
          }
          close();
          await reload();
        } catch (e) { toast(e.message, true); }
      };
      show(c ? c.name : tr('Calendario o lista'), kids, [
        h('button', { class: 'btn pri', onclick: save }, tr('Guardar')),
        c && c.sub ? h('button', { class: 'btn', onclick: () => { ok('update ' + c.file, tr('Actualizando...')); close(); } }, tr('Actualizar ahora')) : null,
        c ? h('button', { class: 'btn', onclick: () => exportCal(c.file, c.name) }, tr('Exportar')) : null,
        c ? h('button', { class: 'btn red', onclick: () => { if (confirm(c.sub ? tr('¿Dejar de seguir "%s"? No cambia nada en el calendario de afuera.', c.name) : tr('¿Borrar "%s" con todo lo que tiene (%d)?', c.name, c.count))) { ok('caldel ' + c.file); close(); } } }, c.sub ? tr('Dejar de seguir') : tr('Borrar')) : null,
      ]);
    }

    function subscribe() {
      let col = S.colors[S.cals.length % 10];
      const url = h('input', { type: 'url', placeholder: 'https://', maxlength: 900, autocomplete: 'off', spellcheck: 'false' });
      const name = h('input', { type: 'text', placeholder: tr('El del calendario'), maxlength: 60 });
      show(tr('Suscribirse a un calendario'), [
        h('p', { class: 'muted' }, tr('Google, iCloud y Outlook dan una dirección que termina en .ics para ver un calendario desde otro lado. La placa lo muestra y lo actualiza sola; no se puede cambiar desde acá.')),
        h('label', {}, tr('Dirección')), url, h('label', {}, tr('Nombre')), name, h('label', {}, tr('Color')), dots(col, false, c => { col = c; }),
        h('p', { class: 'muted small' }, tr('Quien tenga la dirección puede leer tu calendario: queda guardada en la placa, no en la tarjeta, y esta página no la vuelve a mostrar.')),
      ], [h('button', { class: 'btn pri', onclick: async () => {
        try { await say(`sub ${col} ${name.value.trim()}\n${url.value.trim()}`); url.value = ''; close(); await reload(); } catch (e) { toast(e.message, true); }
      } }, tr('Suscribirse'))]);
    }

    /* ---- files ---- */

    async function importFile(file) {
      const path = `${WEB}/import-${++seq}` + (/\.vcf$/i.test(file.name) ? '.vcf' : '.ics');
      try {
        await P.fsPut(path, file);
        await say('import ' + path);
        let s;
        do { await nap(250); s = await say('state', 'state'); } while (s.imp.state === 1);
        if (s.imp.state !== 2 || !(s.imp.events + s.imp.tasks)) { await say('importdrop'); throw new Error(tr('No es un calendario (.ics) ni contactos (.vcf), o no tiene nada.')); }
        S = s;
        const im = s.imp, ask = im.events && !im.bdays;
        const to = h('select', {}, h('option', { value: '-' }, tr('Uno nuevo: %s', im.name || file.name.replace(/\.\w+$/, ''))), ...S.cals.filter(c => !c.sub && c.kind === 0).map(c => h('option', { value: c.file }, c.name)));
        show(tr('Importar'), [h('p', {}, im.vcf ? tr('Contactos: %d. Con cumpleaños: %d.', im.cards, im.events) : tr('Eventos: %d. Tareas: %d.', im.events, im.tasks)),
          im.whole ? null : h('p', { class: 'agwarn' }, tr('El archivo está cortado: se trae lo que se pudo leer.')), ask ? h('label', {}, tr('¿A qué calendario?')) : null, ask ? to : null],
        [h('button', { class: 'btn pri', onclick: async () => { const v = await ok('importto ' + (ask ? to.value : '-') + '\n' + file.name.replace(/\.\w+$/, '').slice(0, 60)); if (v) { close(); toast(v.why); } } }, tr('Importar'))]);
      } catch (e) { toast(e.message, true); }
    }

    async function exportCal(file, name) {
      try {
        const v = await say('export ' + file, 'export', 30000);
        if (!v.ok) throw new Error(tr('No se pudo exportar'));
        const b = await P.fsBytes(v.path);
        P.saveBlob(new Blob([b], { type: 'text/calendar' }), P.fsSlug(name, 40, 'agenda') + '.ics');
        P.fsDelete(v.path).catch(() => {});
      } catch (e) { toast(e.message, true); }
    }

    /* ---- keeping up ---- */

    const DRAW = { week: drawWeek, month: drawMonth, tasks: drawTasks, bdays: drawBdays, find: drawFind };

    async function reload() {
      if (!S) return;
      S = await say('state', 'state');
      if (!alive) return;
      drawn = S.ver + ' ' + S.today;
      drawTop();
      drawSide();
      try { await DRAW[tab](); } catch (e) { put(body, h('p', { class: 'muted' }, e.message)); }
    }

    function asleep() {
      S = null;
      put(top); put(warn); put(side); side.style.display = 'none';
      put(body, h('p', {}, tr('Agenda no está abierta en la placa.')), h('div', { class: 'btns' }, h('button', { class: 'btn pri', onclick: async () => { try { await P.openApp(APP); } catch (e) { toast(e.message, true); } } }, tr('Abrirla'))));
    }

    let side0 = '';
    async function look() {
      try {
        const v = await api(LIVE + '&key=state').catch(() => null);
        if (!v) {
          /* it may be alive and never have been asked */
          const s = await ask('state', 'state', 2500).catch(() => null);
          if (!alive) return;
          if (!s) { asleep(); return; }
        }
        const s = v && S ? v : await say('state', 'state', 4000);
        if (!alive) return;
        if (s.loading) return;
        side.style.display = '';
        if (!S) { S = s; day = s.today; await reload(); return; }
        const sig = JSON.stringify(s.cals) + s.mute.join();
        if (s.ver + ' ' + s.today !== drawn && !modal && document.activeElement !== body.querySelector('.agquick')) await reload();
        else if (sig !== side0) { S = s; drawSide(); }
        side0 = sig;
      } catch { if (alive && !S) asleep(); }
    }

    let busy = false;
    const beat = async () => { if (busy) return; busy = true; try { await look(); } finally { busy = false; } };
    beat();
    const timer = setInterval(beat, 3000);
    return () => { alive = false; clearInterval(timer); close(); };
  },
});
