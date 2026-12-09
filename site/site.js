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
  document.querySelectorAll("figure img").forEach(img => {
    img.addEventListener("click", () => {
      box.querySelector("img").src = img.currentSrc || img.src;
      box.querySelector("img").alt = img.alt;
      const cap = img.closest("figure").querySelector("figcaption");
      box.querySelector("p").textContent = cap ? cap.textContent : img.alt;
      box.hidden = false;
      document.body.classList.add("noscroll");
    });
  });
})();
