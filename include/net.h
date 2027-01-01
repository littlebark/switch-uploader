#pragma once
#include "album.h"

typedef struct {
    int http;         /* HTTP status code, 0 if the exchange failed */
    char err[128];    /* human readable error, empty on transport success */
} HttpResult;

/* POST the raw bytes of `e` to `url` (http:// only) as the request body.
   Returns 0 when an HTTP response was received (check out->http),
   -1 on transport / local errors (out->err describes it). */
int http_post_entry(const char *url, const char *content_type, const char *user_agent,
                    const char *file_name, const AlbumEntry *e, HttpResult *out);
