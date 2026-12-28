#include "rio_ws143c_audio.h"
#include "rio_ws143c_bus.h"
#include "rio_board_ws143c_map.h"

#ifdef ARDUINO_ARCH_ESP32
#include <Arduino.h>
#include <driver/i2s_std.h>
#include <atomic>
#include <algorithm>
#include <cstring>

namespace {
bool audio_inited = false;
i2s_chan_handle_t i2s_tx = nullptr;
i2s_chan_handle_t i2s_rx = nullptr;
uint32_t active_rate = 0;
std::atomic<uint8_t> vol_pct{65};
std::atomic<bool> vol_muted{false};

bool es8311_wr(uint8_t reg, uint8_t val) {
 return rio_ws143c_i2c_write_reg(rio_ws143c::codec_dac_address, reg, val);
}
bool es7210_wr(uint8_t reg, uint8_t val) {
 return rio_ws143c_i2c_write_reg(rio_ws143c::codec_adc_address, reg, val);
}

bool init_es8311(uint32_t rate) {
 // MCLK = 256 * fs; slave mode I2S 16-bit
 const uint8_t clk_div = (rate == 16000) ? 0x10 : 0x10;
 const struct { uint8_t r, v; } seq[] = {
  {0x00, 0x80}, // Reset
  {0x01, 0x3F}, // MCLK on, all clocks enabled
  {0x02, 0x00}, // Mult=1, PreDiv=1
  {0x03, clk_div},
  {0x04, 0x10}, // LRCK divider
  {0x05, 0x00},
  {0x06, 0x03}, // BCLK divider
  {0x07, 0x00},
  {0x08, 0xFF},
  {0x09, 0x0C}, // SDP IN: I2S 16-bit
  {0x0A, 0x0C}, // SDP OUT: I2S 16-bit
  {0x0D, 0x01}, // Power up analog
  {0x0E, 0x02}, // Analog PGA/ADC bias
  {0x12, 0x00}, // Power up DAC
  {0x13, 0x10}, // Enable output driver
  {0x1C, 0x6A}, // DC offset cancellation
  {0x32, 0xBF}, // DAC volume (0 dB ~ 0xBF)
  {0x37, 0x08}, // DAC EQ bypass
 };
 for (const auto& kv : seq) {
  if (!es8311_wr(kv.r, kv.v)) return false;
  if (kv.r == 0x00) delay(5);
 }
 return true;
}

bool init_es7210() {
 const struct { uint8_t r, v; } seq[] = {
  {0x00, 0xFF}, // Reset
  {0x00, 0x41}, // Normal mode
  {0x01, 0x3F}, // Enable clocks
  {0x03, 0x08}, // OSR
  {0x04, 0x03}, // LRCK div H
  {0x05, 0x00}, // LRCK div L
  {0x06, 0x04}, // Power down control clear
  {0x07, 0x20}, // I2S 16-bit, slave
  {0x08, 0x10}, // SDOUT1 enabled
  {0x11, 0x60}, // MCLK/LRCK ratio
  {0x40, 0x42}, // Analog power up
  {0x41, 0x70}, // MICBIAS12 = 2.8V
  {0x42, 0x70}, // MICBIAS34
  {0x43, 0x1B}, // MIC1 PGA gain (+27 dB)
  {0x44, 0x1B}, // MIC2 PGA gain (+27 dB)
  {0x45, 0x00}, // MIC3 (AEC ref) 0 dB
  {0x46, 0x00}, // MIC4
  {0x47, 0x08}, // Enable MIC1/2
  {0x48, 0x08},
  {0x4B, 0x0F}, // Enable ADCs
  {0x4C, 0x0F},
  {0x00, 0x71}, // Start ADC
 };
 for (const auto& kv : seq) {
  if (!es7210_wr(kv.r, kv.v)) return false;
  if (kv.r == 0x00 && kv.v == 0xFF) delay(5);
 }
 return true;
}

void teardown_i2s() {
 if (i2s_tx) { i2s_channel_disable(i2s_tx); i2s_del_channel(i2s_tx); i2s_tx = nullptr; }
 if (i2s_rx) { i2s_channel_disable(i2s_rx); i2s_del_channel(i2s_rx); i2s_rx = nullptr; }
 active_rate = 0;
}

bool setup_i2s(uint32_t rate) {
 if (i2s_tx && i2s_rx && active_rate == rate) return true;
 teardown_i2s();
 i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
 chan.dma_desc_num = 6;
 chan.dma_frame_num = 256;
 if (i2s_new_channel(&chan, &i2s_tx, &i2s_rx) != ESP_OK) {
  i2s_tx = nullptr; i2s_rx = nullptr;
  return false;
 }
 i2s_std_config_t std{};
 std.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(rate);
 std.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
 std.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
 std.gpio_cfg.mclk = static_cast<gpio_num_t>(rio_ws143c::i2s_mclk);
 std.gpio_cfg.bclk = static_cast<gpio_num_t>(rio_ws143c::i2s_sclk);
 std.gpio_cfg.ws   = static_cast<gpio_num_t>(rio_ws143c::i2s_lrck);
 std.gpio_cfg.dout = static_cast<gpio_num_t>(rio_ws143c::i2s_dout);
 std.gpio_cfg.din  = static_cast<gpio_num_t>(rio_ws143c::i2s_din);
 if (i2s_channel_init_std_mode(i2s_tx, &std) != ESP_OK ||
     i2s_channel_init_std_mode(i2s_rx, &std) != ESP_OK ||
     i2s_channel_enable(i2s_tx) != ESP_OK ||
     i2s_channel_enable(i2s_rx) != ESP_OK) {
  teardown_i2s();
  return false;
 }
 active_rate = rate;
 return true;
}

bool cap_begin(void*, uint32_t rate) {
 if (!audio_inited || (rate != 16000 && rate != 24000)) return false;
 digitalWrite(rio_ws143c::pa_ctrl, LOW);
 return setup_i2s(rate) && init_es7210();
}

int cap_read(void*, int16_t* out, size_t n) {
 if (!i2s_rx || !out || !n || n > 512) return -1;
 int16_t stereo[1024]{};
 size_t bytes = 0;
 const esp_err_t e = i2s_channel_read(i2s_rx, stereo, n * 4u, &bytes, 40);
 if ((e != ESP_OK && e != ESP_ERR_TIMEOUT) || (bytes % 4u) != 0) return -1;
 const size_t frames = bytes / 4u;
 for (size_t i = 0; i < frames; ++i) {
  // Left channel carries primary MIC1 from ES7210 SDOUT1
  out[i] = stereo[2 * i];
 }
 return static_cast<int>(frames);
}

void cap_end(void*) {}

bool play_begin(void*, uint32_t rate, size_t n) {
 if (!audio_inited || (rate != 16000 && rate != 24000) || !n) return false;
 digitalWrite(rio_ws143c::pa_ctrl, LOW);
 if (!setup_i2s(rate) || !init_es8311(rate)) return false;
 digitalWrite(rio_ws143c::pa_ctrl, HIGH);
 delay(10); // NS4150B pop-suppression settle
 return true;
}

bool play_write(void*, const int16_t* in, size_t n) {
 if (!i2s_tx || !in || !n || n > 512) return false;
 int16_t stereo[1024];
 const unsigned gain = vol_muted.load() ? 0u : vol_pct.load();
 for (size_t i = 0; i < n; ++i) {
  const int16_t s = static_cast<int16_t>((int32_t(in[i]) * int32_t(gain)) / 100);
  stereo[2 * i] = stereo[2 * i + 1] = s;
 }
 size_t done = 0;
 return i2s_channel_write(i2s_tx, stereo, n * 4u, &done, 80) == ESP_OK && done == n * 4u;
}

void play_end(void*, bool stopped) {
 if (!stopped && i2s_tx) {
  int16_t zero[512]{};
  size_t done = 0;
  for (int i = 0; i < 3; ++i) {
   if (i2s_channel_write(i2s_tx, zero, sizeof(zero), &done, 50) != ESP_OK) break;
  }
 }
 digitalWrite(rio_ws143c::pa_ctrl, LOW);
}

uint32_t now_ms(void*) { return millis(); }
} // namespace

