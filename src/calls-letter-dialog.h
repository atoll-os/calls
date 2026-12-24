/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <adwaita.h>

G_BEGIN_DECLS

#define CALLS_TYPE_LETTER_DIALOG (calls_letter_dialog_get_type ())

G_DECLARE_FINAL_TYPE (CallsLetterDialog, calls_letter_dialog, CALLS, LETTER_DIALOG, AdwDialog)

AdwDialog *calls_letter_dialog_new         (void);
void       calls_letter_dialog_add_section (CallsLetterDialog *self,
                                            const char        *label,
                                            guint              position);

G_END_DECLS
