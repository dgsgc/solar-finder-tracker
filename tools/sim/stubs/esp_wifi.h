#pragma once
typedef enum { WIFI_PS_NONE, WIFI_PS_MIN_MODEM, WIFI_PS_MAX_MODEM } wifi_ps_type_t;
inline int esp_wifi_get_ps(wifi_ps_type_t* t) { *t = WIFI_PS_NONE; return 0; }
inline int esp_wifi_disconnect() { return 0; }
