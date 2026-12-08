/*
 * Register-map constants mirrored from protocol/at32f421_regs.h
 * (BRIDGE_MAP_VERSION 0x08) and src/event_log.h. Keep in sync when the map
 * changes.
 */

export const REG = {
  MAGIC: 0x00,
  VERSION: 0x01,
  FLAGS: 0x02,
  DEVICES: 0x03,
  DS18B20: 0x04,
  ERROR: 0x05,
  CYCLE_L: 0x06,
  SEQ: 0x08,
  FRAMES: 0x09,
  HEALTH: 0x0d,
  ERR_BUS: 0x0e,
  SPEED: 0x0f,
  TEMP: 0x10,
  TEMP_STATUS: 0x30,
  EEPROM: 0x40,
  EEPROM_STATUS: 0x48,
  DIAG_GATE: 0x49,
  DIAG_GATE_POS: 0x4a,
  BANK: 0x4b,
  DIAG_START: 0x4c,
  DIAG_BUS: 0x4d,
  DIAG_EARLY_NACK: 0x4e,
  DIAG_EARLY_NACK_POS: 0x4f,
  DIAG_ABORT: 0x50,
  DIAG_ABORT_POS: 0x51,
  DIAG_NACK_POS: 0x52,
  DIAG_OW_STATE: 0x5c,
  DIAG_OW_REPROG: 0x5d,
  DIAG_OW_PHASE: 0x5e,
  DIAG_OW_MGR: 0x5f,
  RTC_UNIX: 0x53,
  RTC_STATUS: 0x57,
  CMD: 0x60,
  SELECTED: 0x61,
  FAULT: 0x62,
  MAP_CRC_L: 0x63,
  MGR: 0x65,
  STALL: 0x66,
  STALL_STATE: 0x67,
  STALL_P2: 0x68,
  STALL_AVG: 0x69,
  DIAG_CRC_FFFF: 0x6c,
  DIAG_BUSY: 0x6d,
  DIAG_ACK: 0x6e,
  DIAG_REASON: 0x6f,
  SCRATCH: 0x70,
  MAX_STEP: 0x79,
  MAX_STATE: 0x7b,
  OUF_POS: 0x7c,
  OUF_PTR: 0x7d,
  EEP_START: 0x7e,
  EEP_POLL: 0x7f,
  ROMS: 0x80,
};

export const MAGIC_BYTE = 0x5a;

export const FAMILY = {
  DS18B20: 0x28,
  DS2431: 0x2d,
  DS2413: 0x3a,
};

export function familyName(family) {
  switch (family) {
    case FAMILY.DS18B20: return 'DS18B20';
    case FAMILY.DS2431: return 'DS2431';
    case FAMILY.DS2413: return 'DS2413';
    default: return `0x${family.toString(16).padStart(2, '0')}`;
  }
}

/* Byte ranges excluded from the map CRC, matching crc_skip() in
 * src/manager.c and the RP2040 tester. */
export const CRC_SKIP = [
  [REG.FLAGS, REG.FLAGS],
  [REG.SEQ, REG.SEQ],
  [REG.BANK, REG.BANK],
  [REG.FRAMES, REG.SPEED],
  [REG.CMD, REG.DIAG_REASON],
  [REG.DIAG_GATE, REG.DIAG_GATE_POS],
  [REG.DIAG_START, REG.DIAG_BUS],
  [REG.DIAG_EARLY_NACK, REG.DIAG_EARLY_NACK_POS],
  [REG.DIAG_ABORT, REG.DIAG_NACK_POS],
  [REG.DIAG_OW_STATE, REG.DIAG_OW_MGR],
  [REG.RTC_UNIX, 0x5b],
  [REG.MAX_STEP, REG.EEP_POLL],
];

export const FLAG_BITS = [
  { mask: 0x01, name: 'SEARCH_DONE' },
  { mask: 0x02, name: 'SEARCH_ERROR', bad: true },
  { mask: 0x04, name: 'BUSY' },
  { mask: 0x08, name: 'SNAPSHOT' },
  { mask: 0x10, name: 'EEPROM_OK' },
  { mask: 0x20, name: 'TEMP_ERROR', bad: true },
  { mask: 0x40, name: 'BUS_PARASITE', warn: true },
];

export const HEALTH_BITS = [
  { mask: 0x01, name: 'BUSERR', bad: true },
  { mask: 0x02, name: 'ARLOST', bad: true },
  { mask: 0x04, name: 'OUF', bad: true },
  { mask: 0x08, name: 'SDA_STUCK', bad: true },
  { mask: 0x10, name: 'RECOVERED', warn: true },
  { mask: 0x20, name: 'RECOVERY_FAILED', bad: true },
  { mask: 0x40, name: 'WDT_RESET', warn: true },
  { mask: 0x80, name: 'SW_RESET', warn: true },
];

export const MGR_STATES = [
  'search', 'convert', 'read', 'eeprom', 'publish', 'wait', 'power',
];

export const OW_STATUS = {
  0x00: 'ok',
  0x01: 'busy',
  0x02: 'no presence',
  0x03: 'crc error',
  0x04: 'param',
  0x05: 'bus error',
  0x06: 'end',
  0x07: 'timeout',
  0xff: 'no slot',
};

export const RTC_STATUS_BITS = [
  { mask: 0x01, name: 'set' },
  { mask: 0x02, name: 'valid' },
  { mask: 0x04, name: 'hext' },
  { mask: 0x08, name: 'stale', bad: true },
  { mask: 0x80, name: 'error', bad: true },
];

export const EVENT_TYPES = {
  1: 'power-on',
  2: 'wdt reset',
  3: 'software reset',
  4: 'manager stall',
  5: 'manager recovery',
  6: 'system reset',
  7: 'i2c fault',
  8: 'stall detail',
  9: 'dma detail',
};

export const EVENT_REASONS = {
  1: 'timeout',
  2: 'repeated stall',
  3: 'BUSERR',
  4: 'ARLOST',
  5: 'OUF',
};

/* Event journal header/record layout, from src/event_log.h and
 * docs/event-log.md. */
export const LOG = {
  SIZE: 256,
  HEADER_SIZE: 32,
  RECORD_SIZE: 18,
  MAGIC: [0x45, 0x54, 0x56, 0x31],
  VERSION: 2,
  CRITICAL_CAPACITY: 8,
  FAULT_CAPACITY: 4,
  FAULT_BASE_INDEX: 8,
};

export const CMD = {
  RESCAN: 1,
  REREAD_EEPROM: 2,
  CLEAR_COUNTERS: 3,
  PAUSE: 4,
  RESUME: 5,
  STALL_RESET: 7,
  CLEAR_LOG: 8,
};