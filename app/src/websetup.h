/* Tiny Wi-Fi setup web page served by the app (single-threaded, non-blocking).
 * Only active while the Wi-Fi settings screen is open on the Nest, and only accepts a
 * change with the 4-digit PIN shown on that screen: changing Wi-Fi needs someone at the
 * device. Requests: GET / (form + scanned networks), POST /wifi (pin, ssid, pass). */
#ifndef NEST_HA_WEBSETUP_H
#define NEST_HA_WEBSETUP_H

/* Open the listening socket (does not accept anything until websetup_enable). */
int  websetup_open(int port);
/* Enable with a new random PIN (returned), or disable. */
int  websetup_enable(int on);
int  websetup_port(void);
/* Accept/handle at most one pending request; never blocks. Call from the main loop. */
void websetup_service(void);
/* Last result shown on screen, e.g. "Connecting to MyWiFi..." ("" if none). */
const char *websetup_message(void);
void websetup_close(void);

#endif
