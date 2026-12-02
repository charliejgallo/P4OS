/* The Celulares app's page in the board's portal (docs/PORTAL-PAGES.md):
 * the connected phone's logcat and its shell, from the browser.
 *
 * It talks to the app (aos.celulares) on the live channel. The app puts:
 *   st   {"state": 0 off .. 3 online 4 failed, "fastboot", "model",
 *         "where", "log": whether logcat runs}
 *   log  the last 300 lines of logcat, "seq\tlevel\ttime\ttag\tmessage"
 *        each, the newest last; the page keeps up to 5000 and adds the
 *        ones with a seq it has not seen
 *   con  the console's text, its last 64 KB
 * and takes "log start", "log stop", "sh <line>" (typed with its Enter)
 * and "shraw <hex>" (bytes as they are: ^C is 03). The phone is connected
 * on the board; the app has to be open there (in front or not).
 * Texts in Spanish through tr() (web.celulares.lang). */
const P = window.P4OS;
const tr = P.tr || ((s, ...a) => { let i = 0; return s.replace(/%[sd]/g, () => a[i++]); });
const { h, put, api, toast, openApp } = P;

const APP = 'aos.celulares';
const LIVE = 'live?app=' + encodeURIComponent(APP);
const KEEP = 5000;
const LEVELS = 'VDIWEF';

if (!document.getElementById('css-celulares')) {
  const st = document.createElement('style');
  st.id = 'css-celulares';
  st.textContent = `
.clbar { display: flex; flex-wrap: wrap; gap: 8px; align-items: center; margin-bottom: 10px; }
.clbar input[type=text] { flex: 1; min-width: 120px; font: inherit; padding: 8px 12px; border-radius: 10px; border: 1px solid var(--line); background: var(--card2); color: inherit; }
.clbar select { width: auto; flex: 0 0 auto; font: inherit; padding: 8px 10px; border-radius: 10px; border: 1px solid var(--line); background: var(--card2); color: inherit; }
.cllog, .clcon { background: #0b0d10; color: #d7dae0; border: 1px solid var(--line); border-radius: 12px; padding: 10px 14px; overflow: auto;
  font: 12.5px/1.5 ui-monospace, "JetBrains Mono", Menlo, monospace; margin: 0; }
.cllog { height: 460px; white-space: pre; }
.clcon { height: 360px; white-space: pre-wrap; word-break: break-word; }
.cllog .V { color: #9aa0a6; } .cllog .D { color: #6cb6ff; } .cllog .I { color: #7ee787; }
.cllog .W { color: #f0b72f; } .cllog .E { color: #ff7b72; } .cllog .F, .cllog .A { color: #d2a8ff; }
.cllog .t { color: #6e7681; }
.clst { display: inline-block; font-size: 13px; padding: 3px 10px; border-radius: 12px; background: var(--card2); color: var(--dim); }
.clst.on { background: rgba(48, 209, 88, .16); color: var(--green); } .clst.wait { background: rgba(255, 159, 10, .18); color: var(--orange); }
.clin { display: flex; gap: 8px; margin-top: 8px; align-items: center; }
.clin input { flex: 1; font: 14px ui-monospace, "JetBrains Mono", Menlo, monospace; padding: 9px 12px; border-radius: 10px; border: 1px solid var(--line); background: var(--card2); color: inherit; }
.clhead { display: flex; align-items: baseline; gap: 10px; margin: 18px 0 8px; } .clhead h2 { margin: 0; }
`;
  document.head.append(st);
}

