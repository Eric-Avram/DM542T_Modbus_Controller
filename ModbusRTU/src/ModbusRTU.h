/*
    ModbusRTU.h - Header for the non-blocking ModbusRTU Library
    Copyright (C) 2026 Eric Avram (Induxio) - non-blocking receive and send
    Based on ModbusSerial.h from Modbus-Serial 2.0.6:
    Copyright (C) 2023 Pascal JEAN aka epsilonrt
    Copyright (C) 2014 André Sarmento Barbosa
*/
#include <Arduino.h>
#include <Modbus.h>

#pragma once

/**
 * @brief Size of the receive buffer in bytes.
 *
 * Bytes are copied from the serial port into this buffer as they arrive, so a
 * request can be longer than the serial RX buffer (64 bytes on AVR).
 * Requests longer than this are dropped. Define it before including this header
 * to change it.
 */
#ifndef MODBUSRTU_RX_BUFFER_SIZE
#define MODBUSRTU_RX_BUFFER_SIZE 128
#endif

/**
 * @enum MB_PARITY
 * @brief Parity
 *
 * See paragraph [2.5.1 RTU Transmission Mode] from
 * MODBUS over serial line specification and implementation guide V1.02
 * http://www.modbus.org/docs/Modbus_over_serial_line_V1_02.pdf
 *
 * The format (11 bits) for each byte in RTU mode is :
 * Coding System:
 *
 * * 8–bit binary
 *
 * Bits per Byte:
 *
 *  * 1 start bit
 *  * 8 data bits, least significant bit sent first
 *  * 1 bit for parity completion
 *  * 1 stop bit
 *  .
 *
 * Even parity is required, other modes ( odd parity, no parity )
 * may also be used. In order to ensure a maximum compatibility with
 * other products, it is recommended to support also No parity mode.
 * The default parity mode must be even parity.
 * Remark : the use of no parity requires 2 stop bits.
 */
enum MB_PARITY {
  MB_PARITY_NONE = SERIAL_8N2, ///< No parity
  MB_PARITY_EVEN = SERIAL_8E1, ///< Even parity
  MB_PARITY_ODD  = SERIAL_8O1  ///< Odd parity
};

/**
 * @class ModbusRTU
 * @brief Non-blocking Modbus RTU slave over a serial line
 *
 * Same API as ModbusSerial, but task() never waits:
 * - received bytes are collected on every call, and the frame is processed once
 *   the line has been silent for t3.5 (1750 us above 19200 baud);
 * - the reply is written to the serial TX buffer and sent by the UART interrupt,
 *   without flush() or delays;
 * - with an RS485 driver, the DE pin is released from task() once the last byte
 *   has been sent.
 *
 * task() has to be called often (every loop()), at least once per t3.5, otherwise
 * the reply is delayed by the time between two calls.
 */
class ModbusRTU : public Modbus {

  public:
    /**
     * @brief Constructor
     * @param port serial port to use
     * @param slaveId identifier 1-247
     * @param txenPin if an RS485 circuit is used, this corresponds to the
     * pin number connected to the transmit enable (DE) and receive disable (/RE) pin.
     * -1 if not used.
     */
    ModbusRTU (Stream & port, byte slaveId, int txenPin = -1);

    /**
     * @brief Configure ModbusRTU object
     *
     * configures txenPin on output if necessary and calculates the times of the RTU frame.
     *
     * @warning the \c begin() function of the serial port passed to the constructor
     * must be called **BEFORE** calling this function.
     *
     * @param baud baudrate in accordance with that used by the serial port
     */
    void config (unsigned long baud);

    /**
     * @brief Task that performs all operations on MODBUS, without blocking
     *
     * Call once inside loop(), as often as possible.
     */
    void task();

    /**
     * @brief Change the value of slave identifier
     * @param slaveId identifier 1-247
     */
    void setSlaveId (byte slaveId);

    /**
     * @brief Return slave identifier
     */
    byte getSlaveId();

    /**
     * @brief True while a reply is being sent (RS485 DE pin still active)
     */
    bool isTransmitting() const { return m_transmitting; }

    /**
     * @brief Broadcast address
     */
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

    unsigned int m_t35;      // frame delay (us)
    unsigned int m_tChar;    // time to send one character (us)

    // receive state
    byte  m_rxBuf[MODBUSRTU_RX_BUFFER_SIZE];
    unsigned int m_rxLen;    // bytes received for the current frame
    bool  m_rxOverflow;      // frame longer than the buffer, it will be dropped
    unsigned long m_rxLastUs;  // micros() of the last received byte

    // transmit state (RS485 only)
    bool  m_transmitting;
    unsigned long m_txStartUs;
    unsigned long m_txDurationUs;

    void processFrame();
    void beginTransmit();
    void endTransmit (unsigned int bytes);

  private:
    word calcCrc (byte address, byte * pduframe, byte pdulen);
};
