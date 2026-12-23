/*
 * P4OS - the portal's page of the GitHub client: the favourites, how they
 * are, the notices and the token.
 *
 * Everything goes through the app on the live channel (docs/PORTAL-PAGES.md,
 * "Live data"; apps/github/main/gh_web.c), so the app has to be open. The
 * token goes one way: this page sends what is typed and forgets it, and
 * what comes back says only that there is one, of what kind and whose.
 */
const P = window.P4OS;
const { h, put, api, toast } = P;
const tr = P.tr || ((s, ...a) => { let i = 0; return s.replace(/%[sd]/g, () => a[i++]); });

const APP = 'aos.github', LIVE = 'live?app=' + APP;
const W = { FAIL: 1, DONE: 2, RELEASE: 4, NOTIF: 8, NOIMG: 16 };

if (!document.getElementById('css-github')) {
  const st = document.createElement('style');
  st.id = 'css-github';
  st.textContent = `
.ghgrid { display: grid; grid-template-columns: repeat(auto-fit, minmax(min(100%, 340px), 1fr)); gap: 14px; align-items: start; }
.ghgrid h2 { margin: 0 0 10px; font-size: 17px; }
.ghfav { display: flex; align-items: center; gap: 8px; padding: 9px 0; border-bottom: 1px solid var(--line); }
.ghfav:last-child { border-bottom: 0; }
.ghfav .ghn { flex: 1; min-width: 0; overflow-wrap: anywhere; }
.ghfav .btn { padding: 5px 10px; }
.ghin { display: flex; gap: 8px; margin-top: 10px; }
.ghin input { flex: 1; min-width: 0; box-sizing: border-box; padding: 9px 11px; border-radius: 10px; border: 1px solid var(--line); background: var(--card2); color: inherit; font: inherit; }
.ghck { display: flex; gap: 10px; align-items: center; padding: 7px 0; cursor: pointer; }
.ghck input { width: 18px; height: 18px; accent-color: var(--accent); flex: none; }
.ghbar { height: 6px; border-radius: 3px; background: var(--card2); overflow: hidden; margin: 6px 0 14px; max-width: 520px; }
.ghbar i { display: block; height: 100%; background: var(--green); } .ghbar.low i { background: var(--orange); }
.ghwarn { color: var(--orange); }
.ghsum { padding: 11px 0; border-bottom: 1px solid var(--line); overflow-wrap: anywhere; } .ghsum:last-child { border-bottom: 0; }
.ghsum b { font-weight: 600; } .ghsum div { margin-top: 3px; }
.ghok { color: var(--green); } .ghbad { color: var(--red); } .ghgo { color: var(--orange); }
.ghper td { padding: 5px 12px 5px 0; vertical-align: top; } .ghper td:first-child { white-space: nowrap; }
.ghsel { padding: 6px 8px; border-radius: 8px; border: 1px solid var(--line); background: var(--card2); color: inherit; font: inherit; }
`;
  document.head.append(st);
}

/* The board draws emoji from code points of its own (plane 15) */
const clean = s => String(s || '').replace(/[\u{F0000}-\u{FFFFD}]/gu, '◌');
const say = line => api(LIVE, { method: 'POST', body: line });
const get = key => api(LIVE + '&key=' + key);
const hm = t => new Date(t * 1000).toTimeString().slice(0, 5);

function ago(t) {
  if (!t) return '';
  const s = Date.now() / 1000 - t;
  if (s < 60) return tr('recién');
  if (s < 3600) return tr('hace %d min', Math.floor(s / 60));
  if (s < 86400) return tr('hace %d h', Math.floor(s / 3600));
  return tr('hace %d d', Math.floor(s / 86400));
}

