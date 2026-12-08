import {
  REG, MAGIC_BYTE, FAMILY, CRC_SKIP, FLAG_BITS, HEALTH_BITS, MGR_STATES,
  OW_STATUS, RTC_STATUS_BITS, LOG,
} from './regmap.js';

export function crc16Ccitt(bytes, first = 0, end = bytes.length, skip = null) {
  let crc = 0xffff;

  for (let i = first; i < end; i++) {
    if (skip !== null && skip(i)) {
      continue;
    }
    crc ^= (bytes[i] & 0xff) << 8;
    for (let b = 0; b < 8; b++) {
      crc = ((crc & 0x8000) !== 0) ? ((crc << 1) ^ 0x1021) & 0xffff
                                   : (crc << 1) & 0xffff;
    }
  }
  return crc;
}

export function crc8Dallas(bytes) {
  let crc = 0;

  for (const value of bytes) {
    let b = value & 0xff;

    for (let i = 0; i < 8; i++) {
      const mix = (crc ^ b) & 1;

      crc >>= 1;
      if (mix !== 0) {
        crc ^= 0x8c;
      }
      b >>= 1;
    }
  }
  return crc;
}

export function skipForMapCrc(index) {
  return CRC_SKIP.some(([lo, hi]) => index >= lo && index <= hi);
}

export function computeMapCrc(map) {
  return crc16Ccitt(map, 0, 256, skipForMapCrc);
}

export function computeLogCrc(blob) {
  return crc16Ccitt(blob, 0, 256, (i) => i === 24 || i === 25);
}

export function computeRecordCrc(record) {
  return crc16Ccitt(record, 0, 16, null);
}

export function hexToBytes(hex) {
  if (typeof hex !== 'string' || (hex.length % 2) !== 0) {
    throw new Error('bad hex');
  }
  const out = new Uint8Array(hex.length / 2);

  for (let i = 0; i < out.length; i++) {
    out[i] = parseInt(hex.slice(2 * i, 2 * i + 2), 16);
  }
  return out;
}

export function bytesToHex(bytes) {
  let s = '';

  for (const b of bytes) {
    s += b.toString(16).padStart(2, '0');
  }
  return s;
}

function u16(map, off) {
  return map[off] | (map[off + 1] << 8);
}

function u32(map, off) {
  return (map[off] | (map[off + 1] << 8) | (map[off + 2] << 16) |
          (map[off + 3] << 24)) >>> 0;
}

function i16(map, off) {
  const v = u16(map, off);

  return (v & 0x8000) ? v - 0x10000 : v;
}

function bitsOf(value, table) {
  return table.map((t) => ({ ...t, on: (value & t.mask) !== 0 }));
}

function statusName(code) {
  return OW_STATUS[code] ?? `code ${code}`;
}

function formatRom(rom) {
  return Array.from(rom, (b) => b.toString(16).padStart(2, '0').toUpperCase())
    .join('');
}

function decodeScratch(bytes) {
  const crcOk = crc8Dallas(bytes.slice(0, 8)) === bytes[8];
  const raw = bytes[0] | (bytes[1] << 8);
  const temperature = (raw & 0x8000) ? null : raw / 16;
  const cfg = bytes[4];
  const signed = (b) => (b & 0x80) ? b - 256 : b;

  return {
    bytes,
    crcOk,
    raw,
    temperature,
    th: signed(bytes[2]),
    tl: signed(bytes[3]),
    cfg,
    resolution: 9 + ((cfg >> 5) & 0x03),
    countRemain: bytes[6],
    countPerC: bytes[7],
  };
}

