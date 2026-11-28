/* Page controller: Web Serial link, tester command sequencing and demo mode.
 *
 * The RP2040 tester owns the I2C link, so every action (rescan, pause, RTC
 * sync) is a tester command. While `viz` streams, the tester drains all input
 * and only reacts to 'q'/ESC/Ctrl-C, so a command is queued, preceded by a
 * 'q', and sent once the stream reports its bye line. Streaming then restarts
 * on its own. The line editor may echo bytes before the prompt, so a leading
 * "> " is stripped from incoming lines. */

import { SerialLink } from './serial.js';
import { DemoSource } from './demo.js';
import { decodeLog, decodeMap, hexToBytes, bridgeNow } from './decode.js';
import { Ui } from './ui.js';

const ANSI_RE = /\x1b\[[0-9;?]*[A-Za-z]|\x1b\][^\x07]*\x07/g;
const SAMPLE_TIMEOUT_MS = 5000;
const START_RETRY_MS = 4000;
const BOOT_GRACE_MS = 1500;
const STOP_TIMEOUT_MS = 1500;
const ACTION_GAP_MS = 250;
const BYE_GAP_MS = 150;

class App {
  constructor() {
    this.hz = 4;
    this.mode = 'off';
    this.state = 'idle';
    this.connecting = false;
    this.link = null;
    this.demo = null;
    this.demoTimer = null;
    this.actionTimer = null;
    this.stopTimer = null;
    this.queue = [];
    this.lastMap = null;
    this.lastRxAt = 0;
    this.lastSampleAt = 0;
    this.startedAt = 0;
    this.connectAt = 0;
    this.warned = { magic: false, mapCrc: false, logCrc: false };

    this.ui = new Ui({
      onConnect: () => this.toggleConnect(),
      onDemo: () => this.toggleDemo(),
      onSync: () => this.syncRtc(),
      onRescan: () => this.sendCommand('cmd 1'),
      onPause: () => this.togglePause(),
      onHz: (hz) => this.setHz(hz),
      onSelect: (n) => this.sendCommand(`select ${n}`),
    });

    this.ui.setConnectLabel(false);
    this.ui.setLink('', 'offline');
    this.ui.setHz(this.hz);
    if (!SerialLink.supported()) {
      this.ui.banner('Web Serial is not available here. Open the page in Chrome or Edge ' +
        'over http://localhost or https. Demo mode works without it.', true);
    } else if (window.location.protocol === 'file:') {
      this.ui.banner('Opened from the filesystem: the port chooser will not grant access ' +
        'to this origin. Serve the folder instead: python -m http.server 8765, then open ' +
        'http://127.0.0.1:8765/.');
    } else if (/\bElectron\/|Qoder\//i.test(navigator.userAgent)) {
      this.ui.banner('This embedded browser exposes Web Serial but cannot show the system ' +
        'port chooser, so Connect will fail. Serve the folder and open ' +
        'http://127.0.0.1:8765/ in Chrome or Edge. Demo mode works here.');
    }
    this.watchdog = setInterval(() => this.tick(), 2000);
  }

  now() {
    return Date.now();
  }

  isActive() {
    return this.state === 'streaming' || this.state === 'starting';
  }

  async toggleConnect() {
    if (this.mode === 'serial') {
      await this.disconnect();
      return;
    }
    if (this.mode === 'demo') {
      this.stopDemo();
    }
    await this.connect();
  }

  async connect() {
    if (this.connecting) {
      return;
    }
    this.connecting = true;
    this.ui.setConnecting(true);
    this.ui.clearData();
    try {
      const link = new SerialLink({
        onLine: (line) => this.onLine(line),
        onState: (state, err) => this.onLinkState(state, err),
      });

      await link.connect();
      this.link = link;
      this.mode = 'serial';
      this.state = 'boot';
      this.queue = [];
      this.connectAt = this.now();
      this.lastRxAt = this.connectAt;
      this.ui.setLink('on', 'serial');
      this.ui.setConnectLabel(true);
      this.ui.banner('');
      this.ui.log('serial port open at 115200 baud');
      this.write(`T${bridgeNow()}`);
    } catch (err) {
      this.mode = 'off';
      this.state = 'idle';
      this.link = null;
      this.ui.setConnectLabel(false);
      if (err?.name === 'NotFoundError') {
        this.ui.setLink('', 'offline');
        this.ui.banner('The serial port chooser returned no port. Open this page in ' +
          'Chrome or Edge at http://127.0.0.1:8765/ (embedded previews and file:// ' +
          'origins never show it). If the chooser did open but listed nothing, check ' +
          'that the Pico runs the tester firmware and appears as a USB serial (COM) ' +
          'device.');
        this.ui.log('no serial port selected');
        return;
      }
      if (err?.name === 'SecurityError' || err?.name === 'NotAllowedError') {
        this.ui.setLink('', 'blocked');
        this.ui.banner('Serial access is blocked. Serve the page from http://localhost or ' +
          'https, keep it focused and allow the port.', true);
        this.ui.log(`serial permission denied: ${err.message ?? err}`);
        return;
      }
      this.ui.setLink('err', 'error');
      this.ui.banner(`Serial connect failed: ${err.message ?? err}`, true);
      this.ui.log(`connect failed: ${err.message ?? err}`);
    } finally {
      this.connecting = false;
      this.ui.setConnecting(false);
    }
  }

