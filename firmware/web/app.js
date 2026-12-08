'use strict';
// COREWind DAQ web GUI (served by the ESP32, works offline, no external assets).
(() => {
  const LIVE_PERIOD_MS = 1000;
  const LINK_STALE_MS = 3500;
  const DATA_STALE_MS = 3000;
  const MAX_POINTS = 600;
  const PW_KEY = 'cw_pw';

  const STATUS_RU = {
    NO_SIGNAL: 'нет сигнала',
    NO_PULSES: 'нет импульсов (стоп или обрыв)',
    COUNTER_GAP: 'пропуск опроса счётчика',
    OUT_OF_BAND: 'частота вне диапазона датчика (помеха или ошибка подключения)',
    MISSING: 'датчик не найден',
    ERROR: 'ошибка чтения',
    STALE: 'данные устарели',
    UNMAPPED: 'щуп не назначен',
    UNCALIBRATED: 'не откалиброван',
    OUT_OF_RANGE: 'вне диапазона калибровки',
    BELOW_MIN_POWER: 'мала входная мощность',
    IMPLAUSIBLE: 'неправдоподобное значение',
    NO_DATA: 'нет данных',
  };
  const BAD_STATUS = new Set(['NO_SIGNAL', 'COUNTER_GAP', 'OUT_OF_BAND', 'IMPLAUSIBLE', 'MISSING', 'ERROR', 'STALE', 'NO_DATA']);

  const $ = (id) => document.getElementById(id);
  const state = {
    live: null, lastOkAt: 0, bootId: null, lastSeq: null, timeTried: false,
    hist: newHist(), selG: null, selR: null, cal: null, tempRoms: '', stopArmed: 0,
  };

  // ---------- helpers ----------
  function el(tag, props, ...children) {
    const e = document.createElement(tag);
    if (props) {
      for (const [k, v] of Object.entries(props)) {
        if (k === 'className') e.className = v;
        else if (k.startsWith('on')) e[k] = v;
        else if (v !== undefined && v !== null) e.setAttribute(k, v);
      }
    }
    for (const c of children) if (c !== null && c !== undefined) e.append(c);
    return e;
  }
  const isNum = (v) => typeof v === 'number' && Number.isFinite(v);
  function fmt(v, digits) {
    if (!isNum(v)) return '—';
    return v.toLocaleString('ru-RU', { minimumFractionDigits: digits, maximumFractionDigits: digits });
  }
  function fmtBytes(n) {
    if (!isNum(n)) return '—';
    if (n < 1024) return n + ' Б';
    if (n < 1048576) return fmt(n / 1024, 1) + ' КБ';
    return fmt(n / 1048576, 1) + ' МБ';
  }
  function fmtDuration(sec) {
    if (!isNum(sec) || sec < 0) return '—';
    const s = Math.floor(sec % 60), m = Math.floor(sec / 60) % 60, h = Math.floor(sec / 3600);
    return `${h}:${String(m).padStart(2, '0')}:${String(s).padStart(2, '0')}`;
  }
  function fmtLocal(iso) {
    if (!iso) return '—';
    const d = new Date(iso);
    return Number.isNaN(d.getTime()) ? iso : d.toLocaleString('ru-RU');
  }
  function parseNum(s) {
    const v = parseFloat(String(s).replace(',', '.').trim());
    return Number.isFinite(v) ? v : null;
  }
  function toast(msg, isErr) {
    const d = el('div', { className: isErr ? 'err' : '' }, msg);
    $('toast').append(d);
    setTimeout(() => d.remove(), isErr ? 6000 : 3500);
  }
  function getPw() { try { return sessionStorage.getItem(PW_KEY) || ''; } catch (e) { return ''; } }
  function setPw(p) {
    try { if (p) sessionStorage.setItem(PW_KEY, p); else sessionStorage.removeItem(PW_KEY); } catch (e) { /* private mode */ }
  }
  const b64 = (s) => btoa(unescape(encodeURIComponent(s)));

  class ApiError extends Error {
    constructor(message, status) { super(message); this.status = status; }
  }

  // auth: true = required, 'opt' = send if known
  async function api(path, { method = 'GET', body, auth = false, timeout = 5000 } = {}) {
    const headers = {};
    if (body !== undefined) headers['Content-Type'] = 'application/json';
    const pw = getPw();
    if (auth === true && !pw) throw new ApiError('Введите пароль оператора', 401);
    if (auth && pw) headers.Authorization = 'Basic ' + b64('admin:' + pw);
    const ctrl = new AbortController();
    const timer = setTimeout(() => ctrl.abort(), timeout);
    try {
      const r = await fetch(path, {
        method, headers, cache: 'no-store', signal: ctrl.signal,
        body: body !== undefined ? JSON.stringify(body) : undefined,
      });
      const j = await r.json().catch(() => ({}));
      if (r.status === 401 && auth) { setPw(''); renderAuthBoxes(); }
      if (!r.ok || j.ok === false) throw new ApiError(j.message || `Ошибка HTTP ${r.status}`, r.status);
      return j;
    } catch (e) {
      if (e.name === 'AbortError') throw new ApiError('Устройство не отвечает', 0);
      if (e instanceof ApiError) throw e;
      throw new ApiError('Нет связи с устройством', 0);
    } finally {
      clearTimeout(timer);
    }
  }

  // ---------- auth boxes ----------
  function renderAuthBoxes() {
    document.querySelectorAll('[data-auth]').forEach((box) => {
      box.replaceChildren();
      if (getPw()) {
        box.append(
          el('span', { className: 'state ok' }, 'Доступ оператора открыт'),
          el('button', { className: 'btn inline', onclick: () => { setPw(''); renderAuthBoxes(); } }, 'Выйти'),
        );
        return;
      }
      const inp = el('input', { type: 'password', placeholder: 'Пароль оператора', autocomplete: 'current-password' });
      const go = async () => {
        if (!inp.value) return;
        setPw(inp.value);
        try { await api('/api/auth', { auth: true }); toast('Доступ открыт'); } catch (e) { setPw(''); toast(e.message, true); }
        renderAuthBoxes();
      };
      inp.onkeydown = (ev) => { if (ev.key === 'Enter') go(); };
      box.append(el('span', { className: 'state' }, 'Управление защищено паролем:'), inp,
        el('button', { className: 'btn inline', onclick: go }, 'Войти'));
    });
  }

  // ---------- tabs ----------
  let activeTab = 'dash';
  function showTab(name) {
    if (!$('tab-' + name)) name = 'dash';
    activeTab = name;
    document.querySelectorAll('.tabs button').forEach((b) => b.classList.toggle('active', b.dataset.tab === name));
    document.querySelectorAll('.tab').forEach((t) => t.classList.toggle('active', t.id === 'tab-' + name));
    try { history.replaceState(null, '', '#' + name); } catch (e) { /* ignore */ }
    if (name === 'arch') loadArchive();
    if (name === 'cal') loadCalibration();
    if (name === 'diag') loadDiag();
    if (name === 'dash') drawCharts();
  }
  document.querySelectorAll('.tabs button').forEach((b) => { b.onclick = () => showTab(b.dataset.tab); });

  // ---------- history ----------
  function newHist() { return { t: [], ft1: [], ft2: [], rpm1: [], rpm2: [], t1: [], t2: [] }; }
  function histPush(t, v) {
    const h = state.hist;
    h.t.push(t);
    for (const k of ['ft1', 'ft2', 'rpm1', 'rpm2', 't1', 't2']) h[k].push(v ? v[k] : null);
    if (h.t.length > MAX_POINTS) for (const k of Object.keys(h)) h[k].shift();
  }
  function recordPoint(rec) {
    const ok = (st) => st === 'OK';
    const d = rec.derived;
    return {
      ft1: ok(rec.status.torque_1) ? rec.frequency_hz.torque_1 : null,
      ft2: ok(rec.status.torque_2) ? rec.frequency_hz.torque_2 : null,
      rpm1: d.rpm[0].v, rpm2: d.rpm[1].v,
      t1: rec.temperature_c.temp_1, t2: rec.temperature_c.temp_2,
    };
  }
  async function loadHistory() {
    try {
      const j = await api('/api/history?n=' + MAX_POINTS, { timeout: 8000 });
      state.hist = newHist();
      for (let i = 0; i < j.n; i++) {
        if (i > 0 && j.seq[i] !== j.seq[i - 1] + 1) histPush(j.t_ms[i] - 1, null);
        histPush(j.t_ms[i], {
          ft1: j.freq_hz.torque_1[i], ft2: j.freq_hz.torque_2[i],
          rpm1: j.rpm_1[i], rpm2: j.rpm_2[i], t1: j.temp_1_c[i], t2: j.temp_2_c[i],
        });
      }
      if (j.n > 0) state.lastSeq = j.seq[j.n - 1];
      drawCharts();
    } catch (e) { /* live polling continues; history is optional */ }
  }

  // ---------- live ----------
  async function pollLive() {
    try {
      const j = await api('/api/live', { timeout: 3000 });
      state.lastOkAt = Date.now();
      onLive(j);
    } catch (e) { /* link status shows the problem */ }
    renderLink();
    setTimeout(pollLive, LIVE_PERIOD_MS);
  }

  function onLive(j) {
    if (state.bootId !== j.boot_id) {
      if (state.bootId) toast('Устройство перезагрузилось (новый boot_id)', true);
      state.bootId = j.boot_id;
      state.lastSeq = null;
      state.hist = newHist();
      loadHistory();
    }
    if (!j.clock_synced && !state.timeTried) {
      state.timeTried = true;
      api('/api/time', { method: 'POST', auth: 'opt', body: { client_time_ms: Date.now() } }).catch(() => {});
    }
    state.live = j;
    const rec = j.record;
    if (rec && rec.seq !== state.lastSeq) {
      if (state.lastSeq !== null && rec.seq > state.lastSeq + 1) histPush(rec.monotonic_ms - 1, null);
      histPush(rec.monotonic_ms, recordPoint(rec));
      state.lastSeq = rec.seq;
      if (activeTab === 'dash') drawCharts();
    }
    renderDash(j);
    renderPills(j);
    renderExperiment(j);
  }

  function setVal(id, v, unit, digits, st) {
    const dd = $(id);
    const ok = st === 'OK' && isNum(v);
    // OUT_OF_BAND: the measured raw frequency is shown, but marked invalid.
    const raw = st === 'OUT_OF_BAND' && isNum(v);
    dd.replaceChildren(el('span', { className: 'num' }, ok || raw ? fmt(v, digits) : '—'), el('span', { className: 'unit' }, unit));
    dd.classList.toggle('invalid', !ok);
    if (!ok && st) dd.append(el('span', { className: 'st' + (BAD_STATUS.has(st) ? ' bad' : '') }, STATUS_RU[st] || st));
  }

  function renderDash(j) {
    const r = j.record;
    const fresh = r && r.age_ms < DATA_STALE_MS && Date.now() - state.lastOkAt < LINK_STALE_MS;
    const S = (code) => (fresh ? code : 'NO_DATA');
    for (const s of [1, 2]) {
      const i = s - 1;
      setVal('v-ft' + s, r && r.frequency_hz['torque_' + s], 'Гц', 1, S(r && r.status['torque_' + s]));
      setVal('v-fs' + s, r && r.frequency_hz['speed_' + s], 'Гц', 1, S(r && r.status['speed_' + s]));
      setVal('v-rpm' + s, r && r.derived.rpm[i].v, 'об/мин', 1, S(r && r.derived.rpm[i].st));
      setVal('v-tq' + s, r && r.derived.torque_nm[i].v, 'Н·м', 3, S(r && r.derived.torque_nm[i].st));
      setVal('v-p' + s, r && r.derived.power_w[i].v, 'Вт', 1, S(r && r.derived.power_w[i].st));
      setVal('v-t' + s, r && r.temperature_c['temp_' + s], '°C', 2, S(r && r.status['temp_' + s]));
    }
    setVal('v-eff', r && r.derived.efficiency_pct.v, '%', 2, S(r && r.derived.efficiency_pct.st));
    $('dash-meta').textContent = r
      ? `Запись №${r.seq} · окно ${fmt(r.window_ms, 1)} мс · возраст ${fmt(r.age_ms / 1000, 1)} с · ` +
        `время устройства ${j.server_wall_utc ? fmtLocal(j.server_wall_utc) : 'не синхронизировано'} · boot ${j.boot_id}`
      : 'Нет данных измерений';
  }

  function renderPills(j) {
    const rec = $('pill-rec');
    if (j.session.active) {
      rec.className = 'pill rec';
      rec.textContent = `Запись · Ред. ${j.session.gearbox} · Реж. ${j.session.regime}`;
    } else {
      rec.className = 'pill';
      rec.textContent = 'Ожидание';
    }
    const sd = $('pill-sd');
    const st = j.storage;
    sd.className = 'pill ' + (st.sd_mounted ? 'ok' : (j.session.active ? 'bad' : ''));
    sd.textContent = st.sd_mounted ? 'SD ✓' : 'Нет SD';
  }

  function renderLink() {
    const pill = $('pill-link');
    const banner = $('banner');
    const age = Date.now() - state.lastOkAt;
    let msg = '';
    let warn = false;
    if (!state.lastOkAt) {
      pill.className = 'pill'; pill.textContent = 'Подключение…';
    } else if (age > LINK_STALE_MS) {
      pill.className = 'pill bad'; pill.textContent = `Нет связи ${Math.round(age / 1000)} с`;
      msg = `Нет связи с устройством ${Math.round(age / 1000)} с — значения на экране устарели.`;
    } else {
      pill.className = 'pill ok'; pill.textContent = 'Онлайн';
      const j = state.live;
      if (j.selftest_signals) { msg = 'ТЕСТОВАЯ ПРОШИВКА: сигналы генерирует сама плата (GPIO11–14), это не измерения.'; warn = true; }
      else if (!j.record) { msg = 'Нет данных измерений.'; warn = true; }
      else if (j.record.age_ms > DATA_STALE_MS) msg = `Сбор данных остановлен: последняя запись ${Math.round(j.record.age_ms / 1000)} с назад.`;
      else if (j.session.active && !j.storage.sd_mounted) {
        msg = `SD-карта недоступна! Записи копятся в памяти: ${j.storage.pending} из ${j.storage.backlog_capacity}.`;
      } else if (j.storage.lost_records > 0) {
        msg = `Потеряно записей с момента загрузки: ${j.storage.lost_records} (см. журнал сессии).`; warn = true;
      }
    }
    banner.hidden = !msg;
    banner.className = 'banner' + (warn ? ' warn' : '');
    banner.textContent = msg;
  }

  // ---------- charts ----------
  function cssVar(name) { return getComputedStyle(document.documentElement).getPropertyValue(name).trim(); }
  function niceStep(range) {
    const raw = range / 4;
    const mag = Math.pow(10, Math.floor(Math.log10(raw)));
    const n = raw / mag;
    return (n < 1.5 ? 1 : n < 3 ? 2 : n < 7 ? 5 : 10) * mag;
  }
  function drawChart(cv, t, series) {
    const dpr = window.devicePixelRatio || 1;
    const w = cv.clientWidth, h = cv.clientHeight;
    if (!w || !h) return;
    if (cv.width !== Math.round(w * dpr) || cv.height !== Math.round(h * dpr)) {
      cv.width = Math.round(w * dpr); cv.height = Math.round(h * dpr);
    }
    const ctx = cv.getContext('2d');
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    ctx.clearRect(0, 0, w, h);
    ctx.font = '11px system-ui, sans-serif';
    const muted = cssVar('--muted');
    let lo = Infinity, hi = -Infinity;
    for (const s of series) for (const v of s.ys) if (isNum(v)) { lo = Math.min(lo, v); hi = Math.max(hi, v); }
    if (!isNum(lo) || t.length === 0) {
      ctx.fillStyle = muted; ctx.textAlign = 'center';
      ctx.fillText('нет достоверных данных', w / 2, h / 2);
      return;
    }
    if (hi - lo < 1e-9) { const pad = Math.abs(lo) * 1e-3 || 1; lo -= pad; hi += pad; }
    const span = hi - lo; lo -= span * 0.08; hi += span * 0.08;
    const padL = 54, padR = 6, padT = 4, padB = 16;
    const tMax = t[t.length - 1];
    const tMin = Math.min(t[0], tMax - 60000);
    const X = (tv) => padL + ((tv - tMin) / (tMax - tMin)) * (w - padL - padR);
    const Y = (v) => padT + (1 - (v - lo) / (hi - lo)) * (h - padT - padB);
    const step = niceStep(hi - lo);
    const digits = Math.max(0, -Math.floor(Math.log10(step)));
    ctx.strokeStyle = cssVar('--grid'); ctx.fillStyle = muted; ctx.lineWidth = 1; ctx.textAlign = 'right';
    for (let v = Math.ceil(lo / step) * step; v <= hi; v += step) {
      const y = Math.round(Y(v)) + 0.5;
      ctx.beginPath(); ctx.moveTo(padL, y); ctx.lineTo(w - padR, y); ctx.stroke();
      ctx.fillText(fmt(v, digits), padL - 4, y + 4);
    }
    ctx.textAlign = 'left'; ctx.fillText(`−${Math.round((tMax - tMin) / 60000)} мин`, padL, h - 3);
    ctx.textAlign = 'right'; ctx.fillText('сейчас', w - padR, h - 3);
    ctx.lineWidth = 1.8; ctx.lineJoin = 'round';
    for (const s of series) {
      ctx.strokeStyle = cssVar(s.color);
      ctx.beginPath();
      let pen = false;
      s.ys.forEach((v, i) => {
        if (!isNum(v)) { pen = false; return; }
        const x = X(t[i]), y = Y(v);
        if (pen) ctx.lineTo(x, y); else { ctx.moveTo(x, y); pen = true; }
      });
      ctx.stroke();
    }
  }
  function drawCharts() {
    const h = state.hist;
    drawChart($('ch-freq'), h.t, [{ ys: h.ft1, color: '--s1' }, { ys: h.ft2, color: '--s2' }]);
    drawChart($('ch-rpm'), h.t, [{ ys: h.rpm1, color: '--s1' }, { ys: h.rpm2, color: '--s2' }]);
    drawChart($('ch-temp'), h.t, [{ ys: h.t1, color: '--s1' }, { ys: h.t2, color: '--s2' }]);
  }
  window.addEventListener('resize', () => { if (activeTab === 'dash') drawCharts(); });

  // ---------- experiment ----------
  function buildMatrix() {
    const m = $('matrix');
    m.append(el('span'));
    for (let r = 1; r <= 9; r++) m.append(el('span', { className: 'hdr' }, 'Р' + r));
    for (let g = 1; g <= 4; g++) {
      m.append(el('span', { className: 'rowhdr' }, 'Редуктор ' + g));
      for (let r = 1; r <= 9; r++) {
        m.append(el('button', {
          'data-g': g, 'data-r': r, 'aria-label': `Редуктор ${g}, режим ${r}`,
          onclick: () => { state.selG = g; state.selR = r; renderSelection(); },
        }, String(r)));
      }
    }
  }
  function renderSelection() {
    document.querySelectorAll('#matrix button').forEach((b) => {
      b.classList.toggle('sel', Number(b.dataset.g) === state.selG && Number(b.dataset.r) === state.selR);
    });
    $('exp-sel').textContent = state.selG ? `Редуктор ${state.selG}, режим ${state.selR}` : 'Редуктор и режим не выбраны';
  }
  function renderExperiment(j) {
    const s = j.session;
    $('exp-idle').hidden = s.active;
    $('exp-active').hidden = !s.active;
    $('btn-start').disabled = !j.storage.sd_mounted;
    $('btn-start').title = j.storage.sd_mounted ? '' : 'SD-карта недоступна';
    if (!s.active) return;
    const startMs = s.start_wall_utc ? Date.parse(s.start_wall_utc) : NaN;
    const rows = [
      ['Сессия', s.run_id],
      ['Редуктор / режим', `${s.gearbox} / ${s.regime}`],
      ['Оператор', s.operator || '—'],
      ['Начало', fmtLocal(s.start_wall_utc)],
      ['Длительность', Number.isNaN(startMs) ? '—' : fmtDuration((Date.now() - startMs) / 1000)],
      ['Записано строк (с загрузки)', String(j.storage.rows_written)],
      ['Ожидают записи на SD', String(j.storage.pending)],
      ['Потеряно записей', String(j.storage.lost_records)],
    ];
    if (s.resumed_after_reboot) rows.push(['Внимание', 'сессия возобновлена после перезагрузки']);
    $('exp-info').replaceChildren(...rows.map(([k, v]) => el('div', null, el('dt', null, k), el('dd', { className: 'mono' }, v))));
  }
  $('btn-start').onclick = async () => {
    if (!state.selG) { toast('Выберите редуктор и режим', true); return; }
    try {
      const j = await api('/api/session/start', {
        method: 'POST', auth: true,
        body: { gearbox: state.selG, regime: state.selR, operator: $('exp-op').value.trim(), notes: $('exp-notes').value.trim(), client_time_ms: Date.now() },
      });
      toast('Запись начата: ' + j.session.run_id);
      $('exp-notes').value = '';
    } catch (e) { toast(e.message, true); }
  };
  $('btn-stop').onclick = async () => {
    const btn = $('btn-stop');
    if (Date.now() - state.stopArmed > 4000) {
      state.stopArmed = Date.now();
      btn.textContent = 'Нажмите ещё раз для остановки';
      setTimeout(() => { btn.textContent = 'Остановить запись'; }, 4000);
      return;
    }
    state.stopArmed = 0;
    btn.textContent = 'Остановить запись';
    try {
      await api('/api/session/stop', { method: 'POST', auth: true, body: { client_time_ms: Date.now() } });
      toast('Запись остановлена');
    } catch (e) { toast(e.message, true); }
  };
  $('btn-note').onclick = async () => {
    const text = $('exp-note').value.trim();
    if (!text) return;
    try {
      await api('/api/session/note', { method: 'POST', auth: true, body: { text } });
      $('exp-note').value = '';
      toast('Заметка добавлена');
    } catch (e) { toast(e.message, true); }
  };

  // ---------- calibration ----------
  function averageFreq(sensor) {
    const ys = state.hist['ft' + sensor].slice(-10).filter(isNum);
    if (ys.length < 5) return null;
    const mean = ys.reduce((a, b) => a + b, 0) / ys.length;
    const sd = Math.sqrt(ys.reduce((a, b) => a + (b - mean) ** 2, 0) / ys.length);
    return { mean, sd, n: ys.length };
  }
  function fillAvg(inputId, sensor) {
    const a = averageFreq(sensor);
    if (!a) { toast(`ZJ${sensor}: недостаточно достоверных окон за 10 с`, true); return; }
    $(inputId).value = a.mean.toFixed(2);
    toast(`ZJ${sensor}: среднее ${fmt(a.mean, 2)} Гц по ${a.n} окнам, σ = ${fmt(a.sd, 2)} Гц`);
    updateLoadArm();
  }
  function numStr(v) { return isNum(v) && v !== 0 ? String(v) : ''; }
  function calCard(c) {
    const s = c.sensor;
    const id = (k) => `cal${s}-${k}`;
    const field = (k, label, value) => el('div', null, el('label', { for: id(k) }, label),
      el('input', { id: id(k), type: 'number', step: 'any', value }));
    const valid = el('input', { id: id('valid'), type: 'checkbox' });
    valid.checked = !!c.torque_valid;
    const status = c.torque_valid
      ? `Действует · версия ${c.version} · ${c.date}`
      : `Не откалиброван (версия записи ${c.version})`;
    return el('article', { className: 'card' },
      el('h2', null, `ZJ${s} `, el('span', { className: 'tag' }, s === 1 ? '· вход' : '· выход')),
      el('p', { className: c.torque_valid ? 'note' : 'st bad' }, status),
      c.note ? el('p', { className: 'note' }, 'Комментарий: ' + c.note) : null,
      el('div', { className: 'row' }, field('k', 'K, Н·м/Гц', numStr(c.k_nm_per_hz)), field('f0', 'f0, Гц', numStr(c.f0_hz))),
      el('div', { className: 'actions' }, el('button', { className: 'btn inline', onclick: () => fillAvg(id('f0'), s) }, 'f0 = текущая частота (10 с)')),
      el('div', { className: 'row' }, field('min', 'Мин. частота, Гц', numStr(c.min_hz)), field('max', 'Макс. частота, Гц', numStr(c.max_hz))),
      el('div', { className: 'row' }, field('ppr', 'Импульсов скорости на оборот', String(c.ppr))),
      el('label', { for: id('note') }, 'Комментарий (кто, чем, условия)'),
      el('input', { id: id('note'), maxlength: '95', value: c.note }),
      el('label', { className: 'check' }, valid, 'Калибровка момента действительна'),
      el('div', { className: 'actions' }, el('button', { className: 'btn primary', onclick: () => saveCal(s) }, 'Сохранить новую версию')),
    );
  }
  async function loadCalibration() {
    try {
      state.cal = await api('/api/calibration');
      $('cal-cards').replaceChildren(...state.cal.sensors.map(calCard));
    } catch (e) { toast(e.message, true); }
  }
  async function saveCal(s) {
    const v = (k) => parseNum($(`cal${s}-${k}`).value);
    const body = {
      sensor: s, torque_valid: $(`cal${s}-valid`).checked,
      k_nm_per_hz: v('k') ?? 0, f0_hz: v('f0') ?? 0, min_hz: v('min') ?? 0, max_hz: v('max') ?? 0,
      ppr: v('ppr'), note: $(`cal${s}-note`).value.trim(), client_time_ms: Date.now(),
    };
    if (body.ppr === null) { toast('Укажите число импульсов на оборот', true); return; }
    try {
      const j = await api('/api/calibration', { method: 'POST', auth: true, body });
      toast(`ZJ${s}: сохранена версия ${j.version}`);
      if (!j.logged_to_sd_queue) toast('Внимание: запись в журнал калибровок на SD не поставлена в очередь', true);
      loadCalibration();
    } catch (e) { toast(e.message, true); }
  }
  function updateLoadArm() {
    const m = parseNum($('la-m').value), l = parseNum($('la-l').value);
    const f0 = parseNum($('la-f0').value), f1 = parseNum($('la-f1').value);
    const out = $('la-out');
    if (m === null || l === null) { out.textContent = 'Введите массу и плечо'; return null; }
    const M = m * 9.80665 * l;
    if (f0 === null || f1 === null || Math.abs(f1 - f0) < 1e-6) { out.textContent = `M = ${fmt(M, 4)} Н·м; для K нужны f0 и f1`; return null; }
    const K = M / (f1 - f0);
    out.textContent = `M = ${fmt(M, 4)} Н·м; Δf = ${fmt(f1 - f0, 2)} Гц; K = ${K.toPrecision(6)} Н·м/Гц`;
    return { K, f0 };
  }
  ['la-m', 'la-l', 'la-f0', 'la-f1'].forEach((i) => { $(i).oninput = updateLoadArm; });
  document.querySelectorAll('[data-avg]').forEach((b) => {
    b.onclick = () => fillAvg(b.dataset.avg, Number($('la-sensor').value));
  });
  $('la-apply').onclick = () => {
    const r = updateLoadArm();
    const s = $('la-sensor').value;
    if (!r || !$(`cal${s}-k`)) { toast('Недостаточно данных для расчёта', true); return; }
    $(`cal${s}-k`).value = r.K.toPrecision(8);
    $(`cal${s}-f0`).value = r.f0;
    toast(`K и f0 подставлены в форму ZJ${s}. Проверьте и сохраните.`);
  };

  // ---------- archive ----------
  async function loadArchive() {
    const body = $('arch-body');
    try {
      const j = await api('/api/sessions', { timeout: 15000 });
      if (!j.sessions.length) {
        body.replaceChildren(el('tr', null, el('td', { colspan: '6', className: 'note' }, 'Сессий пока нет')));
        return;
      }
      body.replaceChildren(...j.sessions.map((s) => {
        const href = (kind) => `/api/sessions/download?run=${encodeURIComponent(s.run_id)}&kind=${kind}`;
        const name = el('td', { className: 'mono' }, s.run_id);
        if (s.run_id === j.active_run) name.append(el('span', { className: 'st bad' }, '● идёт запись'));
        return el('tr', null, name,
          el('td', null, s.gearbox ?? '—'), el('td', null, s.regime ?? '—'),
          el('td', null, fmtLocal(s.start_wall_utc)), el('td', { className: 'r' }, fmtBytes(s.csv_bytes)),
          el('td', { className: 'links' },
            el('a', { href: href('csv'), download: '' }, 'CSV'),
            el('a', { href: href('events'), download: '' }, 'События'),
            el('a', { href: href('json'), download: '' }, 'Метаданные')));
      }));
    } catch (e) {
      body.replaceChildren(el('tr', null, el('td', { colspan: '6', className: 'st bad' }, e.message)));
    }
  }
  $('btn-arch').onclick = loadArchive;

  // ---------- diagnostics ----------
  function kvTable(title, rows) {
    return el('article', { className: 'card' }, el('h2', null, title),
      el('table', null, el('tbody', null, ...rows.map(([k, v]) =>
        el('tr', null, el('td', null, k), el('td', { className: 'mono' }, v === null || v === undefined ? '—' : String(v)))))));
  }
  const yesNo = (b) => (b ? 'да' : 'нет');
  function renderDiag(d) {
    const a = d.acquisition, lt = a.latest;
    const chanRows = lt ? ['torque_1', 'speed_1', 'torque_2', 'speed_2'].map((c) =>
      [`${c} (GPIO${a.pins[c]})`, `${lt.counts[c]} имп · ${fmt(lt.frequency_hz[c], 2)} Гц · ${lt.status[c]}` +
        (a.pin_level ? ` · уровень входа ${a.pin_level[c]}` : '')]) : [['—', 'нет данных']];
    const t = d.temperature;
    const st = d.storage, n = d.network;
    $('diag').replaceChildren(
      kvTable('Устройство', [['ID', d.device.device_id], ['Прошивка', d.device.firmware], ['boot_id', d.device.boot_id],
        ['Загрузок', d.device.boot_count], ['Причина сброса', d.device.reset_reason], ['Аптайм', fmtDuration(d.device.uptime_s)],
        ['Пароли по умолчанию', d.device.insecure_default_secrets ? 'ДА — замените в secrets.h' : 'нет']]),
      kvTable('Сбор данных', [['Записей', a.records], ['Окно мин / макс, мс', `${fmt(a.window_min_ms, 3)} / ${fmt(a.window_max_ms, 3)}`],
        ['Макс. пауза опроса, мс', fmt(a.max_poll_gap_ms, 2)], ['Окон с пропуском опроса', a.counter_gap_windows],
        ['Потери очереди', a.queue_drops], ['Возраст последней записи, мс', a.last_record_age_ms]]),
      kvTable('Импульсные каналы (последнее окно)', chanRows),
      kvTable('DS18B20 (GPIO10)', [['Найдено щупов', t.found.length], ['Адреса', t.found.join(', ') || '—'],
        ['Назначение', t.auto_mapped ? 'автоматическое (не подтверждено)' : 'сохранено оператором'],
        ...t.channels.map((c) => [`T${c.channel} ${c.rom || '—'}`, `${c.status}${isNum(c.temp_c) ? ' · ' + fmt(c.temp_c, 2) + ' °C' : ''}`]),
        ['Ошибок чтения', t.read_errors]]),
      kvTable('SD-карта', [['Смонтирована', yesNo(st.sd_mounted)], ['Тип', st.card_type], ['Ёмкость, МБ', st.card_mb],
        ['Занято / всего, МБ', `${st.fs_used_mb} / ${st.fs_total_mb}`], ['Открытая сессия', st.open_run || '—'],
        ['Ожидают записи', `${st.pending} / ${st.backlog_capacity}`], ['Строк записано', st.rows_written],
        ['Потеряно записей', st.lost_records], ['Ошибок записи', st.write_errors], ['Монтирований', st.sd_mounts],
        ['Последняя ошибка', st.last_error || '—']]),
      kvTable('Сеть', [['Точка доступа', `${n.ap_ssid} · ${n.ap_ip} · ${n.ap_up ? 'работает' : 'НЕ ЗАПУЩЕНА'}`], ['Клиентов', n.ap_clients],
        ['Клиент Wi-Fi', n.sta_enabled ? `${n.sta_ssid}: ${n.sta_connected ? n.sta_ip + ' · ' + n.rssi_dbm + ' дБм' : 'нет связи'}` : 'выключен'],
        ['Переподключений', n.sta_reconnects]]),
      kvTable('Прочее', [['Дисплей', d.display.type + (d.display.i2c_address ? ` @0x${d.display.i2c_address.toString(16)}` : '')],
        ['Часы синхронизированы', yesNo(d.clock.synced)], ['Время устройства', fmtLocal(d.clock.now_utc)],
        ['Память: куча своб. / мин.', `${fmtBytes(d.memory.heap_free)} / ${fmtBytes(d.memory.heap_min_free)}`],
        ['PSRAM своб. / всего', `${fmtBytes(d.memory.psram_free)} / ${fmtBytes(d.memory.psram_size)}`],
        ['Неудачных входов', d.auth_failures]]),
    );
    const roms = t.found.join(',') + '|' + t.channels.map((c) => c.rom).join(',');
    if (roms !== state.tempRoms) {
      state.tempRoms = roms;
      for (const c of t.channels) {
        const sel = $('tm-' + c.channel);
        const opts = [el('option', { value: '' }, '— не назначен —')];
        const all = new Set(t.found);
        if (c.rom) all.add(c.rom);
        for (const r of all) opts.push(el('option', { value: r }, r + (t.found.includes(r) ? '' : ' (не найден)')));
        sel.replaceChildren(...opts);
        sel.value = c.rom || '';
      }
    }
  }
  async function loadDiag() {
    try { renderDiag(await api('/api/status')); } catch (e) { toast(e.message, true); }
  }
  setInterval(() => { if (activeTab === 'diag') loadDiag(); }, 5000);
  $('btn-tmap').onclick = async () => {
    try {
      await api('/api/temps/map', { method: 'POST', auth: true, body: { temp_1: $('tm-1').value, temp_2: $('tm-2').value } });
      toast('Назначение сохранено');
      state.tempRoms = '';
      loadDiag();
    } catch (e) { toast(e.message, true); }
  };
  $('btn-time').onclick = async () => {
    try {
      await api('/api/time', { method: 'POST', auth: 'opt', body: { client_time_ms: Date.now() } });
      toast('Время синхронизировано');
      loadDiag();
    } catch (e) { toast(e.message, true); }
  };

  // ---------- start ----------
  buildMatrix();
  renderSelection();
  renderAuthBoxes();
  showTab((location.hash || '#dash').slice(1));
  pollLive();
})();
