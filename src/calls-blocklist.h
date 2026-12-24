/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include "calls-call.h"
#include "calls-origin.h"

G_BEGIN_DECLS

typedef enum {
  CALLS_BLOCKLIST_ACCEPT,
  CALLS_BLOCKLIST_REJECT,
  CALLS_BLOCKLIST_WAIT,       /* the number of the call may still come */
} CallsBlocklistDecision;

char                  *calls_blocklist_normalize           (const char  *number,
                                                            const char  *country_code);
gboolean               calls_blocklist_is_emergency_number (const char  *number);
gboolean               calls_blocklist_can_block           (const char  *number);
gboolean               calls_blocklist_contains            (const char  *number);
void                   calls_blocklist_add                 (const char  *number);
void                   calls_blocklist_remove              (const char  *number);
CallsBlocklistDecision calls_blocklist_decide              (CallsCall   *call,
                                                            CallsOrigin *origin);
void                   calls_blocklist_note_outgoing       (const char  *number);

G_END_DECLS
