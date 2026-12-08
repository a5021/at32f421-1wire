import test from 'node:test';
import assert from 'node:assert/strict';

import {
  bytesToHex, computeMapCrc, crc8Dallas, crc16Ccitt,
  decodeLog, decodeMap, formatTime, bridgeNow, hexToBytes, skipForMapCrc,
} from '../js/decode.js';
import { DemoSource } from '../js/demo.js';
import { LOG } from '../js/regmap.js';

const ASCII = new TextEncoder().encode('123456789');

test('CRC-8 Dallas matches the Maxim check vector', () => {
  assert.equal(crc8Dallas(ASCII), 0xa1);
  assert.equal(crc8Dallas(new Uint8Array(0)), 0);
});

test('CRC-16 CCITT-FALSE check value', () => {
  assert.equal(crc16Ccitt(ASCII), 0x29b1);
  assert.equal(crc16Ccitt(new Uint8Array(0)), 0xffff);
});

test('known DS18B20 ROM CRC', () => {
  const rom = new Uint8Array([0x28, 0x7f, 0x1e, 0x5b, 0x16, 0x03, 0x00, 0xfe]);

  assert.equal(crc8Dallas(rom.slice(0, 7)), 0xfe);
  assert.equal(crc8Dallas(rom), 0);
});

test('map CRC skip ranges', () => {
  for (const i of [0x02, 0x08, 0x09, 0x0f, 0x49, 0x53, 0x5b, 0x5c, 0x5d, 0x5e, 0x5f,
                   0x60, 0x6f, 0x79, 0x7f]) {
    assert.equal(skipForMapCrc(i), true, `0x${i.toString(16)} must be skipped`);
  }
  for (const i of [0x00, 0x01, 0x03, 0x10, 0x30, 0x40, 0x48, 0x70, 0x80, 0xff]) {
    assert.equal(skipForMapCrc(i), false, `0x${i.toString(16)} must be covered`);
  }
});

test('hex round trip', () => {
  const bytes = new Uint8Array([0, 1, 0x0a, 0xff, 0x5a]);

  assert.equal(bytesToHex(bytes), '00010aff5a');
  assert.deepEqual(hexToBytes('00010aff5a'), bytes);
  assert.throws(() => hexToBytes('abc'));
});

test('demo map decodes with a valid CRC', () => {
  const sample = new DemoSource().next();
  const map = decodeMap(hexToBytes(sample.map));

  assert.equal(sample.map.length, 512);
  assert.equal(map.magicOk, true);
  assert.equal(map.version, 0x08);
  assert.equal(map.mapCrc.ok, true);
  assert.equal(map.devices, 4);
  assert.equal(map.ds18b20, 3);
  assert.equal(map.frames, 48216);
  assert.equal(map.speed, 1);

  assert.throws(() => decodeMap(new Uint8Array(255)));
});

test('demo devices map ROM order to temperature slots', () => {
  const map = decodeMap(hexToBytes(new DemoSource().next().map));
  const [first, second, third, fourth] = map.sensors;

  assert.equal(map.sensors.length, 4);
  assert.equal(first.family, 0x28);
  assert.equal(first.ordinal, 0);
  assert.equal(first.romText, bytesToHex(first.rom).toUpperCase());
  assert.equal(first.romOk, true);
  assert.ok(second.romText.startsWith('2D'));
  assert.equal(second.family, 0x2d);
  assert.equal(second.ordinal, null);
  assert.equal(second.statusText, '—');
  assert.equal(third.family, 0x28);
  assert.equal(third.ordinal, 1);
  assert.equal(fourth.ordinal, 2);
  assert.ok(Math.abs(first.celsius - 21.25) < 0.1);
  assert.ok(Math.abs(third.celsius - 22.5) < 0.1);
  assert.ok(Math.abs(fourth.celsius - 19.75) < 0.1);
  assert.equal(first.celsius, first.raw / 16);
  assert.equal(first.statusText, 'ok');
  assert.equal(first.ok, true);
});

