// LovyanGFX panel configuration for the LilyGo T-Display-S3.
// 1.9" ST7789, 170x320, driven over an 8-bit i80 parallel bus.
// Note: GPIO15 (PWR_ON / LCD power enable) must be driven HIGH before lcd.init()
//       — done in Display::begin().
#pragma once

#define LGFX_USE_V1
#include <LovyanGFX.hpp>

// Backlight (GPIO38) is driven directly via LEDC in Display::begin(), not through
// LovyanGFX's Light_PWM — more reliable on the Arduino-ESP32 v3 core.
class LGFX_TDisplayS3 : public lgfx::LGFX_Device {
  lgfx::Panel_ST7789   _panel;
  lgfx::Bus_Parallel8  _bus;

 public:
  LGFX_TDisplayS3() {
    {  // 8-bit parallel (i80) bus
      auto cfg = _bus.config();
      cfg.freq_write = 20000000;
      cfg.pin_wr = 8;
      cfg.pin_rd = 9;
      cfg.pin_rs = 7;  // D/C
      cfg.pin_d0 = 39;
      cfg.pin_d1 = 40;
      cfg.pin_d2 = 41;
      cfg.pin_d3 = 42;
      cfg.pin_d4 = 45;
      cfg.pin_d5 = 46;
      cfg.pin_d6 = 47;
      cfg.pin_d7 = 48;
      _bus.config(cfg);
      _panel.setBus(&_bus);
    }
    {  // ST7789 panel
      auto cfg = _panel.config();
      cfg.pin_cs = 6;
      cfg.pin_rst = 5;
      cfg.pin_busy = -1;
      cfg.panel_width = 170;
      cfg.panel_height = 320;
      cfg.offset_x = 35;
      cfg.offset_y = 0;
      cfg.offset_rotation = 0;
      cfg.readable = false;
      cfg.invert = true;
      cfg.rgb_order = false;
      cfg.dlen_16bit = false;
      cfg.bus_shared = false;
      _panel.config(cfg);
    }
    setPanel(&_panel);
  }
};
