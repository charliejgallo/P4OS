/* Charla's page in the board's portal (docs/PORTAL-PAGES.md): the services,
 * their keys, the instructions and the saved conversations.
 *
 * It meets the app on the card (apps/charla/main/ch.h has the files):
 * /data/charla/servicios.txt and ajustes.txt are written here and the app
 * reads them again within a second. A key is never read back: the page
 * leaves it in /data/charla/clave.txt as "<id>\n<key>" and the app moves
 * it into the board's preferences and deletes the file at once, so the
 * page only knows whether it was taken. */
const P = window.P4OS;
const tr = P.tr || ((s, ...a) => { let i = 0; return s.replace(/%[sd]/g, () => a[i++]); });
const DIR = '/data/charla';
const SVC = DIR + '/servicios.txt';
const SET = DIR + '/ajustes.txt';
const KEY = DIR + '/clave.txt';
const CHATS = DIR + '/chats';
const APP_ID = 'aos.charla';

/* the app's PRESETS (charla.c) */
const PRESETS = [
  { name: 'Anthropic', kind: 'anthropic', url: 'https://api.anthropic.com/v1', model: 'claude-opus-5-5' },
  { name: 'OpenAI', kind: 'openai', url: 'https://api.openai.com/v1', model: 'gpt-4.1-mini' },
  { name: 'OpenRouter', kind: 'openai', url: 'https://openrouter.ai/api/v1', model: 'openrouter/auto' },
  { name: 'Groq', kind: 'openai', url: 'https://api.groq.com/openai/v1', model: 'llama-3.3-70b-versatile' },
  { name: 'Gemini', kind: 'openai', url: 'https://generativelanguage.googleapis.com/v1beta/openai', model: 'gemini-2.5-flash' },
  { name: 'Mistral', kind: 'openai', url: 'https://api.mistral.ai/v1', model: 'mistral-small-latest' },
  { name: 'DeepSeek', kind: 'openai', url: 'https://api.deepseek.com/v1', model: 'deepseek-chat' },
  { name: 'Ollama', kind: 'openai', url: 'http://compu.local:11434/v1', model: '' },
  { name: 'LM Studio', kind: 'openai', url: 'http://compu.local:1234/v1', model: '' },
  { name: 'Mi servidor', kind: 'openai', url: 'https://', model: '' },
];

const unesc = s => s.replace(/\\(.)/g, (_, c) => c === 'n' ? '\n' : c);
const esc = s => s.replace(/\\/g, '\\\\').replace(/\r/g, '').replace(/\n/g, '\\n');
const clean = s => (s || '').replace(/[|\r\n]/g, ' ').trim();

function parseSvc(text) {
  return (text || '').split('\n').filter(l => l && !l.startsWith('#')).map(l => {
    const f = l.split('|');
    return { id: +f[0], kind: f[1] === 'anthropic' ? 'anthropic' : 'openai', name: f[2] || '', url: f[3] || '', model: f[4] || '' };
  }).filter(s => s.id > 0);
}
const svcText = list => "# Charla's services: id|kind (openai or anthropic)|name|url|model. Keys are not here.\n" +
  list.map(s => [s.id, s.kind, clean(s.name), clean(s.url).replace(/\/+$/, ''), clean(s.model).replace(/ /g, '-')].join('|')).join('\n') + '\n';

function parseSet(text) {
  const o = { active: 0, system: '' };
  for (const l of (text || '').split('\n')) {
    if (l.startsWith('activo=')) o.active = +l.slice(7);
    else if (l.startsWith('sistema=')) o.system = unesc(l.slice(8));
  }
  return o;
}
const setText = o => `activo=${o.active}\nsistema=${esc(o.system)}\n`;

function parseChat(text) {
  const c = { title: '', msgs: [] };
  for (const l of (text || '').split('\n')) {
    if (l.length < 2 || l[1] !== ' ') continue;
    const v = unesc(l.slice(2));
    if (l[0] === 'T') c.title = v;
    else if (l[0] === 'U' || l[0] === 'A') c.msgs.push({ role: l[0] === 'U' ? 'user' : 'assistant', text: v });
  }
  return c;
}

