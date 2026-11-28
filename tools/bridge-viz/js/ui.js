/* Dashboard rendering. Pure DOM, no framework: the page must stay a single
 * static directory served over http:// (Web Serial needs a secure context). */

import {
  EVENT_REASONS, EVENT_TYPES, MGR_STATES, familyName,
} from './regmap.js';
import { formatTime } from './decode.js';

const PALETTE = ['#4cc9f0', '#f72585', '#ffd166', '#80ed99', '#c77dff', '#ff9f1c'];
const CHART_WINDOW_S = 60;
const SERIES_LIMIT_S = 180;
const BAD_EVENT_TYPES = new Set([2, 3, 4, 6, 7, 8, 9]);

function $(id) {
  return document.getElementById(id);
}

function el(tag, cls, text) {
  const node = document.createElement(tag);

  if (cls) {
    node.className = cls;
  }
  if (text !== undefined) {
    node.textContent = text;
  }
  return node;
}

function hex(value, width) {
  return `0x${(value >>> 0).toString(16).padStart(width, '0')}`;
}

function tempText(celsius) {
  if (celsius === null || !Number.isFinite(celsius)) {
    return '—';
  }
  return `${celsius >= 0 ? '+' : ''}${celsius.toFixed(2)}`;
}

export class Ui {
  constructor(handlers) {
    this.h = handlers;
    this.badge = $('link-badge');
    this.bannerEl = $('banner');
    this.linklog = $('linklog');
    this.chart = $('chart');
    this.series = new Map();
    this.chartRange = null;
    this.lastMap = null;
    this.lastLog = null;
    this.lastSample = null;

    $('btn-connect').addEventListener('click', () => this.h.onConnect());
    $('btn-demo').addEventListener('click', () => this.h.onDemo());
    $('btn-sync').addEventListener('click', () => this.h.onSync());
    $('btn-rescan').addEventListener('click', () => this.h.onRescan());
    $('btn-pause').addEventListener('click', () => this.h.onPause());
    $('sel-hz').addEventListener('change', (ev) => this.h.onHz(Number(ev.target.value)));
    $('show-raw').addEventListener('change', () => this.renderRaw());
    $('sensors').addEventListener('click', (ev) => {
      const row = ev.target.closest('tr[data-ordinal]');

      if (row) {
        this.h.onSelect(Number(row.dataset.ordinal));
      }
    });
  }

  setLink(kind, text) {
    this.badge.className = `badge ${kind}`;
    this.badge.textContent = text;
  }

  setDemoActive(active) {
    $('btn-demo').classList.toggle('active', active);
  }

  setConnectLabel(connected) {
    $('btn-connect').textContent = connected ? 'Disconnect' : 'Connect';
    $('btn-connect').classList.toggle('active', connected);
  }

  setConnecting(busy) {
    $('btn-connect').disabled = busy;
    $('btn-demo').disabled = busy;
  }

  setHz(hz) {
    $('sel-hz').value = String(hz);
  }

  banner(text, error = false) {
    if (!text) {
      this.bannerEl.hidden = true;
      return;
    }
    this.bannerEl.hidden = false;
    this.bannerEl.textContent = text;
    this.bannerEl.classList.toggle('error', error);
  }

  log(text) {
    const stamp = new Date().toISOString().slice(11, 19);

    this.linklog.textContent += `[${stamp}] ${text}\n`;
    if (this.linklog.textContent.length > 20000) {
      this.linklog.textContent = this.linklog.textContent.slice(-16000);
    }
    const details = this.linklog.parentElement;

    if (details.open) {
      this.linklog.scrollTop = this.linklog.scrollHeight;
    }
  }

  clearData() {
    this.series.clear();
    this.chartRange = null;
    this.lastMap = null;
    this.lastLog = null;
    this.lastSample = null;
  }

