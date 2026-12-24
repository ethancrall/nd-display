// netfix.h - DNS helpers. Normally the router's DNS is used. If a lookup fails (some routers, e.g. Xfinity XB8, answer
// the board's first query with error -54), the board retries and switches to public DNS servers (Cloudflare, Google).
// On a network where lookups work this file changes nothing.
#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <lwip/dns.h>
#include "logbuf.h"

// Boot-time freezes and glitch bands on the loading screen happened while the slideshow task was decoding/sending pictures at the
// same moment the main task was downloading (a download reads and parses several hundred KB through PSRAM, which the display
// DMA also reads from). So every download wraps itself in a NetBusy: the slideshow pauses (and any picture it is in the middle
// of finishes first) until the download is done.
static volatile int  g_netBusy = 0;
static volatile bool g_splashWorking = false;
struct NetBusy {
  NetBusy()  { g_netBusy = g_netBusy + 1; __sync_synchronize(); const uint32_t t = millis(); while (g_splashWorking && millis() - t < 2000) vTaskDelay(1); }
  ~NetBusy() { g_netBusy = g_netBusy - 1; }
};

// Public DNS (Cloudflare, then Google), used only after the router's DNS has failed. Once chosen it is kept: some
// routers (Xfinity XB8) re-advertise their own IPv6 DNS server every few seconds, which silently replaces ours.
static bool g_publicDns = false;
static void applyPublicDns() {
  ip_addr_t d0, d1; ipaddr_aton("1.1.1.1", &d0); ipaddr_aton("8.8.8.8", &d1);
  dns_setserver(0, &d0); dns_setserver(1, &d1);
  g_publicDns = true;
}
// Call often (cheap): puts the public servers back if something replaced them.
static void dnsKeep() {
  if (!g_publicDns) return;
  const ip_addr_t* d0 = dns_getserver(0);
  ip_addr_t want; ipaddr_aton("1.1.1.1", &want);
  if (!d0 || !ip_addr_cmp(d0, &want)) { applyPublicDns(); nlogln("[dns] router replaced the DNS server, put the public one back"); }
}

// Resolves the host of an https URL, up to 4 tries, so the real request finds it in the DNS cache.
static bool dnsWarm(const char* url) {
  const char* h = strstr(url, "://"); h = h ? h + 3 : url;
  char host[64]; size_t n = 0;
  while (h[n] && h[n] != '/' && h[n] != ':' && n < sizeof host - 1) { host[n] = h[n]; n++; }
  host[n] = 0;
  for (int i = 1; i <= 4; i++) {
    IPAddress ip;
    if (WiFi.hostByName(host, ip) == 1) return true;
    nlogf("[dns] %s lookup failed (try %d of 4)%s\n", host, i, i == 1 ? ", switching to public DNS" : "");
    applyPublicDns(); delay(300);
  }
  return false;
}
