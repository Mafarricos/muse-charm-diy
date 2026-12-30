/*
 * google_tts.h - speak Muse gadget replies with Google Translate TTS.
 *
 * Registers a muse_tts_provider_t (components/muse/muse_tts.h) that sends
 * each reply's text to the unofficial, keyless translate_tts endpoint
 * and streams the returned MP3 back to the voice session, which plays it
 * through the board's speaker with captions following.
 *
 * Privacy: the full text of every spoken reply leaves the device to
 * Google. That is the point of this provider, but it is opt-in
 * (CONFIG_MUSE_GOOGLE_TTS, off unless the sdkconfig overlay is used).
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Registers the provider with muse_tts_set_provider(). Call once at
 * startup, before the Muse session starts. Safe to call when Wi-Fi is
 * not up yet: fetches simply fail until the network is available, and
 * the session falls back to silent captions. */
void google_tts_register(void);

/* Exclusive app/OTA/catalog: cancel any reply, wait safely for an
 * active fetch, free only the ring. Task/lock/provider survive and
 * the next start() recreates the ring, so TTS works again after. */
void google_tts_release(void);

#ifdef __cplusplus
}
#endif
