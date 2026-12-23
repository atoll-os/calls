/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include "calls-call-group.h"

#include <gtk/gtk.h>

G_BEGIN_DECLS

#define CALLS_TYPE_HISTORY_MODEL (calls_history_model_get_type ())

G_DECLARE_FINAL_TYPE (CallsHistoryModel, calls_history_model, CALLS, HISTORY_MODEL, GObject)

CallsHistoryModel *calls_history_model_new             (GListModel        *records);
void               calls_history_model_set_only_missed (CallsHistoryModel *self,
                                                        gboolean           only_missed);
void               calls_history_model_hide            (CallsHistoryModel *self,
                                                        CallsCallRecord   *record);
void               calls_history_model_unhide          (CallsHistoryModel *self,
                                                        CallsCallRecord   *record);
void               calls_history_model_new_day         (CallsHistoryModel *self);

G_END_DECLS