  renderSample(msg, map, journal, rawBytes) {
    this.lastSample = msg;
    this.lastMap = map;
    this.lastLog = journal;
    this.rawBytes = rawBytes;

    this.renderTiles(msg, map, journal);
    this.renderSensors(map);
    this.pushSeries(map);
    this.drawChart();
    this.renderJournal(journal);
    this.renderDiag(map);
    this.renderScratch(map);
    this.renderRaw();
  }

  renderTiles(msg, map, journal) {
    const healthTile = $('t-health');

    healthTile.textContent = map.health === 0 ? 'clean' : hex(map.health, 2);
    healthTile.className = `v ${map.health === 0 ? 'good' : 'bad'}`;
    fillChips($('c-health'), map.healthBits.filter((b) => b.on));

    $('t-flags').textContent = hex(map.flags, 2);
    fillChips($('c-flags'), map.flagBits.filter((b) => b.on));

    $('t-devices').textContent = String(map.devices);
    $('t-devices-sub').textContent =
      `${map.ds18b20} DS18B20` + (map.emptySlots ? `, ${map.emptySlots} empty` : '');

    $('t-cycle').textContent = `#${map.cycle} · seq ${map.seq}`;
    $('t-frames').textContent = map.frames.toLocaleString('en-US');
    $('t-bus').textContent = `${msg.khz} kHz`;

    $('t-mgr').textContent = map.mgr.stateName;
    $('t-mgr-sub').textContent = map.mgr.paused ? 'paused' : 'running';

    const rtcBits = map.rtc.bits.filter((b) => b.on);
    const rtcText = formatTime(map.rtc.unix);

    $('t-rtc').textContent = rtcText ?? (map.rtc.unix ? `unix ${map.rtc.unix}` : 'not set');
    $('t-rtc-sub').textContent = rtcBits.length
      ? rtcBits.map((b) => b.name).join(' · ') : 'status 0x00';

    $('t-crc').textContent = map.mapCrc.ok
      ? `ok ${hex(map.mapCrc.stored, 4)}`
      : `${hex(map.mapCrc.stored, 4)} ≠ ${hex(map.mapCrc.computed, 4)}`;
    $('t-crc').className = `v ${map.mapCrc.ok ? 'good' : 'bad'}`;

    $('btn-pause').textContent = map.mgr.paused ? 'Resume' : 'Pause';
    $('chart-info').textContent =
      `${msg.hz} Hz · updated ${new Date().toLocaleTimeString()} · journal seq ${journal ? journal.seq : '—'}`;
  }

  renderSensors(map) {
    const body = $('sensors');
    const selected = map.selected;

    body.replaceChildren();
    $('devices-info').textContent =
      `selected #${selected} · ${map.errorCode === 0 ? 'search ok' : `search err ${map.errorCode}`}`;

    for (const s of map.sensors) {
      const row = el('tr');
      const temp = el('td', 'num', s.ordinal === null ? '—' : tempText(s.celsius));
      const status = el('td');

      temp.classList.add('temp');
      row.dataset.slot = String(s.slot);
      if (s.ordinal !== null) {
        row.dataset.ordinal = String(s.ordinal);
      } else {
        row.classList.add('muted');
      }
      if (s.ordinal === selected) {
        row.classList.add('selected');
      }
      if (!s.ok) {
        row.classList.add('bad');
      }
      row.append(el('td', 'num', `#${s.slot}`));
      row.append(el('td', '', familyName(s.family)));
      row.append(el('td', 'mono', s.romText));
      row.append(temp);
      status.textContent = s.ordinal === null
        ? (s.romOk ? 'no scratchpad' : 'bad ROM CRC') : s.statusText;
      status.className = s.ok ? 'good' : 'bad';
      row.append(status);
      row.append(el('td', 'mono', s.romOk ? '' : 'crc!'));
      body.append(row);
    }
    if (map.sensors.length === 0) {
      const row = el('tr');

      row.append(el('td', 'hint', 'no devices'));
      body.append(row);
    }
  }

