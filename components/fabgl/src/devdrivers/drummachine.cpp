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


#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#ifndef FABGL_EMULATED
  #include "esp_heap_caps.h"
  #include "esp_memory_utils.h"
#endif

#include "drummachine.h"



namespace fabgl {



////////////////////////////////////////////////////////////////////////////////////////////////////////////
// DrumSample


int16_t DrumSample::s_decodeTable[256];


static constexpr int MULAW_BIAS = 0x84;
static constexpr int MULAW_CLIP = 32635;


void DrumSample::initDecodeTable()
{
  if (s_decodeTable[0] != 0)
    return;   // already built
  for (int i = 0; i < 256; ++i) {
    int u        = ~i & 0xFF;
    int exponent = (u >> 4) & 7;
    int mantissa = u & 0x0F;
    int value    = (((mantissa << 3) + MULAW_BIAS) << exponent) - MULAW_BIAS;
    s_decodeTable[i] = (u & 0x80) ? -value : value;
  }
}


uint8_t DrumSample::encode(int value)
{
  int sign = 0;
  if (value < 0) {
    sign  = 0x80;
    value = -value;
  }
  if (value > MULAW_CLIP)
    value = MULAW_CLIP;
  value += MULAW_BIAS;
  int exponent = 7;
  for (int mask = 0x4000; exponent > 0 && (value & mask) == 0; mask >>= 1)
    --exponent;
  int mantissa = (value >> (exponent + 3)) & 0x0F;
  return ~(sign | (exponent << 4) | mantissa) & 0xFF;
}


DrumSample::DrumSample()
  : m_data(nullptr),
    m_length(0),
    m_sampleRate(0),
    m_format(DrumSampleFormat::PCM16),
    m_owned(false)
{
}


DrumSample::DrumSample(uint8_t const * muLawData, int length, int sampleRate)
  : m_data(muLawData),
    m_length(length),
    m_sampleRate(sampleRate),
    m_format(DrumSampleFormat::MuLaw),
    m_owned(false)
{
}


DrumSample::DrumSample(int16_t const * pcmData, int length, int sampleRate)
  : m_data(pcmData),
    m_length(length),
    m_sampleRate(sampleRate),
    m_format(DrumSampleFormat::PCM16),
    m_owned(false)
{
}


DrumSample::~DrumSample()
{
  clear();
}


void DrumSample::clear()
{
  if (m_owned)
    free((void *) m_data);
  m_data   = nullptr;
  m_length = 0;
  m_owned  = false;
}


// a buffer for the converted samples, in PSRAM when available
static uint8_t * allocSampleBuffer(int size)
{
  #ifndef FABGL_EMULATED
  auto buf = (uint8_t *) heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!buf)
    buf = (uint8_t *) heap_caps_malloc(size, MALLOC_CAP_8BIT);
  return buf;
  #else
  return (uint8_t *) malloc(size);
  #endif
}


// copies to PSRAM with a MEMW after every store: on ESP32 before rev3 a PSRAM store followed by a load may be lost
// (the library is not compiled with the PSRAM cache workaround)
static void safeCopy(uint8_t * dest, uint8_t const * src, int count)
{
  #ifndef FABGL_EMULATED
  if (esp_ptr_external_ram(dest)) {
    for (int i = 0; i < count; ++i) {
      dest[i] = src[i];
      __asm__ __volatile__ ("memw");
    }
    return;
  }
  #endif
  memcpy(dest, src, count);
}


namespace {

// reads the frames of a WAV data chunk as mono float values (-1..1)
struct WAVReader {

  FILE *   file;
  int      format;      // 1 = PCM, 3 = float
  int      channels;
  int      bytesPerSample;
  int      frameSize;
  int      frames;      // frames to read
  int      readFrames;
  uint8_t  buf[1024];
  int      bufFrames;
  int      bufPos;
  bool     error;

  bool readChunk()
  {
    int count = imin((int) sizeof(buf) / frameSize, frames - readFrames);
    if (count <= 0)
      return false;
    if (fread(buf, frameSize, count, file) != (size_t) count) {
      error = true;
      return false;
    }
    bufFrames = count;
    bufPos    = 0;
    return true;
  }

