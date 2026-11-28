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
 * @brief This file contains the sample based drum machine: DrumSample, DrumPattern and DrumMachine
 */


#include <stdint.h>
#include <stddef.h>

#include "fabglconf.h"
#include "soundgen.h"



namespace fabgl {



/** \ingroup Enumerations
 * @brief Result of DrumSample::loadWAV()
 */
enum class DrumSampleError {
  None,            /**< Success */
  OpenFailed,      /**< The file cannot be opened */
  InvalidFormat,   /**< Not a RIFF/WAVE file, or the file is damaged */
  Unsupported,     /**< Unsupported encoding (only PCM 8/16/24/32 bit and 32 bit float are supported) */
  OutOfMemory,     /**< Not enough memory for the samples */
  ReadError,       /**< Read error */
};


/** \ingroup Enumerations
 * @brief Sample format of a DrumSample
 */
enum class DrumSampleFormat {
  PCM16,   /**< 16 bit linear: the best quality */
  MuLaw,   /**< 8 bit G.711 mu-law: half the memory, quantization noise about 37 dB below the signal */
};


/**
 * @brief The sound of a drum instrument: 16 bit linear or 8 bit mu-law samples
 *
 * Samples are stored as 16 bit linear values (DrumSampleFormat::PCM16) or as 8 bit G.711 mu-law values
 * (DrumSampleFormat::MuLaw, the companding used by the classic sampling drum machines of the eighties): half the
 * memory, but the quantization noise (about 37 dB below the signal) follows the waveform and is audible on the tails
 * of the tones (bass drum, toms) when the sound generator is oversampled (SoundGenerator::setOversampling()).
 *
 * A sample either refers to constant data (for example a factory sound in flash) or owns a buffer loaded from a WAV
 * file with loadWAV(). Loaded samples go to PSRAM when available.
 *
 * Example:
 *
 *     DrumSample kick(kickData, sizeof(kickData) / 2, 22050);   // constant data, int16_t kickData[]
 *     DrumSample user;
 *     if (user.loadWAV("/sdcard/drums/kick.wav", 22050) == DrumSampleError::None)
 *       drumMachine.setSample(0, &user);
 *
 * @ingroup audio
 */
class DrumSample {

public:

  /** @brief Creates an empty sample */
  DrumSample();

  /**
   * @brief Creates a sample that refers to constant mu-law data (not copied, not freed)
   *
   * @param muLawData Samples, mu-law encoded (see encode())
   * @param length Number of samples
   * @param sampleRate Sample rate in Hertz
   */
  DrumSample(uint8_t const * muLawData, int length, int sampleRate);

  /**
   * @brief Creates a sample that refers to constant 16 bit linear data (not copied, not freed)
   *
   * @param pcmData Samples, 16 bit signed
   * @param length Number of samples
   * @param sampleRate Sample rate in Hertz
   */
  DrumSample(int16_t const * pcmData, int length, int sampleRate);

  ~DrumSample();

  DrumSample(DrumSample const &) = delete;
  DrumSample & operator=(DrumSample const &) = delete;

  /**
   * @brief Loads a WAV file
   *
   * Supports PCM 8, 16, 24, 32 bit and 32 bit float, mono or stereo (mixed to mono), any sample rate (converted to
   * sampleRate). The sound is normalized to the full scale and stored in the specified format (16 bit: 2 bytes per
   * sample, mu-law: 1 byte). The previous content is released.
   *
   * @param filename Path of the file (for example "/sdcard/drums/kick.wav")
   * @param sampleRate Sample rate of the sample (usually the rate of the sound generator)
   * @param maxLength Maximum number of samples: longer sounds are truncated (with a short fade out)
   * @param format Storage format
   *
   * @return DrumSampleError::None on success
   */
  DrumSampleError loadWAV(char const * filename, int sampleRate, int maxLength = 22050 * 4, DrumSampleFormat format = DrumSampleFormat::PCM16);

  /** @brief Releases the samples (the sample becomes empty) */
  void clear();

  /** @brief Gets the samples (int16_t or mu-law bytes, see format()) */
  void const * data() const      { return m_data; }

