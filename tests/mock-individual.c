/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "mock-individual.h"

struct _MockIndividual {
  FolksIndividual parent_instance;

  char           *id;
  char           *name;
  char           *numbers;
  gboolean        favourite;
};

G_DEFINE_TYPE (MockIndividual, mock_individual, FOLKS_TYPE_INDIVIDUAL)

enum {
  PROP_0,
  PROP_PHONE_NUMBERS,
  PROP_DISPLAY_NAME,
  PROP_IS_FAVOURITE,
};

const char    *__wrap_folks_individual_get_display_name (FolksIndividual *individual);
const char    *__wrap_folks_individual_get_id (FolksIndividual *individual);
gboolean       __wrap_folks_favourite_details_get_is_favourite (FolksFavouriteDetails *details);
GeeMap        *__wrap_folks_individual_aggregator_get_individuals (FolksIndividualAggregator *aggregator);


const char *
__wrap_folks_individual_get_display_name (FolksIndividual *individual)
{
  return MOCK_INDIVIDUAL (individual)->name;
}


const char *
__wrap_folks_individual_get_id (FolksIndividual *individual)
{
  return MOCK_INDIVIDUAL (individual)->id;
}


gboolean
__wrap_folks_favourite_details_get_is_favourite (FolksFavouriteDetails *details)
{
  return MOCK_INDIVIDUAL (details)->favourite;
}


static GeeMap *
get_individuals (void)
{
  static GeeMap *individuals = NULL;

  if (!individuals)
    individuals = GEE_MAP (gee_tree_map_new (G_TYPE_STRING, (GBoxedCopyFunc) g_strdup, g_free,
                                             FOLKS_TYPE_INDIVIDUAL, g_object_ref, g_object_unref,
                                             NULL, NULL, NULL, NULL, NULL, NULL));

  return individuals;
}


GeeMap *
__wrap_folks_individual_aggregator_get_individuals (FolksIndividualAggregator *aggregator)
{
  return get_individuals ();
}


void
mock_individuals_add (FolksIndividual *individual)
{
  gee_map_set (get_individuals (), MOCK_INDIVIDUAL (individual)->id, individual);
  g_object_unref (individual);
}


static GeeSet *
new_numbers (const char *numbers)
{
  GeeHashSet *set = gee_hash_set_new (FOLKS_TYPE_PHONE_FIELD_DETAILS, g_object_ref, g_object_unref,
                                      NULL, NULL, NULL, NULL, NULL, NULL);
  g_auto (GStrv) parts = g_strsplit (numbers ? numbers : "", ",", -1);

  for (guint i = 0; parts[i]; i++) {
    g_auto (GStrv) pair = g_strsplit (parts[i], ":", 2);
    g_autoptr (FolksPhoneFieldDetails) phone = folks_phone_field_details_new (pair[1], NULL);

    if (*pair[0])
      folks_abstract_field_details_add_parameter (FOLKS_ABSTRACT_FIELD_DETAILS (phone), "type", pair[0]);
    gee_collection_add (GEE_COLLECTION (set), phone);
  }

  return GEE_SET (set);
}


static void
get_property (GObject    *object,
              guint       id,
              GValue     *value,
              GParamSpec *pspec)
{
  MockIndividual *self = MOCK_INDIVIDUAL (object);

  switch (id) {
  case PROP_PHONE_NUMBERS:
    g_value_take_object (value, new_numbers (self->numbers));
    break;

  case PROP_DISPLAY_NAME:
    g_value_set_string (value, self->name);
    break;

  case PROP_IS_FAVOURITE:
    g_value_set_boolean (value, self->favourite);
    break;

  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
    break;
  }
}


static void
set_property (GObject      *object,
              guint         id,
              const GValue *value,
              GParamSpec   *pspec)
{
}


static void
finalize (GObject *object)
{
  MockIndividual *self = MOCK_INDIVIDUAL (object);

  g_free (self->id);
  g_free (self->name);
  g_free (self->numbers);

  G_OBJECT_CLASS (mock_individual_parent_class)->finalize (object);
}


static void
mock_individual_class_init (MockIndividualClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);

  object_class->get_property = get_property;
  object_class->set_property = set_property;
  object_class->finalize = finalize;

  g_object_class_override_property (object_class, PROP_PHONE_NUMBERS, "phone-numbers");
  g_object_class_override_property (object_class, PROP_DISPLAY_NAME, "display-name");
  g_object_class_override_property (object_class, PROP_IS_FAVOURITE, "is-favourite");
}


static void
mock_individual_init (MockIndividual *self)
{
  static guint last_id = 0;

  self->id = g_strdup_printf ("mock-%u", ++last_id);
}


FolksIndividual *
mock_individual_new (const char *name,
                     gboolean    favourite,
                     const char *numbers)
{
  MockIndividual *self = g_object_new (MOCK_TYPE_INDIVIDUAL, NULL);

  self->name = g_strdup (name);
  self->favourite = favourite;
  self->numbers = g_strdup (numbers);

  return FOLKS_INDIVIDUAL (self);
}


void
mock_individual_set_name (MockIndividual *self,
                          const char     *name)
{
  g_set_str (&self->name, name);
  g_object_notify (G_OBJECT (self), "display-name");
}


void
mock_individual_set_favourite (MockIndividual *self,
                               gboolean        favourite)
{
  self->favourite = favourite;
  g_object_notify (G_OBJECT (self), "is-favourite");
}


void
mock_individual_set_numbers (MockIndividual *self,
                             const char     *numbers)
{
  g_set_str (&self->numbers, numbers);
  g_object_notify (G_OBJECT (self), "phone-numbers");
}
