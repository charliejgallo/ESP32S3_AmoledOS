// The apps' icons, drawn as the watch draws them; the card of an app or a
// watchface on a tap; a bigger view of a photo on a tap.
(function () {
  "use strict";

  // The icons. Each canvas has the app's colours (data-a, data-b) and one of:
  // data-aic, the AIC blob the portal's aic.js interprets on its circle;
  // data-path, an LVGL symbol's outline (Font Awesome, data-w wide of 512).
  const S = 82;                     // the launcher's size: the blobs are tuned to it

  function b64(s) {
    const bin = atob(s), out = new Uint8Array(bin.length);
    for (let i = 0; i < bin.length; i++) out[i] = bin.charCodeAt(i);
    return out;
  }

  function drawIcon(cv) {
    const d = cv.dataset;
    const colors = { color_a: d.a || "0A84FF", color_b: d.b || "003C8A" };
    if (d.aic && window.AIC) {
      window.AIC.render(cv, colors, b64(d.aic), S);
      return;
    }
    const dpr = window.devicePixelRatio || 1;
    cv.width = S * dpr; cv.height = S * dpr;
    const ctx = cv.getContext("2d");
    ctx.scale(dpr, dpr);
    const g = ctx.createLinearGradient(0, 0, 0, S);
    g.addColorStop(0, "#" + colors.color_a); g.addColorStop(1, "#" + colors.color_b);
    ctx.fillStyle = g;
    ctx.beginPath(); ctx.arc(S / 2, S / 2, S / 2, 0, Math.PI * 2); ctx.fill();
    if (d.path) {
      // the watch draws the symbol in its 28 px title font on an 82 px icon
      const k = S * 0.34 / 512, w = +d.w || 512;
      ctx.translate(S / 2 - w * k / 2, S / 2 - 256 * k);
      ctx.scale(k, k);
      ctx.fillStyle = "#fff";
      ctx.fill(new Path2D(d.path));
    }
  }

  const icons = document.querySelectorAll("canvas.ico[data-a]");
  if ("IntersectionObserver" in window) {
    const io = new IntersectionObserver(entries => {
      for (const e of entries) if (e.isIntersecting) { io.unobserve(e.target); drawIcon(e.target); }
    }, { rootMargin: "400px" });
    icons.forEach(c => io.observe(c));
  } else {
    icons.forEach(drawIcon);
  }

  // The card of an app or a face: a tap on it in a list. The cards come from
  // cards.json (tools/gen_site.py), fetched the first time. The address takes
  // #app/<id>, so a card can be linked to.
  const card = document.getElementById("card");
  let cards = null;
  const loadCards = () => cards || (cards = fetch("cards.json").then(r => r.json()));
  const mb = n => n >= 1e6 ? (n / 1e6).toFixed(1) + " MB" : Math.max(1, Math.round(n / 1e3)) + " KB";
  const el = (tag, text, cls) => { const e = document.createElement(tag); e.textContent = text; if (cls) e.className = cls; return e; };
  const items = "[data-id]";

  async function openCard(id, push) {
    const btn = document.querySelector(`button${items}[data-id="${CSS.escape(id)}"]`);
    if (!card || !btn) return;
    let a;
    try { a = (await loadCards())[id]; } catch { a = null; }
    if (!a) return;

    const ico = card.querySelector("canvas.ico");
    const src = btn.querySelector("canvas.ico");
    ico.hidden = !src;
    card.querySelector(".c-head").classList.toggle("no-ico", !src);
    card.classList.toggle("is-face", a.kind === "face");
    if (src) {
      ico.style.background = src.style.background;
      for (const k of ["a", "b", "aic", "path", "w"]) { if (src.dataset[k]) ico.dataset[k] = src.dataset[k]; else delete ico.dataset[k]; }
      drawIcon(ico);
    }

    card.querySelector("#c-name").textContent = a.name;
    card.querySelector(".c-meta").textContent = [...a.meta, a.size ? mb(a.size) : ""].filter(Boolean).join(" · ");
    card.querySelector(".c-about").textContent = a.about;

    const shots = card.querySelector(".c-shots");
    shots.replaceChildren(...a.shots.map((s, i) => {
      const w = document.createElement("span");
      w.className = "watch";
      const img = new Image();
      img.decoding = "async"; img.src = s;
      img.alt = `${a.name}, picture ${i + 1} of ${a.shots.length}`;
      w.append(img);
      return w;
    }));
    shots.scrollLeft = 0;

    // a face's other pictures: wide ones, several screens side by side
    card.querySelector(".c-extras").replaceChildren(...(a.extras || []).map(x => {
      const f = document.createElement("figure");
      const img = new Image();
      img.decoding = "async"; img.src = x.src; img.alt = x.cap;
      f.append(img, el("figcaption", x.cap));
      return f;
    }));

    const links = card.querySelector(".c-links");
    links.replaceChildren();
    if (a.by) {
      const l = el(a.by.url ? "a" : "span", `By ${a.by.name}`);
      if (a.by.url) l.href = a.by.url;
      links.append(l, " · ");
    }
    if (a.src) { const l = el("a", "Source code"); l.href = a.src; links.append(l); }

    if (push !== false) history.replaceState(null, "", "#app/" + encodeURIComponent(id));
    if (!card.open) card.showModal();
    card.scrollTop = 0;
  }

  if (card) {
    document.querySelectorAll(`button${items}`).forEach(b => b.addEventListener("click", () => openCard(b.dataset.id)));
    card.querySelector(".c-close").addEventListener("click", () => card.close());
    // a tap on the dark around the card closes it
    // (the dialog's own padding is the dialog too: so by where, not by target)
    card.addEventListener("click", e => {
      const r = card.getBoundingClientRect();
      if (e.clientX < r.left || e.clientX > r.right || e.clientY < r.top || e.clientY > r.bottom) card.close();
    });
    card.addEventListener("close", () => {
      if (location.hash.startsWith("#app/")) history.replaceState(null, "", location.pathname + location.search);
    });
    const fromHash = () => {
      const m = location.hash.match(/^#app\/(.+)$/);
      if (m) openCard(decodeURIComponent(m[1]), false);
    };
    window.addEventListener("hashchange", fromHash);
    fromHash();
  }

  // A tap on a photo of the gallery shows it bigger.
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
  document.querySelectorAll(".gallery figure img").forEach(img => {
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
