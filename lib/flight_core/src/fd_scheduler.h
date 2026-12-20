#pragma once

#include <cstdint>

namespace fd {

enum class DataSource : uint8_t { None, AdsbFi, AdsbLol };

const char* sourceName(DataSource s);

enum class FetchOutcome : uint8_t {
  Success,       // valid response parsed (may contain zero aircraft)
  NetworkError,  // DNS/TCP/TLS failure or timeout
  RateLimited,   // HTTP 429
  ServerError,   // HTTP 5xx
  ClientError,   // other HTTP 4xx (likely a bad request; back off hard)
  BadPayload,    // HTTP 200 but unparsable/unexpected body
};

FetchOutcome classifyHttpStatus(int httpStatus);

// Parses an HTTP Retry-After value: delta-seconds ("120") or an IMF-fixdate
// ("Sun, 06 Nov 1994 08:49:37 GMT", needs nowEpochS > 0). Result capped at maxMs.
bool parseRetryAfter(const char* value, int64_t nowEpochS, uint32_t& outMs, uint32_t maxMs = 3600000UL);

// Converts a UTC civil date to Unix seconds.
int64_t unixFromUtc(int year, int month, int day, int hour, int minute, int second);

// Per-endpoint pacing: a minimum interval between requests plus exponential backoff
// on failure, never earlier than any server-supplied Retry-After.
class SourceGate {
 public:
  SourceGate(uint32_t minIntervalMs, uint32_t baseBackoffMs, uint32_t maxBackoffMs);
  bool ready(uint64_t nowMs) const { return nowMs >= nextAllowedMs_; }
  uint64_t nextAllowedMs() const { return nextAllowedMs_; }
  void onAttempt(uint64_t nowMs);
  void onSuccess();
  // retryAfterMs = 0 if the server gave none; hardFailure doubles the base backoff (4xx).
  void onFailure(uint64_t nowMs, uint32_t retryAfterMs, bool hardFailure = false);

 private:
  uint32_t minIntervalMs_;
  uint32_t baseBackoffMs_;
  uint32_t maxBackoffMs_;
  uint32_t failures_ = 0;
  uint64_t nextAllowedMs_ = 0;
};

// Decides which ADS-B source to query. adsb.fi is primary at the poll interval;
// adsb.lol is used only while adsb.fi is failing/backing off, and its own minimum
// interval is derived from a daily request budget so it stays under its quota
// (a budget of 0 disables the fallback).
class FetchPlanner {
 public:
  FetchPlanner(uint32_t pollIntervalMs, uint32_t fallbackDailyBudget);

  // Source to query now, or None if nothing is due/allowed yet.
  DataSource next(uint64_t nowMs) const;
  void onAttempt(DataSource s, uint64_t nowMs);
  void onResult(DataSource s, FetchOutcome outcome, uint64_t nowMs, uint32_t retryAfterMs);

  uint32_t fallbackMinIntervalMs() const { return fallbackMinIntervalMs_; }

 private:
  uint32_t pollIntervalMs_;
  uint32_t fallbackMinIntervalMs_;
  bool fallbackEnabled_;
  uint64_t nextPollMs_ = 0;
  SourceGate primary_;
  SourceGate fallback_;
};

}  // namespace fd