export function decodeMap(input) {
  const map = Uint8Array.from(input);

  if (map.length !== 256) {
    throw new Error(`map must be 256 bytes, got ${map.length}`);
  }

  const flagsValue = map[REG.FLAGS];
  const healthValue = map[REG.HEALTH];
  const mgrValue = map[REG.MGR];
  const ds18b20 = map[REG.DS18B20];
  const devices = map[REG.DEVICES];
  const storedCrc = u16(map, REG.MAP_CRC_L);
  const computedCrc = computeMapCrc(map);
  const sensors = [];
  const slots = Math.min(devices, 16);
  let dsOrdinal = 0;
  let emptySlots = 0;

  for (let slot = 0; slot < slots; slot++) {
    const rom = Array.from(map.slice(REG.ROMS + 8 * slot, REG.ROMS + 8 * slot + 8));

    if (rom.every((b) => b === 0xff)) {
      emptySlots++;
      continue;
    }
    const family = rom[0];
    const romOk = crc8Dallas(rom.slice(0, 7)) === rom[7];

    if (family === FAMILY.DS18B20) {
      if (dsOrdinal < ds18b20 && dsOrdinal < 16) {
        const raw = i16(map, REG.TEMP + 2 * dsOrdinal);
        const status = map[REG.TEMP_STATUS + dsOrdinal];

        sensors.push({
          slot,
          ordinal: dsOrdinal,
          rom,
          romText: formatRom(rom),
          family,
          romOk,
          raw,
          celsius: raw === 0x8000 ? null : raw / 16,
          status,
          statusText: statusName(status),
          ok: (status === 0) && (raw !== 0x8000),
        });
      }
      dsOrdinal++;
    } else {
      sensors.push({
        slot,
        ordinal: null,
        rom,
        romText: formatRom(rom),
        family,
        romOk,
        raw: null,
        celsius: null,
        status: null,
        statusText: '—',
        ok: true,
      });
    }
  }

  const eepromStatus = map[REG.EEPROM_STATUS];

  return {
    magicOk: map[REG.MAGIC] === MAGIC_BYTE,
    version: map[REG.VERSION],
    flags: flagsValue,
    flagBits: bitsOf(flagsValue, FLAG_BITS),
    devices,
    ds18b20,
    errorCode: map[REG.ERROR],
    cycle: u16(map, REG.CYCLE_L),
    seq: map[REG.SEQ],
    frames: u32(map, REG.FRAMES),
    health: healthValue,
    healthBits: bitsOf(healthValue, HEALTH_BITS),
    errBus: map[REG.ERR_BUS],
    speed: map[REG.SPEED],
    sensors,
    emptySlots,
    eeprom: Array.from(map.slice(REG.EEPROM, REG.EEPROM + 8)),
    eepromStatus,
    eepromStatusText: eepromStatus === 0 ? 'ok'
      : eepromStatus === 0xff ? 'invalid' : statusName(eepromStatus),
    eepromOk: eepromStatus === 0,
    scratch: decodeScratch(map.slice(REG.SCRATCH, REG.SCRATCH + 9)),
    selected: map[REG.SELECTED] & 0x0f,
    mgr: {
      value: mgrValue,
      state: mgrValue & 0x0f,
      stateName: MGR_STATES[mgrValue & 0x0f] ?? `state ${mgrValue & 0x0f}`,
      paused: (mgrValue & 0x80) !== 0,
    },
    stall: {
      p0: map[REG.STALL],
      p1: map[REG.STALL_STATE],
      p2: map[REG.STALL_P2],
      avg: [map[REG.STALL_AVG], map[REG.STALL_AVG + 1], map[REG.STALL_AVG + 2]],
    },
    diag: {
      gate: map[REG.DIAG_GATE],
      gatePos: map[REG.DIAG_GATE_POS],
      start: map[REG.DIAG_START],
      bus: map[REG.DIAG_BUS],
      earlyNack: map[REG.DIAG_EARLY_NACK],
      earlyNackPos: map[REG.DIAG_EARLY_NACK_POS],
      abort: map[REG.DIAG_ABORT],
      abortPos: map[REG.DIAG_ABORT_POS],
      nackPos: map[REG.DIAG_NACK_POS],
      crcFfff: map[REG.DIAG_CRC_FFFF],
      busyPos: map[REG.DIAG_BUSY],
      ackMisdecode: map[REG.DIAG_ACK],
      ouf: map[REG.DIAG_REASON],
      oufPos: map[REG.OUF_POS],
      oufPtr: map[REG.OUF_PTR],
      maxStep: u16(map, REG.MAX_STEP),
      maxState: map[REG.MAX_STATE],
      maxStateName: MGR_STATES[map[REG.MAX_STATE]] ?? `state ${map[REG.MAX_STATE]}`,
      eepStart: map[REG.EEP_START],
      eepPoll: map[REG.EEP_POLL],
    },
    rtc: {
      unix: u32(map, REG.RTC_UNIX),
      status: map[REG.RTC_STATUS],
      bits: bitsOf(map[REG.RTC_STATUS], RTC_STATUS_BITS),
    },
    mapCrc: {
      stored: storedCrc,
      computed: computedCrc,
      ok: storedCrc === computedCrc,
    },
  };
}

