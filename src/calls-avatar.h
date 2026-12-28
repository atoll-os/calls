/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <adwaita.h>

G_BEGIN_DECLS

/* How much is kept, in bytes of pixels */
#define CALLS_AVATAR_CACHE_SIZE (16 * 1024 * 1024)

void  calls_avatar_set_icon       (AdwAvatar     *avatar,
                                   GLoadableIcon *icon);

/* for the tests */
void  calls_avatar_set_cache_size (gsize          max_bytes);
gsize calls_avatar_get_cached     (void);
guint calls_avatar_get_n_read     (void);

G_END_DECLS