  float sampleValue(uint8_t const * p)
  {
    switch (bytesPerSample) {
      case 1:
        return ((int) p[0] - 128) / 128.0f;
      case 2:
        return (int16_t) (p[0] | (p[1] << 8)) / 32768.0f;
      case 3:
        return (int32_t) ((p[0] << 8) | (p[1] << 16) | (p[2] << 24)) / 2147483648.0f;
      default:
        if (format == 3) {
          float f;
          memcpy(&f, p, 4);
          return f;
        }
        return (int32_t) (p[0] | (p[1] << 8) | (p[2] << 16) | (p[3] << 24)) / 2147483648.0f;
    }
  }

  // false at the end of the data
  bool next(float * value)
  {
    if (readFrames >= frames)
      return false;
    if (bufPos >= bufFrames && !readChunk())
      return false;
    uint8_t const * frame = buf + bufPos * frameSize;
    float sum = 0;
    for (int c = 0; c < channels; ++c)
      sum += sampleValue(frame + c * bytesPerSample);
    *value = sum / channels;
    ++bufPos;
    ++readFrames;
    return true;
  }

  void rewind(long dataPos)
  {
    fseek(file, dataPos, SEEK_SET);
    readFrames = 0;
    bufFrames  = 0;
    bufPos     = 0;
  }
};


// collects the encoded samples and copies them to the destination buffer in chunks
struct SampleWriter {
  uint8_t * dest;
  int       count;
  uint8_t   chunk[256];
  int       chunkLen;

  void put(uint8_t value)
  {
    chunk[chunkLen++] = value;
    if (chunkLen == sizeof(chunk))
      flush();
  }

  void flush()
  {
    safeCopy(dest + count, chunk, chunkLen);
    count   += chunkLen;
    chunkLen = 0;
  }
};


uint32_t readLE(uint8_t const * p, int bytes)
{
  uint32_t r = 0;
  for (int i = bytes - 1; i >= 0; --i)
    r = (r << 8) | p[i];
  return r;
}

} // anonymous namespace


