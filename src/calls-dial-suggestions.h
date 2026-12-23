/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <adwaita.h>

G_BEGIN_DECLS

#define CALLS_TYPE_DIAL_SUGGESTIONS (calls_dial_suggestions_get_type ())

G_DECLARE_FINAL_TYPE (CallsDialSuggestions, calls_dial_suggestions, CALLS, DIAL_SUGGESTIONS, AdwBin)

void calls_dial_suggestions_set_number (CallsDialSuggestions *self,
                                        const char           *number);

G_END_DECLS
