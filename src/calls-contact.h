/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <folks/folks.h>

G_BEGIN_DECLS

/* The section of names that do not start with a letter */
#define CALLS_CONTACT_NO_LETTER "#"

/**
 * CallsContactNumber:
 * @number: The number to show and to dial
 * @type: (nullable): What kind of number it is, for the user
 */
typedef struct {
  char *number;
  char *type;
  int   rank;
} CallsContactNumber;

GPtrArray *calls_contact_get_numbers (FolksIndividual *individual);
char      *calls_contact_get_letter  (const char      *name);
int        calls_contact_compare_letters (const char *a,
                                          const char *b);
gboolean   calls_contact_matches     (FolksIndividual *individual,
                                      const char      *search);

G_END_DECLS