  /** @brief Gets the sample format */
  DrumSampleFormat format() const { return m_format; }

  /** @brief Gets the number of samples */
  int length() const             { return m_length; }

  /** @brief Gets the sample rate in Hertz */
  int sampleRate() const         { return m_sampleRate; }

  /** @brief Determines whether the sample is empty */
  bool empty() const             { return m_length == 0; }

  /** @brief Determines whether the samples are owned (loaded from a file) */
  bool owned() const             { return m_owned; }

  /** @brief Gets the duration in milliseconds */
  int durationMS() const         { return m_sampleRate ? (int) ((int64_t) m_length * 1000 / m_sampleRate) : 0; }

  /**
   * @brief Encodes a 16 bit linear value to mu-law
   *
   * @param value Linear value (-32768..32767)
   *
   * @return mu-law value
   */
  static uint8_t encode(int value);

  /**
   * @brief Decodes a mu-law value
   *
   * @param value mu-law value
   *
   * @return 16 bit linear value (-32124..32124)
   */
  static int16_t decode(uint8_t value)    { return s_decodeTable[value]; }

  /** @brief Builds the decoding table (called by DrumMachine) */
  static void initDecodeTable();

  // mu-law -> 16 bit linear
  static int16_t s_decodeTable[256];

private:

  void const *     m_data;
  int              m_length;
  int              m_sampleRate;
  DrumSampleFormat m_format;
  bool             m_owned;
};



/**
 * @brief A drum pattern: up to 32 steps (1/16 notes) for 16 instruments
 *
 * Each step stores the velocity of every instrument: 0 = no hit, 1 = soft, 2 = normal, 3 = accent (2 bits per
 * instrument, a 32 bit word per step). A pattern also has its tempo, swing and name.
 *
 * Factory patterns can be written as text, one string per instrument (see setRow()):
 *
 *     pattern.setRow(0, "X...x...X...x...");   // bass drum
 *     pattern.setRow(1, "....X.......X...");   // snare
 *
 * @ingroup audio
 */
struct DrumPattern {

  /** @brief Maximum number of steps */
  static constexpr int MAX_STEPS       = 32;

  /** @brief Number of instruments */
  static constexpr int INSTRUMENTS     = 16;

  /** @brief Maximum name length (terminator not included) */
  static constexpr int NAME_LENGTH     = 15;

  uint32_t steps[MAX_STEPS];         /**< Velocities of the instruments for each step (2 bits per instrument) */
  uint8_t  length;                   /**< Number of steps (1..MAX_STEPS) */
  uint8_t  swing;                    /**< Swing percentage (50 = straight .. 75): delay of the even 1/16 notes */
  uint16_t tempo;                    /**< Tempo in beats per minute (quarter notes) */
  char     name[NAME_LENGTH + 1];    /**< Name */

  DrumPattern() { clear(); }

  /** @brief Removes all hits and sets the defaults: 16 steps, 120 BPM, no swing, no name */
  void clear();

  /** @brief Removes all hits of all instruments */
  void clearSteps();

  /**
   * @brief Gets the velocity of an instrument at a step
   *
   * @param step Step (0..MAX_STEPS-1)
   * @param instrument Instrument (0..INSTRUMENTS-1)
   *
   * @return 0 = no hit, 1 = soft, 2 = normal, 3 = accent
   */
  int get(int step, int instrument) const       { return (steps[step] >> (instrument * 2)) & 3; }

  /**
   * @brief Sets the velocity of an instrument at a step
   *
   * @param step Step (0..MAX_STEPS-1)
   * @param instrument Instrument (0..INSTRUMENTS-1)
   * @param velocity 0 = no hit, 1 = soft, 2 = normal, 3 = accent
   */
  void set(int step, int instrument, int velocity);

  /**
   * @brief Removes all hits of an instrument
   *
   * @param instrument Instrument (0..INSTRUMENTS-1)
   */
  void clearInstrument(int instrument);

