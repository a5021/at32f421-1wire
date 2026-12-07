/* Synthetic samples for the dashboard demo mode. The blobs are real 256-byte
 * map and journal images with valid CRCs, so the demo exercises the same
 * decoder as hardware. */

import { REG, LOG, FAMILY } from './regmap.js';
import {
  bridgeNow, bytesToHex, computeLogCrc, computeMapCrc, computeRecordCrc, crc8Dallas,
} from './decode.js';

function makeRom(family, serial) {
  const rom = new Uint8Array(8);

  rom[0] = family;
  for (let i = 0; i < serial.length; i++) {
    rom[1 + i] = serial[i];
  }
  rom[7] = crc8Dallas(rom.slice(0, 7));
  return rom;
}

function put16(bytes, off, value) {
  bytes[off] = value & 0xff;
  bytes[off + 1] = (value >> 8) & 0xff;
}

function put32(bytes, off, value) {
  bytes[off] = value & 0xff;
  bytes[off + 1] = (value >> 8) & 0xff;
  bytes[off + 2] = (value >> 16) & 0xff;
  bytes[off + 3] = (value >> 24) & 0xff;
}

export class DemoSource {
  constructor() {
    this.tickIndex = 0;
    this.cycle = 120;
    this.seq = 40;
    this.frames = 48213;
    this.utc = bridgeNow();
    this.temps = [21.25, 22.5, 19.75];
    this.roms = [
      makeRom(FAMILY.DS18B20, [0x11, 0x22, 0x33, 0x44, 0x55, 0x01]),
      makeRom(FAMILY.DS2431, [0xa1, 0xb2, 0xc3, 0xd4, 0xe5, 0x66]),
      makeRom(FAMILY.DS18B20, [0x77, 0x88, 0x99, 0xaa, 0xbb, 0x02]),
      makeRom(FAMILY.DS18B20, [0xcc, 0xdd, 0xee, 0x12, 0x34, 0x03]),
    ];
    this.log = this.buildLog();
  }

  next() {
    this.tickIndex++;
    this.cycle = (this.cycle + 1) & 0xffff;
    this.seq = (this.seq + 2) & 0xff;
    this.frames = (this.frames + 3) >>> 0;
    this.temps = this.temps.map((t, i) =>
      t + (Math.sin(this.tickIndex / 20 + i * 1.7) * 0.06) +
      ((i === 1) ? 0.002 : 0));

    const map = this.buildMap();

    return {
      viz: 1,
      t: this.tickIndex * 250,
      hz: 4,
      khz: 400,
      utc: this.utc + Math.floor(this.tickIndex / 4),
      rst: 0x07,
      map: bytesToHex(map),
      log: bytesToHex(this.log),
      lage: 0,
    };
  }

  buildMap() {
    const map = new Uint8Array(256);

    map[REG.MAGIC] = 0x5a;
    map[REG.VERSION] = 0x08;
    map[REG.FLAGS] = 0x01 | 0x08 | 0x10;   /* search done, snapshot, eeprom ok */
    map[REG.DEVICES] = this.roms.length;
    map[REG.DS18B20] = 3;
    map[REG.ERROR] = 0;
    put16(map, REG.CYCLE_L, this.cycle);
    map[REG.SEQ] = this.seq;
    put32(map, REG.FRAMES, this.frames);
    map[REG.SPEED] = 1;

    for (let i = 0; i < this.temps.length; i++) {
      put16(map, REG.TEMP + 2 * i, Math.round(this.temps[i] * 16) & 0xffff);
      map[REG.TEMP_STATUS + i] = 0;
    }
    for (let i = 0; i < 8; i++) {
      map[REG.EEPROM + i] = 0x10 + i;
    }
    map[REG.EEPROM_STATUS] = 0;

    const scratch = map.subarray(REG.SCRATCH, REG.SCRATCH + 9);

    put16(scratch, 0, Math.round(this.temps[0] * 16) & 0xffff);
    scratch[2] = 30;               /* TH  */
    scratch[3] = 18;               /* TL  */
    scratch[4] = 0x7f;             /* 12-bit, non-blocking */
    scratch[5] = 0xff;
    scratch[6] = 0x0c;
    scratch[7] = 0x10;
    scratch[8] = crc8Dallas(scratch.slice(0, 8));

    map[REG.SELECTED] = 0;
    map[REG.MGR] = 5;              /* wait */
    map[REG.STALL] = 4;
    map[REG.STALL_STATE] = 5;
    map[REG.STALL_P2] = 4;
    map[REG.STALL_AVG] = 3;
    map[REG.STALL_AVG + 1] = 4;
    map[REG.STALL_AVG + 2] = 3;
    map[REG.MAX_STATE] = 4;
    put16(map, REG.MAX_STEP, 140);
    map[REG.EEP_START] = 240;
    map[REG.EEP_POLL] = 190;

    for (let i = 0; i < this.roms.length; i++) {
      map.set(this.roms[i], REG.ROMS + 8 * i);
    }

    put32(map, REG.RTC_UNIX, this.utc + Math.floor(this.tickIndex / 4));
    map[REG.RTC_STATUS] = 0x07;    /* set, valid, hext stable */

    put16(map, REG.MAP_CRC_L, computeMapCrc(map));
    return map;
  }

  buildLog() {
    const blob = new Uint8Array(LOG.SIZE);

    blob.set(LOG.MAGIC, 0);
    put16(blob, 4, LOG.VERSION);
    put16(blob, 6, LOG.RECORD_SIZE);
    put16(blob, 8, LOG.CRITICAL_CAPACITY + LOG.FAULT_CAPACITY);
    put16(blob, 10, 3);
    put16(blob, 12, 2);            /* critical head */
    put16(blob, 14, 1);            /* fault head */
    put32(blob, 16, 3);            /* sequence */
    put32(blob, 20, this.utc - 30);

    writeRecord(blob, 0, this.utc - 300, 300, 1, 0, 0, 0, 0, 0);
    writeRecord(blob, 1, this.utc - 30, 330, 7, 5, 3, 0, 12, 3);
    writeRecord(blob, 8, this.utc - 60, 300, 7, 4, 3, 0, 11, 5);

    blob[26] = 0;                  /* manager reset-loop counter */
    blob[27] = 2;                  /* critical count */
    blob[28] = 1;                  /* fault count */
    put16(blob, 24, computeLogCrc(blob));
    return blob;
  }
}

function writeRecord(blob, index, utc, uptime, type, state, reason, reset,
                     cycle, repeats) {
  const off = LOG.HEADER_SIZE + index * LOG.RECORD_SIZE;
  const rec = blob.subarray(off, off + LOG.RECORD_SIZE);

  put32(rec, 0, utc);
  put32(rec, 4, uptime);
  rec[8] = type;
  rec[9] = state;
  rec[10] = reason;
  rec[11] = reset;
  put16(rec, 12, cycle);
  put16(rec, 14, repeats);
  put16(rec, 16, computeRecordCrc(rec));
}