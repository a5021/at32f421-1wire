/* Web Serial transport: newline-delimited text in both directions. */

export class SerialLink {
  constructor({ onLine, onState }) {
    this.onLine = onLine;
    this.onState = onState;
    this.port = null;
    this.reader = null;
    this.writer = null;
    this.decoder = new TextDecoder();
    this.buffer = '';
    this.closing = false;
  }

  static supported() {
    return typeof navigator !== 'undefined' && 'serial' in navigator;
  }

  async connect() {
    if (!SerialLink.supported()) {
      throw new Error('Web Serial is not available in this browser');
    }
    if (this.port !== null) {
      throw new Error('already connected');
    }
    /* A port the user granted earlier opens without the chooser, which keeps
     * reconnects working even where the dialog is flaky. */
    const known = await navigator.serial.getPorts().catch(() => []);
    const granted = known.length === 1 ? known[0] : null;
    let port = granted ?? await navigator.serial.requestPort();

    try {
      await this.openPort(port);
    } catch (err) {
      if (granted === null) {
        throw err;
      }
      port = await navigator.serial.requestPort();
      await this.openPort(port);
    }
  }

  async openPort(port) {
    this.port = port;
    try {
      await port.open({ baudRate: 115200 });
    } catch (err) {
      this.port = null;
      throw err;
    }
    this.reader = this.port.readable.getReader();
    this.writer = this.port.writable.getWriter();
    this.closing = false;
    this.buffer = '';
    this.onState('open');
    this.pump();
  }

  async pump() {
    try {
      for (;;) {
        const { value, done } = await this.reader.read();

        if (done) {
          break;
        }
        this.buffer += this.decoder.decode(value, { stream: true });
        let index;

        while ((index = this.buffer.indexOf('\n')) >= 0) {
          let line = this.buffer.slice(0, index);

          this.buffer = this.buffer.slice(index + 1);
          if (line.endsWith('\r')) {
            line = line.slice(0, -1);
          }
          this.onLine(line);
        }
      }
    } catch (err) {
      if (!this.closing) {
        this.onState('error', err instanceof Error ? err.message : String(err));
      }
    } finally {
      if (!this.closing) {
        this.onState('closed');
      }
    }
  }

  async send(text) {
    if (this.writer === null) {
      return false;
    }
    await this.writer.write(new TextEncoder().encode(text + '\n'));
    return true;
  }

  async close() {
    this.closing = true;
    try {
      await this.reader?.cancel();
    } catch {
      /* reader already gone */
    }
    try {
      this.reader?.releaseLock();
    } catch {
      /* already released */
    }
    this.reader = null;
    try {
      this.writer?.releaseLock();
    } catch {
      /* already released */
    }
    this.writer = null;
    try {
      await this.port?.close();
    } catch {
      /* port already closed */
    }
    this.port = null;
    this.onState('closed');
  }
}