  pushSeries(map) {
    const now = Date.now() / 1000;

    for (const s of map.sensors) {
      if (s.ordinal === null || s.celsius === null) {
        continue;
      }
      let series = this.series.get(s.romText);

      if (!series) {
        series = {
          label: `#${s.ordinal} ${s.romText.slice(-6)}`,
          color: PALETTE[this.series.size % PALETTE.length],
          points: [],
        };
        this.series.set(s.romText, series);
      }
      series.points.push([now, s.celsius]);
      while (series.points.length > 0 && now - series.points[0][0] > SERIES_LIMIT_S) {
        series.points.shift();
      }
    }
  }

  chartDomain(min, max) {
    const span = Math.max(max - min, 1e-6);
    const margin = Math.max(0.2, span * 0.12);
    let lo = min - margin;
    let hi = max + margin;

    if (hi - lo < 0.5) {
      const mid = (lo + hi) / 2;

      lo = mid - 0.25;
      hi = mid + 0.25;
    }
    const steps = [0.05, 0.1, 0.2, 0.25, 0.5, 1, 2, 5, 10, 20];
    const step = steps.find((s) => (hi - lo) / s <= 6) ?? 20;

    lo = Math.floor(lo / step) * step;
    hi = Math.ceil(hi / step) * step;

    /* Keep the previous range while the data still fits it and the new fit
     * is not much tighter, so the axis does not jump on every sample. */
    const prev = this.chartRange;

    if (prev && min >= prev.lo && max <= prev.hi &&
        hi - lo >= (prev.hi - prev.lo) * 0.6) {
      return prev;
    }
    this.chartRange = { lo, hi, step };
    return this.chartRange;
  }

  drawChart() {
    const cv = this.chart;
    const cssW = Math.max(320, Math.round(cv.getBoundingClientRect().width));
    const cssH = 260;
    const dpr = window.devicePixelRatio || 1;

    if (cv.width !== Math.round(cssW * dpr) || cv.height !== Math.round(cssH * dpr)) {
      cv.width = Math.round(cssW * dpr);
      cv.height = Math.round(cssH * dpr);
    }
    const ctx = cv.getContext('2d');

    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    ctx.clearRect(0, 0, cssW, cssH);

    const pad = { l: 46, r: 12, t: 10, b: 22 };
    const plotW = cssW - pad.l - pad.r;
    const plotH = cssH - pad.t - pad.b;
    const now = Date.now() / 1000;
    const t0 = now - CHART_WINDOW_S;
    const visible = [];

    for (const series of this.series.values()) {
      const pts = series.points.filter(([ts]) => ts >= t0);

      if (pts.length > 0) {
        visible.push({ ...series, points: pts });
      }
    }

    ctx.font = '11px Consolas, monospace';
    ctx.strokeStyle = '#263041';
    ctx.fillStyle = '#8b98a9';

    if (visible.length === 0) {
      ctx.fillText('waiting for temperature samples', pad.l, pad.t + plotH / 2);
      this.drawLegend([]);
      return;
    }

    let min = Infinity;
    let max = -Infinity;

    for (const s of visible) {
      for (const [, v] of s.points) {
        min = Math.min(min, v);
        max = Math.max(max, v);
      }
    }
    const { lo, hi, step } = this.chartDomain(min, max);
    const yOf = (v) => pad.t + plotH - ((v - lo) / (hi - lo)) * plotH;
    const xOf = (ts) => pad.l + ((ts - t0) / CHART_WINDOW_S) * plotW;

    const decimals = (String(step).split('.')[1] ?? '').length;
    const ticks = Math.round((hi - lo) / step);

    ctx.beginPath();
    for (let i = 0; i <= ticks; i++) {
      const v = lo + i * step;
      const y = Math.round(yOf(v)) + 0.5;

      ctx.moveTo(pad.l, y);
      ctx.lineTo(pad.l + plotW, y);
      ctx.fillText(v.toFixed(decimals), 6, y + 3);
    }
    ctx.stroke();

    for (let ago = CHART_WINDOW_S; ago >= 0; ago -= 15) {
      const x = Math.round(xOf(now - ago)) + 0.5;

      ctx.beginPath();
      ctx.moveTo(x, pad.t);
      ctx.lineTo(x, pad.t + plotH);
      ctx.stroke();
      ctx.fillText(ago === 0 ? 'now' : `-${ago}s`, x - 12, cssH - 6);
    }

    ctx.save();
    ctx.beginPath();
    ctx.rect(pad.l, pad.t, plotW, plotH);
    ctx.clip();

    for (const s of visible) {
      ctx.strokeStyle = s.color;
      ctx.lineWidth = 1.6;
      ctx.beginPath();
      s.points.forEach(([ts, v], i) => {
        const x = xOf(ts);
        const y = yOf(v);

        if (i === 0) {
          ctx.moveTo(x, y);
        } else {
          ctx.lineTo(x, y);
        }
      });
      ctx.stroke();

      const [lastTs, lastV] = s.points[s.points.length - 1];

      ctx.fillStyle = s.color;
      ctx.beginPath();
      ctx.arc(xOf(lastTs), yOf(lastV), 2.4, 0, Math.PI * 2);
      ctx.fill();
    }
    ctx.restore();
    this.drawLegend(visible);
  }