P.registerPage({
  id: 'charla',
  name: tr('Charla'),
  icon: '💬',
  render(main) {
    const { h, put } = P;
    if (!document.getElementById('css-charla')) {
      document.head.appendChild(h('style', { id: 'css-charla' }, `
        .chf { display:grid; grid-template-columns: 9em 1fr; gap:8px 12px; align-items:center; padding:12px 16px }
        .chf input, .chf select, .chsys { width:100%; box-sizing:border-box; font:inherit; padding:7px 9px;
          border-radius:8px; border:1px solid var(--line); background:var(--card2); color:inherit }
        .chsys { min-height:7em; resize:vertical }
        .chmsg { padding:10px 14px; border-top:1px solid var(--line); white-space:pre-wrap; overflow-wrap:anywhere }
        .chmsg.user { color:var(--accent) }
        .chon { color:var(--green); font-weight:600 }`));
    }
    let svcs = [], set = { active: 0, system: '' }, gone = false;
    const svcBox = h('div', { class: 'card' }, h('div', { class: 'row muted' }, tr('Cargando…')));
    const formBox = h('div');
    const sysTa = h('textarea', { class: 'chsys', placeholder: tr('Por ejemplo: contestá corto y en castellano rioplatense.') });
    const chatBox = h('div', { class: 'card' });

    async function saveSvc() {
      await P.fsMkdir(DIR).catch(() => {});
      await P.fsPut(SVC, svcText(svcs));
    }
    async function saveSet() {
      await P.fsMkdir(DIR).catch(() => {});
      await P.fsPut(SET, setText(set));
    }

    function drawSvcs() {
      if (!svcs.length) { put(svcBox, h('div', { class: 'row muted' }, tr('Todavía no hay servicios: agregá uno abajo.'))); return; }
      put(svcBox, svcs.map(s => h('div', { class: 'row', style: 'gap:12px; flex-wrap:wrap' },
        h('div', { class: 'grow' },
          h('div', {}, s.name, ' ', s.id === set.active ? h('span', { class: 'chon' }, tr('· en uso')) : ''),
          h('div', { class: 'small muted mono' }, `${s.kind === 'anthropic' ? 'Anthropic' : 'OpenAI'} · ${s.url} · ${s.model || tr('sin modelo')}`)),
        h('div', { class: 'btns' },
          s.id === set.active ? '' : h('button', { class: 'btn', onclick: async () => {
            set.active = s.id;
            try { await saveSet(); drawSvcs(); P.toast(tr('Listo: la placa lo usa desde ahora')); } catch (e) { P.toast(e.message, true); }
          } }, tr('Usar')),
          h('button', { class: 'btn', onclick: () => editSvc(s) }, tr('Cambiar'))))));
    }

    function editSvc(s, isNew) {
      const name = h('input', { value: s.name });
      const kind = h('select', {}, h('option', { value: 'openai' }, tr('OpenAI y compatibles')), h('option', { value: 'anthropic' }, 'Anthropic'));
      kind.value = s.kind;
      const url = h('input', { value: s.url, class: 'mono' });
      const model = h('input', { value: s.model, class: 'mono' });
      const key = h('input', { type: 'password', autocomplete: 'off', placeholder: tr('vacío: no la cambia') });
      async function save(close) {
        if (!/^https?:\/\//.test(url.value.trim())) { P.toast(tr('La dirección empieza con http:// o https://'), true); return false; }
        Object.assign(s, { name: clean(name.value) || tr('Servicio'), kind: kind.value, url: url.value.trim().replace(/\/+$/, ''), model: clean(model.value) });
        if (isNew) { svcs.push(s); isNew = false; if (!set.active) set.active = s.id; }
        try {
          await saveSvc();
          if (set.active === s.id) await saveSet();
          if (key.value) {
            await P.fsPut(KEY, `${s.id}\n${key.value.trim()}\n`);
            key.value = '';
            setTimeout(async () => {
              const left = await P.fsText(KEY).catch(() => null);
              P.toast(left == null ? tr('La placa guardó la clave') : tr('La clave queda esperando a que se abra Charla en la placa'), left != null);
            }, 2500);
          }
          drawSvcs();
          if (close) put(formBox);
          P.toast(tr('Guardado'));
          return true;
        } catch (e) { P.toast(e.message, true); return false; }
      }
      put(formBox, h('div', { class: 'card', style: 'margin-top:12px' },
        h('div', { class: 'chf' },
          h('label', {}, tr('Nombre')), name,
          h('label', {}, tr('Protocolo')), kind,
          h('label', {}, tr('Dirección')), url,
          h('label', {}, tr('Modelo')), model,
          h('label', {}, tr('Clave')), key),
        h('div', { class: 'btns pad' },
          h('button', { class: 'btn pri', onclick: () => save(true) }, tr('Guardar')),
          h('button', { class: 'btn', onclick: () => put(formBox) }, tr('Cancelar')),
          isNew ? '' : h('button', { class: 'btn red', onclick: async () => {
            if (!confirm(tr('¿Borrar "%s" y su clave?', s.name))) return;
            svcs = svcs.filter(x => x !== s);
            if (set.active === s.id) set.active = svcs.length ? svcs[0].id : 0;
            try { await saveSvc(); await saveSet(); await P.fsPut(KEY, `${s.id}\n\n`); drawSvcs(); put(formBox); } catch (e) { P.toast(e.message, true); }
          } }, tr('Borrar'))),
        h('p', { class: 'note pad' }, tr('La clave viaja a la placa y se guarda en sus preferencias, no en la tarjeta; esta página no la puede volver a leer. Ollama y LM Studio, en una computadora de tu red, no piden clave.'))));
      name.focus();
    }

    function addMenu() {
      const sel = h('select', {}, PRESETS.map((p, i) => h('option', { value: i }, p.name)));
      put(formBox, h('div', { class: 'card', style: 'margin-top:12px' }, h('div', { class: 'row', style: 'gap:12px' },
        h('div', { class: 'grow' }, tr('Servicio')), sel,
        h('button', { class: 'btn pri', onclick: () => {
          const p = PRESETS[+sel.value];
          const id = svcs.reduce((m, s) => Math.max(m, s.id), 0) + 1;
          editSvc({ id, kind: p.kind, name: p.name, url: p.url, model: p.model }, true);
        } }, tr('Seguir')))));
    }

    async function drawChats() {
      let files = [];
      try { files = await P.fsList(CHATS); } catch (e) { /* none yet */ }
      files = files.filter(f => !f.dir && /^\d+\.txt$/.test(f.name)).sort((a, b) => parseInt(b.name) - parseInt(a.name));
      if (gone) return;
      if (!files.length) { put(chatBox, h('div', { class: 'row muted' }, tr('Todavía no hay conversaciones guardadas.'))); return; }
      put(chatBox, files.map(f => {
        const body = h('div');
        const title = h('span', {}, f.name);
        P.fsText(`${CHATS}/${f.name}`).then(t => { title.textContent = parseChat(t).title || tr('(sin título)'); });
        let open = false;
        return h('div', {},
          h('div', { class: 'row', style: 'gap:12px' },
            h('div', { class: 'grow' }, title, h('div', { class: 'small muted' }, P.fmtDate(f.mtime))),
            h('div', { class: 'btns' },
              h('button', { class: 'btn', onclick: async () => {
                open = !open;
                if (!open) { put(body); return; }
                const c = parseChat(await P.fsText(`${CHATS}/${f.name}`));
                put(body, c.msgs.map(m => h('div', { class: 'chmsg ' + m.role }, m.text)));
              } }, tr('Ver')),
              h('button', { class: 'btn', onclick: async () => {
                const c = parseChat(await P.fsText(`${CHATS}/${f.name}`));
                const md = `# ${c.title}\n\n` + c.msgs.map(m => `**${m.role === 'user' ? tr('Vos') : tr('Modelo')}:**\n\n${m.text}\n`).join('\n');
                P.saveBlob(new Blob([md], { type: 'text/markdown' }), `charla-${parseInt(f.name)}.md`);
              } }, tr('Bajar')),
              h('button', { class: 'btn red', onclick: async () => {
                if (!confirm(tr('¿Borrar esta conversación?'))) return;
                try { await P.fsDelete(`${CHATS}/${f.name}`); drawChats(); } catch (e) { P.toast(e.message, true); }
              } }, tr('Borrar')))),
          body);
      }));
    }

    async function load() {
      const [a, b] = await Promise.all([P.fsText(SVC).catch(() => null), P.fsText(SET).catch(() => null)]);
      if (gone) return;
      svcs = parseSvc(a);
      set = parseSet(b);
      sysTa.value = set.system;
      drawSvcs();
      drawChats();
    }

    put(main, h('h1', {}, tr('Charla')),
      h('p', { class: 'note' }, tr('Charla habla con modelos de lenguaje por la red: servicios como Anthropic, OpenAI, OpenRouter, Groq o Gemini, o uno que corra en una computadora de tu red.')),
      h('h2', {}, tr('Servicios')), svcBox,
      h('div', { class: 'btns', style: 'margin-top:10px' },
        h('button', { class: 'btn pri', onclick: addMenu }, tr('Agregar servicio')),
        h('button', { class: 'btn', onclick: () => P.openApp(APP_ID).then(() => P.toast(tr('Abierta en la placa'))).catch(e => P.toast(e.message, true)) }, tr('Abrir Charla en la placa'))),
      formBox,
      h('h2', {}, tr('Instrucciones para el modelo')),
      h('div', { class: 'card pad' }, sysTa,
        h('div', { class: 'btns', style: 'margin-top:10px' }, h('button', { class: 'btn', onclick: async () => {
          set.system = sysTa.value;
          try { await saveSet(); P.toast(tr('Guardado')); } catch (e) { P.toast(e.message, true); }
        } }, tr('Guardar')))),
      h('h2', {}, tr('Conversaciones')), chatBox);
    load();
    return () => { gone = true; };
  },
});
