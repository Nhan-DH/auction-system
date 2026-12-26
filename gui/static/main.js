/* Main SPA controller: AppState, SSE event bridge, theme toggle & smooth countdown ticker. */
(function () {
  const {
    ICONS, escapeHtml, fmtVnd, fmtCountdown, syncServerTime, serverNow,
    toast, getJson, postJson, closeModal,
  } = window.API;

  const THEME_KEY = "auction_g11_theme";

  const state = {
    host: "127.0.0.1",
    port: 5500,
    assets: [],
    sessionId: null,
    connected: false,
    logPath: "",
    sse: null,
    user: null,
    view: "auth",
    sessions: [],
    roomSnapshots: {},
    roomFeeds: {},
    room: null,
    pendingWin: null,
    kickedReason: "",
    disconnectedReason: "",
    remindBanner: null,
  };

  const refreshedUpcoming = new Set();
  let upcomingRefreshTimer = null;

  function applyTheme(theme) {
    const t = theme === "dark" ? "dark" : "light";
    document.documentElement.setAttribute("data-theme", t);
    localStorage.setItem(THEME_KEY, t);
    const icon = document.getElementById("theme-icon");
    if (icon) {
      const inner = (t === "dark" ? ICONS.sun : ICONS.moon).replace(/^<svg[^>]*>|<\/svg>$/g, "");
      icon.outerHTML = `<svg id="theme-icon" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round">${inner}</svg>`;
    }
  }

  function timeNowStr() {
    return new Date().toLocaleTimeString("vi-VN", { hour12: false });
  }

  function formatFeedEvent(tsMs, evType, username, detail) {
    const time = tsMs ? new Date(tsMs).toLocaleTimeString("vi-VN", { hour12: false }) : timeNowStr();
    const who = username && username !== "-" ? username : "";
    let text = `${evType} ${detail || ""}`.trim();
    let kind = "";

    if (evType === "OPENED") {
      text = "Phiên đấu giá đã bắt đầu.";
    } else if (evType === "BID") {
      text = `${who || "Người dùng"} đặt giá ${fmtVnd(detail)}.`;
    } else if (evType === "EXTEND") {
      const m = String(detail || "").match(/ext=(\d+)/);
      text = m
        ? `Gia hạn chống bắn tỉa lần ${m[1]}/5 (+15 giây).`
        : `Gia hạn chống bắn tỉa (+15 giây) sau lượt đặt của ${who || "người dùng"}.`;
      kind = "warn";
    } else if (evType === "BUYNOW_OFF") {
      text = `Nút Mua ngay đã vô hiệu (giá đạt ${fmtVnd(detail)}).`;
      kind = "warn";
    } else if (evType === "WARN") {
      text = "Cảnh báo 15 giây cuối!";
      kind = "warn";
    } else if (evType === "BUYNOW") {
      text = `${who || "Người dùng"} bấm Mua ngay ở mức ${fmtVnd(detail)}.`;
      kind = "ended";
    } else if (evType === "ENDED") {
      text = (!who || detail === "NO_BID")
        ? "Phiên kết thúc — Không có người thắng."
        : `Phiên kết thúc — Người thắng: ${who} (${fmtVnd(detail)}).`;
      kind = "ended";
    }
    return { key: `${tsMs}|${evType}|${username}|${detail}`, time, text, kind };
  }

  function pushRoomFeed(text, kind = "") {
    if (!state.room) return;
    state.room.feed.push({ time: timeNowStr(), text, kind });
    if (state.room.feed.length > 200) state.room.feed.shift();
  }

  function renderHeader() {
    const connDot = document.getElementById("conn-dot");
    const connText = document.getElementById("conn-text");
    const userPill = document.getElementById("user-pill");
    const navTabs = document.getElementById("nav-tabs");
    const btnLogout = document.getElementById("btn-logout");

    if (state.connected) {
      connDot.className = "dot online";
      connText.textContent = `${state.host}:${state.port}`;
    } else {
      connDot.className = "dot offline";
      connText.textContent = "Chưa kết nối";
    }

    if (!state.user) {
      navTabs.classList.add("hidden");
      userPill.classList.add("hidden");
      btnLogout.classList.add("hidden");
      return;
    }

    navTabs.classList.remove("hidden");
    userPill.classList.remove("hidden");
    btnLogout.classList.remove("hidden");

    const u = state.user;
    const isAdmin = u.role === 1;
    const locked = u.lock_until_ms > serverNow();
    userPill.innerHTML = `
      <strong>${escapeHtml(u.username)}</strong>
      ${isAdmin ? '<span class="badge badge-primary">ADMIN</span>' : window.API.tierBadge(u.tier)}
      ${locked ? '<span class="badge badge-danger">Khóa</span>' : ""}
    `;

    const tabs = [
      { id: "lobby", label: "Sảnh chờ", icon: ICONS.grid },
      { id: "room", label: state.room ? `Phòng #${state.room.sid}` : "Phòng đấu giá", icon: ICONS.gavel },
    ];
    if (!isAdmin) {
      tabs.push({ id: "history", label: "Lịch sử của tôi", icon: ICONS.history });
    } else {
      tabs.push({ id: "admin-create", label: "Tạo phiên", icon: ICONS.plus });
      tabs.push({ id: "admin-users", label: "Tài khoản", icon: ICONS.users });
    }
    tabs.push({ id: "profile", label: "Hồ sơ", icon: ICONS.user });

    navTabs.innerHTML = tabs.map((t) => `
      <button class="nav-tab ${state.view === t.id ? "active" : ""}" type="button" data-nav="${t.id}">
        ${t.icon}<span>${escapeHtml(t.label)}</span>
      </button>
    `).join("");

    navTabs.querySelectorAll("[data-nav]").forEach((b) => {
      b.addEventListener("click", () => navigate(b.dataset.nav));
    });
  }

  function renderBanners() {
    const root = document.getElementById("banner-root");
    const items = [];

    if (state.kickedReason) {
      items.push(`
        <div class="banner banner-danger">
          <div class="banner-text">${ICONS.alert}<span><strong>Phiên đăng nhập đã bị ngắt:</strong> ${escapeHtml(state.kickedReason)}</span></div>
          <button class="btn btn-sm" type="button" id="bn-dismiss-kick">Đóng</button>
        </div>
      `);
    }
    if (state.disconnectedReason && !state.connected) {
      items.push(`
        <div class="banner banner-danger">
          <div class="banner-text">${ICONS.alert}<span><strong>Mất kết nối máy chủ:</strong> ${escapeHtml(state.disconnectedReason)}</span></div>
          <button class="btn btn-sm btn-primary" type="button" id="bn-go-auth">Kết nối lại</button>
        </div>
      `);
    }
    if (state.remindBanner && state.user) {
      items.push(`
        <div class="banner banner-info">
          <div class="banner-text">${ICONS.clock}<span>Phiên <strong>#${state.remindBanner.sid}</strong> sắp mở sau <strong class="timer" data-countdown-ms="${state.remindBanner.start_ms}">${fmtCountdown(state.remindBanner.start_ms)}</strong>.</span></div>
          <div class="row-gap">
            <button class="btn btn-sm btn-primary" type="button" id="bn-remind-open">Xem chi tiết</button>
            <button class="btn btn-sm" type="button" id="bn-remind-dismiss">Đóng</button>
          </div>
        </div>
      `);
    }
    if (state.pendingWin && state.user) {
      const w = state.pendingWin;
      items.push(`
        <div class="banner banner-warning">
          <div class="banner-text">${ICONS.trophy}<span>Bạn thắng phiên <strong>#${w.sid}</strong> (${fmtVnd(w.final_price)}) — còn <strong class="timer" data-countdown-ms="${w.deadline_ms}">${fmtCountdown(w.deadline_ms)}</strong> để xác nhận nhận giải.</span></div>
          <button class="btn btn-sm btn-cta" type="button" id="bn-open-win">Xác nhận ngay</button>
        </div>
      `);
    }

    root.innerHTML = items.join("");
    const dk = root.querySelector("#bn-dismiss-kick");
    if (dk) dk.addEventListener("click", () => { state.kickedReason = ""; renderBanners(); });
    const ga = root.querySelector("#bn-go-auth");
    if (ga) ga.addEventListener("click", () => { state.disconnectedReason = ""; state.view = "auth"; renderBanners(); renderCurrentView(); });
    const ro = root.querySelector("#bn-remind-open");
    if (ro) ro.addEventListener("click", () => window.ViewsLobby.openDetailModal(state.remindBanner.sid, App));
    const rd = root.querySelector("#bn-remind-dismiss");
    if (rd) rd.addEventListener("click", () => { state.remindBanner = null; renderBanners(); });
    const ow = root.querySelector("#bn-open-win");
    if (ow) ow.addEventListener("click", () => window.ViewsRoom.openWinModal(state.pendingWin, App));
  }

  function renderCurrentView() {
    const root = document.getElementById("view-root");
    renderHeader();
    if (!state.user || state.view === "auth") {
      window.ViewsAuth.renderAuthScreen(root, App);
      return;
    }
    if (state.view === "lobby") {
      window.ViewsLobby.renderLobbyScreen(root, App, false);
    } else if (state.view === "room") {
      window.ViewsRoom.renderRoomScreen(root, App);
    } else if (state.view === "history") {
      window.ViewsLobby.renderHistoryScreen(root, App);
    } else if (state.view === "admin-create") {
      window.ViewsAdmin.renderAdminCreateScreen(root, App);
    } else if (state.view === "admin-users") {
      window.ViewsAdmin.renderAdminUsersScreen(root, App);
    } else if (state.view === "profile") {
      window.ViewsAuth.renderProfileScreen(root, App);
    }
  }

  function navigate(view) {
    state.view = view;
    renderCurrentView();
    const root = document.getElementById("view-root");
    if (root) root.focus();
  }

  function startSSE(sessionId) {
    stopSSE();
    const es = new EventSource(`/api/events?session_id=${encodeURIComponent(sessionId)}`);
    es.onmessage = (msg) => {
      try {
        const data = JSON.parse(msg.data);
        if (data.type === "evt") handleServerEvent(data.event, data.fields || []);
        else if (data.type === "disconnected") {
          handleDisconnected(data.message || "Mất kết nối tới máy chủ");
        }
      } catch (_err) {
        // Ignore malformed SSE chunk
      }
    };
    state.sse = es;
  }

  function stopSSE() {
    if (state.sse) {
      state.sse.close();
      state.sse = null;
    }
  }

  function handleDisconnected(reason) {
    stopSSE();
    state.connected = false;
    state.sessionId = null;
    state.user = null;
    state.room = null;
    if (!state.kickedReason) {
      state.disconnectedReason = reason;
    }
    state.view = "auth";
    renderBanners();
    renderCurrentView();
  }

  function handleServerEvent(ev, f) {
    // 12 EVT types per protocol spec
    if (ev === "KICKED") {
      state.kickedReason = f[0] || "Tài khoản đăng nhập từ thiết bị khác";
      state.user = null;
      state.room = null;
      state.pendingWin = null;
      stopSSE();
      disconnect();
      renderBanners();
      toast(state.kickedReason, "error", 7000);
      return;
    }
    if (ev === "REMIND") {
      // REMIND <sid> <start_ms> <server_time_ms>
      syncServerTime(f[2]);
      state.remindBanner = { sid: Number(f[0]), start_ms: Number(f[1]) };
      renderBanners();
      toast(`Nhắc lịch: Phiên #${f[0]} sắp mở!`, "info", 6000);
      return;
    }
    if (ev === "CANCELLED") {
      toast(`Phiên #${f[0]} đã bị Admin hủy.`, "warning", 5500);
      if (state.view === "lobby") window.ViewsLobby.renderLobbyScreen(document.getElementById("view-root"), App, false);
      return;
    }
    if (ev === "FEED") {
      // FEED <sid> <ts_ms> <evType> <username> <detail>
      const sid = Number(f[0]);
      const tsMs = Number(f[1]);
      const evType = f[2] || "";
      const username = f[3] || "-";
      const detail = f[4] || "";
      const entry = formatFeedEvent(tsMs, evType, username, detail);
      if (!state.roomFeeds[sid]) state.roomFeeds[sid] = [];
      const list = state.roomFeeds[sid];
      if (!list.some((it) => it.key === entry.key)) {
        list.push(entry);
        if (list.length > 200) list.shift();
      }
      if (state.room && state.room.sid === sid) {
        state.room.feed = list;
        if (state.view === "room") window.ViewsRoom.renderRoomScreen(document.getElementById("view-root"), App);
      }
      return;
    }
    if (ev === "ROOM") {
      // ROOM <sid> <price> <leader_or_-> <end_ms> <server_time_ms> <extensions>
      const sid = Number(f[0]);
      syncServerTime(f[4]);
      const price = Number(f[1]);
      const leader = f[2] || "-";
      const endMs = Number(f[3]);
      const ext = Number(f[5]);
      state.roomSnapshots[sid] = {
        price,
        leader,
        end_ms: endMs,
        extensions: ext,
        server_time_ms: Number(f[4]),
      };
      if (state.room && state.room.sid === sid) {
        const prevExt = state.room.extensions;
        state.room.price = price;
        state.room.leader = leader;
        state.room.end_ms = endMs;
        state.room.extensions = ext;
        if (ext > prevExt) state.room.warned = false;
        if (state.view === "room") window.ViewsRoom.renderRoomScreen(document.getElementById("view-root"), App);
      }
      return;
    }
    if (ev === "OUTBID") {
      // OUTBID <sid> <new_price> <new_leader>
      const msg = `Bạn vừa bị ${f[2]} vượt giá tại phiên #${f[0]} (${fmtVnd(f[1])})!`;
      toast(msg, "warning", 5500);
      if (state.view === "room") window.ViewsRoom.renderRoomScreen(document.getElementById("view-root"), App);
      return;
    }
    if (ev === "WARN") {
      // WARN <sid> <end_ms> <server_time_ms>
      syncServerTime(f[2]);
      if (state.room && state.room.sid === Number(f[0])) {
        state.room.end_ms = Number(f[1]);
        state.room.warned = true;
        if (state.view === "room") window.ViewsRoom.renderRoomScreen(document.getElementById("view-root"), App);
      }
      toast(`Phiên #${f[0]} chỉ còn ≤ 15 giây!`, "warning", 4500);
      return;
    }
    if (ev === "ENDED") {
      // ENDED <sid> <result> <winner_or_-> <final_price>
      const sid = Number(f[0]);
      const result = Number(f[1]);
      const winner = f[2] || "-";
      const finalPrice = Number(f[3]);
      if (state.room && state.room.sid === sid) {
        state.room.ended = true;
        state.room.result = result;
        state.room.winner = winner;
        state.room.final_price = finalPrice;
        state.room.warned = false;
        if (state.view === "room") window.ViewsRoom.renderRoomScreen(document.getElementById("view-root"), App);
      }
      toast(`Phiên #${sid} đã kết thúc${winner !== "-" ? ` (${winner} — ${fmtVnd(finalPrice)})` : ""}.`, "info", 5500);
      if (state.view === "lobby") window.ViewsLobby.renderLobbyScreen(document.getElementById("view-root"), App, false);
      return;
    }
    if (ev === "WIN") {
      // WIN <sid> <final_price> <deposit> <pay_remain> <confirm_deadline_ms> <server_time_ms>
      syncServerTime(f[5]);
      state.pendingWin = {
        sid: Number(f[0]),
        final_price: Number(f[1]),
        deposit: Number(f[2]),
        pay_remain: Number(f[3]),
        deadline_ms: Number(f[4]),
      };
      renderBanners();
      window.ViewsRoom.openWinModal(state.pendingWin, App);
      return;
    }
    if (ev === "REFUND") {
      toast(`Đã hoàn cọc mô phỏng ${fmtVnd(f[1])} cho phiên #${f[0]}.`, "success", 5500);
      return;
    }
    if (ev === "FORFEIT") {
      toast(`Bạn đã mất tiền cọc ${fmtVnd(f[1])} tại phiên #${f[0]}.`, "error", 6500);
      if (state.pendingWin && state.pendingWin.sid === Number(f[0])) {
        state.pendingWin = null;
        renderBanners();
      }
      return;
    }
    if (ev === "PENALTY") {
      const until = Number(f[0]);
      if (state.user) {
        state.user.violations = 0;
        state.user.lock_until_ms = until;
      }
      renderHeader();
      toast("Tài khoản đã đủ 2 điểm vi phạm và bị khóa quyền đấu giá!", "error", 7500);
      return;
    }
    if (ev === "TIER") {
      if (state.user) {
        state.user.tier = Number(f[0]);
        state.user.points = Number(f[1]);
      }
      renderHeader();
      toast("Chúc mừng! Tài khoản của bạn đã được nâng lên hạng VIP!", "success", 7500);
    }
  }

  async function connect(host, port) {
    state.kickedReason = "";
    state.disconnectedReason = "";
    const res = await postJson("/api/connect", {
      host,
      port,
      verbose: true,
      old_session_id: state.sessionId || "",
    });
    if (!res.ok) return res;
    state.sessionId = res.session_id;
    state.host = res.host;
    state.port = res.port;
    state.logPath = res.log_path || "";
    state.connected = true;
    startSSE(state.sessionId);
    renderBanners();
    renderCurrentView();
    return res;
  }

  async function disconnect() {
    stopSSE();
    const old = state.sessionId;
    state.sessionId = null;
    state.connected = false;
    state.user = null;
    state.room = null;
    state.roomSnapshots = {};
    state.roomFeeds = {};
    state.pendingWin = null;
    state.view = "auth";
    refreshedUpcoming.clear();
    if (old) {
      try {
        await postJson("/api/disconnect", { session_id: old });
      } catch (_e) {
        // Ignore
      }
    }
    renderBanners();
    renderCurrentView();
  }

  async function cmd(name, args = []) {
    if (!state.sessionId) {
      return { ok: false, cmd: name, code: 503, message: "Chưa kết nối tới máy chủ", fields: [], items: [] };
    }
    return await postJson("/api/cmd", { session_id: state.sessionId, cmd: name, args });
  }

  async function login(username, password) {
    const res = await cmd("LOGIN", [username, password]);
    if (!res.ok) return res;
    // OK LOGIN <user_id> <role> <tier> <points> <violations> <lock_until_ms> <room_id>
    const f = res.fields;
    state.kickedReason = "";
    state.user = {
      id: Number(f[0]),
      username,
      role: Number(f[1]),
      tier: Number(f[2]),
      points: Number(f[3]),
      violations: Number(f[4]),
      lock_until_ms: Number(f[5]),
    };
    const roomId = Number(f[6]);
    toast(`Xin chào, ${username}!`, "success");
    if (roomId > 0) {
      await joinRoom(roomId);
    } else {
      navigate("lobby");
    }
    return res;
  }

  async function logout() {
    await cmd("LOGOUT");
    state.user = null;
    state.room = null;
    state.roomSnapshots = {};
    state.roomFeeds = {};
    state.pendingWin = null;
    state.remindBanner = null;
    state.view = "auth";
    refreshedUpcoming.clear();
    renderBanners();
    renderCurrentView();
  }

  async function joinRoom(sid) {
    state.roomFeeds[sid] = [];
    const r = await cmd("JOIN", [sid]);
    if (!r.ok) {
      toast(`[${r.code}] ${r.message}`, "error");
      return;
    }
    // OK JOIN <sid> <BIDDER|SPECTATOR> <start_price> <step> <buy_price>
    const meta = (state.sessions || []).find((x) => x.id === sid);
    const snap = state.roomSnapshots[sid];
    const initPrice = snap ? snap.price : (meta ? meta.price : 0);
    const initLeader = snap ? snap.leader : "-";
    const initEndMs = snap ? snap.end_ms : (meta ? meta.end_ms : 0);
    const initExt = snap ? snap.extensions : 0;
    state.room = {
      sid: Number(r.fields[0]),
      role_str: r.fields[1],
      start_price: Number(r.fields[2]),
      step: Number(r.fields[3]),
      buy_price: Number(r.fields[4]),
      code: meta ? meta.code : "",
      name: meta ? meta.name : "",
      min_tier: meta ? meta.min_tier : 0,
      image: "",
      price: initPrice,
      leader: initLeader,
      end_ms: initEndMs,
      extensions: initExt,
      warned: false,
      ended: false,
      result: 0,
      winner: "-",
      final_price: 0,
      feed: state.roomFeeds[sid],
    };
    navigate("room");
    // Enrich product metadata silently from DETAIL
    const dRes = await cmd("DETAIL", [sid]);
    if (dRes.ok && state.room && state.room.sid === sid) {
      const d = window.API.parseDetail(dRes.fields);
      state.room.code = d.code;
      state.room.name = d.name;
      state.room.image = d.image;
      state.room.min_tier = d.min_tier;
      if (state.view === "room") window.ViewsRoom.renderRoomScreen(document.getElementById("view-root"), App);
    }
  }

  async function leaveRoom() {
    if (!state.room) {
      navigate("lobby");
      return;
    }
    if (state.room.ended) {
      state.room = null;
      navigate("lobby");
      return;
    }
    const r = await cmd("LEAVE");
    if (!r.ok) {
      const alreadyLeft = r.code === 409 && /Khong o trong phong nao/i.test(r.message || "");
      if (!alreadyLeft) {
        toast(`[${r.code}] ${r.message}`, "error");
        return;
      }
    }
    state.room = null;
    navigate("lobby");
  }

  function tickCountdowns() {
    let needLobbyRefresh = false;
    document.querySelectorAll("[data-countdown-ms]").forEach((el) => {
      const target = Number(el.dataset.countdownMs || 0);
      if (!target) return;
      el.textContent = fmtCountdown(target);
      const diff = target - serverNow();
      if (el.dataset.warnTarget || el.dataset.roomTimer) {
        if (diff > 0 && diff <= 15000) el.style.color = "var(--danger)";
        else el.style.color = "";
      }
      if (el.dataset.upcomingSid && diff <= 0) {
        const sid = el.dataset.upcomingSid;
        if (!refreshedUpcoming.has(sid)) {
          refreshedUpcoming.add(sid);
          needLobbyRefresh = true;
        }
      }
    });
    if (needLobbyRefresh && state.user && state.view === "lobby" && !upcomingRefreshTimer) {
      upcomingRefreshTimer = setTimeout(() => {
        upcomingRefreshTimer = null;
        if (state.user && state.view === "lobby") {
          window.ViewsLobby.renderLobbyScreen(document.getElementById("view-root"), App, false);
        }
      }, 1200);
    }
  }

  const App = {
    state,
    connect,
    disconnect,
    cmd,
    login,
    logout,
    joinRoom,
    leaveRoom,
    navigate,
    renderHeader,
    renderBanners,
    renderCurrentView,
    pushRoomFeed,
  };
  window.App = App;

  document.addEventListener("DOMContentLoaded", async () => {
    applyTheme(localStorage.getItem(THEME_KEY) || "light");
    document.getElementById("theme-toggle").addEventListener("click", () => {
      const cur = document.documentElement.getAttribute("data-theme") || "light";
      applyTheme(cur === "dark" ? "light" : "dark");
    });
    document.getElementById("btn-logout").addEventListener("click", logout);
    document.getElementById("brand-home").addEventListener("click", () => {
      if (state.user) navigate("lobby");
    });
    document.addEventListener("keydown", (e) => {
      if (e.key === "Escape") closeModal();
    });
    window.addEventListener("beforeunload", () => {
      if (state.sessionId && navigator.sendBeacon) {
        navigator.sendBeacon("/api/disconnect", JSON.stringify({ session_id: state.sessionId }));
      }
    });

    try {
      const def = await getJson("/api/defaults");
      if (def.ok) {
        state.host = def.default_host || "127.0.0.1";
        state.port = def.default_port || 5500;
        state.assets = def.assets || [];
        if (!def.client_exists) {
          toast("Chưa có binary ./auction_client. Hãy chạy `make demo` trước!", "error", 9000);
        }
      }
    } catch (_e) {
      // Ignore
    }

    renderCurrentView();
    setInterval(tickCountdowns, 1000);
  });
})();