function clampCount(count, capacity) {
  return count <= capacity ? count : capacity;
}

function decodeRecord(blob, absoluteIndex) {
  const off = LOG.HEADER_SIZE + absoluteIndex * LOG.RECORD_SIZE;
  const rec = blob.slice(off, off + LOG.RECORD_SIZE);
  const storedCrc = u16(rec, 16);

  return {
    index: absoluteIndex,
    utc: u32(rec, 0),
    uptime: u32(rec, 4),
    type: rec[8],
    state: rec[9],
    reason: rec[10],
    reset: rec[11],
    cycle: u16(rec, 12),
    repeats: u16(rec, 14),
    crcStored: storedCrc,
    crcOk: storedCrc === computeRecordCrc(rec),
  };
}

function collectRing(blob, out, ring, base, capacity, head, count) {
  const n = clampCount(count, capacity);
  const start = (head + capacity - n) % capacity;

  for (let i = 0; i < n; i++) {
    const ringIndex = (start + i) % capacity;

    out.records.push({ ring, ...decodeRecord(blob, base + ringIndex) });
  }
}

export function decodeLog(input) {
  const blob = Uint8Array.from(input);

  if (blob.length !== LOG.SIZE) {
    throw new Error(`log must be ${LOG.SIZE} bytes, got ${blob.length}`);
  }

  const crcStored = u16(blob, 24);
  const crcComputed = computeLogCrc(blob);
  const out = {
    magicOk: LOG.MAGIC.every((v, i) => blob[i] === v),
    version: u16(blob, 4),
    recordSize: u16(blob, 6),
    capacity: u16(blob, 8),
    count: u16(blob, 10),
    criticalHead: u16(blob, 12),
    faultHead: u16(blob, 14),
    seq: u32(blob, 16),
    newest: u32(blob, 20),
    crcStored,
    crcComputed,
    crcOk: crcStored === crcComputed,
    resetCounter: blob[26],
    criticalCount: blob[27],
    faultCount: blob[28],
    records: [],
  };

  out.ok = out.magicOk && out.version === LOG.VERSION && out.crcOk;
  collectRing(blob, out, 'critical', 0, LOG.CRITICAL_CAPACITY,
              out.criticalHead, out.criticalCount);
  collectRing(blob, out, 'fault', LOG.FAULT_BASE_INDEX, LOG.FAULT_CAPACITY,
              out.faultHead, out.faultCount);
  return out;
}

/* The bridge RTC and journal store UTC Unix seconds.  The wire format stays
 * UTC; only the rendering uses the browser's local time zone. */
export function bridgeNow(ms = Date.now()) {
  return Math.floor(ms / 1000);
}

export function formatTime(seconds) {
  if (!Number.isFinite(seconds) || seconds < 946684800) {
    return null;
  }
  const d = new Date(seconds * 1000);
  const pad = (n) => String(n).padStart(2, '0');

  return `${d.getFullYear()}-${pad(d.getMonth() + 1)}-${pad(d.getDate())} ` +
         `${pad(d.getHours())}:${pad(d.getMinutes())}:${pad(d.getSeconds())}`;
}