DrumSampleError DrumSample::loadWAV(char const * filename, int sampleRate, int maxLength, DrumSampleFormat format)
{
  clear();

  FILE * file = fopen(filename, "rb");
  if (!file)
    return DrumSampleError::OpenFailed;

  auto result = DrumSampleError::InvalidFormat;
  auto reader = new WAVReader;
  auto writer = new SampleWriter;

  uint8_t header[40];
  int     wavFormat = 0, channels = 0, srcRate = 0, bits = 0, blockAlign = 0;
  bool    pcm16 = format == DrumSampleFormat::PCM16;
  long    dataPos = 0;
  int     dataSize = 0;

  if (fread(header, 1, 12, file) != 12 || memcmp(header, "RIFF", 4) || memcmp(header + 8, "WAVE", 4))
    goto done;

  // chunks
  while (true) {
    if (fread(header, 1, 8, file) != 8)
      goto done;
    int size = (int) readLE(header + 4, 4);
    if (size < 0)
      goto done;
    if (memcmp(header, "fmt ", 4) == 0) {
      int len = imin(size, (int) sizeof(header));
      if (len < 16 || fread(header, 1, len, file) != (size_t) len)
        goto done;
      wavFormat  = readLE(header, 2);
      channels   = readLE(header + 2, 2);
      srcRate    = readLE(header + 4, 4);
      blockAlign = readLE(header + 12, 2);
      bits       = readLE(header + 14, 2);
      if (wavFormat == 0xFFFE && len >= 26)
        wavFormat = readLE(header + 24, 2);   // WAVE_FORMAT_EXTENSIBLE: subformat
      fseek(file, size - len + (size & 1), SEEK_CUR);
    } else if (memcmp(header, "data", 4) == 0) {
      dataPos  = ftell(file);
      dataSize = size;
      break;
    } else
      fseek(file, size + (size & 1), SEEK_CUR);
  }

  if (channels < 1 || channels > 8 || srcRate < 1000 || srcRate > 200000 || blockAlign < 1) {
    result = DrumSampleError::InvalidFormat;
    goto done;
  }
  if (!((wavFormat == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32)) || (wavFormat == 3 && bits == 32))) {
    result = DrumSampleError::Unsupported;
    goto done;
  }
  if (blockAlign != channels * bits / 8) {
    result = DrumSampleError::InvalidFormat;
    goto done;
  }

  {
    reader->file           = file;
    reader->format         = wavFormat;
    reader->channels       = channels;
    reader->bytesPerSample = bits / 8;
    reader->frameSize      = blockAlign;
    reader->error          = false;

    int srcFrames = dataSize / blockAlign;
    int outLength = (int) ((int64_t) srcFrames * sampleRate / srcRate);
    if (outLength > maxLength) {
      outLength = maxLength;
      srcFrames = (int) imin(srcFrames, (int) ((int64_t) maxLength * srcRate / sampleRate + 2));
    }
    if (outLength < 2) {
      result = DrumSampleError::InvalidFormat;
      goto done;
    }
    reader->frames = srcFrames;

    // first pass: peak level, to normalize
    float peak = 0, v;
    reader->rewind(dataPos);
    while (reader->next(&v))
      peak = fmaxf(peak, fabsf(v));
    if (reader->error) {
      result = DrumSampleError::ReadError;
      goto done;
    }
    float gain = 32767.0f * (peak > 0.0001f ? 0.98f / peak : 1.0f);

    auto data = allocSampleBuffer(outLength * (pcm16 ? 2 : 1));
    if (!data) {
      result = DrumSampleError::OutOfMemory;
      goto done;
    }

    // second pass: sample rate conversion (box average when reducing, linear interpolation when increasing)
    constexpr int FADE = 64;   // fade out of the last samples
    int  out = 0;
    auto emit = [&](float value) {
      if (out >= outLength)
        return;
      float s = value * gain;
      if (out >= outLength - FADE)
        s = s * (outLength - out) / FADE;
      int x = (int) lroundf(fminf(32767.0f, fmaxf(-32767.0f, s)));
      if (pcm16) {
        writer->put(x & 0xFF);          // little endian
        writer->put((x >> 8) & 0xFF);
      } else
        writer->put(encode(x));
      ++out;
    };
    writer->dest     = data;
    writer->count    = 0;
    writer->chunkLen = 0;
    reader->rewind(dataPos);
    if (srcRate > sampleRate) {
      float sum   = 0;
      int   count = 0;
      int64_t bin = 0;
      for (int64_t k = 0; reader->next(&v); ++k) {
        int64_t b = k * sampleRate / srcRate;
        if (b != bin) {
          emit(sum / count);
          sum   = 0;
          count = 0;
          bin   = b;
        }
        sum += v;
        ++count;
      }
      if (count)
        emit(sum / count);
    } else {
      float   prev = 0, cur = 0;
      int64_t curIndex = -1;    // index of "cur" in the source
      for (int j = 0; j < outLength; ++j) {
        // source position of the output sample j
        int64_t pos  = (int64_t) j * srcRate * 65536 / sampleRate;
        int64_t ipos = pos >> 16;
        while (curIndex < ipos + 1) {
          prev = cur;
          if (!reader->next(&cur))
            cur = 0;
          ++curIndex;
        }
        float t = (pos & 0xFFFF) / 65536.0f;
        emit(prev + (cur - prev) * t);
      }
    }
    while (out < outLength)
      emit(0);
    writer->flush();

    if (reader->error) {
      free(data);
      result = DrumSampleError::ReadError;
      goto done;
    }

    m_data       = data;
    m_length     = outLength;
    m_sampleRate = sampleRate;
    m_format     = format;
    m_owned      = true;
    result       = DrumSampleError::None;
  }

done:
  delete writer;
  delete reader;
  fclose(file);
  return result;
}


// DrumSample
////////////////////////////////////////////////////////////////////////////////////////////////////////////



////////////////////////////////////////////////////////////////////////////////////////////////////////////
// DrumPattern


void DrumPattern::clear()
{
  clearSteps();
  length = 16;
  swing  = 50;
  tempo  = 120;
  memset(name, 0, sizeof(name));
}


void DrumPattern::clearSteps()
{
  memset(steps, 0, sizeof(steps));
}


