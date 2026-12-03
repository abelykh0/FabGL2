// FabGL Emulator - shared memory link between the frontend (FabGLEmulator.app: monitor, speaker, keyboard, mouse)
// and an example process (the emulated board).
//
// The frontend creates the shared memory object and starts the example with FABGL_EMU_SHM=<name> in the
// environment. Every ring is single producer / single consumer.
#pragma once

#include <stdint.h>
#include <atomic>


namespace emulink {


constexpr uint32_t MAGIC   = 0x45474C46;   // "FLGE"
constexpr uint32_t VERSION = 1;

// largest picture: the monitor accepts any mode up to this size (visible area)
constexpr int MAX_WIDTH  = 2048;
constexpr int MAX_HEIGHT = 1536;

constexpr int AUDIO_RATE        = 48000;
constexpr int AUDIO_RING_SIZE   = 16384;   // samples (power of 2)
constexpr int INPUT_RING_SIZE   = 1024;    // events (power of 2)


// input events: frontend -> board
enum class InputType : uint8_t {
  KeyDown,        // code = PS/2 set 2 make code (0xE0xx for extended keys, 0xE1 for Pause)
  KeyUp,
  Mouse,          // dx, dy (right / down positive), dz (wheel, down positive), buttons (bit 0 left, 1 right, 2 middle)
  ReleaseAll,     // all keys released (window lost focus)
};

struct InputEvent {
  InputType type;
  uint8_t   buttons;
  uint16_t  code;
  int16_t   dx;
  int16_t   dy;
  int16_t   dz;
  int16_t   reserved;
};


struct Frame {
  uint32_t width;           // visible area of the current video mode
  uint32_t height;
  uint32_t seq;
  float    refreshRate;     // Hz
  float    pixelClock;      // MHz
  char     modeName[32];
  uint32_t pixels[MAX_WIDTH * MAX_HEIGHT];   // 0xAARRGGBB, row stride = MAX_WIDTH
};


// board status bits (status field)
constexpr uint32_t STATUS_KEYBOARD   = 1 << 0;   // a keyboard is connected (port initialized)
constexpr uint32_t STATUS_MOUSE      = 1 << 1;   // a mouse is connected and reporting is enabled
constexpr uint32_t STATUS_LED_NUM    = 1 << 4;   // keyboard LEDs
constexpr uint32_t STATUS_LED_CAPS   = 1 << 5;
constexpr uint32_t STATUS_LED_SCROLL = 1 << 6;
constexpr uint32_t STATUS_SOUND      = 1 << 8;   // the DAC is playing
constexpr uint32_t STATUS_SDCARD     = 1 << 9;   // SD card mounted
constexpr uint32_t STATUS_WIFI       = 1 << 10;  // WiFi connected


struct Shared {
  uint32_t              magic;
  uint32_t              version;
  uint32_t              structSize;

  // board -> frontend
  std::atomic<uint32_t> status;
  std::atomic<uint32_t> heartbeat;          // incremented by the board every 100 ms

  // video: triple buffer. frameLatest = index of the last complete frame (0..2) | (sequence << 2), 0xffffffff = none
  std::atomic<uint32_t> frameLatest;
  std::atomic<uint32_t> frameReading;       // index read by the frontend (3 = none)
  std::atomic<uint32_t> videoSignal;        // 1 = the monitor receives a valid signal

  // audio: mono int16 at AUDIO_RATE, board -> frontend
  std::atomic<uint32_t> audioWrite;
  std::atomic<uint32_t> audioRead;
  int16_t               audio[AUDIO_RING_SIZE];

  // input: frontend -> board
  std::atomic<uint32_t> inputWrite;
  std::atomic<uint32_t> inputRead;
  InputEvent            input[INPUT_RING_SIZE];

  Frame                 frames[3];
};


inline size_t sharedSize()
{
  return (sizeof(Shared) + 16383) & ~(size_t)16383;
}


// frontend side: get the latest frame (nullptr if none). Call endRead() when done.
inline Frame const * beginRead(Shared * s)
{
  uint32_t latest;
  uint32_t idx;
  do {
    latest = s->frameLatest.load();
    if (latest == 0xffffffff)
      return nullptr;
    idx = latest & 3;
    s->frameReading.store(idx);
  } while ((s->frameLatest.load() & 3) != idx);
  return &s->frames[idx];
}


inline void endRead(Shared * s)
{
  s->frameReading.store(3);
}


} // namespace emulink
