/*
  Created by Fabrizio Di Vittorio (fdivitto2013@gmail.com) - <http://www.fabgl.com>
  Copyright (c) 2019-2026 Fabrizio Di Vittorio.
  All rights reserved.


* Please contact fdivitto2013@gmail.com if you need a commercial license.


* This library and related software is available under GPL v3.

  FabGL is free software: you can redistribute it and/or modify
  it under the terms of the GNU General Public License as published by
  the Free Software Foundation, either version 3 of the License, or
  (at your option) any later version.

  FabGL is distributed in the hope that it will be useful,
  but WITHOUT ANY WARRANTY; without even the implied warranty of
  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
  GNU General Public License for more details.

  You should have received a copy of the GNU General Public License
  along with FabGL.  If not, see <http://www.gnu.org/licenses/>.
 */


#pragma once


/**
 * @file
 *
 * @brief This file contains the fabgl::BLEMIDI definition.
 */


#include <stdint.h>
#include <stddef.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#include "fabutils.h"


namespace fabgl {


/**
 * @brief A MIDI message: status byte and up to two data bytes
 *
 * @ingroup comm
 */
struct MIDIMessage {
  uint8_t status;   /**< Status byte (0x80..0xFF). The low nibble of channel messages is the channel (0..15) */
  uint8_t data1;    /**< First data byte (note, controller...), 0 when not used */
  uint8_t data2;    /**< Second data byte (velocity, value...), 0 when not used */
};


/**
 * @brief MIDI input over Bluetooth Low Energy (BLE-MIDI peripheral)
 *
 * The device advertises the standard BLE-MIDI service with the specified name: a central (an iPad, a Mac, a
 * BLE-MIDI adapter like CME WIDI...) connects to it and writes MIDI packets. Packets are decoded (running status,
 * several messages per packet, timestamps) and the messages are put in a queue, read with getMessage().
 * System exclusive messages and Active Sensing are discarded. One connection at a time.
 *
 * The NimBLE host must be enabled in sdkconfig (otherwise begin() returns false):
 *
 *     CONFIG_BT_ENABLED=y
 *     CONFIG_BT_NIMBLE_ENABLED=y
 *     CONFIG_BTDM_CTRL_MODE_BLE_ONLY=y
 *     CONFIG_BT_NIMBLE_MAX_CONNECTIONS=1
 *     CONFIG_BTDM_CTRL_BLE_MAX_CONN=1
 *     CONFIG_BT_NIMBLE_ROLE_CENTRAL=n
 *     CONFIG_BT_NIMBLE_ROLE_OBSERVER=n
 *     CONFIG_BT_NIMBLE_PINNED_TO_CORE_0=y
 *     CONFIG_BTDM_CTRL_PINNED_TO_CORE_0=y
 *
 * Memory: on the ESP32 Bluetooth reserves about 23 KB of internal RAM at boot (after releaseClassicBTMemory()) and
 * adds 13 KB of static data; NimBLE and the controller then allocate about 30-40 KB (less with smaller NimBLE pools,
 * see the Synth example sdkconfig.defaults). The reserved area splits the internal RAM in smaller regions: the
 * display frame buffer may get fewer lines than requested.
 *
 * Example:
 *
 *     fabgl::BLEMIDI midi;
 *
 *     extern "C" void app_main() {
 *       fabgl::BLEMIDI::releaseClassicBTMemory();   // before allocating the display
 *       ...
 *       midi.begin("FabGL MIDI");
 *       while (true) {
 *         fabgl::MIDIMessage msg;
 *         while (midi.getMessage(&msg))
 *           printf("%02X %02X %02X\n", msg.status, msg.data1, msg.data2);
 *         vTaskDelay(1);
 *       }
 *     }
 *
 * @ingroup comm
 */
class BLEMIDI {

public:

  BLEMIDI();

  ~BLEMIDI();

  /**
   * @brief Releases the internal RAM reserved for classic Bluetooth (BR/EDR), about 15 KB
   *
   * BLE doesn't use it. Call it at the beginning of app_main(), before allocating large buffers (like the display
   * frame buffer), so they can use it. Does nothing when Bluetooth is not enabled.
   */
  static void releaseClassicBTMemory();

  /**
   * @brief Starts the Bluetooth stack and advertises the BLE-MIDI service
   *
   * Only one instance can be started. The NimBLE host task runs on core 0.
   *
   * @param deviceName Name shown by the central when it scans for MIDI devices
   * @param queueSize Size of the queue of received messages (when it is full new messages are discarded)
   *
   * @return True on success. False if NimBLE is not enabled in sdkconfig, another instance is running or there is not
   *         enough memory
   */
  bool begin(char const * deviceName, int queueSize = 64);

  /**
   * @brief Determines whether a central is connected
   *
   * @return True when connected
   */
  bool connected() { return m_connected; }

  /**
   * @brief Gets the next received message (non blocking)
   *
   * When the central disconnects an "All Notes Off" (controller 123) message is queued for every channel.
   *
   * @param msg Where to store the message
   *
   * @return True if a message has been stored, false if the queue is empty
   */
  bool getMessage(MIDIMessage * msg);

  /**
   * @brief Number of messages discarded because the queue was full
   *
   * @return Discarded messages count since begin()
   */
  int droppedMessages() { return m_dropped; }

  /**
   * @brief Called after one or more messages have been queued
   *
   * It runs in the Bluetooth host task (core 0): keep it short. It can be used to wake the task that reads the
   * messages (for example posting an event to the GUI application with uiApp::postEvent()).
   */
  Delegate<> onMessages;

  // used by the Bluetooth callbacks
  void packetReceived(uint8_t const * data, int len);
  void setConnected(bool value);

private:

  void putMessage(uint8_t status, uint8_t data1, uint8_t data2);
  static int dataBytes(uint8_t status);

  QueueHandle_t   m_queue;
  volatile bool   m_connected;
  int             m_dropped;   // written only by the Bluetooth host task
  int             m_putCount;   // written only by the Bluetooth host task

  // decoder state (kept between packets)
  uint8_t         m_runningStatus;
  bool            m_inSysEx;
};


} // end of namespace
