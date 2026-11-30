(() => {
  "use strict";

  const $ = (s, c = document) => c.querySelector(s);
  const $$ = (s, c = document) => Array.from(c.querySelectorAll(s));
  const motionQuery = window.matchMedia("(prefers-reduced-motion: reduce)");
  let reduceMotion = motionQuery.matches;

  const syncMotion = () => {
    reduceMotion = motionQuery.matches;
    document.documentElement.dataset.motion = reduceMotion ? "reduced" : "full";
    if (reduceMotion) {
      $$(".reveal").forEach((el) => el.classList.add("is-visible"));
      $$("[data-app-demo]").forEach((el) => el.classList.add("is-preview-ready"));
    }
  };
  syncMotion();
  if (motionQuery.addEventListener) motionQuery.addEventListener("change", syncMotion);
  else motionQuery.addListener?.(syncMotion);

  /* Theme */
  const stored = (() => { try { return localStorage.getItem("dockly-theme"); } catch { return null; } })();
  const applyTheme = (theme) => {
    document.documentElement.dataset.theme = theme;
    const meta = $('meta[name="theme-color"]');
    if (meta) meta.content = theme === "light" ? "#e9f1ff" : "#060913";
    const btn = $("[data-theme-toggle]");
    if (btn) {
      const next = theme === "light" ? "dark" : "light";
      const label = `Switch to ${next} theme`;
      btn.setAttribute("aria-label", label);
      btn.setAttribute("data-tooltip", label);
      btn.setAttribute("aria-pressed", String(theme === "dark"));
    }
  };
  applyTheme(stored || "dark");
  $("[data-theme-toggle]")?.addEventListener("click", () => {
    const next = document.documentElement.dataset.theme === "light" ? "dark" : "light";
    applyTheme(next);
    try { localStorage.setItem("dockly-theme", next); } catch {}
  });

  /* Sticky header */
  const header = $(".site-header");
  const onScroll = () => header?.classList.toggle("is-stuck", window.scrollY > 8);
  onScroll();
  window.addEventListener("scroll", onScroll, { passive: true });

  /* Mobile nav */
  const navToggle = $("[data-nav-toggle]");
  const nav = $(".site-nav");
  const closeNav = () => {
    nav?.classList.remove("is-open");
    navToggle?.setAttribute("aria-expanded", "false");
    navToggle?.setAttribute("aria-label", "Open navigation");
    navToggle?.setAttribute("data-tooltip", "Open navigation");
  };
  navToggle?.addEventListener("click", () => {
    const open = nav?.classList.toggle("is-open") ?? false;
    const label = open ? "Close navigation" : "Open navigation";
    navToggle.setAttribute("aria-expanded", String(open));
    navToggle.setAttribute("aria-label", label);
    navToggle.setAttribute("data-tooltip", label);
  });
  $$(".site-nav a").forEach((a) => a.addEventListener("click", closeNav));
  document.addEventListener("click", (e) => {
    if (!nav?.contains(e.target) && e.target !== navToggle && !navToggle?.contains(e.target)) closeNav();
  });
  document.addEventListener("keydown", (e) => { if (e.key === "Escape") closeNav(); });

  /* Current page */
  const current = location.pathname.split("/").pop() || "index.html";
  $$(".site-nav a").forEach((a) => {
    const href = a.getAttribute("href");
    if (href === current || (current === "" && href === "index.html")) a.setAttribute("aria-current", "page");
  });

  /* App mock navigation */
  $$("[data-app-nav]").forEach((btn) => {
    btn.addEventListener("click", () => {
      const target = btn.dataset.appNav;
      const root = btn.closest("[data-app-demo]");
      if (!root) return;
      $$("[data-app-nav]", root).forEach((b) => {
        b.classList.toggle("is-active", b === btn);
        if (b === btn) b.setAttribute("aria-current", "true");
        else b.removeAttribute("aria-current");
      });
      $$("[data-view]", root).forEach((v) => v.classList.toggle("is-active", v.dataset.view === target));
      const label = $("[data-app-title]", root);
      if (label) label.textContent = btn.dataset.appLabel || btn.textContent.trim();
    });
  });

  /* App mock layout switcher */
  $$("[data-app-layout]").forEach((btn) => {
    btn.addEventListener("click", () => {
      const layout = btn.dataset.appLayout;
      const root = btn.closest("[data-app-demo]");
      if (!root || !layout) return;
      root.dataset.layout = layout;
      $$("[data-app-layout]", root).forEach((b) => {
        const active = b === btn;
        b.classList.toggle("is-active", active);
        b.setAttribute("aria-pressed", String(active));
      });
    });
  });

  /* Copy-to-clipboard icon buttons */
  $$("[data-copy]").forEach((btn) => {
    let timer;
    btn.addEventListener("click", async () => {
      const text = btn.dataset.copy;
      if (!text) return;
      try {
        await navigator.clipboard.writeText(text);
      } catch {
        const area = document.createElement("textarea");
        area.value = text;
        area.style.position = "fixed";
        area.style.opacity = "0";
        document.body.appendChild(area);
        area.select();
        document.execCommand("copy");
        area.remove();
      }
      const idleLabel = btn.dataset.copyLabel || "Copy";
      btn.classList.add("is-copied");
      btn.setAttribute("data-tooltip", "Copied!");
      btn.setAttribute("aria-label", "Copied!");
      clearTimeout(timer);
      timer = setTimeout(() => {
        btn.classList.remove("is-copied");
        btn.setAttribute("data-tooltip", idleLabel);
        btn.setAttribute("aria-label", idleLabel);
      }, 1800);
    });
  });

  /* Stagger groups: children receive a short, capped reveal delay */
  const prepareStagger = () => {
    $$("[data-stagger]").forEach((group) => {
      Array.from(group.children).forEach((child, index) => {
        child.classList.add("reveal");
        if (!child.style.getPropertyValue("--reveal-delay")) {
          child.style.setProperty("--reveal-delay", `${Math.min(index, 7) * 70}ms`);
        }
      });
    });
  };

  /* Scroll reveal */
  const setupReveals = () => {
    const items = $$(".reveal");
    if (reduceMotion || !("IntersectionObserver" in window)) {
      items.forEach((el) => el.classList.add("is-visible"));
      return;
    }
    const observer = new IntersectionObserver((entries, obs) => {
      entries.forEach((entry) => {
        if (!entry.isIntersecting) return;
        entry.target.classList.add("is-visible");
        obs.unobserve(entry.target);
      });
    }, { threshold: 0.1, rootMargin: "0px 0px -40px 0px" });
    items.forEach((el) => {
      const rect = el.getBoundingClientRect();
      if (rect.top < window.innerHeight * 0.9 && rect.bottom > 0) {
        el.classList.add("is-visible");
        return;
      }
      observer.observe(el);
    });
  };

  /* Application preview: reveal once, then animate contents on each view switch */
  const setupPreviews = () => {
    $$("[data-app-demo]").forEach((root) => {
      $$(".app-card, .list-row, .recent-item", root).forEach((el) => {
        const siblings = $$(".app-card, .list-row, .recent-item", el.parentElement);
        el.style.setProperty("--preview-delay", `${Math.max(0, siblings.indexOf(el)) * 60}ms`);
      });

      if (reduceMotion || !("IntersectionObserver" in window)) {
        root.classList.add("is-preview-ready");
        return;
      }
      const observer = new IntersectionObserver((entries) => {
        entries.forEach((entry) => {
          if (!entry.isIntersecting) return;
          root.classList.add("is-preview-ready");
          observer.disconnect();
        });
      }, { threshold: 0.18, rootMargin: "0px 0px -32px 0px" });
      const rect = root.getBoundingClientRect();
      if (rect.top < window.innerHeight * 0.9 && rect.bottom > 0) root.classList.add("is-preview-ready");
      else observer.observe(root);
    });
  };

  /* Guide contents indicator */
  const setupSectionNav = () => {
    const aside = $(".docs-aside");
    if (!aside) return;
    const links = $$('a[href^="#"]', aside);
    const targets = links.map((a) => document.getElementById(a.hash.slice(1))).filter(Boolean);
    if (!targets.length) return;

    const update = () => {
      const marker = window.innerHeight * 0.45;
      let active = null;
      targets.forEach((target) => {
        const rect = target.getBoundingClientRect();
        if (rect.top <= marker && rect.bottom > 0) active = target;
      });
      links.forEach((a) => a.classList.toggle("is-active", Boolean(active) && a.hash === `#${active.id}`));
    };

    if (reduceMotion || !("IntersectionObserver" in window)) {
      links.forEach((a) => a.classList.remove("is-active"));
      return;
    }
    const observer = new IntersectionObserver(update, {
      threshold: [0, 0.2, 0.6],
      rootMargin: "-20% 0px -55% 0px"
    });
    targets.forEach((target) => observer.observe(target));
    update();
  };

  prepareStagger();
  setupReveals();
  setupPreviews();
  setupSectionNav();

  /* Start the staggered page entrance after initial styles are applied */
  void document.body.offsetWidth;
  document.body.classList.add("is-ready");
})();
