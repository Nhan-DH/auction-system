/* Lobby (LIST), Session Detail & Simulated Deposit Modal, and My History (HISTORY) */
(function () {
  const {
    ICONS, RESULT_LABELS, escapeHtml, fmtVnd, fmtCountdown, fmtDateTime,
    resolveImgUrl, tierBadge, statusBadge, depositBadge, parseListItem,
    parseDetail, toast, openModal, closeModal, confirmDialog, serverNow,
  } = window.API;

  const filterState = {
    query: "",
    tier: "all",
    status: "all",
  };

  function filterSessions(sessions) {
    const q = filterState.query.trim().toLowerCase();
    return sessions
      .filter((s) => {
        if (filterState.tier !== "all" && String(s.min_tier) !== filterState.tier) return false;
        if (filterState.status !== "all" && String(s.status) !== filterState.status) return false;
        if (q && !s.name.toLowerCase().includes(q) && !s.code.toLowerCase().includes(q)) return false;
        return true;
      })
      .sort((a, b) => {
        // Group priority: ACTIVE -> UPCOMING -> PENDING -> ENDED -> CANCELLED
        const order = { 1: 0, 0: 1, 2: 2, 3: 3, 4: 4 };
        if (order[a.status] !== order[b.status]) return order[a.status] - order[b.status];
        return b.id - a.id;
      });
  }

  async function loadSessions(App) {
    const res = await App.cmd("LIST");
    if (!res.ok) {
      toast(`[${res.code}] ${res.message}`, "error");
      return [];
    }
    const list = res.items.map(parseListItem);
    App.state.sessions = list;
    return list;
  }

  function renderSessionCard(s, user) {
    const isAdmin = user && user.role === 1;
    let countdownHtml = "";
    if (s.status === 0) {
      countdownHtml = `<span>Mở phòng sau</span><strong class="timer" data-countdown-ms="${s.start_ms}" data-upcoming-sid="${s.id}">${fmtCountdown(s.start_ms)}</strong>`;
    } else if (s.status === 1) {
      countdownHtml = `<span>Thời gian còn lại</span><strong class="timer" data-countdown-ms="${s.end_ms}" data-warn-target="1">${fmtCountdown(s.end_ms)}</strong>`;
    } else if (s.status === 2) {
      countdownHtml = `<span>Trạng thái</span><strong>Chờ người thắng xác nhận</strong>`;
    } else if (s.status === 3) {
      countdownHtml = `<span>Kết quả</span><strong>${escapeHtml(RESULT_LABELS[s.result] || "—")}</strong>`;
    } else {
      countdownHtml = `<span>Trạng thái</span><strong style="color:var(--danger);">Đã hủy trước giờ mở</strong>`;
    }

    const priceLabel = s.status === 3 && s.result === 1 ? "Giá chốt" : "Giá hiện tại";
    const priceVal = s.price > 0 ? fmtVnd(s.price) : "Chưa có lượt giá";

    return `
      <article class="card card-interactive session-card" data-sid="${s.id}">
        <div class="session-card-top">
          <div>
            <span class="session-code">#${s.id} · ${escapeHtml(s.code)}</span>
            <h3 class="session-name">${escapeHtml(s.name)}</h3>
          </div>
          <div style="display:flex;flex-direction:column;gap:5px;align-items:flex-end;">
            ${statusBadge(s.status)}
            ${tierBadge(s.min_tier)}
          </div>
        </div>

        <div class="session-metrics">
          <div>
            <span class="metric-label">Giá khởi điểm</span>
            <span class="metric-value num">${fmtVnd(s.start_price)}</span>
          </div>
          <div>
            <span class="metric-label">${priceLabel}</span>
            <span class="metric-value num ${s.price > 0 ? "accent" : ""}">${escapeHtml(priceVal)}</span>
          </div>
          <div>
            <span class="metric-label">Tiền cọc</span>
            <span class="metric-value num">${fmtVnd(s.deposit)}</span>
          </div>
          <div>
            <span class="metric-label">Người thắng</span>
            <span class="metric-value">${escapeHtml(s.winner_name || "—")}</span>
          </div>
        </div>

        <div class="session-countdown">${countdownHtml}</div>

        <div class="session-actions">
          <button class="btn btn-sm" type="button" data-action="detail" data-sid="${s.id}">${ICONS.info} Chi tiết</button>
          ${s.status === 0 && !isAdmin ? `<button class="btn btn-sm btn-primary" type="button" data-action="detail" data-sid="${s.id}">Nộp cọc</button>` : ""}
          ${s.status === 1 ? `<button class="btn btn-sm btn-cta" type="button" data-action="join" data-sid="${s.id}">${ICONS.gavel} Vào phòng</button>` : ""}
          ${isAdmin ? `<button class="btn btn-sm" type="button" data-action="logs" data-sid="${s.id}">${ICONS.fileText} Nhật ký</button>` : ""}
          ${isAdmin && s.status === 0 ? `<button class="btn btn-sm btn-danger" type="button" data-action="cancel" data-sid="${s.id}">Hủy phiên</button>` : ""}
        </div>
      </article>
    `;
  }

  async function renderLobbyScreen(root, App, skipFetch = false) {
    if (!skipFetch) {
      root.innerHTML = `<div class="card"><div class="helper">Đang tải danh sách phiên đấu giá...</div></div>`;
      await loadSessions(App);
    }
    const sessions = App.state.sessions || [];
    const filtered = filterSessions(sessions);
    const isAdmin = App.state.user && App.state.user.role === 1;

    const statusOptions = [
      ["all", "Tất cả", sessions.length],
      ["1", "Đang đấu giá", sessions.filter((x) => x.status === 1).length],
      ["0", "Sắp diễn ra", sessions.filter((x) => x.status === 0).length],
      ["2", "Chờ xác nhận", sessions.filter((x) => x.status === 2).length],
      ["3", "Đã kết thúc", sessions.filter((x) => x.status === 3).length],
      ["4", "Đã hủy", sessions.filter((x) => x.status === 4).length],
    ];

    root.innerHTML = `
      <div class="page-header">
        <div>
          <h1 class="page-title">Sảnh chờ đấu giá</h1>
          <p class="page-subtitle">Theo dõi đếm ngược đồng bộ máy chủ, nộp cọc mô phỏng và vào phòng đấu giá thời gian thực.</p>
        </div>
        <div class="row-gap">
          <button class="btn" type="button" id="lobby-refresh">${ICONS.refresh} Làm mới</button>
          ${isAdmin ? `<button class="btn btn-cta" type="button" id="lobby-create">${ICONS.plus} Tạo phiên mới</button>` : ""}
        </div>
      </div>

      <div class="filter-pills" role="tablist" aria-label="Lọc theo trạng thái">
        ${statusOptions.map(([val, label, cnt]) => `
          <button class="filter-pill ${filterState.status === val ? "active" : ""}" type="button" data-status="${val}">
            ${escapeHtml(label)} <span class="num" style="opacity:0.8;">(${cnt})</span>
          </button>
        `).join("")}
      </div>

      <div class="toolbar">
        <input class="input" id="lobby-search" type="search" placeholder="Tìm theo tên hoặc mã sản phẩm..." value="${escapeHtml(filterState.query)}">
        <select class="select" id="lobby-tier" aria-label="Lọc theo hạng phòng">
          <option value="all" ${filterState.tier === "all" ? "selected" : ""}>Tất cả hạng phòng</option>
          <option value="0" ${filterState.tier === "0" ? "selected" : ""}>Chỉ phòng Thường</option>
          <option value="1" ${filterState.tier === "1" ? "selected" : ""}>Chỉ phòng VIP</option>
        </select>
      </div>

      ${filtered.length === 0 ? `
        <div class="card empty-state">
          ${ICONS.grid}
          <h3>Không có phiên đấu giá phù hợp</h3>
          <p>${sessions.length === 0 ? (isAdmin ? "Hãy tạo phiên đấu giá đầu tiên để bắt đầu." : "Hiện chưa có phiên nào được Admin mở.") : "Thử thay đổi từ khóa hoặc bộ lọc trạng thái."}</p>
          ${isAdmin && sessions.length === 0 ? `<button class="btn btn-cta" type="button" id="empty-create">${ICONS.plus} Tạo phiên</button>` : ""}
        </div>
      ` : `
        <div class="session-grid">
          ${filtered.map((s) => renderSessionCard(s, App.state.user)).join("")}
        </div>
      `}
    `;

    root.querySelector("#lobby-refresh").addEventListener("click", () => renderLobbyScreen(root, App, false));
    const createBtn = root.querySelector("#lobby-create") || root.querySelector("#empty-create");
    if (createBtn) createBtn.addEventListener("click", () => App.navigate("admin-create"));

    root.querySelectorAll(".filter-pill").forEach((pill) => {
      pill.addEventListener("click", () => {
        filterState.status = pill.dataset.status;
        renderLobbyScreen(root, App, true);
      });
    });

    root.querySelector("#lobby-search").addEventListener("input", (e) => {
      filterState.query = e.target.value;
      const pos = e.target.selectionStart;
      renderLobbyScreen(root, App, true);
      const inp = root.querySelector("#lobby-search");
      if (inp) {
        inp.focus();
        inp.setSelectionRange(pos, pos);
      }
    });

    root.querySelector("#lobby-tier").addEventListener("change", (e) => {
      filterState.tier = e.target.value;
      renderLobbyScreen(root, App, true);
    });

    root.querySelectorAll("[data-action='detail']").forEach((b) => {
      b.addEventListener("click", () => openDetailModal(Number(b.dataset.sid), App));
    });
    root.querySelectorAll("[data-action='join']").forEach((b) => {
      b.addEventListener("click", () => App.joinRoom(Number(b.dataset.sid)));
    });
    root.querySelectorAll("[data-action='logs']").forEach((b) => {
      b.addEventListener("click", () => window.ViewsAdmin.openLogsModal(Number(b.dataset.sid), App));
    });
    root.querySelectorAll("[data-action='cancel']").forEach((b) => {
      b.addEventListener("click", () => {
        const sid = Number(b.dataset.sid);
        confirmDialog({
          title: `Xác nhận hủy phiên #${sid}`,
          messageHtml: `Bạn có chắc muốn hủy phiên <strong>#${sid}</strong>?<br>Mọi khoản tiền cọc đã nộp của phiên sẽ được tự động hoàn lại (mô phỏng) và gửi thông báo tới người đang trực tuyến.`,
          confirmText: "Hủy phiên ngay",
          confirmClass: "btn-danger",
          onConfirm: async () => {
            const r = await App.cmd("CANCEL", [sid]);
            if (!r.ok) {
              toast(`[${r.code}] ${r.message}`, "error");
              return;
            }
            toast(`Đã hủy phiên #${sid} và hoàn cọc cho các người tham gia.`, "success");
            renderLobbyScreen(root, App, false);
          },
        });
      });
    });
  }

  async function openDetailModal(sid, App) {
    const res = await App.cmd("DETAIL", [sid]);
    if (!res.ok) {
      toast(`[${res.code}] ${res.message}`, "error");
      return;
    }
    const d = parseDetail(res.fields);
    const user = App.state.user;
    const isAdmin = user && user.role === 1;
    const isLocked = user && user.lock_until_ms > serverNow();
    const canDeposit = !isAdmin && d.status === 0 && d.deposit_status === 0;
    const lowTier = !isAdmin && user && user.tier < d.min_tier;

    const bodyHtml = `
      <div class="detail-grid">
        <img class="detail-img" src="${escapeHtml(resolveImgUrl(d.image))}" alt="${escapeHtml(d.name)}" onerror="this.onerror=null;this.src='/assets/sample-watch.svg';">
        <div>
          <div class="row-gap" style="margin-bottom:6px;">
            <span class="session-code">Phiên #${d.id} · ${escapeHtml(d.code)}</span>
            ${statusBadge(d.status)}
            ${tierBadge(d.min_tier)}
          </div>
          <h3 style="margin:0 0 8px;font-size:19px;">${escapeHtml(d.name)}</h3>
          <div style="font-size:13.5px;color:var(--text-soft);display:flex;flex-direction:column;gap:4px;">
            <div><strong>Tình trạng:</strong> ${escapeHtml(d.condition || "—")}</div>
            <div><strong>Xuất xứ:</strong> ${escapeHtml(d.origin || "—")}</div>
            <div><strong>Quy định riêng:</strong> ${escapeHtml(d.rules || "Không có")}</div>
          </div>
        </div>
      </div>

      <div class="divider"></div>
      <div class="kv-list">
        <div><span class="kv-k">Giá khởi điểm</span><span class="kv-v num">${fmtVnd(d.start_price)}</span></div>
        <div><span class="kv-k">Bước giá tối thiểu</span><span class="kv-v num">${fmtVnd(d.step)}</span></div>
        <div><span class="kv-k">Giá mua ngay</span><span class="kv-v num">${d.buy_price > 0 ? fmtVnd(d.buy_price) : "Không bật"}</span></div>
        <div><span class="kv-k">Tiền cọc (${d.deposit_rate}%)</span><span class="kv-v num" style="color:var(--cta);">${fmtVnd(d.deposit)}</span></div>
        <div><span class="kv-k">Giờ mở phòng</span><span class="kv-v num">${fmtDateTime(d.start_ms)}</span></div>
        <div><span class="kv-k">Trạng thái cọc của bạn</span><span class="kv-v">${isAdmin ? "Admin không nộp cọc" : depositBadge(d.deposit_status)}</span></div>
      </div>

      ${canDeposit && (isLocked || lowTier) ? `
        <div class="banner banner-warning mt-16">
          <div class="banner-text">
            ${ICONS.alert}
            <span>${isLocked ? "Tài khoản đang bị khóa đấu giá nên chưa thể nộp cọc." : "Phiên yêu cầu hạng VIP (từ 50.000.000 điểm trở lên). Bạn vẫn có thể vào xem ở chế độ Chỉ xem."}</span>
          </div>
        </div>
      ` : ""}
    `;

    const footerHtml = `
      <button class="btn" type="button" id="dtl-close">Đóng</button>
      ${canDeposit ? `<button class="btn btn-cta" type="button" id="dtl-deposit" ${isLocked || lowTier ? "disabled" : ""}>Nộp tiền cọc (Mô phỏng)</button>` : ""}
      ${d.status === 1 ? `<button class="btn btn-primary" type="button" id="dtl-join">${ICONS.gavel} Vào phòng đấu giá</button>` : ""}
    `;

    openModal({
      title: `Chi tiết sản phẩm & phiên #${d.id}`,
      bodyHtml,
      footerHtml,
      large: true,
      onMount: (mroot) => {
        mroot.querySelector("#dtl-close").addEventListener("click", () => closeModal());
        const jBtn = mroot.querySelector("#dtl-join");
        if (jBtn) {
          jBtn.addEventListener("click", () => {
            closeModal();
            App.joinRoom(d.id);
          });
        }
        const depBtn = mroot.querySelector("#dtl-deposit");
        if (depBtn) {
          depBtn.addEventListener("click", () => {
            confirmDialog({
              title: "Xác nhận nộp tiền cọc (Mô phỏng)",
              messageHtml: `Sản phẩm: <strong>${escapeHtml(d.name)}</strong><br>Số tiền cọc cố định (${d.deposit_rate}%): <strong class="num" style="color:var(--cta);">${fmtVnd(d.deposit)}</strong><br><br><span style="color:var(--text-muted);font-size:13px;">Hệ thống chỉ mô phỏng thanh toán. Bấm nút bên dưới để xác nhận đã thanh toán khoản cọc và nhận quyền Bidder.</span>`,
              confirmText: "Xác nhận đã thanh toán",
              confirmClass: "btn-cta",
              onConfirm: async () => {
                const r = await App.cmd("DEPOSIT", [d.id]);
                if (!r.ok) {
                  toast(`[${r.code}] ${r.message}`, "error");
                  return;
                }
                toast(`Đã ghi nhận nộp cọc ${fmtVnd(r.fields[1])} cho phiên #${d.id}!`, "success");
                openDetailModal(d.id, App);
              },
            });
          });
        }
      },
    });
  }

  async function renderHistoryScreen(root, App) {
    root.innerHTML = `<div class="card"><div class="helper">Đang tải lịch sử tham gia...</div></div>`;
    const res = await App.cmd("HISTORY");
    if (!res.ok) {
      root.innerHTML = `<div class="card"><div class="field-error">[${res.code}] ${escapeHtml(res.message)}</div></div>`;
      return;
    }
    // [sid, item_name, status, result, final_price, winner_name, deposit_status]
    const rows = res.items.map((f) => ({
      sid: Number(f[0]),
      name: f[1] || "",
      status: Number(f[2]),
      result: Number(f[3]),
      final_price: Number(f[4]),
      winner: f[5] && f[5] !== "-" ? f[5] : "—",
      dep_status: Number(f[6]),
    }));

    root.innerHTML = `
      <div class="page-header">
        <div>
          <h1 class="page-title">Lịch sử tham gia của tôi</h1>
          <p class="page-subtitle">Mỗi phiên bạn đã nộp cọc hiển thị 1 dòng tổng hợp kết quả và trạng thái tiền cọc (không gồm diễn biến từng lượt giá).</p>
        </div>
        <button class="btn" type="button" id="hist-refresh">${ICONS.refresh} Làm mới</button>
      </div>

      ${rows.length === 0 ? `
        <div class="card empty-state">
          ${ICONS.history}
          <h3>Bạn chưa tham gia phiên nào</h3>
          <p>Hãy nộp cọc ở một phiên Sắp diễn ra tại Sảnh chờ để bắt đầu đấu giá.</p>
          <button class="btn btn-primary" type="button" id="hist-lobby">Về Sảnh chờ</button>
        </div>
      ` : `
        <div class="card" style="padding:0;overflow:hidden;">
          <div class="table-wrap" style="border:none;border-radius:0;">
            <table>
              <thead>
                <tr>
                  <th>Phiên</th>
                  <th>Sản phẩm</th>
                  <th>Trạng thái</th>
                  <th>Kết quả</th>
                  <th>Giá chốt</th>
                  <th>Người thắng</th>
                  <th>Tiền cọc</th>
                </tr>
              </thead>
              <tbody>
                ${rows.map((r) => `
                  <tr>
                    <td class="num"><strong>#${r.sid}</strong></td>
                    <td>${escapeHtml(r.name)}</td>
                    <td>${statusBadge(r.status)}</td>
                    <td>${escapeHtml(RESULT_LABELS[r.result] || "—")}</td>
                    <td class="num">${r.final_price > 0 ? fmtVnd(r.final_price) : "—"}</td>
                    <td>${escapeHtml(r.winner)}</td>
                    <td>${depositBadge(r.dep_status)}</td>
                  </tr>
                `).join("")}
              </tbody>
            </table>
          </div>
        </div>
      `}
    `;

    root.querySelector("#hist-refresh").addEventListener("click", () => renderHistoryScreen(root, App));
    const back = root.querySelector("#hist-lobby");
    if (back) back.addEventListener("click", () => App.navigate("lobby"));
  }

  window.ViewsLobby = { renderLobbyScreen, openDetailModal, renderHistoryScreen, loadSessions };
})();