  drawLegend(visible) {
    const box = $('legend');

    box.replaceChildren();
    for (const s of visible) {
      const item = el('span');
      const swatch = el('i', 'swatch');
      const last = s.points[s.points.length - 1][1];

      swatch.style.background = s.color;
      item.append(swatch, el('span', '', `${s.label}: ${tempText(last)} °C`));
      box.append(item);
    }
  }

  renderJournal(journal) {
    const list = $('journal');

    list.replaceChildren();
    if (!journal) {
      list.append(el('li', 'empty', 'journal unavailable'));
      $('log-summary').textContent = '';
      return;
    }
    const total = journal.criticalCount + journal.faultCount;

    $('log-summary').textContent =
      `${total} events · seq ${journal.seq} · crc ${journal.ok ? 'ok' : 'BAD'} · reset ${journal.resetCounter}`;

    if (journal.records.length === 0) {
      list.append(el('li', 'empty', 'no events recorded'));
      return;
    }

    for (const rec of [...journal.records].sort((a, b) => b.utc - a.utc)) {
      const li = el('li');
      const head = el('div', 'jr-head');
      const type = el('span', 'jr-type');
      const bad = BAD_EVENT_TYPES.has(rec.type) || rec.reason !== 0;

      type.classList.toggle('bad', bad);
      type.textContent = EVENT_TYPES[rec.type] ?? `type ${rec.type}`;
      if (rec.reason !== 0) {
        type.textContent += ` · ${EVENT_REASONS[rec.reason] ?? `reason ${rec.reason}`}`;
      }

      const ring = el('span', 'jr-ring',
        `${rec.ring}${rec.crcOk ? '' : ' · crc!'}`);
      const meta = el('div', 'jr-meta');
      const when = formatTime(rec.utc);

      meta.textContent =
        `${when ?? `utc ${rec.utc}`} · +${rec.uptime}s · ` +
        `${MGR_STATES[rec.state] ?? `state ${rec.state}`} · ` +
        `cycle ${rec.cycle} · repeats ${rec.repeats}` +
        (rec.reset ? ` · reset ${rec.reset}` : '');
      head.append(type, ring);
      li.append(head, meta);
      list.append(li);
    }
  }

