#include "display.h"

#include <GxEPD2_BW.h>
#include <SPI.h>
#include <U8g2_for_Adafruit_GFX.h>

#include "config.h"
#include "pins.h"

namespace display {

namespace {

// Good Display GDEY0579T93-type panel: 792x272, two cascaded SSD1683 controllers,
// as used on the CrowPanel 5.79". Supported by GxEPD2 since 1.5.9.
using Panel = GxEPD2_579_GDEY0579T93;
GxEPD2_BW<Panel, Panel::HEIGHT> epd(Panel(EPD_CS, EPD_DC, EPD_RST, EPD_BUSY));
U8G2_FOR_ADAFRUIT_GFX u8g2;

constexpr int kFullRefreshEvery = 20;      // partial refreshes between de-ghosting full refreshes
int partialSinceFull = kFullRefreshEvery;  // forces a full refresh first

constexpr int kW = Panel::WIDTH;   // 792
constexpr int kH = Panel::HEIGHT;  // 272
constexpr int kSplitX = 484;       // hero | list divider
constexpr int kBannerTop = 214;
constexpr int kFooterLine = 244;

int textWidth(const std::string& s) { return u8g2.getUTF8Width(s.c_str()); }

// Shortens s (UTF-8 aware) with a trailing ".." until it fits maxW pixels.
std::string fit(std::string s, int maxW) {
  if (textWidth(s) <= maxW) return s;
  while (!s.empty()) {
    do {
      s.pop_back();
    } while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80);
    if (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0) == 0xC0) s.pop_back();
    if (textWidth(s + "..") <= maxW) return s + "..";
  }
  return s;
}

// Draws s (shortened to maxW pixels) and returns the x position just after it.
int text(int x, int y, const std::string& s, const uint8_t* font, int maxW = kW) {
  u8g2.setFont(font);
  const std::string f = fit(s, maxW);
  u8g2.setCursor(x, y);
  u8g2.print(f.c_str());
  return x + textWidth(f);
}
void textRight(int xRight, int y, const std::string& s, const uint8_t* font) {
  u8g2.setFont(font);
  u8g2.setCursor(xRight - textWidth(s), y);
  u8g2.print(s.c_str());
}

void textCentered(int y, const std::string& s, const uint8_t* font) {
  u8g2.setFont(font);
  const std::string f = fit(s, kW - 24);
  u8g2.setCursor((kW - textWidth(f)) / 2, y);
  u8g2.print(f.c_str());
}

void drawArrow(int x, int yMid, int len) {
  epd.fillRect(x, yMid - 1, len - 8, 3, GxEPD_BLACK);
  epd.fillTriangle(x + len - 10, yMid - 7, x + len - 10, yMid + 7, x + len, yMid, GxEPD_BLACK);
}

void drawHero(const fd::ScreenModel& m) {
  const int left = 12, right = kSplitX - 12;
  int x = text(left, 48, m.heroIdent, u8g2_font_helvB24_tf, 220);
  if (!m.heroAirline.empty()) text(x + 16, 46, m.heroAirline, u8g2_font_helvR14_tf, right - x - 16);

  if (!m.originCode.empty()) {
    const int cityW = 110;  // each city name is shortened to fit
    x = text(left, 92, m.originCode, u8g2_font_helvB18_tf);
    x = text(x + 6, 92, m.originCity, u8g2_font_helvR12_tf, cityW);
    drawArrow(x + 10, 85, 30);
    x = text(x + 50, 92, m.destCode, u8g2_font_helvB18_tf);
    text(x + 6, 92, m.destCity, u8g2_font_helvR12_tf, right - x - 6);
  } else {
    text(left, 90, "Route unknown", u8g2_font_helvR12_tf);
  }
  text(left, 128, m.heroAircraft, u8g2_font_helvR14_tf, right - left);

  static const char* const kLabels[4] = {"ALTITUDE", "SPEED", "DISTANCE", "DIRECTION"};
  const std::string* values[4] = {&m.heroAlt, &m.heroSpeed, &m.heroDist, &m.heroDir};
  const int colX[4] = {left, left + 128, left + 226, left + 338};
  for (int i = 0; i < 4; ++i) {
    text(colX[i], 168, kLabels[i], u8g2_font_helvR08_tf);
    text(colX[i], 198, *values[i], u8g2_font_helvB18_tf, (i < 3 ? colX[i + 1] - 6 : right) - colX[i]);
  }
}

