/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <folks/folks.h>

G_BEGIN_DECLS

/* A contact without an address book. What Folks reads from its own fields is wrapped by the linker,
 * see mock_individual_link_args in meson.build. */
#define MOCK_TYPE_INDIVIDUAL (mock_individual_get_type ())

G_DECLARE_FINAL_TYPE (MockIndividual, mock_individual, MOCK, INDIVIDUAL, FolksIndividual)

/* @numbers: "type:number", separated by commas */
FolksIndividual *mock_individual_new           (const char     *name,
                                                gboolean        favourite,
                                                const char     *numbers);
void             mock_individual_set_name      (MockIndividual *self,
                                                const char     *name);
void             mock_individual_set_favourite (MockIndividual *self,
                                                gboolean        favourite);
void             mock_individual_set_numbers   (MockIndividual *self,
                                                const char     *numbers);
void             mock_individual_set_avatar    (MockIndividual *self,
                                                const char     *path);
/* Who the contacts provider knows from its start on */
void             mock_individuals_add          (FolksIndividual *individual);

G_END_DECLS
