# ModbusRTU

Non-blocking Modbus RTU slave over a serial line, for Arduino.

This library is a modified copy of [Modbus-Serial](https://github.com/epsilonrt/modbus-serial) 2.0.6 by Pascal Jean (epsilonrt) and André Sarmento Barbosa. The register handling still comes from [Modbus-Arduino](https://github.com/epsilonrt/modbus-arduino) (1.3.0), which has to be installed from the Library Manager. Only the serial transport is changed.

## Why

In Modbus-Serial, `task()` blocks for every request:
* it polls the serial port in a loop with `delayMicroseconds(750)` until no new byte arrives;
* after sending the reply, it calls `flush()` (waits until every byte is sent) and then `delayMicroseconds(1750)`;
* with an RS485 driver it also waits `delay(1)` before sending.

At 115200 baud this is about 4-5 ms per request during which `loop()` does nothing else.

## What is different

| | Modbus-Serial 2.0.6 | ModbusRTU |
|---|---|---|
| Class / header | `ModbusSerial` / `ModbusSerial.h` | `ModbusRTU` / `ModbusRTU.h` |
| Receiving | Waits inside `task()` until the frame is complete | Collects the bytes that arrived and returns; the frame is processed on a later call, once the line has been silent for t3.5 |
| End of frame | No new byte for t1.5 (750 µs) | Silence of t3.5 (1750 µs above 19200 baud), as in the Modbus serial line specification |
| Request length | Limited by the serial RX buffer (64 bytes on AVR) | Up to `MODBUSRTU_RX_BUFFER_SIZE` (128 bytes by default); longer requests are dropped |
| Sending | `write()`, `flush()`, `delayMicroseconds(1750)` | `write()` only; the UART sends the reply by interrupt |
| RS485 DE pin | `delay(1)` before sending, released after `flush()` + 1750 µs | Set just before sending, released from `task()` once the last byte has been sent |
| Frames shorter than 4 bytes | Processed (reads outside the frame) | Dropped |

The API is otherwise the same: `ModbusRTU(Stream& port, byte slaveId, int txenPin = -1)`, `config(baud)`, `task()`, `setSlaveId()`, `getSlaveId()`, plus all the register functions from Modbus-Arduino (`addHreg()`, `Hreg()`, `addCoil()`, ...). New: `isTransmitting()` returns true while the RS485 driver is still enabled.

## Usage

```cpp
#include <ModbusRTU.h>

ModbusRTU mb (Serial, 1);

void setup() {
  Serial.begin (115200, MB_PARITY_EVEN);
  mb.config (115200);
  mb.addHreg (0, 0);
}

void loop() {
  mb.task();   // call as often as possible, it never waits
  // ...
}
```

## Limitations

* `task()` has to be called at least once every t3.5 (1.75 ms above 19200 baud), otherwise the reply is delayed by the time between two calls. Bytes are never lost as long as `task()` runs before the serial RX buffer (64 bytes on AVR) fills up.
* A reply longer than the serial TX buffer (64 bytes on AVR) still blocks inside `write()` until the rest fits in the buffer.
* Gaps longer than t1.5 inside a frame are not detected; such a frame is processed as one frame and normally fails the CRC check.
* `reportServerId()` (function 0x11) still reports server ID 0, as in Modbus-Serial: the override is not called because the base class function is not virtual.

## License

BSD 3-Clause, see [LICENSE](LICENSE). The original copyright notices are kept in the source files.