P.registerPage({
  id: 'github', name: 'Ramas', icon: '⑂', render(main) {
    let alive = true, st = null, drawn = '', sum = null;
    const top = h('div'), favs = h('div', { class: 'card pad' }), tok = h('div', { class: 'card pad' }), nots = h('div', { class: 'card pad' }),
      res = h('div', { class: 'card pad' });
    const grid = h('div', { class: 'ghgrid' }, h('div', { class: 'ghgrid', style: 'grid-template-columns:minmax(0,1fr)' }, favs, nots),
      h('div', { class: 'ghgrid', style: 'grid-template-columns:minmax(0,1fr)' }, res, tok));
    const off = h('div', { class: 'card pad' }, h('p', {}, tr('La aplicación no está abierta en la placa, y es ella la que contesta.')),
      h('div', { class: 'btns' }, h('button', { class: 'btn pri', onclick: async () => { try { await P.openApp(APP); setTimeout(tick, 900); } catch (e) { toast(e.message, true); } } }, tr('Abrirla'))));
    put(main, h('h1', {}, 'Ramas'), h('p', { class: 'note' }, tr('Repositorios de GitHub en la placa. No es una aplicación de GitHub.')), top, off, grid);
    grid.style.display = off.style.display = 'none';

    const send = async line => {
      try { await say(line); setTimeout(tick, 350); } catch (e) { toast(e.message, true); }
    };

    /* the fields are made once: drawing again must not eat what is being typed */
    const name = h('input', { type: 'text', placeholder: tr('dueño/nombre, o su dirección'), autocapitalize: 'off', autocomplete: 'off', spellcheck: 'false' });
    const add = () => {
      const m = name.value.trim().match(/^(?:https?:\/\/(?:www\.)?github\.com\/)?([A-Za-z0-9-]+)\/([A-Za-z0-9._-]+)/);
      if (!m) return toast(tr('Falta el dueño y el nombre, como en su dirección'), true);
      name.value = '';
      return send(`fav ${m[1]}/${m[2].replace(/\.git$/, '')} 1`);
    };
    name.addEventListener('keydown', e => { if (e.key === 'Enter') add(); });
    const favList = h('div');
    put(favs, h('h2', {}, tr('Favoritos')), favList, h('div', { class: 'ghin' }, name, h('button', { class: 'btn pri', onclick: add }, tr('Agregar'))));

    const field = h('input', { type: 'password', placeholder: 'github_pat_...', autocomplete: 'new-password', autocapitalize: 'off', spellcheck: 'false', name: 'p4os-ramas' });
    const saveTok = async () => {
      const v = field.value.trim();
      field.value = '';
      if (!v) return toast(tr('Falta el token'), true);
      if (!/^[A-Za-z0-9_.-]{20,255}$/.test(v)) return toast(tr('Eso no es un token de GitHub'), true);
      try {
        let n = 0;
        try { n = (await get('tok')).n; } catch { /* the first one */ }
        await say('token ' + v);
        for (let i = 0; i < 20; i++) {
          await new Promise(r => setTimeout(r, 250));
          let a = null;
          try { a = await get('tok'); } catch { /* not yet */ }
          if (a && a.n !== n) {
            toast(a.ok ? tr('Guardado en la placa') : tr('Eso no es un token de GitHub'), !a.ok);
            return tick();
          }
        }
        toast(tr('La placa no contestó'), true);
      } catch (e) { toast(e.message, true); }
      return null;
    };
    field.addEventListener('keydown', e => { if (e.key === 'Enter') saveTok(); });
    const tokState = h('div');
    const per = (a, b) => h('tr', {}, h('td', {}, a), h('td', { class: 'muted' }, b));
    put(tok, h('h2', {}, tr('Token')), tokState,
      location.protocol === 'https:' ? null : h('p', { class: 'small ghwarn' }, tr('Esta página no va cifrada: el token pasaría a la vista por tu red. Conviene cargarlo entrando al portal por https.')),
      h('div', { class: 'ghin' }, field, h('button', { class: 'btn pri', onclick: saveTok }, tr('Guardar'))),
      h('p', { class: 'small muted' }, tr('Se guarda en la placa y no vuelve a salir de ella más que hacia api.github.com. Esta página no puede leerlo.')),
      h('details', {}, h('summary', {}, tr('Qué permisos darle')),
        h('p', { class: 'small' }, tr('Uno de grano fino, sólo con los repositorios que quieras ver en la placa. Con todo en «Read-only» alcanza para leer; para escribir, «Read and write» en lo que dice al lado.')),
        h('table', { class: 'small ghper' },
          per('Metadata', tr('lo pone GitHub solo')), per('Contents', tr('código, commits, ramas y releases; sólo lectura')),
          per('Issues', tr('leer; escribir para comentar, abrir y cerrar')), per('Pull requests', tr('leer; escribir para comentar y cerrar')),
          per('Actions', tr('corridas y registros; escribir para relanzar'))),
        h('p', { class: 'small' }, tr('Las notificaciones de la cuenta no se pueden leer con uno de grano fino: piden uno clásico, con «notifications» solamente.')),
        h('p', {}, h('a', { href: 'https://github.com/settings/personal-access-tokens/new', target: '_blank', rel: 'noopener noreferrer' }, tr('Crear uno en GitHub')))));

    const sumList = h('div');
    const askSum = h('button', { class: 'btn', onclick: () => { askSum.disabled = true; send('sum'); } }, tr('Preguntar cómo están'));
    put(res, h('h2', {}, tr('Resumen')), sumList, h('div', { class: 'btns' }, askSum));

    function drawSum() {
      if (!sum) {
        put(sumList, h('p', { class: 'small muted' }, tr('La última corrida y la última release de cada favorito. Cada pregunta gasta consultas de la hora.')));
        askSum.disabled = !st.favs.length;
        return;
      }
      askSum.disabled = sum.wait > 0;
      put(sumList, ...sum.rows.map(r => {
        const live = r.status && r.status !== 'completed', good = r.concl === 'success', bad = r.concl === 'failure' || r.concl === 'timed_out';
        return h('div', { class: 'ghsum' }, h('b', {}, r.r), r.stars >= 0 ? h('span', { class: 'muted small' }, `  ★ ${r.stars}  ·  `, tr('%d abiertos', r.issues)) : null,
          r.err ? h('div', { class: 'small ghwarn' }, r.err) : null,
          r.status ? h('div', { class: 'small' }, h('span', { class: live ? 'ghgo' : good ? 'ghok' : bad ? 'ghbad' : 'muted' },
            live ? tr('En curso') : good ? tr('Bien') : bad ? tr('Falló') : tr('Sin resultado')), '  ', clean(r.title), h('span', { class: 'muted' }, '  ', ago(r.run))) : null,
          r.tag ? h('div', { class: 'small' }, tr('Release %s', clean(r.tag)), h('span', { class: 'muted' }, '  ', ago(r.rel))) : null);
      }), sum.wait ? h('p', { class: 'small muted' }, tr('Preguntando...')) : null,
      sum.rows.length < sum.of ? h('p', { class: 'small muted' }, tr('Sin token se preguntan sólo los primeros %d, para no gastar la hora entera.', sum.rows.length)) : null);
    }

    function draw() {
      const key = JSON.stringify([st, sum]);
      if (key === drawn) return;
      drawn = key;
      const lim = st.limit > 0;
      put(top, h('div', { class: 'small muted' }, !lim ? (st.token ? tr('Con token: 5000 consultas por hora') : tr('Sin cuenta: 60 consultas por hora'))
        : tr('Quedan %d de %d consultas hasta las %s', st.left, st.limit, hm(st.reset))),
      h('div', { class: 'ghbar' + (lim && st.left * 5 < st.limit ? ' low' : '') }, h('i', { style: `width:${lim ? 100 * st.left / st.limit : 100}%` })));
      put(favList, ...st.favs.map((f, i) => h('div', { class: 'ghfav' }, h('span', { class: 'ghn' }, f.r),
        h('button', { class: 'btn' + (f.w ? ' pri' : ''), title: tr('Avisar de este'), 'aria-label': tr('Avisar de este'), 'aria-pressed': String(f.w), onclick: () => send(`watch ${f.r} ${f.w ? 0 : 1}`) }, '🔔'),
        i ? h('button', { class: 'btn', title: tr('Subir'), 'aria-label': tr('Subir'), onclick: () => send(`move ${f.r} ${i - 1}`) }, '↑') : null,
        h('button', { class: 'btn', title: tr('Abrir en la placa'), 'aria-label': tr('Abrir en la placa'), onclick: async () => { await send('open ' + f.r); P.openApp(APP).catch(() => {}); } }, '▸'),
        h('button', { class: 'btn red', title: tr('Quitar'), 'aria-label': tr('Quitar'), onclick: () => send(`fav ${f.r} 0`) }, '×'))),
      st.favs.length ? null : h('p', { class: 'small muted' }, tr('Todavía no hay ninguno.')));

      const kind = { fine: tr('de grano fino'), classic: tr('clásico'), other: tr('de otro tipo') }[st.token];
      put(tokState, !kind ? h('p', { class: 'small' }, tr('No hay ninguno: se ve todo lo público. Hace falta para lo privado, los registros de Actions y para escribir.'))
        : h('p', { class: 'small' }, st.login ? tr('Hay uno cargado, %s, de %s.', kind, st.login) : tr('Hay uno cargado, %s.', kind), ' ',
          h('button', { class: 'btn red', onclick: () => { if (confirm(tr('¿Quitar el token de la placa?'))) send('untoken'); } }, tr('Quitar'))),
      st.bad ? h('p', { class: 'small ghwarn' }, tr('GitHub no lo acepta: puede estar vencido.')) : null);

      const ck = (bit, text) => {
        const c = h('input', { type: 'checkbox' });
        c.checked = !!(st.opts & bit);
        c.addEventListener('change', () => send(`opts ${c.checked ? st.opts | bit : st.opts & ~bit} ${st.every}`));
        return h('label', { class: 'ghck' }, c, h('span', {}, text));
      };
      const every = h('select', { class: 'ghsel' }, ...[...new Set([5, 15, 30, 60, st.every])].sort((a, b) => a - b).map(m => h('option', { value: String(m) }, tr('cada %d min', m))));
      every.value = String(st.every);
      every.addEventListener('change', () => send(`opts ${st.opts} ${every.value}`));
      put(nots, h('h2', {}, tr('Avisos')), h('p', { class: 'small muted' }, tr('De los favoritos con la campana encendida, aunque la aplicación esté cerrada.')),
        ck(W.FAIL, tr('Una corrida falló')), ck(W.DONE, tr('Una corrida terminó bien')), ck(W.RELEASE, tr('Salió una release')),
        st.token === 'classic' ? ck(W.NOTIF, tr('Una notificación de tu cuenta')) : null,
        h('div', { class: 'ghck' }, tr('Mirar'), every),
        st.on ? h('p', { class: 'small muted' }, tr('Está mirando cada %d min.', Math.ceil(st.period / 60)), st.last ? ' ' + tr('Última vez: %s.', ago(st.last)) : '') : null);
      drawSum();
    }

    let first = true;
    async function tick() {
      if (!alive) return;
      try {
        if (first) { await say('state'); await new Promise(r => setTimeout(r, 300)); first = false; }
        st = await get('state');
        try { sum = await get('sum'); } catch { sum = null; }
        if (!alive) return;
        off.style.display = 'none';
        grid.style.display = '';
        draw();
      } catch {
        first = true;
        off.style.display = '';
        grid.style.display = 'none';
        put(top);
        drawn = '';
      }
    }
    tick();
    const t = setInterval(tick, 2000);
    return () => { alive = false; clearInterval(t); };
  },
});