void DrumPattern::set(int step, int instrument, int velocity)
{
  if (step >= 0 && step < MAX_STEPS && instrument >= 0 && instrument < INSTRUMENTS) {
    int shift = instrument * 2;
    steps[step] = (steps[step] & ~(3u << shift)) | ((uint32_t) (velocity & 3) << shift);
  }
}


void DrumPattern::clearInstrument(int instrument)
{
  for (int i = 0; i < MAX_STEPS; ++i)
    set(i, instrument, 0);
}


void DrumPattern::setRow(int instrument, char const * text)
{
  for (int i = 0; i < MAX_STEPS; ++i) {
    int velocity = 0;
    if (text && *text) {
      switch (*text++) {
        case '-': velocity = 1; break;
        case 'x': velocity = 2; break;
        case 'X': velocity = 3; break;
        default:  velocity = 0; break;
      }
    }
    set(i, instrument, velocity);
  }
}


bool DrumPattern::empty() const
{
  for (int i = 0; i < MAX_STEPS; ++i)
    if (steps[i])
      return false;
  return true;
}


void DrumPattern::setName(char const * value)
{
  memset(name, 0, sizeof(name));
  if (value)
    strncpy(name, value, NAME_LENGTH);
}


// DrumPattern
////////////////////////////////////////////////////////////////////////////////////////////////////////////



////////////////////////////////////////////////////////////////////////////////////////////////////////////
// DrumMachine


DrumMachine::DrumMachine()
  : m_soundGenerator(nullptr),
    m_sampleRate(FABGL_SOUNDGEN_DEFAULT_SAMPLE_RATE),
    m_channel(this),
    m_voiceAge(0),
    m_hitsWrite(0),
    m_hitsRead(0),
    m_pattern(nullptr),
    m_nextPattern(nullptr),
    m_songLength(0),
    m_songLoop(true),
    m_songMode(false),
    m_songPos(0),
    m_playing(false),
    m_startRequest(false),
    m_step(-1),
    m_counter(0),
    m_timingChanged(true),
    m_loops(0),
    m_eraseMask(0),
    m_metronome(false),
    m_metronomeLevel(0),
    m_gateLevel(3),
    m_click(nullptr),
    m_clickLength(0),
    m_clickPos(-1),
    m_clickOffset(0),
    m_renderCount(0),
    m_outputLevel(0)
{
  DrumSample::initDecodeTable();
  for (int i = 0; i < INSTRUMENTS; ++i) {
    auto & ins     = m_instruments[i];
    ins.sample     = nullptr;
    ins.pitchInc   = 65536;
    ins.decayCoef  = ENV_ONE;
    ins.level      = 80;
    ins.tune       = 0;
    ins.decay      = 100;
    ins.mute       = false;
    ins.chokeGroup = 0;
    ins.generation = 0;
    m_hitCount[i]  = 0;
    m_skipStep[i]  = -1;
  }
  for (int i = 0; i < VOICES; ++i)
    m_voices[i].instrument = -1;
  m_stepLength[0] = 1 << 8;
  m_stepLength[1] = 1 << 8;
  setVelocityGains(50, 80, 100);
  setMetronome(false);
  m_channel.setVolume(127);
}


DrumMachine::~DrumMachine()
{
  if (m_soundGenerator)
    m_soundGenerator->detach(&m_channel);
  free(m_click);
}


void DrumMachine::begin(SoundGenerator * soundGenerator)
{
  m_soundGenerator = soundGenerator;

  soundGenerator->attach(&m_channel);
  m_channel.enable(true);
  soundGenerator->play(true);

  // the actual sample rate is known after the sound generator starts
  m_sampleRate = soundGenerator->sampleRate();

  // the oversampled output keeps the resolution of the quiet tails: no noise gate
  if (soundGenerator->oversampling() > 1)
    m_gateLevel = 0;

  for (int i = 0; i < INSTRUMENTS; ++i)
    setDecay(i, m_instruments[i].decay);

  // metronome clicks: 12 ms, accent at 2 kHz, normal at 1.5 kHz
  m_clickLength = m_sampleRate * 12 / 1000;
  m_click = (int16_t *) malloc(m_clickLength * 2 * sizeof(int16_t));
  for (int k = 0; k < 2; ++k)
    for (int i = 0; i < m_clickLength; ++i) {
      float t = (float) i / m_sampleRate;
      m_click[k * m_clickLength + i] = (int16_t) (32000.0f * expf(-t * 400.0f) * sinf(2.0f * (float) M_PI * (k ? 1500.0f : 2000.0f) * t));
    }
}


