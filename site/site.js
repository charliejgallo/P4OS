// The apps' icons, drawn as the board draws them, and a bigger view of a
// picture on a tap.
(function () {
  "use strict";

  // The icons. Each canvas has the app's gradient as its CSS background (the
  // rounded square of make_base() in aos_icon.c) and one of: data-aic, the
  // AIC blob the portal's aic.js interprets; data-path, a Material Design
  // Icon's outline; data-text, a glyph that is text ("Lua").
  const S = 82;                                   // the launcher's size: the blobs are tuned to it
  const CLEAR = { color_a: "00000000", color_b: "00000000" };  // aic.js's own base, see-through

  function b64(s) {
    const bin = atob(s), out = new Uint8Array(bin.length);
    for (let i = 0; i < bin.length; i++) out[i] = bin.charCodeAt(i);
    return out;
  }

  function drawIcon(cv) {
    const d = cv.dataset;
    if (d.aic && window.AIC) {
      window.AIC.render(cv, CLEAR, b64(d.aic), S);
      return;
    }
    const dpr = window.devicePixelRatio || 1;
    cv.width = S * dpr; cv.height = S * dpr;
    const ctx = cv.getContext("2d");
    ctx.scale(dpr, dpr);
    ctx.fillStyle = "#fff";
    if (d.path) {
      // the board draws a glyph at about 60 % of the icon (aos_sym_44 at 74 px)
      const k = S * 0.6 / 24;
      ctx.translate(S / 2 - 12 * k, S / 2 - 12 * k);
      ctx.scale(k, k);
      ctx.fill(new Path2D(d.path));
    } else if (d.text) {
      ctx.textAlign = "center"; ctx.textBaseline = "middle";
      ctx.font = "600 " + Math.round(S * 0.32) + "px system-ui, -apple-system, sans-serif";
      ctx.fillText(d.text, S / 2, S / 2 + 1);
    }
  }

  const icons = document.querySelectorAll("canvas.ico");
  if ("IntersectionObserver" in window) {
    const io = new IntersectionObserver(entries => {
      for (const e of entries) if (e.isIntersecting) { io.unobserve(e.target); drawIcon(e.target); }
    }, { rootMargin: "400px" });
    icons.forEach(c => io.observe(c));
  } else {
    icons.forEach(drawIcon);
  }

  // An app's card, as the Store shows it: a tap on an app in the list. The
  // cards come from apps.json (tools/gen_site.py), fetched the first time.
  // The address takes #app/<id>, so a card can be linked to.
  const card = document.getElementById("appcard");
  let cards = null;
  const loadCards = () => cards || (cards = fetch("apps.json").then(r => r.json()));
  const LANGS = { es: "Spanish", en: "English", de: "German", fr: "French", it: "Italian", pt: "Portuguese" };
  const mb = n => n >= 1e6 ? (n / 1e6).toFixed(1) + " MB" : Math.max(1, Math.round(n / 1e3)) + " KB";
  const el = (tag, text, cls) => { const e = document.createElement(tag); e.textContent = text; if (cls) e.className = cls; return e; };

  async function openCard(id, push) {
    if (!card) return;
    let a;
    try { a = (await loadCards())[id]; } catch { a = null; }
    if (!a) return;

    const ico = card.querySelector("canvas.ico");
    ico.style.background = a.icon.bg;
    for (const k of ["aic", "path", "text"]) { if (a.icon[k]) ico.dataset[k] = a.icon[k]; else delete ico.dataset[k]; }
    drawIcon(ico);

    card.querySelector("#ac-name").textContent = a.name;
    card.querySelector(".ac-meta").textContent = [a.cat, a.ver, a.size ? mb(a.size) : ""].filter(Boolean).join(" · ");
    card.querySelector(".ac-about").textContent = a.about;

    const chips = card.querySelector(".ac-chips");
    chips.replaceChildren(...a.needs.map(n => el("span", n, "need")), ...a.feat.map(f => el("span", f)));

    const shots = card.querySelector(".ac-shots");
    shots.replaceChildren(...a.shots.map((s, i) => {
      const img = new Image(s.w, s.h);
      img.loading = "lazy"; img.decoding = "async"; img.src = s.src;
      img.alt = `${a.name}, picture ${i + 1} of ${a.shots.length}`;
      return img;
    }));
    shots.scrollLeft = 0;

    card.querySelector(".ac-desc").replaceChildren(...(a.desc || "").split(/\n\s*\n/).filter(Boolean).map(p => el("p", p)));

    const extras = card.querySelector(".ac-extras");
    extras.textContent = a.extras.length
      ? "Extras on its page in the Store: " + a.extras.map(x => `${x.name} (${mb(x.size)})`).join(", ") + "."
      : "";

    const links = card.querySelector(".ac-links");
    links.replaceChildren();
    if (a.src) { const l = el("a", "Source code"); l.href = a.src; links.append(l, " · "); }
    links.append(`Licence ${a.license}`);
    if (a.langs.length) links.append(" · " + a.langs.map(l => LANGS[l] || l).join(", "));

    if (push !== false) history.replaceState(null, "", "#app/" + encodeURIComponent(id));
    if (!card.open) card.showModal();
    card.scrollTop = 0;
  }

  if (card) {
    document.querySelectorAll(".applist .app").forEach(b => b.addEventListener("click", () => openCard(b.dataset.id)));
    document.querySelectorAll("[data-open-app]").forEach(b => b.addEventListener("click", () => openCard(b.dataset.openApp)));
    card.querySelector(".ac-close").addEventListener("click", () => card.close());
    // a tap on the dark around the card closes it
    // (the dialog's own padding is the dialog too: so by where, not by target)
    card.addEventListener("click", e => {
      const r = card.getBoundingClientRect();
      if (e.clientX < r.left || e.clientX > r.right || e.clientY < r.top || e.clientY > r.bottom) card.close();
    });
    card.addEventListener("close", () => {
      if (location.hash.startsWith("#app/")) history.replaceState(null, "", "#apps");
    });
    const fromHash = () => {
      const m = location.hash.match(/^#app\/(.+)$/);
      if (m) openCard(decodeURIComponent(m[1]), false);
    };
    window.addEventListener("hashchange", fromHash);
    fromHash();
  }

  // The pinout, on a phone, is wider than the screen and scrolls in its own
  // box: it starts on the header itself, in the middle.
  const pin = document.querySelector("figure.pinout");
  if (pin) {
    const centre = () => { if (pin.scrollWidth > pin.clientWidth) pin.scrollLeft = (pin.scrollWidth - pin.clientWidth) / 2; };
    // its width is the CSS's, known before the picture loads
    centre();
    window.addEventListener("resize", centre);
  }

  // A tap on a picture of the workshop or the gallery shows it bigger.
  const box = document.createElement("div");
  box.className = "lightbox";
  box.setAttribute("role", "dialog");
  box.setAttribute("aria-label", "Picture");
  box.innerHTML = '<img alt=""><p></p>';
  box.hidden = true;
  document.body.appendChild(box);
  const close = () => { box.hidden = true; document.body.classList.remove("noscroll"); };
  box.addEventListener("click", close);
  document.addEventListener("keydown", e => { if (e.key === "Escape") close(); });
  document.querySelectorAll("figure img, .machine > img").forEach(img => {
    img.addEventListener("click", () => {
      box.querySelector("img").src = img.currentSrc || img.src;
      box.querySelector("img").alt = img.alt;
      const fig = img.closest("figure");
      const cap = fig && fig.querySelector("figcaption");
      box.querySelector("p").textContent = cap ? cap.textContent : img.alt;
      box.hidden = false;
      document.body.classList.add("noscroll");
    });
  });
})();
