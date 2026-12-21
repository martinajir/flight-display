#pragma once

#include "fd_daily_stats.h"
#include "fd_screen_model.h"

namespace display {

// Powers the panel (GPIO7), starts SPI and initialises the GxEPD2 driver.
void begin();
// Draws the model as the overview or the radar map. Uses partial refresh, with a full
// refresh on the first draw and every 20 updates to clear ghosting.
void render(const fd::ScreenModel& m, bool mapView);
void renderDailyStats(const fd::DailySummary& stats);

}  // namespace display
