/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

void calls_menu_sheet_use_when (GtkMenuButton *button,
                                const char    *title,
                                GObject       *object,
                                const char    *property,
                                const char    *prefix,
                                GActionGroup  *actions);

G_END_DECLS
