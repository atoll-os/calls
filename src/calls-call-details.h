/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include "calls-call-group.h"

#include <adwaita.h>

G_BEGIN_DECLS

#define CALLS_TYPE_CALL_DETAILS (calls_call_details_get_type ())

G_DECLARE_FINAL_TYPE (CallsCallDetails, calls_call_details, CALLS, CALL_DETAILS, AdwDialog)

AdwDialog *calls_call_details_new (CallsCallGroup *group);

G_END_DECLS
