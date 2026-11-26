# ModbusSerial 2.0.6 vs ModbusRTU 0.1.0

Function-by-function comparison between the original library (`ModbusSerial.cpp` / `.h` from Modbus-Serial 2.0.6) and the non-blocking version (`ModbusRTU.cpp` / `.h`).
Lines starting with `-` are removed, `+` are added, the rest is unchanged. Whitespace-only changes (trailing spaces on empty lines) and the class rename are left out to keep the diffs readable.

## Overview

| Function | Change | Why |
|---|---|---|
| Constructor | New members initialised | Receive buffer, timing and RS485 state |
| `config()` | `m_t15` removed, `m_tChar` added, state reset | End of frame now uses t3.5; character time needed for RS485 |
| `task()` | Rewritten | No more waiting: collect bytes, return, process the frame later |
| `processFrame()` | New (code moved out of `task()`) | Copies the buffer to `_frame` and runs the original receive/reply logic |
| `receive()` | Unchanged | |
| `beginTransmit()` | New | DE pin high, without `delay(1)` |
| `endTransmit()` | New | Schedules releasing the DE pin instead of waiting for it |
| `send()` | `flush()` and delays removed | The UART sends the bytes by interrupt |
| `sendPDU()` | `flush()` and delays removed | Same |
| `reportServerId()`, `calcCrc()`, `setSlaveId()`, `getSlaveId()` | Unchanged | |
| `isTransmitting()` | New (header) | Lets the sketch see if the RS485 driver is still enabled |

## Blocking time per request (115200 baud, estimated)

| Step | ModbusSerial | ModbusRTU |
|---|---|---|
| Waiting for the end of the frame inside `task()` | 0.75 - 1.5 ms (`delayMicroseconds(750)` loop) | 0 (checked on every call with `micros()`) |
| Sending the reply | ~1.8 ms for 19 bytes (`flush()`) | ~0 (copied into the 64 byte TX buffer) |
| After sending | 1.75 ms (`delayMicroseconds(1750)`) | 0 |
| RS485 only, before sending | 1 ms (`delay(1)`) | 0 |
| **Total** | **~4.5 ms** | **< 0.2 ms** (processing the request only) |

The reply leaves ~1 ms later than before, because the end of the frame is now detected after t3.5 (1.75 ms) of silence instead of t1.5 (0.75 ms). This is what the Modbus specification requires, and the time is no longer spent inside `task()`.

---

## Header (`ModbusRTU.h`)

```diff
+#ifndef MODBUSRTU_RX_BUFFER_SIZE
+#define MODBUSRTU_RX_BUFFER_SIZE 128
+#endif
```
Size of the new receive buffer. Can be changed by defining it before the include.

```diff
-class ModbusSerial : public Modbus {
+class ModbusRTU : public Modbus {
   public:
-    ModbusSerial (Stream & port, byte slaveId, int txenPin = -1);
+    ModbusRTU (Stream & port, byte slaveId, int txenPin = -1);
     void config (unsigned long baud);
     void task();
     void setSlaveId (byte slaveId);
     byte getSlaveId();
+    bool isTransmitting() const { return m_transmitting; }
     static const byte BroadcastAddress = 0;

   protected:
     bool receive (byte * frame);
     bool sendPDU (byte * pduframe);
     bool send (byte * frame);
     void reportServerId();

   private:
     Stream * m_stream;
     int   m_txenPin;
     byte  m_slaveId;

-    unsigned int m_t15; // inter character time out (us)
-    unsigned int m_t35; // frame delay  (us)
+    unsigned int m_t35;      // frame delay (us)
+    unsigned int m_tChar;    // time to send one character (us)
+
+    // receive state
+    byte  m_rxBuf[MODBUSRTU_RX_BUFFER_SIZE];
+    unsigned int m_rxLen;    // bytes received for the current frame
+    bool  m_rxOverflow;      // frame longer than the buffer, it will be dropped
+    unsigned long m_rxLastUs;  // micros() of the last received byte
+
+    // transmit state (RS485 only)
+    bool  m_transmitting;
+    unsigned long m_txStartUs;
+    unsigned long m_txDurationUs;
+
+    void processFrame();
+    void beginTransmit();
+    void endTransmit (unsigned int bytes);

   private:
     word calcCrc (byte address, byte * pduframe, byte pdulen);
 };
```
The public API stays the same apart from the class name, so a sketch only needs the include and the type changed. The new members hold the state that the old version kept on the stack while it was waiting: how many bytes arrived and when the last one came in (receive), and when the RS485 driver can be released (transmit). This is what costs the extra ~144 bytes of RAM.

---

## Constructor

```diff
 ModbusRTU::ModbusRTU (Stream & port, byte slaveId, int txenPin) :
-  m_stream(&port), m_txenPin(txenPin), m_slaveId(slaveId)
+  m_stream (&port), m_txenPin (txenPin), m_slaveId (slaveId),
+  m_t35 (1750), m_tChar (96),
+  m_rxLen (0), m_rxOverflow (false), m_rxLastUs (0),
+  m_transmitting (false), m_txStartUs (0), m_txDurationUs (0)
 {}
```
All the new members start in a known state. The original left `m_t15` / `m_t35` uninitialised until `config()` was called.

