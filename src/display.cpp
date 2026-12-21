#include "display.h"

#include <GxEPD2_BW.h>
#include <SPI.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <U8g2_for_Adafruit_GFX.h>

#include "config.h"
#include "fd_radar.h"
#include "pins.h"

#if SHOW_BASEMAP
#include "basemap_data.h"
#endif

namespace display {

namespace {

// Good Display GDEY0579T93-type panel: 792x272, two cascaded SSD1683 controllers,
// as used on the CrowPanel 5.79". Supported by GxEPD2 since 1.5.9.
using Panel = GxEPD2_579_GDEY0579T93;
GxEPD2_BW<Panel, Panel::HEIGHT> epd(Panel(EPD_CS, EPD_DC, EPD_RST, EPD_BUSY));
U8G2_FOR_ADAFRUIT_GFX u8g2;

constexpr int kFullRefreshEvery = 20;      // partial refreshes between de-ghosting full refreshes
int partialSinceFull = kFullRefreshEvery;  // forces a full refresh first
bool wasOverhead = false;

constexpr int kW = Panel::WIDTH;   // 792
constexpr int kH = Panel::HEIGHT;  // 272
constexpr int kSplitX = 484;       // hero | list divider
constexpr int kBannerTop = 214;
constexpr int kFooterLine = 244;

// Radar map: full-height north-up circle centred in a wide map area on the left, compact
// hero panel on the right (the banner and footer only span the panel).
constexpr int kMapPanelX = 500;
constexpr int kRadarCx = kMapPanelX / 2;
constexpr int kRadarCy = kH / 2;
constexpr int kRadarR = 130;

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

// Filled plane silhouette rotated to trackDeg; a ringed dot when the track is unknown.
void drawPlane(int cx, int cy, int size, int trackDeg) {
  if (trackDeg < 0) {
    epd.drawCircle(cx, cy, size / 2 + 1, GxEPD_BLACK);
    epd.fillCircle(cx, cy, 1, GxEPD_BLACK);
    return;
  }
  fd::Triangle t[fd::kPlaneTriangles];
  const int n = fd::planeIcon(static_cast<float>(trackDeg), static_cast<float>(size), t);
  for (int i = 0; i < n; ++i) {
    epd.fillTriangle(cx + t[i].a.dx, cy + t[i].a.dy, cx + t[i].b.dx, cy + t[i].b.dy, cx + t[i].c.dx,
                     cy + t[i].c.dy, GxEPD_BLACK);
  }
}

// Fonts and positions for the hero details: large on the overview, compact beside the radar.
struct HeroStyle {
  const uint8_t *ident, *airline, *code, *city, *aircraft, *value;
  int identY, routeY, arrowDy, aircraftY, timesY, labelY, valueY, icon, cityW;
  int colDx[4], rowDy[4];  // stat positions: one row on the overview, a 2x2 grid by the radar
};
constexpr HeroStyle kOverviewHero{u8g2_font_helvB24_tf, u8g2_font_helvR14_tf, u8g2_font_helvB18_tf,
                                  u8g2_font_helvR12_tf, u8g2_font_helvR14_tf, u8g2_font_helvB18_tf,
                                  48, 92, 7, 128, 147, 168, 198, 13, 110, {0, 128, 226, 338}, {0, 0, 0, 0}};
constexpr HeroStyle kMapHero{u8g2_font_helvB18_tf, u8g2_font_helvR12_tf, u8g2_font_helvB14_tf,
                             u8g2_font_helvR10_tf, u8g2_font_helvR12_tf, u8g2_font_helvB14_tf,
                             36, 72, 5, 102, 121, 138, 158, 10, 58, {0, 134, 0, 134}, {0, 0, 40, 40}};
constexpr HeroStyle kOverheadHero{u8g2_font_helvB24_tf, u8g2_font_helvR18_tf, u8g2_font_helvB24_tf,
                                  u8g2_font_helvR14_tf, u8g2_font_helvR14_tf, u8g2_font_helvB24_tf,
                                  91, 137, 8, 166, 0, 190, 225, 14, 220, {0, 190, 380, 570}, {0, 0, 0, 0}};

// Hero details between x = left and right.
void drawHero(const fd::ScreenModel& m, const HeroStyle& s, int left, int right) {
  int x = text(left, s.identY, m.heroIdent, s.ident, 220);
  drawPlane(x + s.icon + 7, s.identY - s.icon + 1, s.icon, m.blips[m.highlight].trackDeg);
  x += 2 * s.icon + 8;
  if (!m.heroAirline.empty()) text(x + 16, s.identY - 2, m.heroAirline, s.airline, right - x - 16);

  if (!m.originCode.empty()) {
    x = text(left, s.routeY, m.originCode, s.code);
    x = text(x + 6, s.routeY, m.originCity, s.city, s.cityW);  // each city is shortened to fit
    drawArrow(x + 10, s.routeY - s.arrowDy, 30);
    x = text(x + 50, s.routeY, m.destCode, s.code);
    text(x + 6, s.routeY, m.destCity, s.city, right - x - 6);
  } else {
    text(left, s.routeY - 2, "Route unknown", s.city);
  }
  text(left, s.aircraftY, m.heroAircraft, s.aircraft, right - left);
  const int mid = (left + right) / 2;
  if (!m.heroDep.empty()) text(left, s.timesY, m.heroDep, u8g2_font_helvR10_tf, mid - left - 6);
  if (!m.heroArr.empty()) text(m.heroDep.empty() ? left : mid, s.timesY, m.heroArr, u8g2_font_helvR10_tf, right - mid);

  static const char* const kLabels[4] = {"ALTITUDE", "SPEED", "DISTANCE", "DIRECTION"};
  const std::string* values[4] = {&m.heroAlt, &m.heroSpeed, &m.heroDist, &m.heroDir};
  for (int i = 0; i < 4; ++i) {
    const int cx = left + s.colDx[i];
    const bool lastInRow = i == 3 || s.rowDy[i + 1] != s.rowDy[i];
    text(cx, s.labelY + s.rowDy[i], kLabels[i], u8g2_font_helvR08_tf);
    text(cx, s.valueY + s.rowDy[i], *values[i], s.value, (lastInRow ? right : left + s.colDx[i + 1] - 6) - cx);
  }
}

void drawList(const fd::ScreenModel& m) {
  const int left = kSplitX + 12, right = kW - 10;
  text(left, 30, m.listHeader, u8g2_font_helvB12_tf, right - left);
  epd.drawFastHLine(left, 38, right - left, GxEPD_BLACK);
  for (int i = 0; i < m.rowCount; ++i) {
    const int y = 62 + i * 29;
    const fd::ScreenRow& r = m.rows[i];
    const bool highlighted = i == m.highlightedRow;
    if (highlighted) {
      epd.fillRect(left - 4, y - 18, right - left + 8, 24, GxEPD_BLACK);
      u8g2.setForegroundColor(GxEPD_WHITE);
      u8g2.setBackgroundColor(GxEPD_BLACK);
    }
    const uint16_t ink = highlighted ? GxEPD_WHITE : GxEPD_BLACK;
    if (r.origin.empty()) {
      text(left, y, r.ident, u8g2_font_helvB12_tf, 104);
    } else {
      // "LHR -> NCE": the fonts have no arrow glyph, so draw a small one.
      const int x = text(left, y, r.origin, u8g2_font_helvB12_tf, 48) + 4;
      epd.fillRect(x, y - 6, 8, 2, ink);
      epd.fillTriangle(x + 7, y - 9, x + 7, y - 1, x + 12, y - 5, ink);
      text(x + 16, y, r.dest, u8g2_font_helvB12_tf, left + 104 - x - 16);
    }
    text(left + 108, y, r.type, u8g2_font_helvR12_tf, 44);
    textRight(right - 70, y, r.alt, u8g2_font_helvR12_tf);
    textRight(right, y, r.dist, u8g2_font_helvR12_tf);
    if (highlighted) {
      u8g2.setForegroundColor(GxEPD_BLACK);
      u8g2.setBackgroundColor(GxEPD_WHITE);
    }
  }
}

// Banner and footer from x = left to the right edge.
void drawBannerAndFooter(const fd::ScreenModel& m, int left) {
  if (!m.banner.empty()) {
    epd.fillRect(left, kBannerTop, kW - left, kFooterLine - kBannerTop - 2, GxEPD_BLACK);
    u8g2.setForegroundColor(GxEPD_WHITE);
    u8g2.setBackgroundColor(GxEPD_BLACK);
    text(left + 10, kBannerTop + 20, m.banner, u8g2_font_helvB12_tf, kW - left - 20);
    u8g2.setForegroundColor(GxEPD_BLACK);
    u8g2.setBackgroundColor(GxEPD_WHITE);
  }
  epd.drawFastHLine(left, kFooterLine, kW - left, GxEPD_BLACK);
  // The panel beside the radar is narrow, so its footer uses a smaller font.
  const uint8_t* font = left > 0 ? u8g2_font_helvR08_tf : u8g2_font_helvR10_tf;
  u8g2.setFont(font);
  const int updatedW = m.updated.empty() ? 0 : textWidth(m.updated) + 20;
  text(left + 8, kH - 9, m.credit, font, kW - left - 16 - updatedW);
  if (!m.updated.empty()) textRight(kW - 8, kH - 9, m.updated, font);
}

fd::Offset radarPoint(float distanceKm, float bearingDeg, double radiusKm) {
  const fd::Offset o = fd::radarOffset(distanceKm, bearingDeg, radiusKm, kRadarR);
  return {kRadarCx + o.dx, kRadarCy + o.dy};
}

#if SHOW_BASEMAP
static_assert(basemap::kRadiusPx == kRadarR && basemap::kHalfWidthPx == kRadarCx &&
                  basemap::kHalfHeightPx == kRadarCy,
              "scripts/basemap.py RADIUS_PX, HALF_W and HALF_H must match the radar layout");
// The generated map is only valid for the location and radius it was built for.
constexpr bool kBasemapMatches = basemap::kHomeLat == HOME_LAT && basemap::kHomeLon == HOME_LON &&
                                 basemap::kRadiusKm == RADIUS_KM;

// Map pixels are relative to home; the map area spans the screen left of the panel.
bool inMap(int x, int y) {
  return x >= -kRadarCx && x < kMapPanelX - 2 - kRadarCx && y >= -kRadarCy && y < kH - kRadarCy;
}

double mapCoord(int16_t v) { return static_cast<double>(v) / basemap::kSubpixels; }

// Water solid, motorways dotted.
bool drawMapLine(const basemap::Line& line) {
  const int spacing = line.kind == basemap::kWater ? 1 : 3;
  bool drawn = false;
  int phase = 0;
  for (size_t i = line.start + 1; i < static_cast<size_t>(line.start) + line.count; ++i) {
    const basemap::Point& p = basemap::kPoints[i - 1];
    const basemap::Point& q = basemap::kPoints[i];
    const double ax = mapCoord(p.x), ay = mapCoord(p.y);
    const double dx = mapCoord(q.x) - ax, dy = mapCoord(q.y) - ay;
    const int steps = std::max(1, static_cast<int>(std::ceil(std::max(std::abs(dx), std::abs(dy)))));
    for (int step = 0; step <= steps; ++step) {
      if ((phase + step) % spacing != 0) continue;
      const int x = std::lround(ax + dx * step / steps);
      const int y = std::lround(ay + dy * step / steps);
      if (!inMap(x, y)) continue;
      epd.drawPixel(kRadarCx + x, kRadarCy + y, GxEPD_BLACK);
      drawn = true;
    }
    phase = (phase + steps) % spacing;
  }
  return drawn;
}

bool drawBasemap() {
  if (!kBasemapMatches) return false;
  bool drawn = false;
  for (size_t i = 0; i < basemap::kLineCount; ++i) {
    if (drawMapLine(basemap::kLines[i])) drawn = true;
  }

  u8g2.setFont(u8g2_font_helvR08_tf);
  for (size_t i = 0; i < basemap::kAirportCount; ++i) {
    const basemap::Airport& airport = basemap::kAirports[i];
    const int x = std::lround(mapCoord(airport.at.x)), y = std::lround(mapCoord(airport.at.y));
    for (int dy = -2; dy <= 2; ++dy) {
      const int dx = 2 - std::abs(dy);
      if (inMap(x - dx, y + dy)) epd.drawPixel(kRadarCx + x - dx, kRadarCy + y + dy, GxEPD_BLACK);
      if (dx != 0 && inMap(x + dx, y + dy)) epd.drawPixel(kRadarCx + x + dx, kRadarCy + y + dy, GxEPD_BLACK);
    }
    drawn = true;

    const int w = u8g2.getUTF8Width(airport.code);
    const int top = y + 3 - u8g2.getFontAscent();
    const int bottom = y + 3 - u8g2.getFontDescent();
    for (int left : {x + 5, x - 5 - w}) {
      if (!inMap(left, top) || !inMap(left + w, bottom)) continue;
      u8g2.setCursor(kRadarCx + left, kRadarCy + y + 3);
      u8g2.print(airport.code);
      break;
    }
  }
  return drawn;
}
#endif

// The hero's recent positions: a dot per fix, joined by a dotted line.
void drawTrail(const fd::ScreenModel& m) {
  fd::Offset prev{};
  for (int i = 0; i < m.trailCount; ++i) {
    const fd::Offset p = radarPoint(m.trail[i].distanceKm, m.trail[i].bearingDeg, m.radiusKm);
    epd.fillCircle(p.dx, p.dy, 2, GxEPD_BLACK);
    if (i > 0) {
      const int n = std::max(std::abs(p.dx - prev.dx), std::abs(p.dy - prev.dy));
      for (int k = 4; k < n; k += 4) {
        epd.fillRect(prev.dx + (p.dx - prev.dx) * k / n, prev.dy + (p.dy - prev.dy) * k / n, 2, 2, GxEPD_BLACK);
      }
    }
    prev = p;
  }
}

// A dashed line from the hero towards its destination, ending in an arrowhead and the
// airport code: at the airport if it is on the radar, else at the outer ring.
void drawDestination(const fd::ScreenModel& m, fd::Offset hero) {
  const fd::Offset from{hero.dx - kRadarCx, hero.dy - kRadarCy};
  const fd::Offset o = fd::destinationMarker(from, m.destBearingDeg, m.destDistanceKm, m.radiusKm, kRadarR);
  const fd::Offset tip{kRadarCx + o.dx, kRadarCy + o.dy};
  const int n = std::max(std::abs(tip.dx - hero.dx), std::abs(tip.dy - hero.dy));
  for (int k = 18; k < n - 8; k += 6) {
    epd.fillRect(hero.dx + (tip.dx - hero.dx) * k / n, hero.dy + (tip.dy - hero.dy) * k / n, 2, 2, GxEPD_BLACK);
  }
  const fd::Offset a = fd::rotateClockwise(-5, 10, m.destBearingDeg);
  const fd::Offset b = fd::rotateClockwise(5, 10, m.destBearingDeg);
  epd.fillTriangle(tip.dx, tip.dy, tip.dx + a.dx, tip.dy + a.dy, tip.dx + b.dx, tip.dy + b.dy, GxEPD_BLACK);

  // Label just behind the arrowhead, kept inside the radar area.
  u8g2.setFont(u8g2_font_helvB10_tf);
  const int w = textWidth(m.destCode);
  const fd::Offset back = fd::rotateClockwise(0, 22, m.destBearingDeg);
  const int x = std::min(std::max(tip.dx + back.dx - w / 2, 2), kMapPanelX - 4 - w);
  const int y = std::min(std::max(tip.dy + back.dy + 5, 14), kH - 4);
  epd.fillRect(x - 2, y - 12, w + 4, 15, GxEPD_WHITE);
  text(x, y, m.destCode, u8g2_font_helvB10_tf);
}

void drawRadar(const fd::ScreenModel& m) {
  epd.drawCircle(kRadarCx, kRadarCy, kRadarR, GxEPD_BLACK);
  epd.drawCircle(kRadarCx, kRadarCy, kRadarR / 2, GxEPD_BLACK);
  text(kRadarCx + 4, kRadarCy - kRadarR + 14, fd::formatRadiusKm(m.radiusKm), u8g2_font_helvR08_tf);
  text(kRadarCx + 4, kRadarCy - kRadarR / 2 + 14, fd::formatRadiusKm(m.radiusKm / 2), u8g2_font_helvR08_tf);
  // North marker above the outer ring, and home at the centre.
  epd.drawFastVLine(kRadarCx, kRadarCy - kRadarR - 3, 9, GxEPD_BLACK);
  u8g2.setFont(u8g2_font_helvB10_tf);
  u8g2.setCursor(kRadarCx - 14, kRadarCy - kRadarR + 16);
  u8g2.print("N");
  epd.drawFastHLine(kRadarCx - 4, kRadarCy, 9, GxEPD_BLACK);
  epd.drawFastVLine(kRadarCx, kRadarCy - 4, 9, GxEPD_BLACK);

  drawTrail(m);
  // Other aircraft farthest first, then the hero on top, ringed.
  for (int i = m.blipCount - 1; i >= 0; --i) {
    if (i == m.highlight) continue;
    const fd::Offset p = radarPoint(m.blips[i].distanceKm, m.blips[i].bearingDeg, m.radiusKm);
    drawPlane(p.dx, p.dy, 8, m.blips[i].trackDeg);
  }
  if (m.blipCount > 0) {
    const fd::MapBlip& b = m.blips[m.highlight];
    const fd::Offset p = radarPoint(b.distanceKm, b.bearingDeg, m.radiusKm);
    if (m.hasDestination) drawDestination(m, p);
    epd.fillCircle(p.dx, p.dy, 14, GxEPD_WHITE);
    epd.drawCircle(p.dx, p.dy, 14, GxEPD_BLACK);
    epd.drawCircle(p.dx, p.dy, 13, GxEPD_BLACK);
    drawPlane(p.dx, p.dy, 12, b.trackDeg);
  }
}

void drawModel(const fd::ScreenModel& m, bool mapView) {
  epd.fillScreen(GxEPD_WHITE);
  if (m.kind == fd::ScreenModel::Kind::Overhead) {
    epd.fillRect(0, 0, kW, 49, GxEPD_BLACK);
    u8g2.setForegroundColor(GxEPD_WHITE);
    text(18, 36, "OVERHEAD", u8g2_font_helvB24_tf);
    textRight(kW - 18, 32, "Press any button to dismiss", u8g2_font_helvR12_tf);
    u8g2.setForegroundColor(GxEPD_BLACK);
    drawHero(m, kOverheadHero, 18, kW - 18);
    drawBannerAndFooter(m, 0);
    return;
  }
  const bool flights = m.kind == fd::ScreenModel::Kind::Flights;
  if (mapView) {
#if SHOW_BASEMAP
    if (drawBasemap()) {
      text(kMapPanelX + 14, kBannerTop - 6, "\xc2\xa9 OpenStreetMap contributors", u8g2_font_helvR08_tf);
    }
#endif
    drawRadar(m);
    epd.drawFastVLine(kMapPanelX, 8, kH - 16, GxEPD_BLACK);
    if (flights) {
      drawHero(m, kMapHero, kMapPanelX + 14, kW - 10);
    } else {
      text(kMapPanelX + 14, 90, m.headline, u8g2_font_helvB18_tf, kW - kMapPanelX - 24);
      text(kMapPanelX + 14, 124, m.detail, u8g2_font_helvR12_tf, kW - kMapPanelX - 24);
    }
    drawBannerAndFooter(m, kMapPanelX + 1);
    return;
  }
  if (flights) {
    drawHero(m, kOverviewHero, 12, kSplitX - 12);
    epd.drawFastVLine(kSplitX, 8, kBannerTop - 16, GxEPD_BLACK);
    drawList(m);
  } else {
    textCentered(110, m.headline, u8g2_font_helvB24_tf);
    textCentered(150, m.detail, u8g2_font_helvR14_tf);
  }
  drawBannerAndFooter(m, 0);
}

void drawDailyStats(const fd::DailySummary& stats) {
  epd.fillScreen(GxEPD_WHITE);
  text(16, 34, "Daily stats", u8g2_font_helvB24_tf);
  if (stats.date) {
    char date[20];
    snprintf(date, sizeof(date), "%04d-%02d-%02d", stats.date / 10000, stats.date / 100 % 100, stats.date % 100);
    textRight(kW - 16, 32, date, u8g2_font_helvR14_tf);
  }
  epd.drawFastHLine(16, 46, kW - 32, GxEPD_BLACK);
  epd.drawFastHLine(16, kFooterLine, kW - 32, GxEPD_BLACK);
  text(16, 263, "Sources: adsb.fi / adsb.lol (ODbL)", u8g2_font_helvR10_tf);
  textRight(kW - 16, 263, "EXIT or knob: overview", u8g2_font_helvR10_tf);
  if (!stats.date) {
    textCentered(137, "Waiting for local time", u8g2_font_helvB18_tf);
    return;
  }

  text(16, 76, "UNIQUE AIRCRAFT", u8g2_font_helvB12_tf);
  text(16, 126, std::to_string(stats.unique) + (stats.uniqueLimited ? "+" : ""), u8g2_font_helvB24_tf);
  const auto drawRank = [](int x, const char* label, const fd::DailyRank* entries) {
    text(x, 76, label, u8g2_font_helvB12_tf);
    if (!entries[0].count) text(x, 109, "--", u8g2_font_helvR14_tf);
    for (int i = 0; i < fd::kDailyRankSize && entries[i].count; ++i) {
      const int y = 109 + i * 35;
      text(x, y, entries[i].code, u8g2_font_helvB14_tf, 113);
      textRight(x + 159, y, std::to_string(entries[i].count), u8g2_font_helvR14_tf);
    }
  };
  drawRank(195, "TOP AIRLINES", stats.airlines);
  drawRank(392, "TOP AIRCRAFT TYPES", stats.types);
  if (stats.ranksLimited) text(195, 218, "Rankings limited by storage", u8g2_font_helvR10_tf);

  constexpr int x = 588;
  text(x, 76, "LOWEST PASS", u8g2_font_helvB12_tf);
  text(x, 109, stats.lowest.hasAltitude ? std::string(fd::displayIdent(stats.lowest)) + "  " +
                 fd::formatAltitude(stats.lowest) : "--", u8g2_font_helvB14_tf, kW - x - 16);
  text(x, 147, "FASTEST PASS", u8g2_font_helvB12_tf);
  char speed[24];
  snprintf(speed, sizeof(speed), "%.0f kt", stats.fastest.groundSpeedKt);
  text(x, 180, stats.fastest.hasGroundSpeed ? std::string(fd::displayIdent(stats.fastest)) + "  " + speed : "--",
       u8g2_font_helvB14_tf, kW - x - 16);
}

template <typename Draw>
void refresh(bool overhead, const Draw& draw) {
  const bool full = overhead != wasOverhead || partialSinceFull >= kFullRefreshEvery;
  if (full) {
    epd.setFullWindow();
  } else {
    epd.setPartialWindow(0, 0, epd.width(), epd.height());
  }
  const uint32_t t0 = millis();
  epd.firstPage();
  do {
    draw();
  } while (epd.nextPage());
  epd.powerOff();
  wasOverhead = overhead;
  partialSinceFull = full ? 0 : partialSinceFull + 1;
  Serial.printf("[epd] %s refresh in %lu ms\n", full ? "full" : "partial", static_cast<unsigned long>(millis() - t0));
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

void render(const fd::ScreenModel& m, bool mapView) {
  refresh(m.kind == fd::ScreenModel::Kind::Overhead, [&] { drawModel(m, mapView); });
}

void renderDailyStats(const fd::DailySummary& stats) {
  refresh(false, [&] { drawDailyStats(stats); });
}

}  // namespace display