void drawList(const fd::ScreenModel& m) {
  const int left = kSplitX + 12, right = kW - 10;
  text(left, 30, m.listHeader, u8g2_font_helvB12_tf, right - left);
  epd.drawFastHLine(left, 38, right - left, GxEPD_BLACK);
  for (int i = 0; i < m.rowCount; ++i) {
    const int y = 66 + i * 36;
    const fd::ScreenRow& r = m.rows[i];
    text(left, y, r.ident, u8g2_font_helvB12_tf, 92);
    text(left + 96, y, r.type, u8g2_font_helvR12_tf, 50);
    textRight(right - 70, y, r.alt, u8g2_font_helvR12_tf);
    textRight(right, y, r.dist, u8g2_font_helvR12_tf);
  }
}

void drawBannerAndFooter(const fd::ScreenModel& m) {
  if (!m.banner.empty()) {
    epd.fillRect(0, kBannerTop, kW, kFooterLine - kBannerTop - 2, GxEPD_BLACK);
    u8g2.setForegroundColor(GxEPD_WHITE);
    u8g2.setBackgroundColor(GxEPD_BLACK);
    text(10, kBannerTop + 20, m.banner, u8g2_font_helvB12_tf, kW - 20);
    u8g2.setForegroundColor(GxEPD_BLACK);
    u8g2.setBackgroundColor(GxEPD_WHITE);
  }
  epd.drawFastHLine(0, kFooterLine, kW, GxEPD_BLACK);
  u8g2.setFont(u8g2_font_helvR10_tf);
  const int updatedW = m.updated.empty() ? 0 : textWidth(m.updated) + 20;
  text(8, kH - 9, m.credit, u8g2_font_helvR10_tf, kW - 16 - updatedW);
  if (!m.updated.empty()) textRight(kW - 8, kH - 9, m.updated, u8g2_font_helvR10_tf);
}

void drawModel(const fd::ScreenModel& m) {
  epd.fillScreen(GxEPD_WHITE);
  if (m.kind == fd::ScreenModel::Kind::Flights) {
    drawHero(m);
    epd.drawFastVLine(kSplitX, 8, kBannerTop - 16, GxEPD_BLACK);
    drawList(m);
  } else {
    textCentered(110, m.headline, u8g2_font_helvB24_tf);
    textCentered(150, m.detail, u8g2_font_helvR14_tf);
  }
  drawBannerAndFooter(m);
}

}  // namespace

void begin() {
  pinMode(EPD_PWR, OUTPUT);
  digitalWrite(EPD_PWR, HIGH);  // panel has no power until this is HIGH
  delay(10);
  SPI.begin(EPD_SCK, -1, EPD_MOSI, EPD_CS);
  epd.epd2.selectSPI(SPI, SPISettings(4000000, MSBFIRST, SPI_MODE0));
  epd.init(0, true, 10, false);
  epd.setRotation(DISPLAY_ROTATION);
  epd.setTextWrap(false);
  u8g2.begin(epd);
  u8g2.setFontMode(1);
  u8g2.setForegroundColor(GxEPD_BLACK);
  u8g2.setBackgroundColor(GxEPD_WHITE);
}

void render(const fd::ScreenModel& m) {
  const bool full = partialSinceFull >= kFullRefreshEvery;
  if (full) {
    epd.setFullWindow();
  } else {
    epd.setPartialWindow(0, 0, epd.width(), epd.height());
  }
  const uint32_t t0 = millis();
  epd.firstPage();
  do {
    drawModel(m);
  } while (epd.nextPage());
  epd.powerOff();
  partialSinceFull = full ? 0 : partialSinceFull + 1;
  Serial.printf("[epd] %s refresh in %lu ms\n", full ? "full" : "partial", static_cast<unsigned long>(millis() - t0));
}

}  // namespace display
