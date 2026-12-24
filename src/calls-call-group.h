/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include "calls-call-record.h"

G_BEGIN_DECLS

#define CALLS_TYPE_CALL_GROUP (calls_call_group_get_type ())

G_DECLARE_FINAL_TYPE (CallsCallGroup, calls_call_group, CALLS, CALL_GROUP, GObject)

typedef enum {
  CALLS_CALL_KIND_INCOMING,
  CALLS_CALL_KIND_MISSED,
  CALLS_CALL_KIND_OUTGOING,
  CALLS_CALL_KIND_NOT_ANSWERED,
  CALLS_CALL_KIND_BLOCKED,
} CallsCallKind;

CallsCallGroup  *calls_call_group_new               (GPtrArray       *records);
guint            calls_call_group_get_n_records     (CallsCallGroup  *self);
CallsCallRecord *calls_call_group_get_record        (CallsCallGroup  *self,
                                                     guint            index);
const char      *calls_call_group_get_target        (CallsCallGroup  *self);
const char      *calls_call_group_get_protocol      (CallsCallGroup  *self);
GDateTime       *calls_call_group_get_time          (CallsCallGroup  *self);
GVariant        *calls_call_group_get_ids           (CallsCallGroup  *self);
gboolean         calls_call_group_has_same_records  (CallsCallGroup  *self,
                                                     GPtrArray       *records);

CallsCallKind    calls_call_record_get_kind         (CallsCallRecord *record);
GDateTime       *calls_call_record_dup_time         (CallsCallRecord *record);
GTimeSpan        calls_call_record_get_duration     (CallsCallRecord *record);
const char      *calls_call_kind_get_icon_name      (CallsCallKind    kind);
const char      *calls_call_kind_to_string          (CallsCallKind    kind);

G_END_DECLS
