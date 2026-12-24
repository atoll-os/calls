/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <adwaita.h>

G_BEGIN_DECLS

#define CALLS_TYPE_PREFERENCES_DIALOG (calls_preferences_dialog_get_type ())

G_DECLARE_FINAL_TYPE (CallsPreferencesDialog, calls_preferences_dialog, CALLS, PREFERENCES_DIALOG, AdwPreferencesDialog)

AdwDialog *calls_preferences_dialog_new (void);

G_END_DECLS
