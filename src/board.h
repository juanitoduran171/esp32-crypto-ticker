#pragma once
// Configuración de pantalla (GC9A01 240x240) y táctil (CST816S) para LovyanGFX.
// Si tu placa no es ninguna de estas, copia un bloque y ajusta los pines.

#define LGFX_USE_V1
#include <LovyanGFX.hpp>

#if defined(BOARD_ESP32_2424S012)          // ESP32-C3 1.28" (ESP32-2424S012)
  #define LCD_SCLK   6
  #define LCD_MOSI   7
  #define LCD_MISO  -1
  #define LCD_DC     2
  #define LCD_CS    10
  #define LCD_RST   -1
  #define LCD_BL     3
  #define TP_SDA     4
  #define TP_SCL     5
  #define TP_INT     0
  #define TP_RST     1
#elif defined(BOARD_WAVESHARE_S3_128)      // Waveshare ESP32-S3-Touch-LCD-1.28
  #define LCD_SCLK  10
  #define LCD_MOSI  11
  #define LCD_MISO  12
  #define LCD_DC     8
  #define LCD_CS     9
  #define LCD_RST   14
  #define LCD_BL     2
  #define TP_SDA     6
  #define TP_SCL     7
  #define TP_INT     5
  #define TP_RST    13
#else
  #error "Define la placa: BOARD_ESP32_2424S012 o BOARD_WAVESHARE_S3_128 (ver platformio.ini)"
#endif

// Gira la imagen si tu pantalla sale girada (0..3)
#ifndef LCD_ROTATION
  #define LCD_ROTATION 0
#endif

class LGFX : public lgfx::LGFX_Device {
  lgfx::Panel_GC9A01  _panel;
  lgfx::Bus_SPI       _bus;
  lgfx::Light_PWM     _light;
  lgfx::Touch_CST816S _touch;

public:
  LGFX() {
    {
      auto cfg = _bus.config();
      cfg.spi_host    = SPI2_HOST;
      cfg.spi_mode    = 0;
      cfg.freq_write  = 40000000;
      cfg.freq_read   = 16000000;
      cfg.spi_3wire   = true;
      cfg.use_lock    = true;
      cfg.dma_channel = SPI_DMA_CH_AUTO;
      cfg.pin_sclk    = LCD_SCLK;
      cfg.pin_mosi    = LCD_MOSI;
      cfg.pin_miso    = LCD_MISO;
      cfg.pin_dc      = LCD_DC;
      _bus.config(cfg);
      _panel.setBus(&_bus);
    }
    {
      auto cfg = _panel.config();
      cfg.pin_cs           = LCD_CS;
      cfg.pin_rst          = LCD_RST;
      cfg.pin_busy         = -1;
      cfg.memory_width     = 240;
      cfg.memory_height    = 240;
      cfg.panel_width      = 240;
      cfg.panel_height     = 240;
      cfg.offset_x         = 0;
      cfg.offset_y         = 0;
      cfg.offset_rotation  = LCD_ROTATION;
      cfg.dummy_read_pixel = 8;
      cfg.dummy_read_bits  = 1;
      cfg.readable         = false;
      cfg.invert           = true;
      cfg.rgb_order        = false;
      cfg.dlen_16bit       = false;
      cfg.bus_shared       = false;
      _panel.config(cfg);
    }
    {
      auto cfg = _light.config();
      cfg.pin_bl      = LCD_BL;
      cfg.invert      = false;
      cfg.freq        = 44100;
      cfg.pwm_channel = 0;
      _light.config(cfg);
      _panel.setLight(&_light);
    }
    {
      auto cfg = _touch.config();
      cfg.x_min           = 0;
      cfg.x_max           = 239;
      cfg.y_min           = 0;
      cfg.y_max           = 239;
      cfg.pin_int         = TP_INT;
      cfg.pin_rst         = TP_RST;
      cfg.bus_shared      = false;
      cfg.offset_rotation = LCD_ROTATION;
      cfg.i2c_port        = 0;
      cfg.i2c_addr        = 0x15;
      cfg.pin_sda         = TP_SDA;
      cfg.pin_scl         = TP_SCL;
      cfg.freq            = 400000;
      _touch.config(cfg);
      _panel.setTouch(&_touch);
    }
    setPanel(&_panel);
  }
};
