/*
    MINIX no-op stand-in for libcanberra's <canberra.h>.

    libcanberra plays event sounds through a backend plugin (alsa/pulse/null);
    MINIX has no audio stack for it to drive, so libcanberra is not built.  plasma-workspace (startplasma startup sound, kcm_notifications /
    kcm_soundtheme / knotifyconfig previews) calls the ca_* API unconditionally.
    This header makes that code compile and link against the empty Canberra::
    Canberra stub target; every call is a silent no-op returning CA_SUCCESS.

    SPDX-License-Identifier: LGPL-2.1-or-later
*/
#ifndef MINIX_CANBERRA_STUB_H
#define MINIX_CANBERRA_STUB_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CA_SUCCESS 0
#define CA_ERROR_NOTSUPPORTED (-1)

/* Property keys referenced by callers; values are irrelevant to the no-op. */
#define CA_PROP_MEDIA_NAME "media.name"
#define CA_PROP_MEDIA_FILENAME "media.filename"
#define CA_PROP_MEDIA_ROLE "media.role"
#define CA_PROP_EVENT_ID "event.id"
#define CA_PROP_CANBERRA_CACHE_CONTROL "canberra.cache-control"
#define CA_PROP_APPLICATION_NAME "application.name"
#define CA_PROP_APPLICATION_ID "application.id"
#define CA_PROP_APPLICATION_ICON_NAME "application.icon_name"
#define CA_PROP_CANBERRA_XDG_THEME_NAME "canberra.xdg-theme.name"
#define CA_PROP_CANBERRA_XDG_THEME_OUTPUT_PROFILE "canberra.xdg-theme.output-profile"
#define CA_PROP_EVENT_DESCRIPTION "event.description"

typedef struct ca_context ca_context;
typedef struct ca_proplist ca_proplist;
typedef void (*ca_finish_callback_t)(ca_context *c, uint32_t id, int error_code, void *userdata);

static inline int ca_context_create(ca_context **c) { if (c) *c = (ca_context *)0; return CA_SUCCESS; }
static inline int ca_context_destroy(ca_context *c) { (void)c; return CA_SUCCESS; }
static inline int ca_context_open(ca_context *c) { (void)c; return CA_SUCCESS; }
static inline int ca_context_change_props(ca_context *c, ...) { (void)c; return CA_SUCCESS; }
static inline int ca_context_play(ca_context *c, uint32_t id, ...) { (void)c; (void)id; return CA_SUCCESS; }
static inline int ca_context_play_full(ca_context *c, uint32_t id, ca_proplist *p, ca_finish_callback_t cb, void *userdata)
{ (void)c; (void)id; (void)p; if (cb) cb(c, id, CA_SUCCESS, userdata); return CA_SUCCESS; }
static inline int ca_context_cancel(ca_context *c, uint32_t id) { (void)c; (void)id; return CA_SUCCESS; }

static inline int ca_proplist_create(ca_proplist **p) { if (p) *p = (ca_proplist *)0; return CA_SUCCESS; }
static inline int ca_proplist_destroy(ca_proplist *p) { (void)p; return CA_SUCCESS; }
static inline int ca_proplist_sets(ca_proplist *p, const char *key, const char *value) { (void)p; (void)key; (void)value; return CA_SUCCESS; }
static inline int ca_proplist_setf(ca_proplist *p, const char *key, const char *format, ...) { (void)p; (void)key; (void)format; return CA_SUCCESS; }

static inline const char *ca_strerror(int code) { (void)code; return "canberra disabled on MINIX"; }

#ifdef __cplusplus
}
#endif

#endif /* MINIX_CANBERRA_STUB_H */
