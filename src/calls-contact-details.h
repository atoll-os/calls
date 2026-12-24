/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <adwaita.h>
#include <folks/folks.h>

G_BEGIN_DECLS

#define CALLS_TYPE_CONTACT_DETAILS (calls_contact_details_get_type ())

G_DECLARE_FINAL_TYPE (CallsContactDetails, calls_contact_details, CALLS, CONTACT_DETAILS, AdwDialog)

AdwDialog *calls_contact_details_new (FolksIndividual *individual);

G_END_DECLS
