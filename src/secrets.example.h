// Copy to secrets.h (git-ignored) and fill in.
#pragma once
#define WIFI_SSID "your-wifi"
#define WIFI_PASS "your-password"
#define TEAM_ID   "87"                       // 87 = Notre Dame
#define TZ_POSIX  "EST5EDT,M3.2.0,M11.1.0"   // US Eastern
#define ADMIN_PASS "notredame"               // web settings page + wireless-update password (change me; 8+ characters)
#define UPDATE_REPO "your-github-user/nd-display"   // GitHub repo whose Releases hold firmware.bin + version.txt ("" = no self-update)
#define NTFY_TOPIC  "nd-display-change-me-4821"      // phone alerts via the free ntfy app; pick a long random name ("" = off)
