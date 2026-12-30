#pragma once
/* Shared ABI between charm_extras.c (catalog UI/installer) and the SDK
 * muse_apps store. The SDK side still defines its own copies of these
 * structs in its component (it cannot include a main/ header), so this
 * header pins our side with _Static_asserts on size/offsets: if either
 * side changes layout, this file must change in the same commit and
 * the asserts force the mismatch to be noticed here first. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    char id[32];
    char name[48];
    char sha256[65];
    uint32_t bytes;
    char icon[12];
    char color[12];
} charm_app_entry_t;

typedef struct {
    int from;
    uint64_t session_generation;
    char request_id[64];
} charm_origin_t;

_Static_assert(offsetof(charm_app_entry_t, name) == 32, "catalog ABI drift");
_Static_assert(offsetof(charm_app_entry_t, sha256) == 80, "catalog ABI drift");
_Static_assert(offsetof(charm_app_entry_t, bytes) == 148, "catalog ABI drift");
_Static_assert(offsetof(charm_app_entry_t, icon) == 152, "catalog ABI drift");
_Static_assert(offsetof(charm_app_entry_t, color) == 164, "catalog ABI drift");
_Static_assert(sizeof(charm_app_entry_t) == 176, "catalog ABI drift");
_Static_assert(offsetof(charm_origin_t, session_generation) == 8, "catalog ABI drift");
_Static_assert(offsetof(charm_origin_t, request_id) == 16, "catalog ABI drift");
_Static_assert(sizeof(charm_origin_t) == 80, "catalog ABI drift");

int muse_apps_store_list(charm_app_entry_t *out, int max);
/* Takes ownership of `bytes` only when it returns true. */
bool muse_apps_store_install_bytes(const charm_origin_t *o, const char *id,
                                   const char *name, const char *icon,
                                   const char *color, uint8_t *bytes,
                                   size_t len);
bool muse_apps_store_open(const charm_origin_t *o, const char *id);
bool muse_apps_store_remove(const charm_origin_t *o, const char *id);