  async disconnect() {
    const link = this.link;

    this.mode = 'off';
    this.state = 'idle';
    this.queue = [];
    this.link = null;
    this.clearSerialTimers();
    this.ui.setConnectLabel(false);
    this.ui.setLink('', 'offline');
    this.ui.banner('');
    if (link) {
      await link.close().catch(() => {});
    }
    this.ui.log('serial port closed');
  }

  clearSerialTimers() {
    clearTimeout(this.actionTimer);
    clearTimeout(this.stopTimer);
    this.actionTimer = null;
    this.stopTimer = null;
  }

  onLinkState(state, err) {
    if (state === 'error') {
      this.ui.log(`serial error: ${err}`);
      this.ui.setLink('err', 'error');
      return;
    }
    if (state === 'closed' && this.mode === 'serial') {
      this.mode = 'off';
      this.state = 'idle';
      this.link = null;
      this.queue = [];
      this.clearSerialTimers();
      this.ui.setConnectLabel(false);
      this.ui.setLink('', 'closed');
      this.ui.banner('Serial link lost. Click Connect to resume.', true);
      this.ui.log('serial link lost');
    }
  }

  toggleDemo() {
    if (this.mode === 'demo') {
      this.stopDemo();
      return;
    }
    if (this.mode === 'serial') {
      this.disconnect().then(() => this.startDemo());
      return;
    }
    this.startDemo();
  }

  startDemo() {
    this.stopDemoTimer();
    this.mode = 'demo';
    this.demo = new DemoSource();
    this.ui.clearData();
    this.ui.setDemoActive(true);
    this.ui.setLink('demo', 'demo');
    this.ui.banner('Demo mode: samples are synthetic and generated in this page.');
    this.ui.log('demo started');
    this.demoTimer = setInterval(() => this.sampleDemo(), 1000 / this.hz);
    this.sampleDemo();
  }

  stopDemoTimer() {
    if (this.demoTimer !== null) {
      clearInterval(this.demoTimer);
      this.demoTimer = null;
    }
  }

  stopDemo() {
    this.stopDemoTimer();
    this.demo = null;
    if (this.mode === 'demo') {
      this.mode = 'off';
      this.state = 'idle';
      this.ui.setDemoActive(false);
      this.ui.setLink('', 'offline');
      this.ui.banner('');
      this.ui.log('demo stopped');
    }
  }

  sampleDemo() {
    if (this.mode === 'demo' && this.demo) {
      this.handleSample(this.demo.next());
    }
  }

  setHz(hz) {
    if (!Number.isFinite(hz) || hz <= 0) {
      return;
    }
    this.hz = Math.min(10, Math.max(1, Math.round(hz)));
    if (this.mode === 'demo') {
      this.stopDemoTimer();
      this.demoTimer = setInterval(() => this.sampleDemo(), 1000 / this.hz);
      return;
    }
    if (this.mode === 'serial' && this.isActive()) {
      this.requestStop();
    }
  }

  syncRtc() {
    const epoch = bridgeNow();

    if (this.mode === 'demo') {
      this.demo.utc = epoch;
      this.ui.log(`demo: RTC set to ${epoch}`);
      return;
    }
    this.sendCommand(`rtcset ${epoch}`);
  }

  togglePause() {
    if (!this.lastMap) {
      this.ui.log('no bridge data yet');
      return;
    }
    this.sendCommand(this.lastMap.mgr.paused ? 'cmd 5' : 'cmd 4');
  }

  sendCommand(cmd) {
    if (this.mode === 'demo') {
      this.ui.log(`demo: "${cmd}" not sent`);
      return;
    }
    if (this.mode !== 'serial') {
      this.ui.log('not connected');
      return;
    }
    this.queue.push(cmd);
    if (this.isActive() || this.state === 'stopping') {
      if (this.state !== 'stopping') {
        this.requestStop();
      }
      return;
    }
    this.pumpActions();
  }

  requestStop() {
    if (!this.isActive()) {
      if (this.state !== 'stopping') {
        this.pumpActions();
      }
      return;
    }
    this.state = 'stopping';
    this.write('q');
    clearTimeout(this.stopTimer);
    this.stopTimer = setTimeout(() => {
      this.ui.log('viz stop timeout, continuing');
      this.state = 'idle';
      this.pumpActions();
    }, STOP_TIMEOUT_MS);
  }

