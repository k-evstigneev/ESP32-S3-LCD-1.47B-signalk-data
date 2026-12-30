#pragma once
#include <stdint.h>
#include <stdio.h>

// Counts messages and gives their rate over the last few complete seconds
struct MessageRate {
  static const uint32_t SECONDS = 5;
  uint32_t total = 0;

  void add(uint32_t now) {
    Bucket &bucket = buckets[now % (SECONDS + 1)];
    if (bucket.second != now) bucket = {now, 0};
    bucket.count++;
    total++;
  }

  uint32_t perSecond(uint32_t now) const {
    uint32_t sum = 0;
    for (const Bucket &bucket : buckets) {
      const uint32_t age = now - bucket.second;
      if (age >= 1 && age <= SECONDS) sum += bucket.count;
    }
    return (sum + SECONDS / 2) / SECONDS;
  }

 private:
  struct Bucket { uint32_t second, count; };
  Bucket buckets[SECONDS + 1] = {};  // one more for the second in progress
};

// The two largest units, e.g. "16m 05s", "1h 16m" or "3d 4h"
inline void formatUptime(uint32_t seconds, char *text, size_t size) {
  const unsigned s = seconds % 60, m = seconds / 60 % 60, h = seconds / 3600 % 24, d = seconds / 86400;
  if (d) snprintf(text, size, "%ud %uh", d, h);
  else if (h) snprintf(text, size, "%uh %um", h, m);
  else if (m) snprintf(text, size, "%um %02us", m, s);
  else snprintf(text, size, "%us", s);
}
