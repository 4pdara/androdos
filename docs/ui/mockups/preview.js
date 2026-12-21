/* Lightweight preview-only controller for AndroDos static HTML mockups.
   Handles external theme switcher (Light / Dark / High Contrast), scale preview (100% / 150% / 200%),
   interactive filter chips + search on the Home screen, and interactive toggle/checkbox state demos. */

(function () {
  const root = document.documentElement;
  const body = document.body;

  function setTheme(theme) {
    root.setAttribute("data-theme", theme);
    try { localStorage.setItem("androdos-mockup-theme", theme); } catch (_) {}
    document.querySelectorAll("[data-set-theme]").forEach(btn => {
      btn.setAttribute("aria-pressed", String(btn.getAttribute("data-set-theme") === theme));
    });
  }

  function setScale(scale) {
    body.setAttribute("data-scale", scale);
    document.querySelectorAll("[data-set-scale]").forEach(btn => {
      btn.setAttribute("aria-pressed", String(btn.getAttribute("data-set-scale") === scale));
    });
  }

  let initialTheme = "light";
  try {
    const saved = localStorage.getItem("androdos-mockup-theme");
    if (saved === "light" || saved === "dark" || saved === "hc") initialTheme = saved;
  } catch (_) {}
  setTheme(initialTheme);
  setScale("100");

  // Home screen live filter chips & search
  let activeFilter = "all";
  function applyHomeFilter() {
    const cards = document.querySelectorAll(".app-card[data-status]");
    if (!cards.length) return;
    const searchEl = document.getElementById("app-search");
    const q = searchEl ? searchEl.value.trim().toLowerCase() : "";
    let visibleCount = 0;

    cards.forEach(card => {
      const status = card.getAttribute("data-status") || "";
      const name = (card.getAttribute("data-name") || card.textContent || "").toLowerCase();
      const matchFilter = activeFilter === "all" || status === activeFilter;
      const matchSearch = !q || name.includes(q);
      const show = matchFilter && matchSearch;
      card.style.display = show ? "" : "none";
      if (show) visibleCount++;
    });

    const emptyMsg = document.getElementById("empty-search-msg");
    if (emptyMsg) emptyMsg.style.display = visibleCount === 0 ? "block" : "none";
  }

  document.addEventListener("input", function (e) {
    if (e.target && e.target.id === "app-search") {
      applyHomeFilter();
    }
  });

  document.addEventListener("click", function (e) {
    const themeBtn = e.target.closest("[data-set-theme]");
    if (themeBtn) {
      setTheme(themeBtn.getAttribute("data-set-theme"));
      return;
    }

    const scaleBtn = e.target.closest("[data-set-scale]");
    if (scaleBtn) {
      setScale(scaleBtn.getAttribute("data-set-scale"));
      return;
    }

    const filterChip = e.target.closest(".chip[data-filter]");
    if (filterChip) {
      const group = filterChip.closest(".home-chips");
      if (group) {
        group.querySelectorAll(".chip[data-filter]").forEach(c => c.setAttribute("aria-pressed", "false"));
      }
      filterChip.setAttribute("aria-pressed", "true");
      activeFilter = filterChip.getAttribute("data-filter") || "all";
      applyHomeFilter();
      return;
    }

    const clearFiltersBtn = e.target.closest("[data-clear-filters]");
    if (clearFiltersBtn) {
      activeFilter = "all";
      const searchEl = document.getElementById("app-search");
      if (searchEl) searchEl.value = "";
      document.querySelectorAll(".chip[data-filter]").forEach(c => {
        c.setAttribute("aria-pressed", String(c.getAttribute("data-filter") === "all"));
      });
      applyHomeFilter();
      return;
    }

    const toggleSwitch = e.target.closest(".toggle-btn:not(:disabled)");
    if (toggleSwitch) {
      const next = toggleSwitch.getAttribute("aria-checked") !== "true";
      toggleSwitch.setAttribute("aria-checked", String(next));
      const wrap = toggleSwitch.closest(".toggle-wrap");
      const label = wrap ? wrap.querySelector(".toggle-state-text") : null;
      if (label) label.textContent = next ? "מופעל" : "כבוי";
      return;
    }

    const togglePressed = e.target.closest("[data-toggle-pressed]");
    if (togglePressed) {
      const next = togglePressed.getAttribute("aria-pressed") !== "true";
      togglePressed.setAttribute("aria-pressed", String(next));
      const onText = togglePressed.getAttribute("data-label-on");
      const offText = togglePressed.getAttribute("data-label-off");
      const span = togglePressed.querySelector(".btn-label");
      if (span && onText && offText) span.textContent = next ? onText : offText;
      const onTitle = togglePressed.getAttribute("data-title-on");
      const offTitle = togglePressed.getAttribute("data-title-off");
      if (onTitle && offTitle) {
        const t = next ? onTitle : offTitle;
        togglePressed.setAttribute("title", t);
        togglePressed.setAttribute("aria-label", t);
      }
      return;
    }

    const segBtn = e.target.closest(".seg-btn");
    if (segBtn) {
      const group = segBtn.closest(".segmented");
      if (group) {
        group.querySelectorAll(".seg-btn").forEach(b => b.setAttribute("aria-pressed", "false"));
        segBtn.setAttribute("aria-pressed", "true");
      }
      const themeTarget = segBtn.getAttribute("data-seg-theme");
      if (themeTarget === "light" || themeTarget === "dark") {
        setTheme(themeTarget);
      }
      return;
    }
  });

  // Live preview sync on Report a Problem dialog
  document.addEventListener("change", function (e) {
    const reportCheck = e.target.closest("[data-report-section]");
    if (reportCheck) {
      const sec = reportCheck.getAttribute("data-report-section");
      const target = document.querySelector('[data-preview-section="' + sec + '"]');
      if (target) target.style.display = reportCheck.checked ? "" : "none";
      const anyChecked = Array.from(document.querySelectorAll("[data-report-section]")).some(el => el.checked);
      const sendBtn = document.getElementById("send-report-btn");
      if (sendBtn) sendBtn.disabled = !anyChecked;
    }

    if (e.target.matches('input[type="radio"]')) {
      const name = e.target.name;
      document.querySelectorAll('input[type="radio"][name="' + name + '"]').forEach(r => {
        const card = r.closest(".radio-card");
        if (card) card.classList.toggle("selected", r.checked);
      });
    }
  });
})();