  pumpActions() {
    if (this.mode !== 'serial') {
      return;
    }
    clearTimeout(this.actionTimer);
    if (this.queue.length === 0) {
      this.startStream();
      return;
    }
    const cmd = this.queue.shift();

    this.write(cmd);
    this.state = 'acting';
    this.actionTimer = setTimeout(() => this.pumpActions(), ACTION_GAP_MS);
  }

  startStream() {
    if (this.mode !== 'serial' || this.isActive()) {
      return;
    }
    clearTimeout(this.stopTimer);
    this.state = 'starting';
    this.startedAt = this.now();
    this.write(`viz ${this.hz}`);
  }

  write(text) {
    if (!this.link) {
      return;
    }
    this.link.send(text).then(() => {
      this.ui.log(`> ${text}`);
    }).catch((err) => {
      this.ui.log(`write failed: ${err.message ?? err}`);
    });
  }

  onLine(raw) {
    let line = raw.replace(ANSI_RE, '').replace(/\r/g, '').trimEnd();

    this.lastRxAt = this.now();
    if (line === '' || line === '>') {
      return;
    }
    if (line.startsWith('> ')) {
      line = line.slice(2);
    }
    if (line.startsWith('TIME?')) {
      this.write(`T${bridgeNow()}`);
      this.ui.log('answered TIME?');
      return;
    }
    if (line.startsWith('{')) {
      this.onJson(line);
      return;
    }
    if (line.startsWith('viz ') && line.includes(' Hz')) {
      this.ui.log(line);
      if (this.state === 'starting') {
        this.state = 'streaming';
        this.lastSampleAt = this.now();
      }
      return;
    }
    this.ui.log(line);
  }

  onJson(line) {
    let msg;

    try {
      msg = JSON.parse(line);
    } catch {
      this.ui.log(`bad json: ${line.slice(0, 80)}`);
      return;
    }
    if (msg.viz !== 1) {
      this.ui.log(`json: ${line.slice(0, 120)}`);
      return;
    }
    if (msg.bye) {
      clearTimeout(this.stopTimer);
      this.state = 'idle';
      this.ui.log('viz stopped');
      setTimeout(() => this.pumpActions(), BYE_GAP_MS);
      return;
    }
    if (msg.err) {
      this.ui.log(`viz error: ${msg.err}`);
      return;
    }
    if (this.state !== 'stopping') {
      this.state = 'streaming';
    }
    this.lastSampleAt = this.now();
    this.handleSample(msg);
  }

  tick() {
    if (this.mode !== 'serial') {
      return;
    }
    const now = this.now();

    if (this.state === 'boot') {
      if (now - this.connectAt > BOOT_GRACE_MS) {
        this.startStream();
      }
      return;
    }
    if (this.state === 'starting' && now - this.startedAt > START_RETRY_MS) {
      this.ui.log('viz did not start, retrying');
      this.startedAt = now;
      this.write(`viz ${this.hz}`);
      return;
    }
    if (this.state === 'streaming' && now - this.lastSampleAt > SAMPLE_TIMEOUT_MS) {
      this.ui.log('no samples for 5 s, restarting stream');
      this.requestStop();
    }
  }

  handleSample(msg) {
    let raw;
    let map;

    try {
      raw = hexToBytes(msg.map);
      map = decodeMap(raw);
    } catch (err) {
      this.ui.log(`map decode failed: ${err.message}`);
      return;
    }

    let journal = null;

    if (msg.log) {
      try {
        journal = decodeLog(hexToBytes(msg.log));
      } catch (err) {
        this.ui.log(`log decode failed: ${err.message}`);
      }
    }

    this.lastMap = map;
    if (this.mode === 'serial') {
      this.ui.banner(map.magicOk ? '' : 'Map magic mismatch: this does not look like ' +
        'the current bridge firmware.', !map.magicOk);
    }
    if (!map.magicOk && !this.warned.magic) {
      this.ui.log('map magic mismatch');
    }
    this.warned.magic = !map.magicOk;

    const mapCrcBad = !map.mapCrc.ok;

    if (mapCrcBad && !this.warned.mapCrc) {
      this.ui.log('map CRC mismatch (live registers may be changing)');
    }
    this.warned.mapCrc = mapCrcBad;

    if (journal) {
      const logCrcBad = !journal.ok;

      if (logCrcBad && !this.warned.logCrc) {
        this.ui.log('journal CRC or header mismatch');
      }
      this.warned.logCrc = logCrcBad;
    }
    this.ui.renderSample(msg, map, journal, raw);
  }
}

window.addEventListener('DOMContentLoaded', () => {
  window.app = new App();
});