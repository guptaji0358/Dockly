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

  /* Features page: interactive spatial hero, 4-act theater, data inspector & skin studio */
  const setupFeaturesExperience = () => {
    /* 1. Hero Spatial & Radial Ring Stage */
    const heroStage = $("[data-hero-stage]");
    if (heroStage) {
      const labelEl = $("[data-hero-stage-label]", heroStage);
      const statusEl = $("[data-hero-stage-status]", heroStage);
      const modeNames = {
        honeycomb: "Honeycomb spatial map",
        orbit: "Orbit spatial view",
        ring: "Radial ring (Ctrl+Space)"
      };
      const setMode = (mode) => {
        heroStage.dataset.mode = mode;
        $$("[data-hero-mode]", heroStage).forEach((btn) => {
          const active = btn.dataset.heroMode === mode;
          btn.classList.toggle("is-active", active);
          btn.setAttribute("aria-pressed", String(active));
        });
        if (labelEl) labelEl.textContent = modeNames[mode] || mode;
      };
      $$("[data-hero-mode]", heroStage).forEach((btn) => {
        btn.addEventListener("click", () => setMode(btn.dataset.heroMode));
      });
      $$(".hex-node, .ring-node", heroStage).forEach((node) => {
        node.addEventListener("click", () => {
          $$(".hex-node", heroStage).forEach((n) => n.classList.remove("is-selected"));
          if (node.classList.contains("hex-node")) node.classList.add("is-selected");
          if (statusEl) {
            statusEl.textContent = `${node.dataset.nodeName} — ${node.dataset.nodeKind}`;
          }
        });
      });
      $("[data-ring-pulse]", heroStage)?.addEventListener("click", () => {
        setMode("honeycomb");
        if (statusEl) statusEl.textContent = "Returned to Honeycomb spatial map";
      });
    }

    /* 2. 4-Act Interactive Feature Theater */
    const theater = $("[data-feature-theater]");
    if (theater) {
      const tabs = $$("[data-theater-tab]", theater);
      const panels = $$("[data-theater-panel]", theater);
      const activateTab = (name) => {
        tabs.forEach((t) => {
          const active = t.dataset.theaterTab === name;
          t.classList.toggle("is-active", active);
          t.setAttribute("aria-selected", String(active));
        });
        panels.forEach((p) => {
          const active = p.dataset.theaterPanel === name;
          p.classList.toggle("is-active", active);
          p.hidden = !active;
        });
      };
      tabs.forEach((tab, idx) => {
        tab.addEventListener("click", () => activateTab(tab.dataset.theaterTab));
        tab.addEventListener("keydown", (e) => {
          if (!["ArrowDown", "ArrowUp", "ArrowLeft", "ArrowRight"].includes(e.key)) return;
          e.preventDefault();
          const dir = (e.key === "ArrowDown" || e.key === "ArrowRight") ? 1 : -1;
          const next = tabs[(idx + dir + tabs.length) % tabs.length];
          next.focus();
          activateTab(next.dataset.theaterTab);
        });
      });

      /* Act 1: Layout & Card Size simulator */
      const simSurface = $("[data-sim-surface]", theater);
      const simLabel = $("[data-sim-layout-label]", theater);
      $$("[data-sim-layout]", theater).forEach((btn) => {
        btn.addEventListener("click", () => {
          const layout = btn.dataset.simLayout;
          if (simSurface) simSurface.dataset.layout = layout;
          if (simLabel) simLabel.textContent = layout.charAt(0).toUpperCase() + layout.slice(1);
          $$("[data-sim-layout]", theater).forEach((b) => {
            const active = b === btn;
            b.classList.toggle("is-active", active);
            b.setAttribute("aria-pressed", String(active));
          });
        });
      });
      $("[data-sim-size]", theater)?.addEventListener("input", (e) => {
        if (simSurface) simSurface.dataset.size = e.target.value;
      });

      /* Act 2: Quick Launcher (Alt+Space) */
      const qlInput = $("[data-ql-input]", theater);
      const qlResults = $("[data-ql-results]", theater);
      const qlFeedback = $("[data-ql-feedback]", theater);
      const qlItems = [
        { name: "Visual Studio Code", cat: "Software", fav: true, recent: true },
        { name: "GitHub · Dockly", cat: "Web · Sites", fav: true, recent: true },
        { name: "Morning Stack", cat: "Collection", fav: true, recent: false },
        { name: "Git Bash", cat: "Software", fav: false, recent: true },
        { name: "Architecture.pdf", cat: "Documents", fav: false, recent: true },
        { name: "Sprint Notes.md", cat: "Documents", fav: false, recent: false },
        { name: "build.ps1", cat: "Documents · Code", fav: false, recent: false }
      ];
      let qlSelected = 0;
      let currentMatches = [];
      const renderQl = (query = "") => {
        if (!qlResults) return;
        const q = query.trim().toLowerCase();
        currentMatches = q
          ? qlItems.filter((it) => it.name.toLowerCase().includes(q) || it.cat.toLowerCase().includes(q))
          : qlItems.filter((it) => it.recent || it.fav);
        currentMatches.sort((a, b) => Number(b.fav) - Number(a.fav));
        qlSelected = 0;
        qlResults.innerHTML = "";
        if (!currentMatches.length) {
          qlResults.innerHTML = '<div class="ql-row"><span>No matching items in library.</span></div>';
          return;
        }
        currentMatches.slice(0, 5).forEach((item, i) => {
          const row = document.createElement("button");
          row.type = "button";
          row.className = `ql-row${i === 0 ? " is-selected" : ""}`;
          row.innerHTML = `<span class="ql-row-main"><strong>${item.name}</strong><small>${item.cat}</small></span>${item.fav ? '<span class="ql-fav" aria-label="Favorite">★</span>' : ""}`;
          row.addEventListener("click", () => {
            if (qlFeedback) qlFeedback.textContent = `Launching ${item.name}...`;
          });
          qlResults.appendChild(row);
        });
      };
      if (qlInput && qlResults) {
        renderQl("");
        qlInput.addEventListener("input", () => renderQl(qlInput.value));
        qlInput.addEventListener("keydown", (e) => {
          if (e.key === "Enter" && currentMatches[qlSelected]) {
            e.preventDefault();
            const chosen = currentMatches[qlSelected];
            if (qlFeedback) {
              qlFeedback.textContent = e.ctrlKey
                ? `Opening folder for ${chosen.name}...`
                : `Launching ${chosen.name}...`;
            }
          } else if (e.key === "Escape") {
            qlInput.value = "";
            renderQl("");
          }
        });
        $$("[data-ql-preset]", theater).forEach((btn) => {
          btn.addEventListener("click", () => {
            qlInput.value = btn.dataset.qlPreset || "";
            renderQl(qlInput.value);
            qlInput.focus();
          });
        });
      }

      /* Act 3: Sequential Workspace Launcher & Smart Drop Router */
      const wsBtn = $("[data-ws-launch]", theater);
      const wsStatus = $("[data-ws-status]", theater);
      const wsSteps = $$("[data-ws-item]", theater);
      let wsTimer = null;
      wsBtn?.addEventListener("click", () => {
        clearTimeout(wsTimer);
        wsSteps.forEach((s) => s.classList.remove("is-running", "is-done"));
        if (reduceMotion) {
          wsSteps.forEach((s) => s.classList.add("is-done"));
          if (wsStatus) wsStatus.textContent = "Launched all 4 items";
          return;
        }
        let idx = 0;
        const stepNext = () => {
          if (idx > 0) {
            wsSteps[idx - 1].classList.remove("is-running");
            wsSteps[idx - 1].classList.add("is-done");
          }
          if (idx >= wsSteps.length) {
            if (wsStatus) wsStatus.textContent = "Workspace ready · 4 launched";
            return;
          }
          wsSteps[idx].classList.add("is-running");
          if (wsStatus) wsStatus.textContent = `Launching ${idx + 1} of ${wsSteps.length}...`;
          idx += 1;
          wsTimer = setTimeout(stepNext, 420);
        };
        stepNext();
      });

      const dropResult = $("[data-drop-result]", theater);
      $$("[data-drop-target]", theater).forEach((chip) => {
        chip.addEventListener("click", () => {
          $$("[data-drop-target]", theater).forEach((c) => c.classList.remove("is-active"));
          chip.classList.add("is-active");
          if (dropResult) {
            dropResult.innerHTML = `<span class="drop-arrow" aria-hidden="true">→</span><span><code>${chip.textContent}</code> routed automatically to <strong>${chip.dataset.dropTarget}</strong></span>`;
          }
        });
      });

      /* Act 4: Target validation & repair */
      const healBadge = $("[data-heal-badge]", theater);
      const healPath = $("[data-heal-path]", theater);
      const healMsg = $("[data-heal-msg]", theater);
      $("[data-heal-fix]", theater)?.addEventListener("click", () => {
        if (healBadge) {
          healBadge.textContent = "Verified";
          healBadge.classList.remove("is-warn");
          healBadge.classList.add("is-ok");
        }
        if (healPath) healPath.innerHTML = "<code>D:\\Tools\\Dockly\\app.exe</code>";
        if (healMsg) healMsg.textContent = "Path updated in library.db and re-validated.";
      });
      $$("[data-heal-action]", theater).forEach((btn) => {
        btn.addEventListener("click", () => {
          if (!healMsg) return;
          healMsg.textContent = btn.dataset.healAction === "admin"
            ? "Queued elevated launch (Run as Administrator)."
            : "Copied full target path to clipboard.";
        });
      });
    }

    /* 3. Local Data Inspector */
    const inspector = $("[data-data-inspector]");
    if (inspector) {
      const readout = $("[data-db-readout]", inspector);
      const dbDocs = {
        library: ["library.db (SQLite · read on demand)", "Holds your active cards, collection membership, custom ordering, and recents. Views load row IDs only and fetch visible cards as needed."],
        catalog: ["catalog.db (SQLite · hidden catalog)", "Populated only when you click Scan this PC. Queries with search + LIMIT so detected programs never flood your library."],
        settings: ["settings.json (Preferences)", "Stores your active skin, color preset, GPU effect level, graphics backend, and custom global shortcuts."],
        cache: ["icons/ & backups/ (Local cache)", "Stores real site favicons, thumbnails, and exported library backups locally on disk."]
      };
      $$("[data-db-file]", inspector).forEach((btn) => {
        btn.addEventListener("click", () => {
          const key = btn.dataset.dbFile;
          $$("[data-db-file]", inspector).forEach((b) => {
            const active = b === btn;
            b.classList.toggle("is-active", active);
            b.setAttribute("aria-pressed", String(active));
          });
          if (readout && dbDocs[key]) {
            readout.innerHTML = `<strong>${dbDocs[key][0]}</strong><p>${dbDocs[key][1]}</p>`;
          }
        });
      });
    }

    /* 4. Live Skin, Accent & Performance Studio */
    const studio = $("[data-skin-studio]");
    if (studio) {
      const meta = $("[data-studio-meta]", studio);
      const fxNote = $("[data-studio-fx-note]", studio);
      let curSkin = "Neon";
      let curAccent = "Ocean";
      let curFx = "Balanced";
      const fxDocs = {
        low: "Low: flat gradient background with zero motion effects for maximum battery life.",
        balanced: "Balanced: animated aurora shader at 30 fps, pointer tilt, and floating tiles.",
        high: "High: aurora at full frame rate, star field, parallax, and glow halos."
      };
      const syncMeta = () => {
        if (meta) meta.textContent = `${curSkin} skin · ${curAccent} · ${curFx}`;
      };
      $$("[data-studio-skin]", studio).forEach((btn) => {
        btn.addEventListener("click", () => {
          studio.dataset.skin = btn.dataset.studioSkin;
          curSkin = btn.textContent.trim();
          $$("[data-studio-skin]", studio).forEach((b) => {
            const active = b === btn;
            b.classList.toggle("is-active", active);
            b.setAttribute("aria-pressed", String(active));
          });
          syncMeta();
        });
      });
      $$("[data-studio-accent]", studio).forEach((btn) => {
        btn.addEventListener("click", () => {
          studio.dataset.accent = btn.dataset.studioAccent;
          curAccent = btn.getAttribute("aria-label") || btn.dataset.studioAccent;
          $$("[data-studio-accent]", studio).forEach((b) => {
            const active = b === btn;
            b.classList.toggle("is-active", active);
            b.setAttribute("aria-pressed", String(active));
          });
          syncMeta();
        });
      });
      $$("[data-studio-fx]", studio).forEach((btn) => {
        btn.addEventListener("click", () => {
          const fx = btn.dataset.studioFx;
          curFx = fx.charAt(0).toUpperCase() + fx.slice(1);
          $$("[data-studio-fx]", studio).forEach((b) => {
            const active = b === btn;
            b.classList.toggle("is-active", active);
            b.setAttribute("aria-pressed", String(active));
          });
          if (fxNote && fxDocs[fx]) fxNote.textContent = fxDocs[fx];
          syncMeta();
        });
      });
    }

    /* 5. 15-Card Feature Grid: Category Filters, Search & Embedded Live Demos */
    const grid = $("[data-feature-grid]");
    if (grid) {
      const cards = $$(".feature-card", grid);
      const emptyEl = $("[data-grid-empty]");
      const searchInput = $("[data-grid-search]");
      let activeCat = "all";

      const applyFilter = () => {
        const q = (searchInput?.value || "").trim().toLowerCase();
        let shown = 0;
        cards.forEach((card) => {
          const catOk = activeCat === "all" || card.dataset.fcat === activeCat;
          const keys = (card.dataset.fkeys || "") + " " + (card.textContent || "");
          const textOk = !q || keys.toLowerCase().includes(q);
          const visible = catOk && textOk;
          card.hidden = !visible;
          if (visible) shown += 1;
        });
        if (emptyEl) emptyEl.hidden = shown > 0;
      };

      $$("[data-grid-cat]").forEach((btn) => {
        btn.addEventListener("click", () => {
          activeCat = btn.dataset.gridCat || "all";
          $$("[data-grid-cat]").forEach((b) => {
            const active = b === btn;
            b.classList.toggle("is-active", active);
            b.setAttribute("aria-pressed", String(active));
          });
          applyFilter();
        });
      });
      searchInput?.addEventListener("input", applyFilter);
      $("[data-grid-reset]")?.addEventListener("click", () => {
        activeCat = "all";
        if (searchInput) searchInput.value = "";
        $$("[data-grid-cat]").forEach((b) => {
          const active = b.dataset.gridCat === "all";
          b.classList.toggle("is-active", active);
          b.setAttribute("aria-pressed", String(active));
        });
        applyFilter();
      });

      /* Card 1: Mini layout switcher */
      const miniBox = $("[data-mini-layout-box]", grid);
      $$("[data-mini-layout]", grid).forEach((btn) => {
        btn.addEventListener("click", () => {
          if (miniBox) miniBox.dataset.miniLayoutBox = btn.dataset.miniLayout;
          $$("[data-mini-layout]", grid).forEach((b) => b.classList.toggle("is-active", b === btn));
        });
      });

      /* Card 2: Mini radial ring toggle */
      const miniRingVis = $("[data-mini-ring-vis]", grid);
      const miniRingStatus = $("[data-mini-ring-status]", grid);
      $("[data-mini-ring-toggle]", grid)?.addEventListener("click", () => {
        const open = miniRingVis?.classList.toggle("is-open") ?? false;
        if (miniRingStatus) miniRingStatus.textContent = open ? "Open · Inner & Outer rings" : "Closed · Click orb";
      });

      /* Card 3: DockGuard state switcher */
      const dgOut = $("[data-dg-readout]", grid);
      const dgText = {
        normal: "Dock visible on right edge · Ctrl+Alt+D toggles",
        fullscreen: "Fullscreen app detected: dock hidden completely (0px edge clutter)",
        calm: "Calm app (blender.exe): dock stays away; needs deliberate edge rest"
      };
      $$("[data-dg-state]", grid).forEach((btn) => {
        btn.addEventListener("click", () => {
          $$("[data-dg-state]", grid).forEach((b) => b.classList.toggle("is-active", b === btn));
          if (dgOut) dgOut.textContent = dgText[btn.dataset.dgState] || "";
        });
      });

      /* Card 4: Mini Quick Launcher */
      const mqlIn = $("[data-mini-ql-input]", grid);
      const mqlOut = $("[data-mini-ql-out]", grid);
      const mqlPool = [
        { name: "VS Code", fav: true },
        { name: "GitHub · Dockly", fav: true },
        { name: "Git Bash", fav: false },
        { name: "Sprint Notes.md", fav: false }
      ];
      mqlIn?.addEventListener("input", () => {
        const q = mqlIn.value.trim().toLowerCase();
        if (!q) {
          if (mqlOut) mqlOut.textContent = "Showing recents: ★ VS Code, ★ GitHub · Dockly";
          return;
        }
        const hits = mqlPool.filter((i) => i.name.toLowerCase().includes(q)).sort((a, b) => Number(b.fav) - Number(a.fav));
        if (mqlOut) mqlOut.textContent = hits.length ? `Top match: ${hits[0].fav ? "★ " : ""}${hits[0].name} (Enter to launch)` : "No matches in library.db";
      });

      /* Card 5: Running Apps & Focus Cycling */
      let focusExisting = true;
      const runOut = $("[data-run-out]", grid);
      $$("[data-run-focus]", grid).forEach((btn) => {
        btn.addEventListener("click", () => {
          focusExisting = btn.dataset.runFocus === "true";
          $$("[data-run-focus]", grid).forEach((b) => b.classList.toggle("is-active", b === btn));
        });
      });
      $("[data-run-trigger]", grid)?.addEventListener("click", () => {
        if (runOut) {
          runOut.textContent = focusExisting
            ? "Brought existing VS Code window forward (no duplicate launched)."
            : "Started a fresh VS Code instance (launchNew).";
        }
      });

      /* Card 6: Auto-Relocate */
      const relBadge = $("[data-rel-badge]", grid);
      const relOut = $("[data-rel-out]", grid);
      $("[data-rel-fix]", grid)?.addEventListener("click", () => {
        if (relBadge) {
          relBadge.textContent = "Verified";
          relBadge.classList.remove("is-warn");
          relBadge.classList.add("is-ok");
        }
        if (relOut) relOut.innerHTML = "Relocated to <code>D:\\Apps\\Dockly\\app.exe</code>";
      });

      /* Card 7: Mini sequential workspace */
      const mwsSteps = $$("[data-mws]", grid);
      const mwsStatus = $("[data-mini-ws-status]", grid);
      let mwsTimer = null;
      $("[data-mini-ws-go]", grid)?.addEventListener("click", () => {
        clearTimeout(mwsTimer);
        mwsSteps.forEach((s) => s.classList.remove("is-running", "is-done"));
        if (reduceMotion) {
          mwsSteps.forEach((s) => s.classList.add("is-done"));
          if (mwsStatus) mwsStatus.textContent = "Launched 4 items";
          return;
        }
        let i = 0;
        const next = () => {
          if (i > 0) {
            mwsSteps[i - 1].classList.remove("is-running");
            mwsSteps[i - 1].classList.add("is-done");
          }
          if (i >= mwsSteps.length) {
            if (mwsStatus) mwsStatus.textContent = "Workspace launched";
            return;
          }
          mwsSteps[i].classList.add("is-running");
          if (mwsStatus) mwsStatus.textContent = `Launching ${i + 1}/4...`;
          i += 1;
          mwsTimer = setTimeout(next, 320);
        };
        next();
      });

      /* Card 8: Smart drop */
      const mdropOut = $("[data-mdrop-out]", grid);
      $$("[data-mdrop]", grid).forEach((btn) => {
        btn.addEventListener("click", () => {
          $$("[data-mdrop]", grid).forEach((b) => b.classList.toggle("is-active", b === btn));
          if (mdropOut) mdropOut.textContent = `${btn.textContent} → routed automatically to ${btn.dataset.mdrop}`;
        });
      });

      /* Card 9: Sites rule */
      const msiteOut = $("[data-msite-out]", grid);
      $$("[data-msite]", grid).forEach((btn) => {
        btn.addEventListener("click", () => {
          $$("[data-msite]", grid).forEach((b) => b.classList.toggle("is-active", b === btn));
          if (msiteOut) msiteOut.textContent = btn.dataset.msite || "";
        });
      });

      /* Card 11: Catalog search */
      const mcatIn = $("[data-mini-cat-input]", grid);
      const mcatOut = $("[data-mini-cat-out]", grid);
      const catPool = ["Git for Windows", "Visual Studio Code", "OBS Studio"];
      mcatIn?.addEventListener("input", () => {
        const q = mcatIn.value.trim().toLowerCase();
        const hits = q ? catPool.filter((c) => c.toLowerCase().includes(q)) : catPool;
        if (mcatOut) mcatOut.textContent = hits.length ? `Catalog matches: ${hits.join(", ")}` : "No matches in catalog.db";
      });

      /* Card 13: ProcInspect */
      const inspectOut = $("[data-inspect-out]", grid);
      $("[data-inspect-run]", grid)?.addEventListener("click", () => {
        if (inspectOut) {
          inspectOut.textContent = "Main: Code.exe (Verified publisher + install folder + PID-reuse safe parent). 0 processes modified.";
        }
      });

      /* Card 14: PerfMonitor Auto-Lite */
      const perfCpu = $("[data-perf-cpu]", grid);
      const perfVal = $("[data-perf-val]", grid);
      const perfOut = $("[data-perf-out]", grid);
      perfCpu?.addEventListener("input", () => {
        const val = parseInt(perfCpu.value, 10) || 25;
        if (perfVal) perfVal.textContent = `${val}%`;
        if (perfOut) {
          perfOut.textContent = val >= 50
            ? `Auto-Lite ACTIVE (${val}% ≥ 50%): animations, glow & blur paused`
            : "Effects: Full (threshold 50% CPU / 60% RAM)";
        }
      });

      /* Card 15: Mini skin switcher */
      const mskinBox = $("[data-mskin-box]", grid);
      $$("[data-mskin]", grid).forEach((btn) => {
        btn.addEventListener("click", () => {
          if (mskinBox) mskinBox.dataset.mskinBox = btn.dataset.mskin;
          $$("[data-mskin]", grid).forEach((b) => b.classList.toggle("is-active", b === btn));
        });
      });
    }
  };

  setupTextReveals();
  prepareStagger();
  setupHeroAmbient();
  setupReveals();
  setupPreviews();
  setupAppCardFeedback();
  setupFeaturesExperience();
  setupPointerEffects();
  setupDividersAndSteps();
  setupSmoothFaq();
  setupSectionNav();

  /* Start the staggered page entrance after initial styles are applied */
  void document.body.offsetWidth;
  document.body.classList.add("is-ready");
})();
