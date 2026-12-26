/* Real-time Auction Room (JOIN, LEAVE, BID, BUYNOW) & Win Confirmation Modal (CONFIRM, REJECT) */
(function () {
  const {
    ICONS, RESULT_LABELS, escapeHtml, fmtVnd, fmtCountdown, fmtDateTime,
    resolveImgUrl, tierBadge, toast, openModal, closeModal, confirmDialog, serverNow,
  } = window.API;

  function renderRoomScreen(root, App) {
    const room = App.state.room;
    if (!room) {
      root.innerHTML = `
        <div class="card empty-state">
          ${ICONS.gavel}
          <h3>Bạn chưa vào phòng đấu giá nào</h3>
          <p>Hãy chọn một phiên đang ở trạng thái <strong>Đang đấu giá</strong> từ Sảnh chờ.</p>
          <button class="btn btn-primary" type="button" id="room-to-lobby">Về Sảnh chờ</button>
        </div>
      `;
      root.querySelector("#room-to-lobby").addEventListener("click", () => App.navigate("lobby"));
      return;
    }

    const user = App.state.user;
    const isAdmin = user && user.role === 1;
    const isBidder = room.role_str === "BIDDER";
    const hasBid = room.leader && room.leader !== "-" && room.price > 0;
    const isLeading = hasBid && user && room.leader === user.username;
    const minBid = hasBid ? room.price + room.step : room.start_price;
    const maxBid = hasBid ? room.price + 5 * room.step : room.start_price + 5 * room.step;
    const buyNowEnabled = room.buy_price > 0 && (!hasBid || room.price < room.buy_price) && !room.ended;
    const timeLeft = room.end_ms - serverNow();
    const isWarn = !room.ended && (room.warned || (room.end_ms > 0 && timeLeft <= 15000));

    let spectatorReason = "";
    if (!isBidder && !room.ended) {
      if (isAdmin) spectatorReason = "Admin chỉ theo dõi trực tiếp, không được đặt giá hay Mua ngay.";
      else if (user && user.lock_until_ms > serverNow()) spectatorReason = "Tài khoản đang bị khóa đấu giá nên chỉ được xem.";
      else if (App.state.pendingWin) spectatorReason = "Bạn đang có phiên Chờ xác nhận nhận giải nên chưa thể đấu giá phiên khác.";
      else spectatorReason = "Bạn chưa nộp cọc (hoặc chưa đạt hạng VIP) cho phiên này nên đang ở chế độ Chỉ xem.";
    }

    const quickOptions = [
      { label: "Tối thiểu", val: minBid },
      { label: "+1 bước", val: minBid + room.step },
      { label: "+2 bước", val: minBid + 2 * room.step },
      { label: "+3 bước", val: minBid + 3 * room.step },
      { label: "Trần (5 bước)", val: maxBid },
    ].filter((opt, idx, arr) => opt.val <= maxBid && arr.findIndex((x) => x.val === opt.val) === idx);

    root.innerHTML = `
      <div class="page-header" style="margin-bottom:14px;">
        <div>
          <div class="row-gap">
            <button class="btn btn-sm" type="button" id="btn-leave" ${isLeading && !room.ended ? 'disabled title="Đang giữ giá cao nhất, không thể rời phòng"' : ""}>${ICONS.arrowLeft} Rời phòng</button>
            <span class="session-code">Phiên #${room.sid}${room.code ? " · " + escapeHtml(room.code) : ""}</span>
            ${room.min_tier != null ? tierBadge(room.min_tier) : ""}
            <span class="badge ${isBidder ? "badge-success" : "badge-neutral"}">${isBidder ? "BIDDER" : "SPECTATOR (Chỉ xem)"}</span>
            ${room.ended ? `<span class="badge badge-danger">Đã kết thúc</span>` : `<span class="badge badge-primary">Đang diễn ra</span>`}
          </div>
          <h1 class="page-title" style="margin-top:8px;">${escapeHtml(room.name || "Phòng đấu giá #" + room.sid)}</h1>
        </div>
        <button class="btn btn-sm" type="button" id="room-detail">${ICONS.info} Chi tiết SP</button>
      </div>

      ${isWarn ? `
        <div class="banner banner-danger" style="margin-bottom:14px;">
          <div class="banner-text">
            ${ICONS.alert}
            <span><strong>Cảnh báo sắp hết giờ!</strong> Còn ≤ 15 giây cuối. Lượt đặt giá hợp lệ sẽ gia hạn thêm 15 giây (đã dùng <strong>${room.extensions}/5</strong> lần).</span>
          </div>
        </div>
      ` : ""}

      <div class="room-layout">
        <div style="display:flex;flex-direction:column;gap:16px;">
          <section class="card">
            ${room.image ? `<img class="room-product-img" src="${escapeHtml(resolveImgUrl(room.image))}" alt="${escapeHtml(room.name || "")}" onerror="this.onerror=null;this.src='/assets/sample-watch.svg';">` : ""}

            <div class="room-telemetry">
              <div class="telemetry-box highlight">
                <span class="metric-label">Giá hiện tại</span>
                <div class="telemetry-value num" id="room-cur-price">${hasBid ? fmtVnd(room.price) : "Chưa có lượt giá"}</div>
                <div class="helper" style="margin-top:4px;">
                  ${hasBid ? `Dẫn đầu: <strong>${escapeHtml(room.leader)}</strong>${isLeading ? ' <span class="badge badge-success" style="padding:1px 6px;font-size:11px;">Bạn</span>' : ""}` : "Lượt đầu từ giá khởi điểm"}
                </div>
              </div>

              <div class="telemetry-box ${isWarn ? "warn-pulse" : ""}" id="room-timer-box">
                <span class="metric-label">Thời gian còn lại</span>
                <div class="telemetry-value timer" data-countdown-ms="${room.end_ms}" data-room-timer="1">${room.ended ? "00:00" : fmtCountdown(room.end_ms)}</div>
                <div class="helper" style="margin-top:4px;">Gia hạn: <strong class="num">${room.extensions} / 5</strong> lần</div>
              </div>

              <div class="telemetry-box">
                <span class="metric-label">Thông số giá</span>
                <div style="font-size:13px;margin-top:5px;display:flex;flex-direction:column;gap:3px;">
                  <span>Khởi điểm: <strong class="num">${fmtVnd(room.start_price)}</strong></span>
                  <span>Bước giá: <strong class="num">${fmtVnd(room.step)}</strong></span>
                  <span>Mua ngay: <strong class="num">${room.buy_price > 0 ? fmtVnd(room.buy_price) : "Không bật"}</strong></span>
                </div>
              </div>
            </div>

            ${room.ended ? `
              <div class="banner banner-info">
                <div class="banner-text">
                  ${ICONS.trophy}
                  <span>Phiên đã kết thúc: <strong>${escapeHtml(RESULT_LABELS[room.result] || "—")}</strong>${room.winner && room.winner !== "-" ? ` · Người thắng: <strong>${escapeHtml(room.winner)}</strong> · Giá chốt: <strong class="num">${fmtVnd(room.final_price)}</strong>` : ""}.</span>
                </div>
              </div>
            ` : isBidder ? `
              <div class="divider"></div>
              <div class="row-between" style="font-size:13.5px;margin-bottom:6px;">
                <span>Đặt giá hợp lệ từ <strong class="num" style="color:var(--success);">${fmtVnd(minBid)}</strong> đến <strong class="num">${fmtVnd(maxBid)}</strong></span>
                <span class="helper">Bội số bước giá · Nhảy giá ≥ +3 bước sẽ hỏi xác nhận</span>
              </div>

              <div class="quick-bids">
                ${quickOptions.map((o) => `
                  <button class="btn btn-sm" type="button" data-quick-bid="${o.val}" ${isLeading ? "disabled" : ""}>
                    ${escapeHtml(o.label)}: <span class="num">${fmtVnd(o.val)}</span>
                  </button>
                `).join("")}
              </div>

              <form id="bid-form" style="display:flex;gap:10px;align-items:end;flex-wrap:wrap;">
                <div class="field" style="flex:1;min-width:200px;">
                  <label for="bid-amount">Số tiền đặt giá (VNĐ)</label>
                  <input class="input num" id="bid-amount" type="number" min="${minBid}" max="${maxBid}" step="${room.step}" value="${minBid}" ${isLeading ? "disabled" : ""} required>
                </div>
                <button class="btn btn-primary btn-lg" id="btn-bid-submit" type="submit" ${isLeading ? "disabled" : ""}>
                  ${ICONS.gavel} Đặt giá
                </button>
              </form>
              ${isLeading ? `<div class="helper mt-12" style="color:var(--success);">Bạn đang dẫn đầu — không được tự tố giá và không thể rời phòng cho đến khi có người vượt giá hoặc phiên kết thúc (vẫn có thể bấm Mua ngay nếu khả dụng).</div>` : ""}
              <div class="field-error" id="bid-err" style="margin-top:6px;"></div>

              ${room.buy_price > 0 ? `
                <div class="divider"></div>
                <div class="row-between">
                  <div>
                    <strong style="font-size:14px;">Mua ngay (Buy Now)</strong>
                    <div class="helper">${buyNowEnabled ? `Chốt ngay với giá <strong class="num">${fmtVnd(room.buy_price)}</strong> (không gia hạn chống bắn tỉa).` : "Đã bị vô hiệu hóa vì giá hiện tại đã đạt hoặc vượt giá mua ngay."}</div>
                  </div>
                  <button class="btn btn-cta btn-lg" type="button" id="btn-buynow" ${buyNowEnabled ? "" : "disabled"}>
                    ${ICONS.bolt} Mua ngay ${fmtVnd(room.buy_price)}
                  </button>
                </div>
              ` : ""}
            ` : `
              <div class="banner banner-info">
                <div class="banner-text">
                  ${ICONS.eye}
                  <span>${escapeHtml(spectatorReason)}</span>
                </div>
              </div>
            `}
          </section>
        </div>

        <aside class="card">
          <div class="row-between" style="margin-bottom:12px;">
            <h2 style="margin:0;font-size:16px;">Diễn biến trực tiếp</h2>
            <span class="helper num">${room.feed.length} sự kiện</span>
          </div>
          ${room.feed.length === 0 ? `
            <div class="helper">Chưa có sự kiện nào trong phiên này.</div>
          ` : `
            <ul class="feed-list" id="room-feed">
              ${room.feed.slice().reverse().map((it) => `
                <li class="feed-item ${escapeHtml(it.kind || "")}">
                  <span class="feed-time num">${escapeHtml(it.time)}</span>
                  <span>${escapeHtml(it.text)}</span>
                </li>
              `).join("")}
            </ul>
          `}
        </aside>
      </div>
    `;

    root.querySelector("#btn-leave").addEventListener("click", () => App.leaveRoom());
    root.querySelector("#room-detail").addEventListener("click", () => window.ViewsLobby.openDetailModal(room.sid, App));

    root.querySelectorAll("[data-quick-bid]").forEach((b) => {
      b.addEventListener("click", () => {
        const inp = root.querySelector("#bid-amount");
        if (inp) {
          inp.value = b.dataset.quickBid;
          inp.focus();
        }
      });
    });

    const bidForm = root.querySelector("#bid-form");
    if (bidForm) {
      bidForm.addEventListener("submit", async (e) => {
        e.preventDefault();
        const errEl = root.querySelector("#bid-err");
        errEl.textContent = "";
        const val = Number(root.querySelector("#bid-amount").value);
        if (!Number.isInteger(val) || val <= 0) {
          errEl.textContent = "Số tiền phải là số nguyên dương.";
          return;
        }
        const sendBid = async () => {
          const btn = root.querySelector("#btn-bid-submit");
          if (btn) btn.disabled = true;
          const r = await App.cmd("BID", [room.sid, val]);
          if (btn && App.state.room && !App.state.room.ended) btn.disabled = false;
          if (!r.ok) {
            errEl.textContent = `[${r.code}] ${r.message}`;
            toast(`[${r.code}] ${r.message}`, "error");
            if (r.code === 403 && App.state.room) {
              App.state.room.role_str = "SPECTATOR";
              App.renderCurrentView();
            }
            return;
          }
          toast(`Đặt giá thành công: ${fmtVnd(val)}!`, "success");
        };

        // Spec §5.1: require confirmation if jump >= minBid + 3 * step
        if (val >= minBid + 3 * room.step) {
          confirmDialog({
            title: "Xác nhận nhảy giá lớn",
            messageHtml: `Bạn đang đặt <strong class="num" style="color:var(--cta);">${fmtVnd(val)}</strong>, cao hơn mức tối thiểu (<span class="num">${fmtVnd(minBid)}</span>) từ 3 lần bước giá trở lên.<br><br>Mọi lượt đặt giá hợp lệ là cam kết vô điều kiện và <strong>không thể hoàn tác</strong>.`,
            confirmText: `Xác nhận đặt ${fmtVnd(val)}`,
            confirmClass: "btn-cta",
            onConfirm: sendBid,
          });
        } else {
          await sendBid();
        }
      });
    }

    const bnBtn = root.querySelector("#btn-buynow");
    if (bnBtn) {
      bnBtn.addEventListener("click", () => {
        confirmDialog({
          title: "Xác nhận Mua ngay (Buy Now)",
          messageHtml: `Bạn sắp chốt phiên <strong>#${room.sid}</strong> với giá mua ngay <strong class="num" style="color:var(--cta);">${fmtVnd(room.buy_price)}</strong>.<br>Phiên sẽ kết thúc ngay lập tức và chuyển sang bước <strong>Chờ xác nhận nhận giải</strong>.`,
          confirmText: "Xác nhận Mua ngay",
          confirmClass: "btn-cta",
          onConfirm: async () => {
            const r = await App.cmd("BUYNOW", [room.sid]);
            if (!r.ok) {
              toast(`[${r.code}] ${r.message}`, "error");
              return;
            }
            toast(`Mua ngay thành công ở mức ${fmtVnd(r.fields[1])}!`, "success");
          },
        });
      });
    }
  }

  function openWinModal(win, App) {
    if (!win) return;
    const bodyHtml = `
      <div class="banner banner-warning" style="margin-bottom:14px;">
        <div class="banner-text">
          ${ICONS.trophy}
          <span>Chúc mừng bạn đã thắng phiên <strong>#${win.sid}</strong>! Hãy xác nhận nhận giải trước khi hết hạn.</span>
        </div>
      </div>

      <div class="kv-list">
        <div><span class="kv-k">Giá chốt</span><span class="kv-v num">${fmtVnd(win.final_price)}</span></div>
        <div><span class="kv-k">Tiền cọc đã giữ (được trừ)</span><span class="kv-v num" style="color:var(--success);">- ${fmtVnd(win.deposit)}</span></div>
        <div style="grid-column:1 / -1;padding:12px;border-radius:10px;background:var(--cta-soft);border:1px solid rgba(245,158,11,0.4);">
          <span class="kv-k">Số tiền còn phải thanh toán</span>
          <span class="kv-v num" style="font-size:22px;color:var(--cta);">${fmtVnd(win.pay_remain)}</span>
        </div>
        <div><span class="kv-k">Hạn chót xác nhận</span><span class="kv-v num">${fmtDateTime(win.deadline_ms)}</span></div>
        <div><span class="kv-k">Thời gian còn lại</span><span class="kv-v timer" style="color:var(--danger);" data-countdown-ms="${win.deadline_ms}">${fmtCountdown(win.deadline_ms)}</span></div>
      </div>

      <div class="helper mt-12">
        • <strong>Xác nhận:</strong> cộng đủ <span class="num">${fmtVnd(win.final_price)}</span> vào điểm tích lũy (1 VNĐ = 1 điểm) và tự nâng lên VIP nếu đủ 50 triệu.<br>
        • <strong>Từ chối / Quá hạn:</strong> mất toàn bộ tiền cọc (<span class="num">${fmtVnd(win.deposit)}</span>) và +1 điểm vi phạm. Đủ 2 điểm sẽ bị khóa quyền đấu giá 24 giờ (60s ở DEMO_MODE), không trừ điểm tích lũy.
      </div>
    `;

    openModal({
      title: `Xác nhận nhận giải — Phiên #${win.sid}`,
      bodyHtml,
      footerHtml: `
        <button class="btn" type="button" id="win-later">Để sau</button>
        <button class="btn btn-danger" type="button" id="win-reject">Từ chối nhận giải</button>
        <button class="btn btn-success" type="button" id="win-confirm">${ICONS.check} Xác nhận nhận giải</button>
      `,
      onMount: (mroot) => {
        mroot.querySelector("#win-later").addEventListener("click", () => closeModal());
        mroot.querySelector("#win-confirm").addEventListener("click", async () => {
          const btn = mroot.querySelector("#win-confirm");
          btn.disabled = true;
          const r = await App.cmd("CONFIRM", [win.sid]);
          if (!r.ok) {
            toast(`[${r.code}] ${r.message}`, "error");
            btn.disabled = false;
            return;
          }
          // OK CONFIRM <sid> <pay_remain> <new_points> <new_tier>
          const newPts = Number(r.fields[2]);
          const newTier = Number(r.fields[3]);
          if (App.state.user) {
            App.state.user.points = newPts;
            App.state.user.tier = newTier;
          }
          App.state.pendingWin = null;
          closeModal();
          App.renderBanners();
          App.renderHeader();
          toast(`Đã xác nhận nhận giải phiên #${win.sid}! Điểm mới: ${newPts.toLocaleString("vi-VN")}.`, "success", 5500);
          App.renderCurrentView();
        });
        mroot.querySelector("#win-reject").addEventListener("click", () => {
          confirmDialog({
            title: `Cảnh báo từ chối nhận giải #${win.sid}`,
            messageHtml: `Bạn sẽ <strong>mất toàn bộ tiền cọc</strong> (<span class="num">${fmtVnd(win.deposit)}</span>) và bị <strong>+1 điểm vi phạm</strong>.<br>Nếu đủ 2 điểm vi phạm, tài khoản sẽ bị khóa quyền đấu giá.`,
            confirmText: "Vẫn từ chối",
            confirmClass: "btn-danger",
            onConfirm: async () => {
              const r = await App.cmd("REJECT", [win.sid]);
              if (!r.ok) {
                toast(`[${r.code}] ${r.message}`, "error");
                return;
              }
              // OK REJECT <sid> <violations> <lock_until_ms>
              if (App.state.user) {
                App.state.user.violations = Number(r.fields[1]);
                App.state.user.lock_until_ms = Number(r.fields[2]);
              }
              App.state.pendingWin = null;
              App.renderBanners();
              App.renderHeader();
              toast(`Đã từ chối nhận giải phiên #${win.sid}. Vi phạm hiện tại: ${r.fields[1]}/2.`, "warning", 5500);
              App.renderCurrentView();
            },
          });
        });
      },
    });
  }

  window.ViewsRoom = { renderRoomScreen, openWinModal };
})();
