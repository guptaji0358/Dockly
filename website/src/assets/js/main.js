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
      $$(".reveal, .step").forEach((el) => el.classList.add("is-visible"));
      $$(".section--border").forEach((el) => el.classList.add("is-divider-visible"));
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

  /* Sticky header + scroll-linked storytelling engine (progress, hero depth, parallax) */
  const header = $(".site-header");
  const progressBar = document.createElement("div");
  progressBar.className = "scroll-progress";
  progressBar.setAttribute("aria-hidden", "true");
  header?.appendChild(progressBar);

  const heroSection = $(".hero");
  const parallaxItems = $$("[data-parallax]").map((el) => ({
    el,
    speed: parseFloat(el.dataset.parallax || "18") || 18,
  }));

  let scrollTicking = false;
  const updateScroll = () => {
    scrollTicking = false;
    const y = window.scrollY;
    const vh = window.innerHeight || 800;
    header?.classList.toggle("is-stuck", y > 8);
    const maxScroll = Math.max(1, document.documentElement.scrollHeight - vh);
    const ratio = Math.min(1, Math.max(0, y / maxScroll));
    document.documentElement.style.setProperty("--scroll-progress", ratio.toFixed(4));

    if (reduceMotion || window.innerWidth <= 980) {
      document.documentElement.style.setProperty("--hero-p", "0");
      parallaxItems.forEach(({ el }) => el.style.removeProperty("--parallax-y"));
      return;
    }

    if (heroSection) {
      const heroRect = heroSection.getBoundingClientRect();
      const heroSpan = Math.max(240, heroRect.height * 0.85);
      const heroP = Math.min(1, Math.max(0, -heroRect.top / heroSpan));
      document.documentElement.style.setProperty("--hero-p", heroP.toFixed(4));
    }

    const viewportCenter = vh * 0.5;
    for (let i = 0; i < parallaxItems.length; i++) {
      const { el, speed } = parallaxItems[i];
      const rect = el.getBoundingClientRect();
      if (rect.bottom < -120 || rect.top > vh + 120) continue;
      const elCenter = rect.top + rect.height * 0.5;
      const norm = Math.max(-1, Math.min(1, (elCenter - viewportCenter) / vh));
      el.style.setProperty("--parallax-y", `${(norm * speed).toFixed(1)}px`);
    }
  };
  const onScroll = () => {
    if (scrollTicking) return;
    scrollTicking = true;
    requestAnimationFrame(updateScroll);
  };
  updateScroll();
  window.addEventListener("scroll", onScroll, { passive: true });
  window.addEventListener("resize", onScroll, { passive: true });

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

  /* Current page + sliding desktop nav indicator */
  const current = location.pathname.split("/").pop() || "index.html";
  let activeNavLink = null;
  $$(".site-nav a").forEach((a) => {
    const href = a.getAttribute("href");
    if (href === current || (current === "" && href === "index.html")) {
      a.setAttribute("aria-current", "page");
      activeNavLink = a;
    }
  });

  const setupNavIndicator = () => {
    if (!nav || !activeNavLink) return;
    const indicator = document.createElement("span");
    indicator.className = "nav-indicator";
    indicator.setAttribute("aria-hidden", "true");
    nav.appendChild(indicator);
    nav.classList.add("has-indicator");

    const moveTo = (el) => {
      if (!el || window.innerWidth <= 980) return;
      const navRect = nav.getBoundingClientRect();
      const linkRect = el.getBoundingClientRect();
      const pad = 14;
      const width = Math.max(16, linkRect.width - pad * 2);
      const x = linkRect.left - navRect.left + pad;
      indicator.style.width = `${width}px`;
      indicator.style.transform = `translate3d(${x}px, 0, 0)`;
    };

    moveTo(activeNavLink);
    $$(".site-nav a").forEach((a) => {
      a.addEventListener("mouseenter", () => moveTo(a));
      a.addEventListener("focus", () => moveTo(a));
    });
    nav.addEventListener("mouseleave", () => moveTo(activeNavLink));
    window.addEventListener("resize", () => moveTo(activeNavLink), { passive: true });
  };
  setupNavIndicator();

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

  /* Masked word-by-word typographic reveals for hero & section headings */
  const setupTextReveals = () => {
    if (reduceMotion) return;
    const headings = $$("h1, .section-head h2, .split h2, .cta-band h2, .doc-block h2");
    headings.forEach((h) => {
      if (h.dataset.textSplitDone) return;
      h.dataset.textSplitDone = "1";
      let wordIndex = 0;

      const wrapText = (text, extraClass = "") => {
        const frag = document.createDocumentFragment();
        const tokens = text.split(/(\s+)/);
        tokens.forEach((tok) => {
          if (!tok) return;
          if (/^\s+$/.test(tok)) {
            frag.appendChild(document.createTextNode(tok));
          } else {
            const clip = document.createElement("span");
            clip.className = "rw-clip";
            const word = document.createElement("span");
            word.className = extraClass ? `rw ${extraClass}` : "rw";
            word.style.setProperty("--rw-delay", `${Math.min(wordIndex, 10) * 48}ms`);
            word.textContent = tok;
            clip.appendChild(word);
            frag.appendChild(clip);
            wordIndex += 1;
          }
        });
        return frag;
      };

      const nodes = Array.from(h.childNodes);
      const rebuilt = document.createDocumentFragment();
      nodes.forEach((node) => {
        if (node.nodeType === Node.TEXT_NODE) {
          rebuilt.appendChild(wrapText(node.textContent || ""));
        } else if (node.nodeType === Node.ELEMENT_NODE && node.classList.contains("accent")) {
          rebuilt.appendChild(wrapText(node.textContent || "", "accent"));
        } else {
          rebuilt.appendChild(node.cloneNode(true));
        }
      });
      h.textContent = "";
      h.appendChild(rebuilt);
    });
  };

  /* Stagger groups: children receive a short, capped reveal delay + optional variant */
  const prepareStagger = () => {
    $$("[data-stagger]").forEach((group) => {
      const variant = group.dataset.staggerVariant || "";
      const stepMs = parseInt(group.dataset.staggerStep || "70", 10) || 70;
      const maxSteps = parseInt(group.dataset.staggerMax || "8", 10) || 8;
      Array.from(group.children).forEach((child, index) => {
        child.classList.add("reveal");
        if (variant && !child.dataset.reveal) {
          child.dataset.reveal = variant;
        }
        if (!child.style.getPropertyValue("--reveal-delay")) {
          child.style.setProperty("--reveal-delay", `${Math.min(index, maxSteps) * stepMs}ms`);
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
      if (rect.top < window.innerHeight * 0.92) {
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

  /* Hero ambient graphics + subtle scroll parallax */
  const setupHeroAmbient = () => {
    const heroVisual = $(".hero-visual");
    if (!heroVisual || reduceMotion) return;
    const ambient = document.createElement("div");
    ambient.className = "hero-ambient";
    ambient.setAttribute("aria-hidden", "true");
    ambient.innerHTML = '<div class="hero-orb hero-orb--1"></div><div class="hero-orb hero-orb--2"></div><div class="hero-ring"></div>';
    heroVisual.prepend(ambient);

    let parallaxTicking = false;
    const updateParallax = () => {
      parallaxTicking = false;
      if (reduceMotion || window.scrollY > window.innerHeight * 1.2) return;
      const offset = Math.min(36, window.scrollY * 0.08);
      ambient.style.transform = `translate3d(0, ${offset.toFixed(1)}px, 0)`;
    };
    window.addEventListener("scroll", () => {
      if (parallaxTicking) return;
      parallaxTicking = true;
      requestAnimationFrame(updateParallax);
    }, { passive: true });
  };

  /* Interactive app-card launch feedback inside preview */
  const setupAppCardFeedback = () => {
    $$("[data-app-demo]").forEach((root) => {
      const titleEl = $("[data-app-title]", root);
      let restoreTimer;
      $$(".app-card", root).forEach((card) => {
        card.addEventListener("click", () => {
          const name = $("h4", card)?.textContent?.trim();
          card.classList.remove("is-launching");
          void card.offsetWidth;
          card.classList.add("is-launching");
          if (titleEl && name) {
            const activeNav = $(".nav-item.is-active", root);
            const fallback = activeNav?.dataset.appLabel || activeNav?.textContent?.trim() || "Home";
            titleEl.textContent = `Launching ${name}...`;
            clearTimeout(restoreTimer);
            restoreTimer = setTimeout(() => {
              titleEl.textContent = fallback;
            }, 1300);
          }
        });
      });
    });
  };

  /* Cursor spotlight + restrained 3D tilt (fine pointer hover devices only) */
  const setupPointerEffects = () => {
    if (reduceMotion || !window.matchMedia("(hover: hover) and (pointer: fine)").matches) return;
    const tiltTargets = new Set($$(".app-window, .showcase, .feature-card"));
    const spotTargets = $$(".app-window, .showcase, .feature-card, .panel, .cta-band, .app-card");

    spotTargets.forEach((el) => {
      let rafId = 0;
      let lastEvent = null;
      const apply = () => {
        rafId = 0;
        if (!lastEvent || reduceMotion) return;
        const rect = el.getBoundingClientRect();
        if (!rect.width || !rect.height) return;
        const x = lastEvent.clientX - rect.left;
        const y = lastEvent.clientY - rect.top;
        el.style.setProperty("--mx", `${x.toFixed(1)}px`);
        el.style.setProperty("--my", `${y.toFixed(1)}px`);
        el.style.setProperty("--spot-opacity", "1");

        if (tiltTargets.has(el)) {
          const maxTilt = el.classList.contains("feature-card") ? 2.4 : 1.6;
          const nx = (x / rect.width) * 2 - 1;
          const ny = (y / rect.height) * 2 - 1;
          el.style.setProperty("--tilt-x", `${(-ny * maxTilt).toFixed(2)}deg`);
          el.style.setProperty("--tilt-y", `${(nx * maxTilt).toFixed(2)}deg`);
        }
      };

      el.addEventListener("pointermove", (e) => {
        lastEvent = e;
        if (!rafId) rafId = requestAnimationFrame(apply);
      });
      el.addEventListener("pointerleave", () => {
        if (rafId) { cancelAnimationFrame(rafId); rafId = 0; }
        el.style.setProperty("--spot-opacity", "0");
        if (tiltTargets.has(el)) {
          el.style.setProperty("--tilt-x", "0deg");
          el.style.setProperty("--tilt-y", "0deg");
        }
      });
    });
  };

  /* Animated section dividers & workflow steps */
  const setupDividersAndSteps = () => {
    const dividers = $$(".section--border");
    const steps = $$(".step");
    if (reduceMotion || !("IntersectionObserver" in window)) {
      dividers.forEach((el) => el.classList.add("is-divider-visible"));
      steps.forEach((el) => el.classList.add("is-visible"));
      return;
    }
    const obs = new IntersectionObserver((entries, observer) => {
      entries.forEach((entry) => {
        if (!entry.isIntersecting) return;
        if (entry.target.classList.contains("section--border")) {
          entry.target.classList.add("is-divider-visible");
        }
        if (entry.target.classList.contains("step")) {
          entry.target.classList.add("is-visible");
        }
        observer.unobserve(entry.target);
      });
    }, { threshold: 0.08, rootMargin: "0px 0px -30px 0px" });
    [...dividers, ...steps].forEach((el) => obs.observe(el));
  };

  /* Smooth FAQ accordion transitions */
  const setupSmoothFaq = () => {
    $$("details.faq").forEach((details) => {
      const summary = $("summary", details);
      const content = $("p", details);
      if (!summary || !content || !details.animate) return;
      let anim = null;
      let isClosing = false;
      let isExpanding = false;

      summary.addEventListener("click", (e) => {
        if (reduceMotion) return;
        e.preventDefault();
        details.style.overflow = "hidden";
        if (isClosing || !details.open) {
          isExpanding = true;
          isClosing = false;
          if (anim) anim.cancel();
          const startH = `${details.offsetHeight}px`;
          details.open = true;
          const endH = `${summary.offsetHeight + content.offsetHeight}px`;
          anim = details.animate(
            [{ height: startH }, { height: endH }],
            { duration: 280, easing: "cubic-bezier(0.22, 1, 0.36, 1)" }
          );
          anim.onfinish = () => {
            details.style.height = "";
            details.style.overflow = "";
            isExpanding = false;
            anim = null;
          };
          anim.oncancel = () => { isExpanding = false; };
        } else if (isExpanding || details.open) {
          isClosing = true;
          isExpanding = false;
          if (anim) anim.cancel();
          const startH = `${details.offsetHeight}px`;
          const endH = `${summary.offsetHeight}px`;
          anim = details.animate(
            [{ height: startH }, { height: endH }],
            { duration: 240, easing: "cubic-bezier(0.4, 0, 0.2, 1)" }
          );
          anim.onfinish = () => {
            details.open = false;
            details.style.height = "";
            details.style.overflow = "";
            isClosing = false;
            anim = null;
          };
          anim.oncancel = () => { isClosing = false; };
        }
      });
    });
  };

  /* Guide contents indicator + target pulse */
  const setupSectionNav = () => {
    const aside = $(".docs-aside");
    if (!aside) return;
    const links = $$('a[href^="#"]', aside);
    const targets = links.map((a) => document.getElementById(a.hash.slice(1))).filter(Boolean);
    if (!targets.length) return;

    links.forEach((a) => {
      a.addEventListener("click", () => {
        if (reduceMotion) return;
        const target = document.getElementById(a.hash.slice(1));
        if (!target) return;
        target.classList.remove("is-target-pulse");
        void target.offsetWidth;
        target.classList.add("is-target-pulse");
        setTimeout(() => target.classList.remove("is-target-pulse"), 900);
      });
    });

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

  setupTextReveals();
  prepareStagger();
  setupHeroAmbient();
  setupReveals();
  setupPreviews();
  setupAppCardFeedback();
  setupPointerEffects();
  setupDividersAndSteps();
  setupSmoothFaq();
  setupSectionNav();

  /* Start the staggered page entrance after initial styles are applied */
  void document.body.offsetWidth;
  document.body.classList.add("is-ready");
})();