  /**
   * @brief Sets the hits of an instrument from a text, one character per step
   *
   * Characters: '.' or ' ' = no hit, '-' = soft, 'x' = normal, 'X' = accent. The text can be shorter than the
   * pattern (the remaining steps are cleared).
   *
   * @param instrument Instrument (0..INSTRUMENTS-1)
   * @param text Steps
   */
  void setRow(int instrument, char const * text);

  /** @brief Determines whether the pattern has no hits */
  bool empty() const;

  /** @brief Sets the name (truncated to NAME_LENGTH characters) */
  void setName(char const * value);
};



/**
 * @brief A sample based drum machine with a step sequencer
 *
 * DrumMachine plays 16 instruments (each one a DrumSample) with up to 24 voices. Every instrument has a level,
 * a tuning (resampling, up to one octave up or down), a decay (shortens the sound) and a mute. Instruments of the
 * same choke group cut each other (for example the closed hi-hat stops the open hi-hat).
 *
 * The sequencer runs inside the sound generator: the timing is exact (16 sample resolution) whatever the
 * application does. It plays a DrumPattern (pattern mode) or a list of patterns (song mode), with tempo and
 * swing of the playing pattern. Patterns can be changed while playing: queuePattern() switches at the end of the
 * current pattern, like the classic drum machines. recordHit() records a hit in real time, quantized to the
 * nearest 1/16 step; setErase() removes the hits of an instrument while the playhead passes them.
 *
 * The parameters can be changed at any time from the application task. The mix has 16 bit resolution, with a soft
 * limiter: enable the oversampled output of the sound generator (SoundGenerator::setOversampling(16)) to keep it on
 * the 8 bit DAC, otherwise the quiet tails of the sounds get a buzzing distortion at their pitch. Without
 * oversampling a noise gate per voice (setNoiseGate()) stops a sound when its tail falls to the last steps of the
 * 8 bit output.
 *
 * Example:
 *
 *     SoundGenerator soundGenerator(22050, GPIO_NUM_25, SoundGenMethod::DAC);
 *     DrumMachine    drums;
 *     DrumSample     kick(kickData, sizeof(kickData), 22050);
 *     DrumPattern    pattern;
 *
 *     soundGenerator.setOversampling(16);   // before begin(): 16 bit resolution on the 8 bit DAC
 *     drums.begin(&soundGenerator);
 *     drums.setSample(0, &kick);
 *     pattern.setRow(0, "X...x...X...x...");
 *     drums.setPattern(&pattern);
 *     drums.play();
 *
 * @ingroup audio
 */
class DrumMachine {

public:

  /** @brief Number of instruments */
  static constexpr int INSTRUMENTS    = DrumPattern::INSTRUMENTS;

  /** @brief Number of voices (sounds playing at the same time) */
  static constexpr int VOICES         = 24;

  /** @brief Samples rendered at once: the timing resolution of the sequencer */
  static constexpr int BLOCK_SIZE     = 16;

  /** @brief Minimum tempo (BPM) */
  static constexpr int MIN_TEMPO      = 30;

  /** @brief Maximum tempo (BPM) */
  static constexpr int MAX_TEMPO      = 300;

  /** @brief Maximum number of entries of a song */
  static constexpr int MAX_SONG_STEPS = 64;

  DrumMachine();

  ~DrumMachine();

  /**
   * @brief Attaches the drum machine to the sound generator and starts the sound generator
   *
   * Call SoundGenerator::setOversampling() before begin(). With oversampling the noise gate is disabled
   * (setNoiseGate(0)): the quiet tails keep their resolution.
   *
   * @param soundGenerator The sound generator
   */
  void begin(SoundGenerator * soundGenerator);

  /** @brief Gets the sample rate of the sound generator */
  int sampleRate()                              { return m_sampleRate; }


  //// instruments ////

  /**
   * @brief Sets the sound of an instrument
   *
   * The voices playing the previous sound are stopped: after this call the previous sample can be destroyed.
   *
   * @param instrument Instrument (0..INSTRUMENTS-1)
   * @param sample The sound (not copied, it must exist while assigned). nullptr = no sound
   */
  void setSample(int instrument, DrumSample const * sample);

  /** @brief Gets the sound of an instrument */
  DrumSample const * sample(int instrument)     { return m_instruments[instrument].sample; }

