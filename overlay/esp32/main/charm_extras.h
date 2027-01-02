#pragma once
#include <stdbool.h>
/* muse-charm-diy extras: prefs (NVS "charm"), night mode, timers, reset. */
bool charm_pref_get(const char *key);
void charm_pref_set(const char *key, bool on);
void charm_extras_start(void);
/* Append to the recent-event log shown in Diagnostics (uptime-stamped). */
void charm_log(const char *fmt, ...);
/* Brightness cap 0..100 (100 = no cap): night schedule / idle clock. */
int charm_brightness_cap(void);
void charm_idle_clock_set_active(bool active);
/* Idle-clock face 0..4 (Classic/Digital/Minimal/Analog/Neon), NVS-persisted. */
int charm_clock_face_get(void);
int charm_clock_face_cycle(void);
const char *charm_clock_face_label(void);
/* Timer row: cycles 1/5/10/25 min then off; label for the row value. */
void charm_timer_cycle(void);
const char *charm_timer_label(void);
/* Erase user settings only (pairing/token/Wi-Fi/language kept), restart. */
void charm_reset_settings(void);