// waits until the sound generator has rendered a whole block after the caller changes
void DrumMachine::waitRender()
{
  if (!m_soundGenerator || !m_soundGenerator->playing())
    return;
  uint32_t start = m_renderCount;
  for (int i = 0; i < 50 && m_renderCount - start < 2; ++i)
    vTaskDelay(1);
}


void DrumMachine::setSample(int instrument, DrumSample const * sample)
{
  auto & ins = m_instruments[instrument];
  ins.sample = sample;
  ins.generation = ins.generation + 1;   // stops the voices of the previous sample
  waitRender();
}


void DrumMachine::setLevel(int instrument, int value)
{
  m_instruments[instrument].level = iclamp(value, 0, 100);
}


void DrumMachine::setTune(int instrument, int cents)
{
  auto & ins   = m_instruments[instrument];
  ins.tune     = iclamp(cents, -1200, 1200);
  ins.pitchInc = (uint32_t) lroundf(65536.0f * powf(2.0f, ins.tune / 1200.0f));
}


void DrumMachine::setDecay(int instrument, int value)
{
  auto & ins = m_instruments[instrument];
  ins.decay  = iclamp(value, 0, 100);
  if (ins.decay >= 100)
    ins.decayCoef = ENV_ONE;
  else {
    // time constant from 15 ms (0) to 3 s (99)
    float tau = 0.015f * powf(200.0f, ins.decay / 99.0f);
    ins.decayCoef = imin(ENV_ONE - 1, (int) (65536.0f * expf(-BLOCK_SIZE / (tau * m_sampleRate))));
  }
}


void DrumMachine::setVelocityGains(int soft, int normal, int accent)
{
  m_velocityGain[0] = 0;
  m_velocityGain[1] = iclamp(soft,   0, 100) * 32767 / 100;
  m_velocityGain[2] = iclamp(normal, 0, 100) * 32767 / 100;
  m_velocityGain[3] = iclamp(accent, 0, 100) * 32767 / 100;
}


void DrumMachine::setMetronome(bool value, int volume)
{
  m_metronomeLevel = iclamp(volume, 0, 100) * 32767 / 100;
  m_metronome      = value;
}


void DrumMachine::trigger(int instrument, int velocity)
{
  if (instrument < 0 || instrument >= INSTRUMENTS)
    return;
  int w    = m_hitsWrite;
  int next = (w + 1) % HIT_QUEUE_SIZE;
  if (next == m_hitsRead)
    return;   // queue full
  m_hits[w].instrument = instrument;
  m_hits[w].velocity   = iclamp(velocity, 1, 3);
  __sync_synchronize();
  m_hitsWrite = next;
}


bool DrumMachine::sounding(int instrument)
{
  for (int i = 0; i < VOICES; ++i)
    if (m_voices[i].instrument == instrument && !m_voices[i].fading)
      return true;
  return false;
}


void DrumMachine::setPattern(DrumPattern * pattern)
{
  m_nextPattern = nullptr;
  m_pattern     = pattern;
  m_loops       = 0;
  m_timingChanged = true;
}


void DrumMachine::queuePattern(DrumPattern * pattern)
{
  if (m_playing && m_pattern)
    m_nextPattern = pattern;
  else
    setPattern(pattern);
}


void DrumMachine::setSong(DrumPattern * const * patterns, int count, bool loop)
{
  int len = 0;
  for (int i = 0; i < count && len < MAX_SONG_STEPS; ++i)
    if (patterns[i])
      m_song[len++] = patterns[i];
  m_songLoop   = loop;
  m_songLength = len;
}


void DrumMachine::play()
{
  if (!m_pattern)
    return;
  m_songMode     = false;
  m_startRequest = true;
  m_playing      = true;
}


void DrumMachine::playSong(int position)
{
  if (m_songLength == 0)
    return;
  m_songMode     = true;
  m_songPos      = iclamp(position, 0, m_songLength - 1);
  m_startRequest = true;
  m_playing      = true;
}


