#pragma once
/* muse-charm-diy: self-update from the project's GitHub Pages site.
 * Polls ota.json; when its version differs from CONFIG_MUSE_CHARM_VERSION,
 * hands the firmware URL to the SDK's ota_start() (HTTPS, signature and
 * board checks, other slot, reboot). Builds carry no SDK token, so the
 * published image is safe to serve publicly. */
void charm_ota_start(void);
/* Manual check from Settings: wakes the OTA task now. */
void charm_ota_check_now(void);
/* 0 idle, 1 checking, 2 up to date, 3 installing, 4 failed/no Wi-Fi */
int charm_ota_state(void);
/* Seconds since the current install started (0 when not installing)
 * and the version being installed ("" when none). The SDK reports no
 * byte progress, so elapsed time is the visible progress signal. */
int charm_ota_install_secs(void);
/* Download progress 0-100 (patch 0013 exposes bytes in the SDK OTA
 * task); 0 before the body starts / when not installing. */
int charm_ota_progress_pct(void);
const char *charm_ota_target(void);
/* Short failure reason for the round screen ("Wi-Fi", "network",
 * "download"); "" when none. Kept tiny so the row never clips. */
const char *charm_ota_error(void);
/* Last OTA stage/detail/heap, persisted in NVS; shown in Diagnostics. */
const char *charm_ota_diag(void);