---

## `config()`

```diff
 void ModbusRTU::config (unsigned long baud) {
   if (m_txenPin >= 0) {
     pinMode (m_txenPin, OUTPUT);
     digitalWrite (m_txenPin, LOW);
   }

+  // 1 character = 11 bits (start, 8 data, parity or 2nd stop, stop), rounded up
+  m_tChar = (11000000UL + baud - 1) / baud;
+
   if (baud > 19200) {
-    m_t15 = 750;
-    m_t35 = 1750;
+    m_t35 = 1750;   // fixed by the standard above 19200 baud
   }
   else {
-    m_t15 = 16500000UL / baud; // 1T * 1.5 = T1.5, 1T = 11 bits
     m_t35 = 38500000UL / baud; // 1T * 3.5 = T3.5, 1T = 11 bits
   }
+
+  m_rxLen = 0;
+  m_rxOverflow = false;
+  m_transmitting = false;
 }
```
* `m_t15` was only used by the waiting loop in `task()`, which is gone.
* `m_tChar` is the time for one character: 96 µs at 115200 baud. It is used to know when the last byte of a reply has left the UART (RS485 only).
* Calling `config()` again starts from a clean receive state.

---

## `task()`

This is the main change.

```diff
 void ModbusRTU::task() {
-  _len = 0;
-
-  while ( m_stream->available() > _len) {
-    _len = m_stream->available();
-    delayMicroseconds (m_t15);
-  }
-
-  if (_len == 0) {
-    return;
-  }
-
-  byte i;
-  _frame = (byte*) malloc (_len);
-
-  for (i = 0 ; i < _len ; i++) {
-    _frame[i] = m_stream->read();
-  }
-
-  if (receive (_frame)) {
-    if (_reply == MB_REPLY_NORMAL) {
-      sendPDU (_frame);
-    }
-    else if (_reply == MB_REPLY_ECHO) {
-      send (_frame);
-    }
-  }
-
-  free (_frame);
-  _len = 0;
+
+  // RS485: keep the driver enabled until the last byte has left the UART,
+  // and drop anything received meanwhile (local echo)
+  if (m_transmitting) {
+    while (m_stream->available() > 0) {
+      m_stream->read();
+    }
+    if ( (unsigned long) (micros() - m_txStartUs) < m_txDurationUs) {
+      return;
+    }
+    digitalWrite (m_txenPin, LOW);
+    m_transmitting = false;
+    return;
+  }
+
+  // Collect the bytes that arrived since the last call
+  bool received = false;
+  while (m_stream->available() > 0) {
+    int b = m_stream->read();
+    if (b < 0) {
+      break;
+    }
+    if (m_rxLen < MODBUSRTU_RX_BUFFER_SIZE) {
+      m_rxBuf[m_rxLen++] = (byte) b;
+    }
+    else {
+      m_rxOverflow = true;
+    }
+    received = true;
+  }
+
+  if (received) {
+    m_rxLastUs = micros();
+    return;   // the frame may not be complete yet
+  }
+
+  // The frame is complete once the line has been silent for t3.5
+  if (m_rxLen == 0 || (unsigned long) (micros() - m_rxLastUs) < m_t35) {
+    return;
+  }
+
+  processFrame();
 }
```

**Old behaviour:** as soon as one byte is in the serial buffer, `task()` stays in the `while` loop. Every 750 µs it checks if more bytes arrived, and only leaves once a check finds no new byte. Then it processes the frame and sends the reply in the same call. Everything happens in one call, and the sketch is stopped the whole time.

**New behaviour:** `task()` works like a small state machine that is advanced on every call:
1. **Sending (RS485 only):** if a reply is still going out, wait for it to finish by checking the time, then release the DE pin. Return either way.
2. **Receiving:** move every byte that is available into `m_rxBuf` and remember the time with `micros()`. If anything arrived, return, since more bytes may follow.
3. **End of frame:** if nothing arrived in this call, and the last byte came in more than t3.5 ago, the frame is complete, so call `processFrame()`. Otherwise return.

`(unsigned long)(micros() - start) < duration` still works when `micros()` overflows (every ~70 minutes), because the subtraction is done in unsigned arithmetic.

---

## `processFrame()` (new)

