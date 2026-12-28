#pragma once
/* muse-charm-diy: self-update from the project's GitHub Pages site.
 * Polls ota.json; when its version differs from CONFIG_MUSE_CHARM_VERSION,
 * hands the firmware URL to the SDK's ota_start() (HTTPS, signature and
 * board checks, other slot, reboot). Builds carry no SDK token, so the
 * published image is safe to serve publicly. */
void charm_ota_start(void);
