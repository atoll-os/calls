/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <cui-call.h>
#include <gtk/gtk.h>

G_BEGIN_DECLS

#define CALLS_TYPE_OTHER_CALL_ROW (calls_other_call_row_get_type ())

G_DECLARE_FINAL_TYPE (CallsOtherCallRow, calls_other_call_row, CALLS, OTHER_CALL_ROW, GtkButton)

CallsOtherCallRow *calls_other_call_row_new      (CuiCall *call);
CuiCall           *calls_other_call_row_get_call (CallsOtherCallRow *self);

G_END_DECLS
