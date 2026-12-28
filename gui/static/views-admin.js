/**
 * @file views-admin.js
 * @author Trịnh Đức Trung (20235854)
 * @brief Giao diện dành cho Admin: tạo phiên (`CREATE`), quản lý tài khoản (`USERS`) và xem nhật ký kiểm toán (`LOG`).
 * @details
 * Đóng gói các màn hình quản trị phía client, hỗ trợ kiểm tra sớm ràng buộc giá/bước giá/mua ngay
 * trước khi gửi lệnh lên server, chọn ảnh mẫu, chọn nhanh thời gian mở phòng và tra cứu log phiên.
 * Xuất API thông qua `window.ViewsAdmin`.
 */
(function () {
  const {
    ICONS, escapeHtml, fmtVnd, fmtPoints, fmtCountdown, fmtDateTime,
    resolveImgUrl, tierBadge, toast, openModal, closeModal, serverNow,
  } = window.API;

  /**
   * @brief Chuyển mốc epoch ms sang định dạng chuỗi của `<input type="datetime-local" step="1">`.
   * @details Dùng giờ địa phương của trình duyệt theo dạng `YYYY-MM-DDTHH:MM:SS`.
   * @param {number} ms Mốc thời gian epoch ms.
   * @return {string} Chuỗi ngày giờ phù hợp gán vào thuộc tính `value` của ô nhập.
   */
  function toLocalDatetimeInput(ms) {
    const d = new Date(ms);
    const pad = (x) => String(x).padStart(2, "0");
    return `${d.getFullYear()}-${pad(d.getMonth() + 1)}-${pad(d.getDate())}T${pad(d.getHours())}:${pad(d.getMinutes())}:${pad(d.getSeconds())}`;
  }

  /**
   * @brief Render biểu mẫu tạo phiên đấu giá mới cho Admin và gửi lệnh `CREATE`.
   * @details
   * Khởi tạo giá trị mặc định (giờ mở = `serverNow() + 60s`, ảnh mẫu SVG đầu tiên, tỷ lệ cọc 25%),
   * gắn helper tính động bước giá tối thiểu, khoảng giá mua ngay `[5x, 10x]`, số tiền cọc làm tròn
   * và các nút chọn nhanh mốc giờ mở demo/chuẩn. Khi submit sẽ xác thực đầu vào ở phía client rồi
   * gửi đúng 12 tham số qua `App.cmd("CREATE", [...])`.
   * @param {HTMLElement} root Phần tử container chính của màn hình.
   * @param {Object} App Đối tượng ứng dụng chính.
   */
  function renderAdminCreateScreen(root, App) {
    const assets = App.state.assets && App.state.assets.length > 0
      ? App.state.assets
      : ["assets/sample-watch.svg", "assets/sample-vase.svg", "assets/sample-camera.svg"];
    const defaultStartMs = serverNow() + 60000;

    root.innerHTML = `
      <div class="page-header">
        <div>
          <h1 class="page-title">Tạo phiên đấu giá mới</h1>
          <p class="page-subtitle">Thiết lập thông tin sản phẩm, giá, tiền cọc (20–30%) và lịch mở phòng.</p>
        </div>
        <button class="btn" type="button" id="adm-back-lobby">${ICONS.arrowLeft} Về Sảnh chờ</button>
      </div>

      <form id="create-form" class="card">
        <div class="form-grid">
          <div class="field">
            <label for="c-code">Mã sản phẩm <span class="req">*</span></label>
            <input class="input" id="c-code" placeholder="vd: DH01" maxlength="31" required>
            <span class="helper">Được tái sử dụng nếu phiên cũ đã hủy / không có người thắng.</span>
          </div>
          <div class="field">
            <label for="c-name">Tên sản phẩm <span class="req">*</span></label>
            <input class="input" id="c-name" placeholder="vd: Đồng hồ cơ Chronograph 1978" maxlength="127" required>
          </div>

          <div class="field">
            <label for="c-tier">Hạng phòng yêu cầu <span class="req">*</span></label>
            <select class="select" id="c-tier">
              <option value="0">Thường (mọi User)</option>
              <option value="1">VIP (từ 50.000.000 điểm)</option>
            </select>
          </div>
          <div class="field">
            <label for="c-origin">Xuất xứ <span class="req">*</span></label>
            <input class="input" id="c-origin" value="Việt Nam" maxlength="127" required>
          </div>

          <div class="field form-full">
            <label for="c-image">Hình ảnh (chọn mẫu hoặc dán URL)</label>
            <div style="display:grid;grid-template-columns:180px 1fr 120px;gap:10px;align-items:center;">
              <select class="select" id="c-img-preset" aria-label="Chọn ảnh mẫu">
                <option value="">-- Ảnh mẫu có sẵn --</option>
                ${assets.map((a) => `<option value="${escapeHtml(a)}">${escapeHtml(a)}</option>`).join("")}
              </select>
              <input class="input" id="c-image" value="${escapeHtml(assets[0])}" placeholder="assets/sample-watch.svg hoặc https://...">
              <img id="c-img-preview" src="${escapeHtml(resolveImgUrl(assets[0]))}" alt="Xem trước sản phẩm" style="width:120px;height:66px;object-fit:cover;border-radius:8px;border:1px solid var(--border);background:var(--surface-2);" onerror="this.onerror=null;this.src='/assets/sample-watch.svg';">
            </div>
          </div>

          <div class="field">
            <label for="c-cond">Mô tả tình trạng <span class="req">*</span></label>
            <input class="input" id="c-cond" value="Mới 98%, đầy đủ hộp" maxlength="255" required>
          </div>
          <div class="field">
            <label for="c-rules">Quy định riêng (tùy chọn)</label>
            <input class="input" id="c-rules" placeholder="Không hoàn trả sau khi xác nhận" maxlength="255">
          </div>

          <div class="field">
            <label for="c-start-price">Giá khởi điểm (VNĐ) <span class="req">*</span></label>
            <input class="input num" id="c-start-price" type="number" min="1" max="1000000000000" value="1000000" required>
            <span class="helper">Lớn hơn 0, tối đa 1.000 tỷ VNĐ.</span>
          </div>
          <div class="field">
            <label for="c-step">Bước giá tối thiểu (VNĐ) <span class="req">*</span></label>
            <input class="input num" id="c-step" type="number" min="1" value="100000" required>
            <span class="helper" id="step-helper">Bắt buộc ≥ 100.000 đ (1/10 giá khởi điểm).</span>
          </div>

          <div class="field">
            <label for="c-buy-price">Giá mua ngay (VNĐ, 0 = tắt)</label>
            <input class="input num" id="c-buy-price" type="number" min="0" value="5000000" required>
            <span class="helper" id="buy-helper">Nếu bật: từ 5.000.000 đ đến 10.000.000 đ (5x–10x).</span>
          </div>
          <div class="field">
            <label for="c-dep-rate">Tỷ lệ tiền cọc: <strong class="num" id="dep-rate-lbl">25%</strong></label>
            <input id="c-dep-rate" type="range" min="20" max="30" step="1" value="25" style="accent-color:var(--cta);min-height:42px;">
            <span class="helper" id="dep-helper">Số tiền cọc làm tròn: <strong class="num" style="color:var(--cta);">250.000 đ</strong></span>
          </div>

          <div class="field form-full">
            <label for="c-start-dt">Thời gian mở phòng <span class="req">*</span></label>
            <input class="input num" id="c-start-dt" type="datetime-local" step="1" value="${toLocalDatetimeInput(defaultStartMs)}" required>
            <div class="preset-row">
              <button class="btn btn-sm" type="button" data-offset-sec="45">+45 giây (demo)</button>
              <button class="btn btn-sm" type="button" data-offset-sec="60">+60 giây (nhắc 30s demo)</button>
              <button class="btn btn-sm" type="button" data-offset-sec="120">+2 phút</button>
              <button class="btn btn-sm" type="button" data-offset-sec="360">+6 phút (nhắc 5p chuẩn)</button>
            </div>
          </div>
        </div>

        <div class="field-error mt-12" id="create-err"></div>
        <div class="row-between mt-16">
          <span class="helper">Không có chức năng chỉnh sửa phiên; nếu sai chỉ cần Hủy phiên ở Sảnh chờ và tạo lại.</span>
          <button class="btn btn-cta btn-lg" type="submit" id="btn-create-submit">${ICONS.plus} Tạo phiên đấu giá</button>
        </div>
      </form>
    `;

    const imgInp = root.querySelector("#c-image");
    const imgPrev = root.querySelector("#c-img-preview");
    const spInp = root.querySelector("#c-start-price");
    const stepInp = root.querySelector("#c-step");
    const buyInp = root.querySelector("#c-buy-price");
    const rateInp = root.querySelector("#c-dep-rate");

    /**
     * @brief Cập nhật động các dòng gợi ý bước giá tối thiểu, khoảng mua ngay và tiền cọc làm tròn.
     * @details Áp dụng cùng công thức làm tròn như server: `Math.floor((startPrice * rate + 50) / 100)`.
     */
    function updateHelpers() {
      const sp = Number(spInp.value || 0);
      const rate = Number(rateInp.value || 25);
      const minStep = sp > 0 ? Math.ceil(sp / 10) : 1;
      const depAmt = sp > 0 ? Math.floor((sp * rate + 50) / 100) : 0;
      root.querySelector("#step-helper").textContent = `Bắt buộc ≥ ${fmtVnd(minStep)} (1/10 giá khởi điểm).`;
      root.querySelector("#buy-helper").textContent = `Nếu bật: từ ${fmtVnd(sp * 5)} đến ${fmtVnd(sp * 10)} (5x–10x).`;
      root.querySelector("#dep-rate-lbl").textContent = `${rate}%`;
      root.querySelector("#dep-helper").innerHTML = `Số tiền cọc làm tròn: <strong class="num" style="color:var(--cta);">${fmtVnd(depAmt)}</strong>`;
    }

    spInp.addEventListener("input", updateHelpers);
    rateInp.addEventListener("input", updateHelpers);
    updateHelpers();

    root.querySelector("#c-img-preset").addEventListener("change", (e) => {
      if (e.target.value) {
        imgInp.value = e.target.value;
        imgPrev.src = resolveImgUrl(e.target.value);
      }
    });
    imgInp.addEventListener("input", () => {
      imgPrev.src = resolveImgUrl(imgInp.value);
    });

    root.querySelectorAll("[data-offset-sec]").forEach((b) => {
      b.addEventListener("click", () => {
        const sec = Number(b.dataset.offsetSec);
        root.querySelector("#c-start-dt").value = toLocalDatetimeInput(serverNow() + sec * 1000);
      });
    });

    root.querySelector("#adm-back-lobby").addEventListener("click", () => App.navigate("lobby"));

    root.querySelector("#create-form").addEventListener("submit", async (e) => {
      e.preventDefault();
      const errEl = root.querySelector("#create-err");
      errEl.textContent = "";

      const code = root.querySelector("#c-code").value.trim();
      const name = root.querySelector("#c-name").value.trim();
      const image = imgInp.value.trim();
      const cond = root.querySelector("#c-cond").value.trim();
      const origin = root.querySelector("#c-origin").value.trim();
      const rules = root.querySelector("#c-rules").value.trim();
      const minTier = Number(root.querySelector("#c-tier").value);
      const startDtVal = root.querySelector("#c-start-dt").value;
      const startMs = new Date(startDtVal).getTime();
      const startPrice = Number(spInp.value);
      const step = Number(stepInp.value);
      const buyPrice = Number(buyInp.value);
      const depRate = Number(rateInp.value);

      if (!Number.isFinite(startMs) || startMs <= serverNow()) {
        errEl.textContent = "Thời gian mở phòng phải ở tương lai.";
        return;
      }
      if (!Number.isInteger(startPrice) || startPrice <= 0) {
        errEl.textContent = "Giá khởi điểm phải là số nguyên dương.";
        return;
      }
      if (step * 10 < startPrice) {
        errEl.textContent = `Bước giá tối thiểu phải ≥ ${fmtVnd(Math.ceil(startPrice / 10))}.`;
        return;
      }
      if (buyPrice !== 0 && (buyPrice < startPrice * 5 || buyPrice > startPrice * 10)) {
        errEl.textContent = `Giá mua ngay phải bằng 0 (tắt) hoặc trong [${fmtVnd(startPrice * 5)} .. ${fmtVnd(startPrice * 10)}].`;
        return;
      }

      const btn = root.querySelector("#btn-create-submit");
      btn.disabled = true;
      btn.textContent = "Đang tạo phiên...";
      // CREATE <code> <name> <image> <cond> <origin> <rules> <min_tier> <start_ms> <start_price> <step> <buy_price> <deposit_rate>
      const r = await App.cmd("CREATE", [
        code, name, image, cond, origin, rules,
        minTier, Math.floor(startMs), startPrice, step, buyPrice, depRate,
      ]);
      if (!r.ok) {
        errEl.textContent = `[${r.code}] ${r.message}`;
        btn.disabled = false;
        btn.innerHTML = `${ICONS.plus} Tạo phiên đấu giá`;
        return;
      }
      toast(`Đã tạo phiên #${r.fields[0]} (${code} — ${name}).`, "success");
      App.navigate("lobby");
    });
  }

  /**
   * @brief Render bảng quản lý tài khoản người dùng dành cho Admin (`USERS`).
   * @details Gọi `App.cmd("USERS")`, giải mã các dòng `[uid, username, role, tier, points, violations, lock_until_ms, online]`.
   * Với tài khoản Admin sẽ ẩn hạng, điểm tích lũy, vi phạm và khóa đấu giá (hiển thị `"—"`).
   * @param {HTMLElement} root Phần tử container chính của màn hình.
   * @param {Object} App Đối tượng ứng dụng chính.
   */
  async function renderAdminUsersScreen(root, App) {
    root.innerHTML = `<div class="card"><div class="helper">Đang tải danh sách tài khoản...</div></div>`;
    const res = await App.cmd("USERS");
    if (!res.ok) {
      root.innerHTML = `<div class="card"><div class="field-error">[${res.code}] ${escapeHtml(res.message)}</div></div>`;
      return;
    }
    // [uid, username, role, tier, points, violations, lock_until_ms, online]
    const users = res.items.map((f) => ({
      id: Number(f[0]),
      username: f[1] || "",
      role: Number(f[2]),
      tier: Number(f[3]),
      points: Number(f[4]),
      violations: Number(f[5]),
      lock_until_ms: Number(f[6]),
      online: Number(f[7]) === 1,
    }));

    root.innerHTML = `
      <div class="page-header">
        <div>
          <h1 class="page-title">Quản lý tài khoản</h1>
          <p class="page-subtitle">Theo dõi hạng thành viên, điểm tích lũy, vi phạm, trạng thái khóa 24h và kết nối trực tuyến.</p>
        </div>
        <button class="btn" type="button" id="users-refresh">${ICONS.refresh} Làm mới</button>
      </div>

      <div class="card" style="padding:0;overflow:hidden;">
        <div class="table-wrap" style="border:none;border-radius:0;">
          <table>
            <thead>
              <tr>
                <th>ID</th>
                <th>Tài khoản</th>
                <th>Vai trò</th>
                <th>Hạng</th>
                <th>Điểm tích lũy</th>
                <th>Vi phạm</th>
                <th>Khóa đấu giá</th>
                <th>Kết nối</th>
              </tr>
            </thead>
            <tbody>
              ${users.map((u) => {
      const locked = u.lock_until_ms > serverNow();
      return `
                  <tr>
                    <td class="num">#${u.id}</td>
                    <td><strong>${escapeHtml(u.username)}</strong></td>
                    <td>${u.role === 1 ? '<span class="badge badge-primary">ADMIN</span>' : '<span class="badge badge-neutral">USER</span>'}</td>
                    <td>${u.role === 1 ? "—" : tierBadge(u.tier)}</td>
                    <td class="num">${u.role === 1 ? "—" : fmtPoints(u.points)}</td>
                    <td class="num">${u.role === 1 ? "—" : `${u.violations} / 2`}</td>
                    <td>${u.role === 1 ? "—" : (locked ? `<span class="badge badge-danger">Còn <span class="timer" data-countdown-ms="${u.lock_until_ms}">${fmtCountdown(u.lock_until_ms)}</span></span>` : '<span class="helper">Không khóa</span>')}</td>
                    <td><span class="status-chip"><span class="dot ${u.online ? "online" : "offline"}"></span>${u.online ? "Online" : "Offline"}</span></td>
                  </tr>
                `;
    }).join("")}
            </tbody>
          </table>
        </div>
      </div>
    `;

    root.querySelector("#users-refresh").addEventListener("click", () => renderAdminUsersScreen(root, App));
  }

  /**
   * @brief Mở modal xem nhật ký kiểm toán (`LOG`) của một phiên đấu giá dành cho Admin.
   * @details Gọi `App.cmd("LOG", [sid])`, hiển thị bảng thời gian, loại sự kiện, người thực hiện
   * và chi tiết theo đúng thứ tự từ server kèm nút làm mới để tải lại bản ghi mới nhất.
   * @param {number} sid Mã phiên cần kiểm toán.
   * @param {Object} App Đối tượng ứng dụng chính.
   */
  async function openLogsModal(sid, App) {
    const res = await App.cmd("LOG", [sid]);
    if (!res.ok) {
      toast(`[${res.code}] ${res.message}`, "error");
      return;
    }
    // [ts_ms, event_type, username, detail]
    const logs = res.items.map((f) => ({
      ts_ms: Number(f[0]),
      event: f[1] || "",
      username: f[2] || "-",
      detail: f[3] || "",
    }));

    const bodyHtml = logs.length === 0
      ? `<div class="helper">Chưa có bản ghi nhật ký nào cho phiên #${sid}.</div>`
      : `
        <div class="table-wrap" style="max-height:58vh;overflow-y:auto;">
          <table>
            <thead>
              <tr>
                <th>Thời gian</th>
                <th>Sự kiện</th>
                <th>Người dùng</th>
                <th>Chi tiết</th>
              </tr>
            </thead>
            <tbody>
              ${logs.map((l) => `
                <tr>
                  <td class="num" style="white-space:nowrap;">${fmtDateTime(l.ts_ms)}</td>
                  <td><span class="badge badge-neutral">${escapeHtml(l.event)}</span></td>
                  <td>${escapeHtml(l.username)}</td>
                  <td style="font-size:12.5px;word-break:break-word;">${escapeHtml(l.detail)}</td>
                </tr>
              `).join("")}
            </tbody>
          </table>
        </div>
      `;

    openModal({
      title: `Nhật ký kiểm toán — Phiên #${sid} (${logs.length} dòng)`,
      bodyHtml,
      footerHtml: `
        <button class="btn" type="button" id="log-refresh">${ICONS.refresh} Làm mới</button>
        <button class="btn btn-primary" type="button" id="log-close">Đóng</button>
      `,
      large: true,
      onMount: (mroot) => {
        mroot.querySelector("#log-close").addEventListener("click", () => closeModal());
        mroot.querySelector("#log-refresh").addEventListener("click", () => openLogsModal(sid, App));
      },
    });
  }

  window.ViewsAdmin = { renderAdminCreateScreen, renderAdminUsersScreen, openLogsModal };
})();