test('demo scratchpad, eeprom, manager and RTC', () => {
  const map = decodeMap(hexToBytes(new DemoSource().next().map));

  assert.equal(map.scratch.crcOk, true);
  assert.equal(map.scratch.resolution, 12);
  assert.equal(map.scratch.th, 30);
  assert.equal(map.scratch.tl, 18);
  assert.equal(map.scratch.countRemain, 12);
  assert.equal(map.scratch.countPerC, 16);
  assert.deepEqual(map.eeprom, [0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17]);
  assert.equal(map.eepromOk, true);
  assert.equal(map.selected, 0);
  assert.equal(map.mgr.stateName, 'wait');
  assert.equal(map.mgr.paused, false);
  assert.equal(map.rtc.bits.find((b) => b.name === 'valid').on, true);
  assert.equal(map.diag.maxStep, 140);
  assert.equal(map.diag.eepStart, 240);
  assert.equal(map.diag.eepPoll, 190);
});

test('a covered byte change breaks the map CRC', () => {
  const bytes = hexToBytes(new DemoSource().next().map);
  const map = decodeMap(bytes);

  assert.equal(computeMapCrc(bytes), map.mapCrc.stored);
  bytes[0x10] ^= 1;
  assert.notEqual(computeMapCrc(bytes), map.mapCrc.stored);
});

test('demo journal decodes both rings oldest-first', () => {
  const sample = new DemoSource().next();
  const log = decodeLog(hexToBytes(sample.log));

  assert.equal(sample.log.length, 512);
  assert.equal(log.magicOk, true);
  assert.equal(log.version, LOG.VERSION);
  assert.equal(log.ok, true);
  assert.equal(log.crcOk, true);
  assert.equal(log.criticalCount, 2);
  assert.equal(log.faultCount, 1);
  assert.equal(log.records.length, 3);
  assert.equal(log.newest, sample.utc - 30);

  assert.equal(log.records[0].ring, 'critical');
  assert.equal(log.records[0].type, 1);
  assert.equal(log.records[1].type, 7);
  assert.equal(log.records[1].reason, 3);
  assert.equal(log.records[1].repeats, 3);
  assert.equal(log.records[2].ring, 'fault');
  assert.equal(log.records[2].repeats, 5);
  for (const rec of log.records) {
    assert.equal(rec.crcOk, true);
    assert.ok(rec.uptime >= 300);
  }
});

test('journal CRC and record CRC catch corruption', () => {
  const blob = hexToBytes(new DemoSource().next().log);
  const good = decodeLog(blob);

  blob[LOG.HEADER_SIZE + 3] ^= 0x40;
  const bad = decodeLog(blob);

  assert.equal(bad.crcOk, false);
  assert.equal(bad.ok, false);
  assert.equal(bad.records[0].crcOk, false);
  assert.equal(good.records[0].crcOk, true);
  assert.equal(bad.crcStored, good.crcStored);
  assert.notEqual(bad.crcComputed, good.crcComputed);
});

test('journal rejects a wrong magic', () => {
  const blob = hexToBytes(new DemoSource().next().log);

  blob[0] = 0;
  assert.equal(decodeLog(blob).magicOk, false);
  assert.throws(() => decodeLog(new Uint8Array(64)));
});

test('formatTime renders stored UTC seconds in local time', () => {
  assert.equal(formatTime(0), null);
  assert.equal(formatTime(946684799), null);
  const d = new Date(1600000000 * 1000);
  const pad = (n) => String(n).padStart(2, '0');
  const local = `${d.getFullYear()}-${pad(d.getMonth() + 1)}-${pad(d.getDate())} ` +
                `${pad(d.getHours())}:${pad(d.getMinutes())}:${pad(d.getSeconds())}`;
  assert.equal(formatTime(1600000000), local);
  assert.equal(bridgeNow(0), 0);
});