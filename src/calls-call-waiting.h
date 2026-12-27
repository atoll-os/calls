/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <glib-object.h>

G_BEGIN_DECLS

#define CALLS_TYPE_CALL_WAITING (calls_call_waiting_get_type ())

G_DECLARE_INTERFACE (CallsCallWaiting, calls_call_waiting, CALLS, CALL_WAITING, GObject)

/**
 * CallsCallWaitingState:
 * @CALLS_CALL_WAITING_STATE_UNKNOWN: Not asked, no answer yet, or the line does not have it
 * @CALLS_CALL_WAITING_STATE_OFF: A second caller finds the line busy
 * @CALLS_CALL_WAITING_STATE_ON: A second call comes in during a call
 */
typedef enum {
  CALLS_CALL_WAITING_STATE_UNKNOWN = 0,
  CALLS_CALL_WAITING_STATE_OFF,
  CALLS_CALL_WAITING_STATE_ON,
} CallsCallWaitingState;

struct _CallsCallWaitingInterface {
  GTypeInterface parent_iface;

  CallsCallWaitingState (*get_state)   (CallsCallWaiting *self);
  void                  (*query)       (CallsCallWaiting *self);
  void                  (*set_enabled) (CallsCallWaiting *self,
                                        gboolean          enabled);
};

CallsCallWaitingState calls_call_waiting_get_state   (CallsCallWaiting *self);
void                  calls_call_waiting_query       (CallsCallWaiting *self);
void                  calls_call_waiting_set_enabled (CallsCallWaiting *self,
                                                      gboolean          enabled);
void                  calls_call_waiting_answered    (CallsCallWaiting *self);

G_END_DECLS
