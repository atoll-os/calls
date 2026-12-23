/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include "calls-call-group.h"

#include <adwaita.h>

G_BEGIN_DECLS

#define CALLS_TYPE_HISTORY_ROW (calls_history_row_get_type ())

G_DECLARE_FINAL_TYPE (CallsHistoryRow, calls_history_row, CALLS, HISTORY_ROW, AdwBin)

GtkWidget *calls_history_row_new       (void);
void       calls_history_row_set_group (CallsHistoryRow *self,
                                        CallsCallGroup  *group);

G_END_DECLS