  /**
   * @brief Sets the level of an instrument
   *
   * @param instrument Instrument (0..INSTRUMENTS-1)
   * @param value Level (0..100)
   */
  void setLevel(int instrument, int value);

  /** @brief Gets the level of an instrument (0..100) */
  int level(int instrument)                     { return m_instruments[instrument].level; }

  /**
   * @brief Sets the tuning of an instrument
   *
   * @param instrument Instrument (0..INSTRUMENTS-1)
   * @param cents Tuning in cents (-1200..1200, 100 = one semitone)
   */
  void setTune(int instrument, int cents);

  /** @brief Gets the tuning of an instrument in cents */
  int tune(int instrument)                      { return m_instruments[instrument].tune; }

  /**
   * @brief Sets the decay of an instrument
   *
   * @param instrument Instrument (0..INSTRUMENTS-1)
   * @param value 100 = the whole sound, lower values fade the sound out faster (0 = about 15 ms)
   */
  void setDecay(int instrument, int value);

  /** @brief Gets the decay of an instrument (0..100) */
  int decay(int instrument)                     { return m_instruments[instrument].decay; }

  /**
   * @brief Mutes an instrument: the sequencer doesn't play it (trigger() still does)
   *
   * @param instrument Instrument (0..INSTRUMENTS-1)
   * @param value True to mute
   */
  void setMute(int instrument, bool value)      { m_instruments[instrument].mute = value; }

  /** @brief Determines whether an instrument is muted */
  bool mute(int instrument)                     { return m_instruments[instrument].mute; }

  /**
   * @brief Sets the choke group of an instrument
   *
   * Instruments of the same group cut each other: a hit stops the sounds of the other instruments of the group.
   *
   * @param instrument Instrument (0..INSTRUMENTS-1)
   * @param group 0 = none, 1..255 = group
   */
  void setChokeGroup(int instrument, int group) { m_instruments[instrument].chokeGroup = group; }

  /** @brief Gets the choke group of an instrument */
  int chokeGroup(int instrument)                { return m_instruments[instrument].chokeGroup; }

  /**
   * @brief Plays an instrument now
   *
   * @param instrument Instrument (0..INSTRUMENTS-1)
   * @param velocity 1 = soft, 2 = normal, 3 = accent
   */
  void trigger(int instrument, int velocity = 2);

  /**
   * @brief Counts the hits of an instrument (live and sequencer), to show the activity
   *
   * @param instrument Instrument (0..INSTRUMENTS-1)
   *
   * @return A counter incremented at every hit
   */
  uint8_t hitCount(int instrument)              { return m_hitCount[instrument]; }

  /** @brief Determines whether an instrument is sounding */
  bool sounding(int instrument);

  /**
   * @brief Sets the gain of the velocities
   *
   * Default: soft 50, normal 80, accent 100.
   *
   * @param soft Gain of soft hits (0..100 percent)
   * @param normal Gain of normal hits (0..100 percent)
   * @param accent Gain of accented hits (0..100 percent)
   */
  void setVelocityGains(int soft, int normal, int accent);

  /**
   * @brief Sets the noise gate of the voices
   *
   * A voice stops (with a short fade) when its output stays below the gate level for 384 samples (17 ms at
   * 22050 Hz: half a period of a 30 Hz tone). The level is measured in steps of the 8 bit output, after the master
   * volume: the tail of a sound at 1-3 steps is quantization noise (a tone becomes a square wave at the same pitch).
   * A voice is gated only after its output has gone above the level, so a sound starting with a silence is not cut.
   *
   * Useful only without the oversampled output of the sound generator (begin() disables the gate when the sound
   * generator is oversampled).
   *
   * @param level Gate level in steps of the 8 bit output (0 = gate disabled, default 3)
   */
  void setNoiseGate(int level)                  { m_gateLevel = level < 0 ? 0 : level; }


  //// mix ////

  /**
   * @brief Gets the sound generator channel that plays the drum machine
   *
   * Its volume (WaveformGenerator::setVolume(), 0..127) is the master volume.
   */
  WaveformGenerator & channel()                 { return m_channel; }

