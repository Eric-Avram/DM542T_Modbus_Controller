# Changelog

## 0.1.0
* Copied from Modbus-Serial 2.0.6 (epsilonrt), renamed `ModbusSerial` to `ModbusRTU`
* `task()` no longer blocks: bytes are collected into an internal buffer on every call, and the frame is processed once the line has been silent for t3.5
* End of frame is now detected with t3.5 instead of t1.5
* Requests can be longer than the serial RX buffer (`MODBUSRTU_RX_BUFFER_SIZE`, 128 bytes by default)
* Removed `flush()` and `delayMicroseconds(t3.5)` after sending, and `delay(1)` before sending with an RS485 driver
* The RS485 DE pin is released from `task()` once the reply has been sent; anything received meanwhile (local echo) is dropped
* Added `isTransmitting()`
* Frames shorter than 4 bytes are dropped
* Examples updated to the new class name