bool rio_ws143c_audio_init() {
 if (audio_inited) return true;
 if (!rio_ws143c_bus_ready() && !rio_ws143c_bus_init()) return false;
 pinMode(rio_ws143c::pa_ctrl, OUTPUT);
 digitalWrite(rio_ws143c::pa_ctrl, LOW);
 pinMode(rio_ws143c::codec_en, OUTPUT);
 digitalWrite(rio_ws143c::codec_en, HIGH);
 delay(20);
 if (!setup_i2s(24000) || !init_es8311(24000) || !init_es7210()) return false;
 audio_inited = true;
 return true;
}

void rio_ws143c_audio_volume(uint8_t level, bool mute, void*) {
 vol_pct.store(std::min<uint8_t>(100, level));
 vol_muted.store(mute);
}

RioVoiceBsp rio_ws143c_audio_callbacks() {
 RioVoiceBsp b{};
 b.capture_begin  = cap_begin;
 b.capture_read   = cap_read;
 b.capture_end    = cap_end;
 b.playback_begin = play_begin;
 b.playback_write = play_write;
 b.playback_end   = play_end;
 b.now_ms         = now_ms;
 return b;
}
#else
bool rio_ws143c_audio_init() { return false; }
void rio_ws143c_audio_volume(uint8_t, bool, void*) {}
RioVoiceBsp rio_ws143c_audio_callbacks() { return {}; }
#endif
