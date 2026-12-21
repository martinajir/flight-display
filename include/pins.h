#pragma once
// Elecrow CrowPanel ESP32 5.79" E-paper HMI (DIS08792E), ESP32-S3-WROOM-1-N8R8.
// Verified against Elecrow's schematics V1.0/V1.2/V1.3 (net names IO7_LCD_3.3_CTL,
// IO45_CS, IO46_D/C, IO47_RES, IO48_BUSY, IO11_SPI_MOSI, IO12_SPI_CLK) and the
// vendor Arduino examples (spi.h, pinMode(7, OUTPUT); digitalWrite(7, HIGH)).

#define EPD_PWR 7    // display power enable: drive HIGH before talking to the panel
#define EPD_CS 45
#define EPD_DC 46
#define EPD_RST 47
#define EPD_BUSY 48
#define EPD_SCK 12
#define EPD_MOSI 11

// MENU, the bottom button (active-low, INPUT_PULLUP), toggles overview / radar map.
#define BTN_MENU 2

// Unused by this firmware, listed for reference.
#define BTN_EXIT 1
#define ROTARY_UP 6
#define ROTARY_DOWN 4
#define ROTARY_CLICK 5