void DrumMachine::stop()
{
  m_playing      = false;
  m_startRequest = false;
  m_eraseMask    = 0;
}


void DrumMachine::setTempo(int bpm)
{
  if (m_pattern) {
    m_pattern->tempo = iclamp(bpm, MIN_TEMPO, MAX_TEMPO);
    m_timingChanged = true;
  }
}


void DrumMachine::setSwing(int percent)
{
  if (m_pattern) {
    m_pattern->swing = iclamp(percent, 50, 75);
    m_timingChanged = true;
  }
}


int DrumMachine::recordHit(int instrument, int velocity)
{
  auto pattern = m_pattern;
  int  step    = m_step;
  if (!m_playing || m_startRequest || !pattern || step < 0 || instrument < 0 || instrument >= INSTRUMENTS) {
    trigger(instrument, velocity);
    return -1;
  }
  int32_t counter = m_counter;                // samples (Q8) to the next step
  int32_t length  = m_stepLength[step & 1];
  int target = step;
  if (counter < length / 2) {
    // nearer to the next step: it is played now, the sequencer must not play it again
    target = (step + 1) % imax(1, pattern->length);
    m_skipStep[instrument] = target;
  }
  pattern->set(target, instrument, iclamp(velocity, 1, 3));
  trigger(instrument, velocity);
  return target;
}


// runs inside the sound generator interrupt
void DrumMachine::updateTiming()
{
  m_timingChanged = false;
  int tempo = iclamp(m_pattern->tempo, MIN_TEMPO, MAX_TEMPO);
  int swing = iclamp(m_pattern->swing, 50, 75);
  int32_t step = m_sampleRate * 15 * 256 / tempo;    // 1/16 note, Q8
  int32_t even = step * 2 * swing / 100;
  m_stepLength[0] = even;
  m_stepLength[1] = step * 2 - even;
}


// runs inside the sound generator interrupt
void DrumMachine::switchPattern(DrumPattern * pattern)
{
  m_pattern = pattern;
  m_loops   = 0;
  m_timingChanged = true;
  for (int i = 0; i < INSTRUMENTS; ++i)
    m_skipStep[i] = -1;
}


// runs inside the sound generator interrupt: advances the sequencer by one block
void DrumMachine::sequencerAdvance()
{
  if (m_startRequest) {
    m_startRequest = false;
    if (m_songMode)
      switchPattern(m_song[m_songPos]);
    else {
      m_nextPattern = nullptr;
      switchPattern(m_pattern);
    }
    m_step    = -1;
    m_counter = BLOCK_SIZE << 8;   // the first step plays in this block
  }

  if (!m_playing || !m_pattern)
    return;

  m_counter -= BLOCK_SIZE << 8;
  while (m_playing && m_counter <= 0) {
    int next = m_step + 1;
    if (m_step >= 0 && next >= m_pattern->length) {
      // end of the pattern
      next = 0;
      DrumPattern * nextPattern = nullptr;
      if (m_songMode) {
        int pos = m_songPos + 1;
        if (pos >= m_songLength) {
          if (!m_songLoop || m_songLength == 0) {
            m_playing = false;
            break;
          }
          pos = 0;
        }
        m_songPos   = pos;
        nextPattern = m_song[pos];
      } else if (m_nextPattern) {
        nextPattern   = m_nextPattern;
        m_nextPattern = nullptr;
      }
      if (nextPattern)
        switchPattern(nextPattern);
      else
        m_loops = m_loops + 1;
    }
    if (next >= m_pattern->length)
      next = 0;   // the pattern has been shortened
    m_step = next;
    if (m_timingChanged)
      updateTiming();
    m_counter += m_stepLength[next & 1];
    playStep();
  }
}


// runs inside the sound generator interrupt
void DrumMachine::playStep()
{
  auto pattern = m_pattern;
  int  step    = m_step;

  if (m_eraseMask) {
    uint32_t clear = 0;
    for (int i = 0; i < INSTRUMENTS; ++i)
      if (m_eraseMask & (1 << i))
        clear |= 3u << (i * 2);
    pattern->steps[step] &= ~clear;
  }

  uint32_t bits = pattern->steps[step];
  for (int i = 0; i < INSTRUMENTS; ++i, bits >>= 2) {
    int velocity = bits & 3;
    if (velocity && !m_instruments[i].mute) {
      if (m_skipStep[i] == step)
        m_skipStep[i] = -1;
      else
        startVoice(i, velocity);
    }
  }

  if (m_metronome && (step & 3) == 0) {
    m_clickPos    = 0;
    m_clickOffset = step == 0 ? 0 : m_clickLength;
  }
}


