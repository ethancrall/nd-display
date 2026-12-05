// logbuf.h - log lines go to the USB serial port AND an 8 KB ring buffer that the web UI serves at /log.
// Use nlogf()/nlogln() where you would use Serial.printf()/Serial.println().
#pragma once
#include <Arduino.h>
#include <stdarg.h>

namespace nlog {
static const size_t N = 8192;
static char ring[N];
static uint32_t total = 0;                       // bytes ever written; the ring holds the last N of them
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;

inline void put(const char* s, size_t n) {
  Serial.write((const uint8_t*)s, n);
  portENTER_CRITICAL(&mux);
  for (size_t i = 0; i < n; i++) ring[(total + i) % N] = s[i];
  total += (uint32_t)n;
  portEXIT_CRITICAL(&mux);
}

// Copies the log from position `since` (0 = everything still buffered) into out (NUL-terminated).
// `next` receives the position to ask for next time.
inline size_t read(uint32_t since, char* out, size_t cap, uint32_t& next) {
  portENTER_CRITICAL(&mux);
  uint32_t end = total, start = since;
  if (end > N && start < end - N) start = end - N;      // older text was overwritten
  if (start > end) start = end;                          // device rebooted since the caller's last poll
  size_t n = end - start;
  if (n > cap - 1) { start = end - (uint32_t)(cap - 1); n = cap - 1; }
  for (size_t i = 0; i < n; i++) out[i] = ring[(start + i) % N];
  out[n] = 0;
  next = end;
  portEXIT_CRITICAL(&mux);
  return n;
}
}  // namespace nlog

inline void nlogf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
inline void nlogf(const char* fmt, ...) {
  char b[320];
  va_list ap; va_start(ap, fmt);
  int n = vsnprintf(b, sizeof b, fmt, ap);
  va_end(ap);
  if (n > 0) nlog::put(b, (size_t)n < sizeof b ? (size_t)n : sizeof b - 1);
}
inline void nlogln(const char* s) { nlog::put(s, strlen(s)); nlog::put("\n", 1); }