```diff
+void ModbusRTU::processFrame() {
+  unsigned int len = m_rxLen;
+  bool overflow = m_rxOverflow;
+
+  m_rxLen = 0;
+  m_rxOverflow = false;
+
+  // address + function code + CRC is the shortest valid frame,
+  // and _len is a byte in the base class
+  if (overflow || len < 4 || len > 255) {
+    return;
+  }
+
+  // The base class reallocates _frame for the reply, so it has to be on the heap
+  _len = (byte) len;
+  _frame = (byte *) malloc (_len);
+  if (!_frame) {
+    _len = 0;
+    return;
+  }
+  memcpy (_frame, m_rxBuf, _len);
+
+  if (receive (_frame)) {
+    if (_reply == MB_REPLY_NORMAL) {
+      sendPDU (_frame);
+    }
+    else if (_reply == MB_REPLY_ECHO) {
+      send (_frame);
+    }
+  }
+
+  free (_frame);
+  _frame = 0;
+  _len = 0;
+}
```
The second half is the original code from `task()`, moved here unchanged. The differences are at the start:
* The frame comes from `m_rxBuf` instead of being read from the serial port.
* Frames that overflowed the buffer, or are shorter than 4 bytes, are dropped. The original would call `receive()` on a 1-3 byte frame and read `frame[_len - 2]` outside the buffer.
* `_frame` still has to be allocated with `malloc()`. `receivePDU()` in Modbus-Arduino builds the reply with `realloc(_frame, ...)`, which only works on heap memory, so `m_rxBuf` can't be passed directly.
* `malloc()` failing is checked now.
* `_frame` is set back to 0 after `free()`, so a stale pointer is never left behind.

---

## `receive()`

Unchanged. It checks the slave address and the CRC, passes the PDU to `receivePDU()` in the base class, and turns off the reply for broadcasts.

---

## `beginTransmit()` / `endTransmit()` (new)

```diff
+void ModbusRTU::beginTransmit() {
+  if (m_txenPin >= 0) {
+    digitalWrite (m_txenPin, HIGH);
+  }
+}
+
+void ModbusRTU::endTransmit (unsigned int bytes) {
+  if (m_txenPin < 0) {
+    return;   // nothing to release, the UART sends the rest by interrupt
+  }
+
+  // write() only blocks while the TX buffer (64 bytes on AVR) is full, so at
+  // most ~64 characters are still waiting here. +1 character as margin for the
+  // byte in the shift register.
+  if (bytes > 64) {
+    bytes = 64;
+  }
+  m_txDurationUs = (unsigned long) (bytes + 1) * m_tChar;
+  m_txStartUs = micros();
+  m_transmitting = true;
+}
```
These replace the identical DE pin code that was duplicated in `send()` and `sendPDU()`.
* `beginTransmit()` sets DE without the `delay(1)`. RS485 transceivers switch in well under a microsecond.
* `endTransmit()` doesn't wait for the bytes to go out. It calculates how long they will take (bytes x 96 µs at 115200) and lets `task()` release the pin once that time has passed.
* Without RS485 (your setup, USB serial), both do nothing.

---

## `send()`

Used for replies that echo the request (write single coil / register).

```diff
 bool ModbusRTU::send (byte* frame) {
-  byte i;
-
-  if (m_txenPin >= 0) {
-    digitalWrite (m_txenPin, HIGH);
-    delay (1);
-  }
-
-  for (i = 0 ; i < _len ; i++) {
-    m_stream->write (frame[i]);
-  }
-
-  m_stream->flush();
-  delayMicroseconds (m_t35);
-
-  if (m_txenPin >= 0) {
-    digitalWrite (m_txenPin, LOW);
-  }
+  beginTransmit();
+
+  m_stream->write (frame, _len);
+
+  endTransmit (_len);
   return true;
 }
```
* `flush()` waited until the last byte was physically sent (~0.8 ms for an 8 byte echo). It's not needed: the bytes are already in the TX buffer and the UART interrupt sends them in the background.
* `delayMicroseconds(m_t35)` kept the slave silent for t3.5 after its own reply. That gap is between the slave's reply and the master's next request, so it's the master's job to respect it, not the slave's.
* The byte-by-byte loop is replaced with `write(buffer, length)`, which does the same.

---

## `sendPDU()`

Used for all other replies (reads, write multiple, exceptions).

```diff
 bool ModbusRTU::sendPDU (byte* pduframe) {
-  if (m_txenPin >= 0) {
-    digitalWrite (m_txenPin, HIGH);
-    delay (1);
-  }
+  beginTransmit();

   //Send slaveId
   m_stream->write (m_slaveId);

   //Send PDU
-  byte i;
-  for (i = 0 ; i < _len ; i++) {
-    m_stream->write (pduframe[i]);
-  }
+  m_stream->write (pduframe, _len);

   //Send CRC
   word crc = calcCrc (m_slaveId, _frame, _len);
   m_stream->write (crc >> 8);
   m_stream->write (crc & 0xFF);

-  m_stream->flush();
-  delayMicroseconds (m_t35);
-
-  if (m_txenPin >= 0) {
-    digitalWrite (m_txenPin, LOW);
-  }
+  endTransmit (_len + 3);
   return true;
 }
```
Same changes as `send()`. `_len + 3` counts the slave ID and the 2 CRC bytes around the PDU.

---

## Unchanged

`setSlaveId()`, `getSlaveId()`, `receive()`, `reportServerId()`, `calcCrc()` and the CRC tables are the same as in the original. `setSlaveId()` / `getSlaveId()` only moved below `task()` in the file.

Still the same as the original, and not fixed in this version: `reportServerId()` (function 0x11) is never called, because `Modbus::reportServerId()` in the base class isn't `virtual`, so the reply always contains server ID 0.