  /**
   * @brief Gets the output level (peak, with a short decay), to show a meter
   *
   * @return Output level (0..100)
   */
  int outputLevel()                             { return m_outputLevel * 100 / 32767; }


  //// sequencer ////

  /**
   * @brief Sets the pattern to play (now)
   *
   * @param pattern The pattern (not copied, it must exist while assigned)
   */
  void setPattern(DrumPattern * pattern);

  /**
   * @brief Sets the pattern to play at the end of the current one (immediately when stopped)
   *
   * @param pattern The pattern
   */
  void queuePattern(DrumPattern * pattern);

  /** @brief Gets the playing pattern */
  DrumPattern * pattern()                       { return m_pattern; }

  /** @brief Gets the queued pattern, nullptr if none */
  DrumPattern * queuedPattern()                 { return m_nextPattern; }

  /**
   * @brief Sets the song: a list of patterns played in sequence by playSong()
   *
   * @param patterns The patterns (the array is copied, the patterns must exist while assigned)
   * @param count Number of patterns (0..MAX_SONG_STEPS)
   * @param loop If true the song restarts from the beginning, otherwise the sequencer stops at the end
   */
  void setSong(DrumPattern * const * patterns, int count, bool loop = true);

  /** @brief Starts playing the pattern from the first step */
  void play();

  /**
   * @brief Starts playing the song
   *
   * @param position First song entry to play
   */
  void playSong(int position = 0);

  /** @brief Stops the sequencer (the sounds play until they end) */
  void stop();

  /** @brief Determines whether the sequencer is playing */
  bool playing()                                { return m_playing; }

  /** @brief Determines whether the sequencer is playing the song */
  bool playingSong()                            { return m_playing && m_songMode; }

  /** @brief Gets the song entry that is playing (-1 = not playing the song) */
  int songPosition()                            { return m_playing && m_songMode ? m_songPos : -1; }

  /** @brief Gets the step that is playing (-1 = stopped) */
  int step()                                    { return m_playing ? m_step : -1; }

  /** @brief Counts the completed repetitions of the playing pattern */
  int loops()                                   { return m_loops; }

  /**
   * @brief Sets the tempo of the playing pattern
   *
   * @param bpm Beats (quarter notes) per minute (MIN_TEMPO..MAX_TEMPO)
   */
  void setTempo(int bpm);

  /**
   * @brief Sets the swing of the playing pattern
   *
   * @param percent 50 = straight, up to 75: the even 1/16 notes are delayed
   */
  void setSwing(int percent);

  /**
   * @brief Records a hit in the playing pattern, quantized to the nearest step, and plays it
   *
   * When the sequencer is stopped the instrument is just played.
   *
   * @param instrument Instrument (0..INSTRUMENTS-1)
   * @param velocity 1 = soft, 2 = normal, 3 = accent
   *
   * @return The recorded step, -1 if not recorded
   */
  int recordHit(int instrument, int velocity = 2);

  /**
   * @brief Erases the hits of instruments while the playhead passes them
   *
   * @param mask Bit mask of the instruments to erase (bit 0 = instrument 0), 0 = none
   */
  void setErase(uint32_t mask)                  { m_eraseMask = mask; }

  /**
   * @brief Enables the metronome: a click on every quarter note, accented on the first beat
   *
   * @param value True to enable
   * @param volume Click level (0..100)
   */
  void setMetronome(bool value, int volume = 60);

  /** @brief Determines whether the metronome is enabled */
  bool metronome()                              { return m_metronome; }

  /**
   * @brief Calculates the duration of a step
   *
   * @param tempo Tempo in BPM
   *
   * @return Step (1/16 note) duration in milliseconds
   */
  static int stepDurationMS(int tempo)          { return 15000 / tempo; }


private:

  static constexpr int ENV_ONE   = 1 << 16;       // envelope full level
  static constexpr int ENV_FLOOR = 64;            // below this level the voice stops
  static constexpr int GATE_BLOCKS = 24;          // noise gate hold time (blocks)