  renderDiag(map) {
    const kv = $('diag');
    const rows = [
      ['BUSERR count', map.errBus, map.errBus > 0],
      ['stall p0/p1/p2', `${map.stall.p0}/${map.stall.p1}/${map.stall.p2}`, false],
      ['stall avg', map.stall.avg.join(' / '), false],
      ['max step', `${map.diag.maxStep} (${map.diag.maxStateName})`, false],
      ['EEPROM start/poll', `${map.diag.eepStart} / ${map.diag.eepPoll}`, false],
      ['gate / pos', `${map.diag.gate} / ${map.diag.gatePos}`, false],
      ['start / bus', `${map.diag.start} / ${map.diag.bus}`, false],
      ['early NACK / pos', `${map.diag.earlyNack} / ${map.diag.earlyNackPos}`, false],
      ['abort / pos', `${map.diag.abort} / ${map.diag.abortPos}`, false],
      ['NACK pos', map.diag.nackPos, false],
      ['CRC 0xFFFF', map.diag.crcFfff, false],
      ['busy pos', map.diag.busyPos, false],
      ['ACK misdecode', map.diag.ackMisdecode, false],
      ['OUF / pos / ptr', `${map.diag.ouf} / ${map.diag.oufPos} / ${map.diag.oufPtr}`, false],
    ];

    kv.replaceChildren();
    for (const [name, value, bad] of rows) {
      const row = el('div', 'row');

      row.append(el('span', 'k', name), el('span', `v${bad ? ' bad' : ''}`, String(value)));
      kv.append(row);
    }
    $('diag-info').textContent = 'live counters, not CRC covered';
    fillChips($('diag-chips'),
      map.healthBits.filter((b) => b.on).map((b) => ({ ...b, bad: !b.warn })));
  }

  renderScratch(map) {
    const s = map.scratch;
    const box = $('scratch');
    const invalid = s.bytes.every((b) => b === 0xff);

    $('scratch-info').textContent = invalid
      ? `selected #${map.selected}: no scratchpad (selection out of range)`
      : `selected #${map.selected}`;
    box.replaceChildren();
    if (invalid) {
      box.append(el('div', 'row', 'all nine bytes are 0xFF'));
    } else {
      addKv(box, 'temperature', `${tempText(s.temperature)} °C`);
      addKv(box, 'TH / TL', `${s.th} / ${s.tl} °C`);
      addKv(box, 'resolution', `${s.resolution} bit (cfg ${hex(s.cfg, 2)})`);
      addKv(box, 'count remain / per °C', `${s.countRemain} / ${s.countPerC}`);
      addKv(box, 'CRC8', s.crcOk ? 'ok' : 'BAD', !s.crcOk);
      addKv(box, 'raw', Array.from(s.bytes, (b) => b.toString(16).padStart(2, '0')).join(' '));
    }

    const eeprom = $('eeprom');

    eeprom.replaceChildren();
    addKv(eeprom, 'DS2431 block',
      map.eeprom.map((b) => b.toString(16).padStart(2, '0')).join(' '));
    addKv(eeprom, 'status', `${map.eepromStatusText} (${hex(map.eepromStatus, 2)})`,
      !map.eepromOk);
  }

  renderRaw() {
    const pre = $('rawmap');
    const show = $('show-raw').checked;

    pre.hidden = !show;
    if (!show || !this.lastMap) {
      return;
    }
    const bytes = this.rawBytes;
    const lines = [];

    for (let row = 0; row < 16; row++) {
      const parts = [];

      for (let i = 0; i < 16; i++) {
        parts.push(bytes[row * 16 + i].toString(16).padStart(2, '0'));
      }
      lines.push(`${hex(row * 16, 2)}: ${parts.join(' ')}`);
    }
    pre.textContent = lines.join('\n');
  }
}

function fillChips(box, bits) {
  box.replaceChildren();
  for (const bit of bits) {
    box.append(el('span', `chip ${bit.bad ? 'bad' : bit.warn ? 'warn' : 'good'}`, bit.name));
  }
}

function addKv(box, key, value, bad = false) {
  const row = el('div', 'row');

  row.append(el('span', 'k', key), el('span', `v${bad ? ' bad' : ''}`, value));
  box.append(row);
}