// runs inside the sound generator interrupt
void DrumMachine::startVoice(int instrument, int velocity)
{
  auto & ins = m_instruments[instrument];
  m_hitCount[instrument] = m_hitCount[instrument] + 1;
  auto sample = ins.sample;
  if (!sample || sample->length() < 2)
    return;

  // the previous sound of the instrument and the sounds of its choke group fade out (no clicks)
  int group = ins.chokeGroup;
  for (int i = 0; i < VOICES; ++i) {
    auto & v = m_voices[i];
    if (v.instrument == instrument || (group && v.instrument >= 0 && m_instruments[v.instrument].chokeGroup == group))
      v.fading = true;
  }

  // a free voice, else the oldest one (preferring the fading ones)
  Voice * voice = nullptr;
  for (int i = 0; i < VOICES && !voice; ++i)
    if (m_voices[i].instrument < 0)
      voice = &m_voices[i];
  if (!voice) {
    uint32_t oldest = 0;
    for (int i = 0; i < VOICES; ++i) {
      auto & v = m_voices[i];
      uint32_t age = m_voiceAge - v.age + (v.fading ? 0x80000000 : 0);
      if (!voice || age > oldest) {
        voice  = &v;
        oldest = age;
      }
    }
  }

  uint32_t inc = ins.pitchInc;
  if (sample->sampleRate() != m_sampleRate)
    inc = ((inc >> 4) * sample->sampleRate() / m_sampleRate) << 4;

  voice->data       = sample->data();
  voice->pcm16      = sample->format() == DrumSampleFormat::PCM16;
  voice->length     = sample->length();
  voice->index      = 0;
  voice->frac       = 0;
  voice->inc        = inc;
  voice->velocity   = m_velocityGain[velocity];
  voice->env        = ENV_ONE;
  voice->gain       = voice->velocity * ins.level / 100;
  voice->generation = ins.generation;
  voice->fading     = false;
  voice->opened     = false;
  voice->quiet      = 0;
  voice->age        = ++m_voiceAge;
  voice->instrument = instrument;
}


// state of a voice while it is mixed into a block
struct VoiceState {
  uint32_t index;   // integer part of the position
  uint32_t frac;    // fractional part (Q16)
  uint32_t inc;     // Q16
  uint32_t last;    // last index
  int32_t  g;       // gain (Q15 << 4), ramps by dg every sample
  int32_t  dg;
  int      peak;    // peak of the output (noise gate)
  bool     ended;
};


static inline int sampleAt(int16_t const * data, int16_t const *, uint32_t index)              { return data[index]; }
static inline int sampleAt(uint8_t const * data, int16_t const * decodeTable, uint32_t index)  { return decodeTable[data[index]]; }


// mixes a block of a voice (linear interpolation), runs inside the sound generator interrupt
template <typename T>
static inline void mixVoice(T const * data, int16_t const * decodeTable, VoiceState & st, int32_t * sum)
{
  uint32_t index = st.index, frac = st.frac, inc = st.inc, last = st.last;
  int32_t  g = st.g, dg = st.dg;
  int      peak = 0;
  for (int n = 0; n < DrumMachine::BLOCK_SIZE; ++n) {
    if (index >= last) {
      st.ended = true;
      break;
    }
    int s0 = sampleAt(data, decodeTable, index);
    int s1 = sampleAt(data, decodeTable, index + 1);
    int s  = s0 + (((s1 - s0) * (int) (frac >> 4)) >> 12);
    g += dg;
    int out = (s * (g >> 4)) >> 15;
    sum[n] += out;
    if (out < 0)
      out = -out;
    if (out > peak)
      peak = out;
    frac  += inc;
    index += frac >> 16;
    frac  &= 0xFFFF;
  }
  st.index = index;
  st.frac  = frac;
  st.peak  = peak;
}


