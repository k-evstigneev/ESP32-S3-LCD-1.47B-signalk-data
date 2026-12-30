// Copy to secrets.h and fill in. secrets.h is git-ignored.
#pragma once

// Leave the SSID empty to run the display + WiFi scan test only.
#define WIFI_SSID ""
#define WIFI_PASSWORD ""

// Leave empty to find the server by mDNS, falling back to the WiFi gateway
// (which is the Raspberry Pi when it is the access point).
#define SIGNALK_HOST ""
#define SIGNALK_PORT 3000
