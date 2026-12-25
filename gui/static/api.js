/* Shared API client, protocol parsers, SVG icons, clock sync & UI helpers. */
(function () {
  const ICONS = {
    gavel: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="m14 13-7.5 7.5c-.83.83-2.17.83-3 0a2.12 2.12 0 0 1 0-3L11 10"/><path d="m16 16 6-6"/><path d="m8 8 6-6"/><path d="m9 7 8 8"/><path d="m21 11-8-8"/></svg>',
    grid: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><rect x="3" y="3" width="7" height="7" rx="1"/><rect x="14" y="3" width="7" height="7" rx="1"/><rect x="14" y="14" width="7" height="7" rx="1"/><rect x="3" y="14" width="7" height="7" rx="1"/></svg>',
    clock: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><circle cx="12" cy="12" r="9"/><polyline points="12 7 12 12 15.5 14"/></svg>',
    history: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M3 12a9 9 0 1 0 3-6.7L3 8"/><path d="M3 3v5h5"/><path d="M12 7v5l3 2"/></svg>',
    plus: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><line x1="12" y1="5" x2="12" y2="19"/><line x1="5" y1="12" x2="19" y2="12"/></svg>',
    users: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M16 21v-2a4 4 0 0 0-4-4H6a4 4 0 0 0-4 4v2"/><circle cx="9" cy="7" r="4"/><path d="M22 21v-2a4 4 0 0 0-3-3.87"/><path d="M16 3.13a4 4 0 0 1 0 7.75"/></svg>',
    user: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><circle cx="12" cy="8" r="4"/><path d="M20 21a8 8 0 0 0-16 0"/></svg>',
    shield: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M12 22s8-4 8-10V5l-8-3-8 3v7c0 6 8 10 8 10z"/></svg>',
    alert: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M10.29 3.86 1.82 18a2 2 0 0 0 1.71 3h16.94a2 2 0 0 0 1.71-3L13.71 3.86a2 2 0 0 0-3.42 0z"/><line x1="12" y1="9" x2="12" y2="13"/><line x1="12" y1="17" x2="12.01" y2="17"/></svg>',
    info: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><circle cx="12" cy="12" r="9"/><line x1="12" y1="16" x2="12" y2="12"/><line x1="12" y1="8" x2="12.01" y2="8"/></svg>',
    check: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><polyline points="20 6 9 17 4 12"/></svg>',
    x: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><line x1="18" y1="6" x2="6" y2="18"/><line x1="6" y1="6" x2="18" y2="18"/></svg>',
    eye: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M2 12s3-7 10-7 10 7 10 7-3 7-10 7-10-7-10-7Z"/><circle cx="12" cy="12" r="3"/></svg>',
    eyeOff: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M9.88 9.88a3 3 0 1 0 4.24 4.24"/><path d="M10.73 5.08A10.43 10.43 0 0 1 12 5c7 0 10 7 10 7a13.16 13.16 0 0 1-1.67 2.68"/><path d="M6.61 6.61A13.526 13.526 0 0 0 2 12s3 7 10 7a9.74 9.74 0 0 0 5.39-1.61"/><line x1="2" y1="2" x2="22" y2="22"/></svg>',
    refresh: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M21 12a9 9 0 1 1-2.64-6.36"/><polyline points="21 3 21 9 15 9"/></svg>',
    sun: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><circle cx="12" cy="12" r="4"/><path d="M12 2v2M12 20v2M4.93 4.93l1.41 1.41M17.66 17.66l1.41 1.41M2 12h2M20 12h2M6.34 17.66l-1.41 1.41M19.07 4.93l-1.41 1.41"/></svg>',
    moon: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M21 12.79A9 9 0 1 1 11.21 3 7 7 0 0 0 21 12.79z"/></svg>',
    lock: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><rect x="3" y="11" width="18" height="11" rx="2"/><path d="M7 11V7a5 5 0 0 1 10 0v4"/></svg>',
    bolt: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><polygon points="13 2 3 14 12 14 11 22 21 10 12 10 13 2"/></svg>',
    fileText: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M14 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V8z"/><polyline points="14 2 14 8 20 8"/><line x1="16" y1="13" x2="8" y2="13"/><line x1="16" y1="17" x2="8" y2="17"/></svg>',
    trophy: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M6 9H4.5a2.5 2.5 0 0 1 0-5H6"/><path d="M18 9h1.5a2.5 2.5 0 0 0 0-5H18"/><path d="M4 22h16"/><path d="M10 14.66V17c0 .55-.47.98-.97 1.21C7.85 18.75 7 20.24 7 22"/><path d="M14 14.66V17c0 .55.47.98.97 1.21C16.15 18.75 17 20.24 17 22"/><path d="M18 2H6v7a6 6 0 0 0 12 0V2Z"/></svg>',
    arrowLeft: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><line x1="19" y1="12" x2="5" y2="12"/><polyline points="12 19 5 12 12 5"/></svg>',
  };

  const STATUS_LABELS = {
    0: "Sắp diễn ra",
    1: "Đang đấu giá",
    2: "Chờ xác nhận",
    3: "Đã kết thúc",
    4: "Đã hủy",
  };
  const STATUS_BADGE = {
    0: "badge-primary",
    1: "badge-success",
    2: "badge-warning",
    3: "badge-neutral",
    4: "badge-danger",
  };
  const RESULT_LABELS = {
    0: "—",
    1: "Có người thắng",
    2: "Không có lượt giá",
    3: "Từ chối / Quá hạn",
    4: "Gián đoạn",
  };
  const DEPOSIT_LABELS = {
    0: "Chưa nộp",
    1: "Đã nộp",
    2: "Đã hoàn",
    3: "Đã trừ vào giá",
    4: "Đã mất",
  };
  const DEPOSIT_BADGE = {
    0: "badge-neutral",
    1: "badge-primary",
    2: "badge-success",
    3: "badge-success",
    4: "badge-danger",
  };
  const TIER_LABELS = { 0: "Thường", 1: "VIP" };
  const VIP_POINTS = 50000000;

  let clockOffsetMs = 0;

  function syncServerTime(serverTimeMs) {
    const val = Number(serverTimeMs);
    if (Number.isFinite(val) && val > 1000000000000) {
      clockOffsetMs = val - Date.now();
    }
  }
  function serverNow() {
    return Date.now() + clockOffsetMs;
  }

  function escapeHtml(str) {
    return String(str == null ? "" : str)
      .replace(/&/g, "&amp;")
      .replace(/</g, "&lt;")
      .replace(/>/g, "&gt;")
      .replace(/"/g, "&quot;")
      .replace(/'/g, "&#39;");
  }

  function fmtVnd(val) {
    const n = Number(val || 0);
    if (!Number.isFinite(n)) return "0 đ";
    return n.toLocaleString("vi-VN") + " đ";
  }

  function fmtPoints(val) {
    const n = Number(val || 0);
    return n.toLocaleString("vi-VN") + " điểm";
  }

  function fmtCountdown(targetMs) {
    const diff = Number(targetMs) - serverNow();
    if (!Number.isFinite(diff) || diff <= 0) return "00:00";
    const totalSec = Math.ceil(diff / 1000);
    const hrs = Math.floor(totalSec / 3600);
    const mins = Math.floor((totalSec % 3600) / 60);
    const secs = totalSec % 60;
    const pad = (x) => String(x).padStart(2, "0");
    if (hrs > 0) return `${pad(hrs)}:${pad(mins)}:${pad(secs)}`;
    return `${pad(mins)}:${pad(secs)}`;
  }

  function fmtDateTime(ms) {
    const n = Number(ms || 0);
    if (!n) return "—";
    const d = new Date(n);
    return d.toLocaleString("vi-VN", {
      hour12: false,
      day: "2-digit",
      month: "2-digit",
      year: "numeric",
      hour: "2-digit",
      minute: "2-digit",
      second: "2-digit",
    });
  }

  function resolveImgUrl(raw) {
    const s = String(raw || "").trim();
    if (!s) return "/assets/sample-watch.svg";
    if (s.startsWith("http://") || s.startsWith("https://") || s.startsWith("/")) return s;
    if (s.startsWith("assets/")) return "/" + s;
    return "/assets/sample-watch.svg";
  }

  function tierBadge(tier) {
    return Number(tier) === 1
      ? `<span class="badge badge-vip">VIP</span>`
      : `<span class="badge badge-neutral">Thường</span>`;
  }

  function statusBadge(status) {
    const s = Number(status);
    return `<span class="badge ${STATUS_BADGE[s] || "badge-neutral"}">${escapeHtml(STATUS_LABELS[s] || "?")}</span>`;
  }

  function depositBadge(depStatus) {
    const d = Number(depStatus);
    return `<span class="badge ${DEPOSIT_BADGE[d] || "badge-neutral"}">${escapeHtml(DEPOSIT_LABELS[d] || "?")}</span>`;
  }

  function parseListItem(f) {
    // [sid, code, name, min_tier, status, result, start_ms, end_ms, start_price, price, deposit, winner_name, server_time_ms]
    syncServerTime(f[12]);
    return {
      id: Number(f[0]),
      code: f[1] || "",
      name: f[2] || "",
      min_tier: Number(f[3]),
      status: Number(f[4]),
      result: Number(f[5]),
      start_ms: Number(f[6]),
      end_ms: Number(f[7]),
      start_price: Number(f[8]),
      price: Number(f[9]),
      deposit: Number(f[10]),
      winner_name: f[11] && f[11] !== "-" ? f[11] : "",
      server_time_ms: Number(f[12]),
    };
  }

  function parseDetail(f) {
    // [sid, code, name, image, condition, origin, rules, min_tier, status, start_ms, end_ms,
    //  start_price, step, buy_price, deposit_rate, deposit, deposit_status, server_time_ms]
    syncServerTime(f[17]);
    return {
      id: Number(f[0]),
      code: f[1] || "",
      name: f[2] || "",
      image: f[3] || "",
      condition: f[4] || "",
      origin: f[5] || "",
      rules: f[6] || "",
      min_tier: Number(f[7]),
      status: Number(f[8]),
      start_ms: Number(f[9]),
      end_ms: Number(f[10]),
      start_price: Number(f[11]),
      step: Number(f[12]),
      buy_price: Number(f[13]),
      deposit_rate: Number(f[14]),
      deposit: Number(f[15]),
      deposit_status: Number(f[16]),
      server_time_ms: Number(f[17]),
    };
  }

  function toast(message, type = "info", duration = 4200) {
    const root = document.getElementById("toast-root");
    if (!root) return;
    const el = document.createElement("div");
    el.className = `toast ${type}`;
    el.innerHTML = `<span>${escapeHtml(message)}</span><button class="icon-btn" style="width:24px;height:24px;border:none;background:transparent;" aria-label="Đóng thông báo">${ICONS.x}</button>`;
    const close = () => {
      if (el.parentNode) el.parentNode.removeChild(el);
    };
    el.querySelector("button").addEventListener("click", close);
    root.appendChild(el);
    if (duration > 0) setTimeout(close, duration);
  }

  function openModal({ title, bodyHtml, footerHtml = "", large = false, onMount = null, onClose = null }) {
    const root = document.getElementById("modal-root");
    if (!root) return;
    root.className = "modal-backdrop";
    root.innerHTML = `
      <div class="modal-panel ${large ? "modal-lg" : ""}" role="dialog" aria-modal="true" aria-label="${escapeHtml(title)}">
        <div class="modal-header">
          <h2 class="modal-title">${escapeHtml(title)}</h2>
          <button class="icon-btn" id="modal-close-btn" type="button" aria-label="Đóng hộp thoại">${ICONS.x}</button>
        </div>
        <div class="modal-body">${bodyHtml}</div>
        ${footerHtml ? `<div class="modal-footer">${footerHtml}</div>` : ""}
      </div>
    `;
    const close = () => closeModal(onClose);
    root.querySelector("#modal-close-btn").addEventListener("click", close);
    root.onclick = (e) => {
      if (e.target === root) close();
    };
    root._onClose = onClose;
    if (onMount) onMount(root);
    const firstBtn = root.querySelector("button.btn-primary, button.btn-cta, button.btn-danger, input, button");
    if (firstBtn) firstBtn.focus();
  }

  function closeModal(overrideCb = null) {
    const root = document.getElementById("modal-root");
    if (!root || root.classList.contains("hidden")) return;
    const cb = overrideCb || root._onClose;
    root.className = "hidden";
    root.innerHTML = "";
    root.onclick = null;
    root._onClose = null;
    if (cb) cb();
  }

  function confirmDialog({ title, messageHtml, confirmText = "Xác nhận", confirmClass = "btn-primary", cancelText = "Hủy", onConfirm }) {
    openModal({
      title,
      bodyHtml: `<div style="font-size:14.5px;line-height:1.55;">${messageHtml}</div>`,
      footerHtml: `
        <button class="btn" type="button" id="dlg-cancel">${escapeHtml(cancelText)}</button>
        <button class="btn ${confirmClass}" type="button" id="dlg-ok">${escapeHtml(confirmText)}</button>
      `,
      onMount: (root) => {
        root.querySelector("#dlg-cancel").addEventListener("click", () => closeModal());
        root.querySelector("#dlg-ok").addEventListener("click", async () => {
          const btn = root.querySelector("#dlg-ok");
          btn.disabled = true;
          closeModal();
          await onConfirm();
        });
      },
    });
  }

  async function postJson(url, payload) {
    const res = await fetch(url, {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify(payload),
    });
    return await res.json();
  }

  async function getJson(url) {
    const res = await fetch(url, { cache: "no-store" });
    return await res.json();
  }

  window.API = {
    ICONS,
    STATUS_LABELS,
    RESULT_LABELS,
    DEPOSIT_LABELS,
    TIER_LABELS,
    VIP_POINTS,
    syncServerTime,
    serverNow,
    escapeHtml,
    fmtVnd,
    fmtPoints,
    fmtCountdown,
    fmtDateTime,
    resolveImgUrl,
    tierBadge,
    statusBadge,
    depositBadge,
    parseListItem,
    parseDetail,
    toast,
    openModal,
    closeModal,
    confirmDialog,
    postJson,
    getJson,
  };
})();