// soft limiter: linear up to HEADROOM, then smoothly bent towards the full scale
static inline int softClip(int x)
{
  constexpr int HEADROOM = 24576;
  constexpr int R        = 32767 - HEADROOM;
  int a = x < 0 ? -x : x;
  if (a <= HEADROOM)
    return x;
  int u = imin(a - HEADROOM, R * 31);
  int y = HEADROOM + R * u / (R + u);
  return x < 0 ? -y : y;
}


// runs inside the sound generator interrupt: fixed point only. Renders BLOCK_SIZE samples (-32767..32767)
void DrumMachine::renderBlock(int16_t * dest)
{
  // live hits
  while (m_hitsRead != m_hitsWrite) {
    auto const & hit = m_hits[m_hitsRead];
    startVoice(hit.instrument, hit.velocity);
    m_hitsRead = (m_hitsRead + 1) % HIT_QUEUE_SIZE;
  }

  sequencerAdvance();

  int32_t sum[BLOCK_SIZE] = { };
  auto const decodeTable = DrumSample::s_decodeTable;

  // noise gate level in mix units: one step of the 8 bit output is 256 * 128 / volume * 4 / 3 (see the mix below)
  int const gate = m_gateLevel ? m_gateLevel * (256 * 128 * 4 / 3) / imax(1, m_channel.volume()) : 0;

  for (int i = 0; i < VOICES; ++i) {
    auto & v = m_voices[i];
    if (v.instrument < 0)
      continue;
    auto & ins = m_instruments[v.instrument];

    // gain at the end of this block (Q15): the gain ramps from the previous one, no zipper noise
    int32_t g1 = 0;
    if (ins.generation != v.generation)
      v.fading = true;
    if (!v.fading) {
      int32_t coef = ins.decayCoef;
      if (coef < ENV_ONE) {
        v.env = (int32_t) (((uint32_t) v.env * (uint32_t) coef) >> 16);
        if (v.env < ENV_FLOOR)
          v.fading = true;
      }
      g1 = (int32_t) (((int64_t) v.velocity * ins.level / 100 * v.env) >> 16);
    }
    if (v.fading)
      g1 = 0;

    int32_t  g     = v.gain << 4;
    int32_t  dg    = g1 - v.gain;           // per sample (Q15 << 4) / 16
    VoiceState st = { v.index, v.frac, v.inc, v.length - 1, g, dg, 0, false };
    if (v.pcm16)
      mixVoice((int16_t const *) v.data, nullptr, st, sum);
    else
      mixVoice((uint8_t const *) v.data, decodeTable, st, sum);
    if (st.ended)
      v.instrument = -1;   // end of the sound
    int peak = st.peak;
    v.index = st.index;
    v.frac  = st.frac;
    v.gain  = g1;
    if (v.fading)
      v.instrument = -1;
    else if (gate) {
      // noise gate: the tail below the gate level fades out in the next block
      if (peak >= gate) {
        v.opened = true;
        v.quiet  = 0;
      } else if (v.opened && ++v.quiet >= GATE_BLOCKS)
        v.fading = true;
    }
  }

  // metronome
  if (m_clickPos >= 0) {
    auto click = m_click + m_clickOffset;
    for (int n = 0; n < BLOCK_SIZE && m_clickPos >= 0; ++n) {
      sum[n] += (click[m_clickPos] * m_metronomeLevel) >> 15;
      if (++m_clickPos >= m_clickLength)
        m_clickPos = -1;
    }
  }

  // mix: master volume, headroom 0.75, soft limiter, 8 bit
  int volume = m_channel.volume();
  int peak   = 0;
  for (int n = 0; n < BLOCK_SIZE; ++n) {
    int x = softClip(((sum[n] * volume) >> 7) * 3 / 4);
    int a = x < 0 ? -x : x;
    if (a > peak)
      peak = a;
    dest[n] = iclamp(x, -32767, 32767);
  }
  // meter: peak hold with a decay of about 0.4 s
  m_outputLevel = imax(peak, m_outputLevel - 32767 * BLOCK_SIZE * 5 / (m_sampleRate * 2));

  m_renderCount = m_renderCount + 1;
}


// DrumMachine
////////////////////////////////////////////////////////////////////////////////////////////////////////////



} // end of namespace
