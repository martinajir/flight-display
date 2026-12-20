#include "fd_scheduler.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace fd {

const char* sourceName(DataSource s) {
  switch (s) {
    case DataSource::AdsbFi:
      return "adsb.fi";
    case DataSource::AdsbLol:
      return "adsb.lol";
    default:
      return "none";
  }
}

FetchOutcome classifyHttpStatus(int status) {
  if (status == 200) return FetchOutcome::Success;
  if (status == 429) return FetchOutcome::RateLimited;
  if (status >= 500 && status <= 599) return FetchOutcome::ServerError;
  if (status >= 400 && status <= 499) return FetchOutcome::ClientError;
  if (status <= 0) return FetchOutcome::NetworkError;
  return FetchOutcome::ServerError;  // unexpected 1xx/3xx: treat as transient server issue
}

int64_t unixFromUtc(int y, int m, int d, int hh, int mm, int ss) {
  // Howard Hinnant's days_from_civil.
  y -= m <= 2;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const int64_t yoe = y - era * 400;
  const int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  const int64_t days = era * 146097 + doe - 719468;
  return days * 86400 + hh * 3600 + mm * 60 + ss;
}

bool parseRetryAfter(const char* value, int64_t nowEpochS, uint32_t& outMs, uint32_t maxMs) {
  if (!value) return false;
  while (*value == ' ') ++value;
  if (!*value) return false;
  if (std::isdigit(static_cast<unsigned char>(*value))) {
    char* end = nullptr;
    const unsigned long secs = std::strtoul(value, &end, 10);
    while (end && *end == ' ') ++end;
    if (end && *end) return false;
    const uint64_t ms = static_cast<uint64_t>(secs) * 1000ULL;
    outMs = ms > maxMs ? maxMs : static_cast<uint32_t>(ms);
    return true;
  }
  if (nowEpochS <= 0) return false;
  int day = 0, year = 0, hh = 0, mi = 0, ss = 0;
  char mon[4] = {0};
  if (std::sscanf(value, "%*3s, %d %3s %d %d:%d:%d GMT", &day, mon, &year, &hh, &mi, &ss) != 6) return false;
  static const char* const kMonths[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                          "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  int month = 0;
  for (int i = 0; i < 12; ++i) {
    if (std::strcmp(mon, kMonths[i]) == 0) month = i + 1;
  }
  if (!month || day < 1 || day > 31 || hh > 23 || mi > 59 || ss > 60) return false;
  const int64_t target = unixFromUtc(year, month, day, hh, mi, ss);
  int64_t deltaMs = (target - nowEpochS) * 1000;
  if (deltaMs < 0) deltaMs = 0;
  outMs = deltaMs > static_cast<int64_t>(maxMs) ? maxMs : static_cast<uint32_t>(deltaMs);
  return true;
}

SourceGate::SourceGate(uint32_t minIntervalMs, uint32_t baseBackoffMs, uint32_t maxBackoffMs)
    : minIntervalMs_(minIntervalMs), baseBackoffMs_(baseBackoffMs), maxBackoffMs_(maxBackoffMs) {}

void SourceGate::onAttempt(uint64_t nowMs) { nextAllowedMs_ = nowMs + minIntervalMs_; }

void SourceGate::onSuccess() { failures_ = 0; }

void SourceGate::onFailure(uint64_t nowMs, uint32_t retryAfterMs, bool hardFailure) {
  if (failures_ < 30) ++failures_;
  uint64_t backoff = static_cast<uint64_t>(baseBackoffMs_) * (hardFailure ? 2 : 1);
  for (uint32_t i = 1; i < failures_ && backoff < maxBackoffMs_; ++i) backoff *= 2;
  if (backoff > maxBackoffMs_) backoff = maxBackoffMs_;
  if (retryAfterMs > backoff) backoff = retryAfterMs;
  const uint64_t until = nowMs + backoff;
  if (until > nextAllowedMs_) nextAllowedMs_ = until;
}

namespace {
// Spacing that keeps a request stream under requestsPerDay over any 24 h window.
uint32_t minIntervalForDailyBudget(uint32_t requestsPerDay) {
  if (requestsPerDay == 0) return UINT32_MAX;
  return static_cast<uint32_t>((86400000ULL + requestsPerDay - 1) / requestsPerDay);
}
}  // namespace

FetchPlanner::FetchPlanner(uint32_t pollIntervalMs, uint32_t fallbackDailyBudget)
    : pollIntervalMs_(pollIntervalMs < 5000 ? 5000 : pollIntervalMs),
      fallbackMinIntervalMs_(minIntervalForDailyBudget(fallbackDailyBudget)),
      fallbackEnabled_(fallbackDailyBudget > 0),
      // adsb.fi public limit is 1 request/second; the poll interval keeps us far below it.
      primary_(1000, 30000, 600000),
      fallback_(fallbackMinIntervalMs_, 60000, 1800000) {}

DataSource FetchPlanner::next(uint64_t nowMs) const {
  if (nowMs < nextPollMs_) return DataSource::None;
  if (primary_.ready(nowMs)) return DataSource::AdsbFi;
  if (fallbackEnabled_ && fallback_.ready(nowMs)) return DataSource::AdsbLol;
  return DataSource::None;
}

void FetchPlanner::onAttempt(DataSource s, uint64_t nowMs) {
  if (s == DataSource::AdsbFi) primary_.onAttempt(nowMs);
  if (s == DataSource::AdsbLol) fallback_.onAttempt(nowMs);
}

void FetchPlanner::onResult(DataSource s, FetchOutcome outcome, uint64_t nowMs, uint32_t retryAfterMs) {
  SourceGate* gate = s == DataSource::AdsbFi ? &primary_ : (s == DataSource::AdsbLol ? &fallback_ : nullptr);
  if (!gate) return;
  if (outcome == FetchOutcome::Success) {
    gate->onSuccess();
    nextPollMs_ = nowMs + pollIntervalMs_;
    return;
  }
  // Leave nextPollMs_ in the past so the other source (if allowed) is tried right away.
  gate->onFailure(nowMs, retryAfterMs, outcome == FetchOutcome::ClientError);
}

}  // namespace fd
