/* Elevated Light Auth Screen (with auto-connect + collapsible LAN config) & User Profile Screen */
(function () {
  const { ICONS, escapeHtml, fmtPoints, fmtCountdown, fmtDateTime, tierBadge, VIP_POINTS, toast } = window.API;

  let authTab = "login";
  let showConnConfig = false;
  let lastConnError = "";

  function bindPwdToggle(root, btnId, inputId) {
    const btn = root.querySelector(btnId);
    const inp = root.querySelector(inputId);
    if (!btn || !inp) return;
    btn.addEventListener("click", () => {
      const show = inp.type === "password";
      inp.type = show ? "text" : "password";
      btn.innerHTML = show ? ICONS.eyeOff : ICONS.eye;
      btn.setAttribute("aria-label", show ? "Ẩn mật khẩu" : "Hiện mật khẩu");
    });
  }

  function renderAuthScreen(root, App) {
    const connected = Boolean(App.state.sessionId && App.state.connected);
    const panelOpen = showConnConfig || Boolean(lastConnError);

    root.innerHTML = `
      <div class="auth-shell">
        <section class="auth-showcase">
          <div>
            <div class="auth-brand-row">
              <span class="badge badge-primary">Đồ án Lập trình mạng · Nhóm 11</span>
              <span class="badge badge-vip">Real-time TCP</span>
            </div>
            <h1 class="auth-headline">Đấu giá minh bạch, <span>thời gian thực</span> trên mạng LAN</h1>
            <p class="auth-lead">
              Mỗi phiên trình duyệt kết nối trực tiếp qua tiến trình C <code>./auction_client</code> bằng pipe cục bộ — giữ trọn gói tin TCP thuần để đối chiếu trên Wireshark và log hệ thống.
            </p>
          </div>

          <div class="auth-features">
            <div class="auth-feature-card">
              <span class="auth-feature-icon blue" aria-hidden="true">${ICONS.clock}</span>
              <div>
                <strong>Đồng hồ đồng bộ &amp; chống bắn tỉa</strong>
                <span>Cảnh báo 15 giây cuối, tự động gia hạn +15 giây tối đa 5 lần mỗi phiên.</span>
              </div>
            </div>
            <div class="auth-feature-card">
              <span class="auth-feature-icon amber" aria-hidden="true">${ICONS.trophy}</span>
              <div>
                <strong>Tiền cọc mô phỏng &amp; 2 hạng Thường – VIP</strong>
                <span>Cọc cố định 20–30%, tự nâng VIP ở mốc 50 triệu điểm, khóa 24h khi đủ 2 vi phạm.</span>
              </div>
            </div>
            <div class="auth-feature-card">
              <span class="auth-feature-icon emerald" aria-hidden="true">${ICONS.shield}</span>
              <div>
                <strong>1 phiên / tài khoản &amp; lưu trữ SQLite WAL</strong>
                <span>Bảo toàn giá dẫn đầu khi rớt mạng, tự hoàn cọc khi Admin hủy hoặc máy chủ khởi động lại.</span>
              </div>
            </div>
          </div>

          <div class="auth-conn-bar">
            <div class="auth-conn-summary">
              <span class="status-chip">
                <span class="dot ${connected ? "online" : "offline"}"></span>
                <span>${connected
                  ? `Đã kết nối ${escapeHtml(App.state.host)}:${escapeHtml(App.state.port)}`
                  : `Máy chủ mặc định: ${escapeHtml(App.state.host)}:${escapeHtml(App.state.port)} (tự kết nối khi đăng nhập)`}</span>
              </span>
              <button class="btn btn-sm btn-ghost" type="button" id="toggle-conn-panel">
                ${panelOpen ? "Ẩn cấu hình LAN" : "Cấu hình máy chủ LAN"}
              </button>
            </div>

            <div class="auth-conn-panel ${panelOpen ? "" : "hidden"}" id="conn-panel">
              <form id="connect-form" class="connect-row">
                <div class="field">
                  <label for="srv-host">Host / IP LAN</label>
                  <input class="input num" id="srv-host" value="${escapeHtml(App.state.host)}" placeholder="127.0.0.1" required>
                </div>
                <div class="field">
                  <label for="srv-port">Port</label>
                  <input class="input num" id="srv-port" type="number" min="1" max="65535" value="${escapeHtml(App.state.port)}" required>
                </div>
                <button class="btn ${connected ? "btn-danger" : "btn-primary"}" id="btn-connect" type="submit">
                  ${connected ? "Ngắt kết nối" : "Kết nối"}
                </button>
              </form>
              ${connected && App.state.logPath
                ? `<div class="helper mt-12">Tệp log client: <code>${escapeHtml(App.state.logPath)}</code></div>`
                : `<div class="helper mt-12">Dùng <code>./scripts/lan-check.sh server 5500</code> để xem IP LAN của máy chủ.</div>`}
              <div class="form-alert mt-12" id="connect-err">${escapeHtml(lastConnError)}</div>
            </div>
          </div>
        </section>

        <section class="auth-card">
          <div class="auth-card-head">
            <h2>${authTab === "login" ? "Chào mừng trở lại" : "Tạo tài khoản mới"}</h2>
            <p>${authTab === "login"
              ? "Đăng nhập để tham gia sảnh chờ, nộp cọc và đấu giá trực tiếp."
              : "Đăng ký nhanh tài khoản người dùng (hạng Thường, 0 điểm ban đầu)."}</p>
          </div>

          <div class="seg-tabs" role="tablist" aria-label="Chọn thao tác tài khoản">
            <button class="seg-tab ${authTab === "login" ? "active" : ""}" type="button" role="tab" aria-selected="${authTab === "login"}" data-tab="login">Đăng nhập</button>
            <button class="seg-tab ${authTab === "register" ? "active" : ""}" type="button" role="tab" aria-selected="${authTab === "register"}" data-tab="register">Đăng ký</button>
          </div>

          ${authTab === "login" ? `
            <form id="login-form" style="display:flex;flex-direction:column;gap:14px;">
              <div class="field">
                <label for="login-user">Tên đăng nhập <span class="req">*</span></label>
                <input class="input" id="login-user" autocomplete="username" placeholder="vd: admin hoặc alice" required>
              </div>
              <div class="field">
                <label for="login-pass">Mật khẩu <span class="req">*</span></label>
                <div class="input-group">
                  <input class="input" id="login-pass" type="password" autocomplete="current-password" placeholder="Nhập mật khẩu" required>
                  <button class="input-addon-btn" type="button" id="toggle-login-pass" aria-label="Hiện mật khẩu">${ICONS.eye}</button>
                </div>
              </div>
              <div class="form-alert" id="auth-err"></div>
              <button class="btn btn-primary btn-lg btn-block" id="btn-login-submit" type="submit">
                ${connected ? "Đăng nhập vào Sàn" : "Kết nối & Đăng nhập"}
              </button>
            </form>
            <div class="auth-admin-hint">
              <span>Admin mặc định: <code>admin</code> / <code>admin123</code></span>
              <button class="btn btn-sm" type="button" id="fill-admin">Điền nhanh Admin</button>
            </div>
          ` : `
            <form id="register-form" style="display:flex;flex-direction:column;gap:13px;">
              <div class="form-grid">
                <div class="field">
                  <label for="reg-user">Tên đăng nhập <span class="req">*</span></label>
                  <input class="input" id="reg-user" placeholder="chữ, số, _ (3..31)" required>
                </div>
                <div class="field">
                  <label for="reg-phone">Số điện thoại <span class="req">*</span></label>
                  <input class="input" id="reg-phone" type="tel" placeholder="0912345678" required>
                </div>
                <div class="field form-full">
                  <label for="reg-email">Email <span class="req">*</span></label>
                  <input class="input" id="reg-email" type="email" placeholder="alice@test.com" required>
                </div>
                <div class="field form-full">
                  <label for="reg-pass">Mật khẩu <span class="req">*</span></label>
                  <div class="input-group">
                    <input class="input" id="reg-pass" type="password" minlength="6" placeholder="Tối thiểu 6 ký tự" required>
                    <button class="input-addon-btn" type="button" id="toggle-reg-pass" aria-label="Hiện mật khẩu">${ICONS.eye}</button>
                  </div>
                </div>
              </div>
              <div class="form-alert" id="auth-err"></div>
              <button class="btn btn-cta btn-lg btn-block" id="btn-reg-submit" type="submit">
                ${connected ? "Tạo tài khoản mới" : "Kết nối & Đăng ký"}
              </button>
            </form>
          `}
        </section>
      </div>
    `;

    root.querySelectorAll(".seg-tab").forEach((b) => {
      b.addEventListener("click", () => {
        authTab = b.dataset.tab;
        renderAuthScreen(root, App);
      });
    });

    root.querySelector("#toggle-conn-panel").addEventListener("click", () => {
      showConnConfig = !panelOpen;
      if (!showConnConfig) lastConnError = "";
      renderAuthScreen(root, App);
    });

    function readServerTarget() {
      const hInp = root.querySelector("#srv-host");
      const pInp = root.querySelector("#srv-port");
      const host = (hInp ? hInp.value.trim() : "") || App.state.host || "127.0.0.1";
      const port = Number((pInp ? pInp.value : "") || App.state.port || 5500);
      return { host, port };
    }

    async function ensureConnected(btn, labelWhenDone) {
      if (App.state.sessionId && App.state.connected) return { ok: true };
      const { host, port } = readServerTarget();
      btn.textContent = `Đang kết nối ${host}:${port}...`;
      const cRes = await App.connect(host, port);
      if (!cRes.ok) {
        lastConnError = cRes.error || "Không thể kết nối tới máy chủ";
        showConnConfig = true;
        btn.disabled = false;
        btn.textContent = labelWhenDone;
        return cRes;
      }
      lastConnError = "";
      return cRes;
    }

    root.querySelector("#connect-form").addEventListener("submit", async (e) => {
      e.preventDefault();
      const errEl = root.querySelector("#connect-err");
      errEl.textContent = "";
      lastConnError = "";
      const btn = root.querySelector("#btn-connect");
      if (connected) {
        btn.disabled = true;
        await App.disconnect();
        return;
      }
      const { host, port } = readServerTarget();
      btn.disabled = true;
      btn.textContent = "Đang kết nối...";
      const res = await App.connect(host, port);
      if (!res.ok) {
        lastConnError = res.error || "Không thể kết nối tới server";
        errEl.textContent = lastConnError;
        btn.disabled = false;
        btn.textContent = "Kết nối";
        return;
      }
      showConnConfig = false;
      toast(`Đã kết nối tới ${host}:${port}.`, "success");
    });

    if (authTab === "login") {
      bindPwdToggle(root, "#toggle-login-pass", "#login-pass");
      root.querySelector("#fill-admin").addEventListener("click", () => {
        root.querySelector("#login-user").value = "admin";
        root.querySelector("#login-pass").value = "admin123";
        root.querySelector("#login-user").focus();
      });
      root.querySelector("#login-form").addEventListener("submit", async (e) => {
        e.preventDefault();
        const errEl = root.querySelector("#auth-err");
        errEl.textContent = "";
        const btn = root.querySelector("#btn-login-submit");
        const u = root.querySelector("#login-user").value.trim();
        const p = root.querySelector("#login-pass").value;
        btn.disabled = true;
        const idleLabel = connected ? "Đăng nhập vào Sàn" : "Kết nối & Đăng nhập";
        const cRes = await ensureConnected(btn, idleLabel);
        if (!cRes.ok) {
          errEl.textContent = cRes.error || "Không thể kết nối tới server";
          const cErr = root.querySelector("#connect-err");
          if (cErr) cErr.textContent = lastConnError;
          const cp = root.querySelector("#conn-panel");
          if (cp) cp.classList.remove("hidden");
          return;
        }
        btn.textContent = "Đang đăng nhập...";
        const res = await App.login(u, p);
        if (!res.ok) {
          errEl.textContent = `[${res.code}] ${res.message}`;
          btn.disabled = false;
          btn.textContent = "Đăng nhập vào Sàn";
        }
      });
    } else {
      bindPwdToggle(root, "#toggle-reg-pass", "#reg-pass");
      root.querySelector("#register-form").addEventListener("submit", async (e) => {
        e.preventDefault();
        const errEl = root.querySelector("#auth-err");
        errEl.textContent = "";
        const btn = root.querySelector("#btn-reg-submit");
        const u = root.querySelector("#reg-user").value.trim();
        const phone = root.querySelector("#reg-phone").value.trim();
        const email = root.querySelector("#reg-email").value.trim();
        const pass = root.querySelector("#reg-pass").value;
        btn.disabled = true;
        const idleLabel = connected ? "Tạo tài khoản mới" : "Kết nối & Đăng ký";
        const cRes = await ensureConnected(btn, idleLabel);
        if (!cRes.ok) {
          errEl.textContent = cRes.error || "Không thể kết nối tới server";
          const cErr = root.querySelector("#connect-err");
          if (cErr) cErr.textContent = lastConnError;
          const cp = root.querySelector("#conn-panel");
          if (cp) cp.classList.remove("hidden");
          return;
        }
        btn.textContent = "Đang tạo tài khoản...";
        const res = await App.cmd("REGISTER", [u, pass, phone, email]);
        if (!res.ok) {
          errEl.textContent = `[${res.code}] ${res.message}`;
          btn.disabled = false;
          btn.textContent = "Tạo tài khoản mới";
          return;
        }
        toast(`Đăng ký thành công tài khoản "${u}" (ID #${res.fields[0]}). Hãy đăng nhập!`, "success");
        authTab = "login";
        renderAuthScreen(root, App);
        const inp = root.querySelector("#login-user");
        if (inp) inp.value = u;
        const pw = root.querySelector("#login-pass");
        if (pw) pw.focus();
      });
    }
  }

  async function renderProfileScreen(root, App) {
    root.innerHTML = `<div class="card"><div class="helper">Đang tải hồ sơ cá nhân...</div></div>`;
    const res = await App.cmd("PROFILE");
    if (!res.ok) {
      root.innerHTML = `<div class="card"><div class="field-error">[${res.code}] ${escapeHtml(res.message)}</div></div>`;
      return;
    }
    const f = res.fields;
    // [uid, username, phone, email, role, tier, points, violations, lock_until_ms]
    const prof = {
      id: Number(f[0]),
      username: f[1] || "",
      phone: f[2] || "",
      email: f[3] || "",
      role: Number(f[4]),
      tier: Number(f[5]),
      points: Number(f[6]),
      violations: Number(f[7]),
      lock_until_ms: Number(f[8]),
    };
    if (App.state.user) {
      Object.assign(App.state.user, {
        username: prof.username,
        role: prof.role,
        tier: prof.tier,
        points: prof.points,
        violations: prof.violations,
        lock_until_ms: prof.lock_until_ms,
      });
      App.renderHeader();
    }
    const pct = Math.min(100, Math.round((prof.points / VIP_POINTS) * 100));
    const locked = prof.lock_until_ms > window.API.serverNow();

    root.innerHTML = `
      <div class="page-header">
        <div>
          <h1 class="page-title">Hồ sơ tài khoản</h1>
          <p class="page-subtitle">${prof.role === 1 ? "Quản lý thông tin liên hệ và mật khẩu tài khoản quản trị." : "Quản lý thông tin liên hệ, mật khẩu, hạng thành viên và trạng thái vi phạm."}</p>
        </div>
        <button class="btn" type="button" id="prof-refresh">${ICONS.refresh} Làm mới</button>
      </div>

      <div class="room-layout">
        <section class="card">
          <div class="row-between">
            <div>
              <span class="session-code">ID #${prof.id} · ${prof.role === 1 ? "Quản trị viên (Admin)" : "Người dùng (User)"}</span>
              <h2 style="margin:4px 0 0;font-size:22px;">${escapeHtml(prof.username)}</h2>
            </div>
            <div class="row-gap">
              ${prof.role === 1 ? '<span class="badge badge-primary">ADMIN</span>' : tierBadge(prof.tier)}
              ${locked ? '<span class="badge badge-danger">Đang bị khóa</span>' : '<span class="badge badge-success">Hoạt động</span>'}
            </div>
          </div>

          <div class="divider"></div>
          <div class="kv-list">
            <div><span class="kv-k">Số điện thoại</span><span class="kv-v num">${escapeHtml(prof.phone)}</span></div>
            <div><span class="kv-k">Email</span><span class="kv-v">${escapeHtml(prof.email)}</span></div>
            ${prof.role === 0 ? `
              <div><span class="kv-k">Điểm tích lũy</span><span class="kv-v num">${fmtPoints(prof.points)}</span></div>
              <div><span class="kv-k">Điểm vi phạm</span><span class="kv-v num">${prof.violations} / 2</span></div>
            ` : ""}
          </div>

          ${prof.role === 0 ? `
            <div class="mt-16">
              <div class="row-between" style="font-size:13px;margin-bottom:6px;">
                <span>Tiến trình lên hạng VIP (50.000.000 điểm)</span>
                <strong class="num">${pct}%</strong>
              </div>
              <div class="progress-track"><div class="progress-fill" style="width:${pct}%"></div></div>
              <div class="helper mt-12">Điểm tích lũy không bao giờ bị trừ và không có hạ hạng.</div>
            </div>
          ` : ""}

          ${locked ? `
            <div class="banner banner-danger mt-16">
              <div class="banner-text">
                ${ICONS.lock}
                <span>Bị khóa quyền đấu giá đến <strong>${fmtDateTime(prof.lock_until_ms)}</strong> (còn <strong class="timer" data-countdown-ms="${prof.lock_until_ms}">${fmtCountdown(prof.lock_until_ms)}</strong>).</span>
              </div>
            </div>
          ` : ""}
        </section>

        <section style="display:flex;flex-direction:column;gap:16px;">
          <div class="card">
            <h3 style="margin:0 0 12px;font-size:16px;">Cập nhật thông tin liên hệ</h3>
            <form id="update-form" style="display:flex;flex-direction:column;gap:12px;">
              <div class="field">
                <label for="upd-phone">Số điện thoại</label>
                <input class="input" id="upd-phone" type="tel" value="${escapeHtml(prof.phone)}" required>
              </div>
              <div class="field">
                <label for="upd-email">Email</label>
                <input class="input" id="upd-email" type="email" value="${escapeHtml(prof.email)}" required>
              </div>
              <div class="form-alert" id="upd-err"></div>
              <button class="btn btn-primary" type="submit">Lưu thay đổi</button>
            </form>
          </div>

          <div class="card">
            <h3 style="margin:0 0 12px;font-size:16px;">Đổi mật khẩu</h3>
            <form id="passwd-form" style="display:flex;flex-direction:column;gap:12px;">
              <div class="field">
                <label for="pw-old">Mật khẩu hiện tại</label>
                <div class="input-group">
                  <input class="input" id="pw-old" type="password" required>
                  <button class="input-addon-btn" type="button" id="toggle-pw-old" aria-label="Hiện mật khẩu">${ICONS.eye}</button>
                </div>
              </div>
              <div class="field">
                <label for="pw-new">Mật khẩu mới</label>
                <div class="input-group">
                  <input class="input" id="pw-new" type="password" minlength="6" placeholder="Tối thiểu 6 ký tự" required>
                  <button class="input-addon-btn" type="button" id="toggle-pw-new" aria-label="Hiện mật khẩu">${ICONS.eye}</button>
                </div>
              </div>
              <div class="form-alert" id="pw-err"></div>
              <button class="btn btn-cta" type="submit">Đổi mật khẩu</button>
            </form>
          </div>
        </section>
      </div>
    `;

    bindPwdToggle(root, "#toggle-pw-old", "#pw-old");
    bindPwdToggle(root, "#toggle-pw-new", "#pw-new");
    root.querySelector("#prof-refresh").addEventListener("click", () => renderProfileScreen(root, App));

    root.querySelector("#update-form").addEventListener("submit", async (e) => {
      e.preventDefault();
      const errEl = root.querySelector("#upd-err");
      errEl.textContent = "";
      const phone = root.querySelector("#upd-phone").value.trim();
      const email = root.querySelector("#upd-email").value.trim();
      const r = await App.cmd("UPDATE", [phone, email]);
      if (!r.ok) {
        errEl.textContent = `[${r.code}] ${r.message}`;
        return;
      }
      toast("Đã cập nhật thông tin liên hệ.", "success");
      renderProfileScreen(root, App);
    });

    root.querySelector("#passwd-form").addEventListener("submit", async (e) => {
      e.preventDefault();
      const errEl = root.querySelector("#pw-err");
      errEl.textContent = "";
      const oldPw = root.querySelector("#pw-old").value;
      const newPw = root.querySelector("#pw-new").value;
      const r = await App.cmd("PASSWD", [oldPw, newPw]);
      if (!r.ok) {
        errEl.textContent = `[${r.code}] ${r.message}`;
        return;
      }
      toast("Đổi mật khẩu thành công.", "success");
      root.querySelector("#pw-old").value = "";
      root.querySelector("#pw-new").value = "";
    });
  }

  window.ViewsAuth = { renderAuthScreen, renderProfileScreen };
})();