P.registerPage({
  id: 'celulares',
  name: tr('Celulares'),
  icon: '📱',
  render(main) {
    let alive = true, state = null, lines = [], lastSeq = -1, paused = false, conText = null, askedLog = false;
    const stPill = h('span', { class: 'clst' }, '…');
    const count = h('span', { class: 'muted small' }, '');

    /* ---- logcat ---- */
    const level = h('select', {}, ...[...LEVELS].map(l => h('option', { value: l }, l)));
    const tag = h('input', { type: 'text', placeholder: tr('etiqueta') });
    const text = h('input', { type: 'text', placeholder: tr('buscar en los mensajes') });
    const logBox = h('pre', { class: 'cllog' });
    const pauseBtn = h('button', { class: 'btn' }, tr('Pausa'));
    const passes = l => LEVELS.indexOf(l.lvl === 'A' ? 'F' : l.lvl) >= LEVELS.indexOf(level.value)
      && (!tag.value || l.tag.toLowerCase().includes(tag.value.toLowerCase()))
      && (!text.value || (l.tag + ' ' + l.msg).toLowerCase().includes(text.value.toLowerCase()));
    function drawLog() {
      if (paused) return;
      const end = logBox.scrollTop + logBox.clientHeight >= logBox.scrollHeight - 8;
      const shown = lines.filter(passes).slice(-1500);
      const frag = document.createDocumentFragment();
      for (const l of shown) {
        frag.append(h('span', { class: 't' }, l.time + ' '), h('span', { class: l.lvl }, `${l.lvl} ${l.tag}: ${l.msg}`), '\n');
      }
      logBox.replaceChildren(frag);
      count.textContent = tr('%s líneas, %s a la vista', lines.length, shown.length);
      if (end) logBox.scrollTop = logBox.scrollHeight;
    }
    for (const el of [level, tag, text]) el.addEventListener('input', drawLog);
    pauseBtn.onclick = () => { paused = !paused; pauseBtn.textContent = paused ? tr('Seguir') : tr('Pausa'); drawLog(); };
    const save = () => {
      const txt = lines.filter(passes).map(l => `${l.time} ${l.lvl} ${l.tag}: ${l.msg}`).join('\n') + '\n';
      const a = h('a', { href: URL.createObjectURL(new Blob([txt], { type: 'text/plain' })), download: 'logcat.txt' });
      document.body.append(a); a.click(); a.remove();
    };
    const send = msg => api(LIVE, { method: 'POST', body: msg });

    /* ---- the console ---- */
    const con = h('pre', { class: 'clcon' });
    const inp = h('input', { type: 'text', placeholder: tr('un comando del teléfono, y Enter'), spellcheck: 'false', autocapitalize: 'off', autocorrect: 'off' });
    const hist = []; let hpos = 0;
    inp.addEventListener('keydown', e => {
      if (e.key === 'Enter') {
        e.preventDefault();
        const v = inp.value;
        if (v.trim()) { hist.push(v); hpos = hist.length; }
        inp.value = '';
        send('sh ' + v).catch(err => toast(err.message, true));
      } else if (e.key === 'ArrowUp' && hpos > 0) { e.preventDefault(); inp.value = hist[--hpos]; }
      else if (e.key === 'ArrowDown' && hpos < hist.length) { e.preventDefault(); hpos++; inp.value = hist[hpos] || ''; }
      else if (e.key === 'c' && e.ctrlKey) { e.preventDefault(); send('shraw 03').catch(err => toast(err.message, true)); }
    });

    put(main,
      h('h1', {}, tr('Celulares')),
      h('div', { class: 'card pad' },
        h('div', { class: 'row' }, h('div', { class: 'grow' }, stPill),
          h('button', { class: 'btn', onclick: () => openApp(APP).then(() => toast(tr('Abierta en la placa')), e => toast(e.message, true)) }, tr('Abrir en la placa'))),
        h('p', { class: 'note' }, tr('El teléfono se conecta en la placa, por USB o por Wi-Fi, en la app Celulares; acá se ven su logcat y su consola.'))),
      h('div', { class: 'clhead' }, h('h2', {}, tr('Logcat')), count),
      h('div', { class: 'clbar' }, level, tag, text, pauseBtn,
        h('button', { class: 'btn', onclick: () => { lines = []; drawLog(); } }, tr('Borrar')),
        h('button', { class: 'btn', onclick: save }, tr('Bajar .txt'))),
      logBox,
      h('div', { class: 'clhead' }, h('h2', {}, tr('Consola'))),
      con,
      h('div', { class: 'clin' }, inp,
        h('button', { class: 'btn', onclick: () => send('shraw 03').catch(e => toast(e.message, true)) }, 'Ctrl-C'),
        h('button', { class: 'btn', onclick: () => send('shraw 09').catch(e => toast(e.message, true)) }, 'Tab')));

    function sayState(s) {
      state = s;
      if (!s) { stPill.className = 'clst'; stPill.textContent = tr('La app no está abierta en la placa'); return; }
      if (s.fastboot) { stPill.className = 'clst wait'; stPill.textContent = tr('Un teléfono en el bootloader (fastboot)'); return; }
      const t = { 0: tr('Sin teléfono'), 1: tr('Conectando…'), 2: tr('Esperando permiso en el teléfono'), 3: `${s.model || tr('Teléfono')} · ${s.where}`, 4: tr('Sin teléfono') }[s.state];
      stPill.className = 'clst ' + (s.state === 3 ? 'on' : s.state === 1 || s.state === 2 ? 'wait' : '');
      stPill.textContent = t;
    }

    async function poll() {
      if (!alive) return;
      if (!document.hidden) {
        try {
          let s = await api(LIVE + '&key=st');
          if (typeof s === 'string') s = JSON.parse(s);
          sayState(s);
          if (s.state === 3 && !s.log && !askedLog) { askedLog = true; await send('log start'); }
          if (s.state !== 3) askedLog = false;
          const lg = String(await api(LIVE + '&key=log').catch(() => ''));
          let added = false;
          /* the app opened again: its numbers start over */
          const rows = lg.split('\n').filter(r => r.includes('\t'));
          if (rows.length && +rows[rows.length - 1].split('\t')[0] < lastSeq) { lastSeq = -1; lines = []; }
          for (const row of rows) {
            const f = row.split('\t');
            if (f.length < 5) continue;
            const seq = +f[0];
            if (seq <= lastSeq) continue;
            lastSeq = seq;
            lines.push({ lvl: f[1], time: f[2], tag: f[3], msg: f.slice(4).join('\t') });
            added = true;
          }
          if (lines.length > KEEP) lines = lines.slice(-KEEP);
          if (added) drawLog();
          const c = String(await api(LIVE + '&key=con').catch(() => ''));
          if (c !== conText) {
            conText = c;
            const end = con.scrollTop + con.clientHeight >= con.scrollHeight - 8;
            con.textContent = c;
            if (end) con.scrollTop = con.scrollHeight;
          }
        } catch { sayState(null); }
      }
      setTimeout(poll, 800);
    }
    setTimeout(poll, 0);
    return () => { alive = false; };
  },
});