  struct Instrument {
    DrumSample const * volatile sample;
    volatile uint32_t  pitchInc;       // Q16 (65536 = sample rate of the sound generator)
    volatile int32_t   decayCoef;      // Q16 per block, ENV_ONE = no decay
    volatile int16_t   level;          // 0..100
    int16_t            tune;           // cents
    int8_t             decay;          // 0..100
    volatile bool      mute;
    volatile uint8_t   chokeGroup;
    volatile uint8_t   generation;     // incremented when the sample changes: stops its voices
  };

  struct Voice {
    void const *    data;
    bool            pcm16;      // int16_t samples, else mu-law
    uint32_t        length;
    uint32_t        index;      // integer part of the position
    uint32_t        frac;       // fractional part of the position (Q16)
    uint32_t        inc;        // Q16
    int32_t         velocity;   // Q15
    int32_t         env;        // Q16
    int32_t         gain;       // Q15, gain at the end of the previous block (ramps)
    int8_t          instrument; // -1 = idle
    uint8_t         generation;
    bool            fading;     // fades to 0 in the next block, then stops
    bool            opened;     // the output went above the gate level
    uint8_t         quiet;      // consecutive blocks below the gate level
    uint32_t        age;
  };

  class Channel : public WaveformGenerator {
  public:
    Channel(DrumMachine * dm) : m_dm(dm), m_pos(BLOCK_SIZE) { }
    int getSample16()
    {
      if (m_pos >= BLOCK_SIZE) {
        m_dm->renderBlock(m_block);
        m_pos = 0;
      }
      return m_block[m_pos++];
    }
    int getSample()
    {
      int x = (getSample16() + 128) >> 8;
      return x > 127 ? 127 : (x < -127 ? -127 : x);
    }
    void setFrequency(int value)    { }
  private:
    DrumMachine * m_dm;
    int16_t       m_block[BLOCK_SIZE];
    int           m_pos;
  };

  // pending live hits (written by the application, consumed by the sound generator)
  static constexpr int HIT_QUEUE_SIZE = 32;
  struct Hit {
    int8_t instrument;
    int8_t velocity;
  };

  void renderBlock(int16_t * dest);
  void sequencerAdvance();
  void playStep();
  void startVoice(int instrument, int velocity);
  void updateTiming();
  void switchPattern(DrumPattern * pattern);
  void waitRender();

  SoundGenerator *        m_soundGenerator;
  int                     m_sampleRate;
  Channel                 m_channel;
  Instrument              m_instruments[INSTRUMENTS];
  Voice                   m_voices[VOICES];
  uint32_t                m_voiceAge;
  volatile uint8_t        m_hitCount[INSTRUMENTS];
  int32_t                 m_velocityGain[4];     // Q15

  Hit                     m_hits[HIT_QUEUE_SIZE];
  volatile int            m_hitsWrite;
  volatile int            m_hitsRead;

  DrumPattern * volatile  m_pattern;
  DrumPattern * volatile  m_nextPattern;
  DrumPattern *           m_song[MAX_SONG_STEPS];
  volatile int            m_songLength;
  volatile bool           m_songLoop;
  volatile bool           m_songMode;
  volatile int            m_songPos;
  volatile bool           m_playing;
  volatile bool           m_startRequest;
  volatile int            m_step;
  volatile int32_t        m_counter;            // samples to the next step (Q8)
  volatile int32_t        m_stepLength[2];      // Q8: even and odd steps (swing)
  volatile bool           m_timingChanged;
  volatile int            m_loops;
  volatile uint32_t       m_eraseMask;
  volatile int8_t         m_skipStep[INSTRUMENTS];  // recorded hits already played live

  volatile bool           m_metronome;
  int                     m_metronomeLevel;     // Q15
  int                     m_gateLevel;          // noise gate, steps of the 8 bit output
  int16_t *               m_click;              // click sound (two pitches)
  int                     m_clickLength;
  int                     m_clickPos;           // -1 = idle
  int                     m_clickOffset;        // 0 = accent, m_clickLength = normal

  volatile uint32_t       m_renderCount;
  int32_t                 m_outputLevel;
};



} // end of namespace
