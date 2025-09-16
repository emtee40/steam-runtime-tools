/*
 * Copyright © 2019-2023 Collabora Ltd.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#pragma once

#include "libglnx.h"

#include <glib.h>

#include "flatpak-bwrap-private.h"
#include "per-arch-dirs.h"

typedef enum
{
  PV_PRELOAD_VARIABLE_INDEX_LD_AUDIT,
  PV_PRELOAD_VARIABLE_INDEX_LD_PRELOAD,
  PV_PRELOAD_VARIABLE_INDEX_NONE
} PvPreloadVariableIndex;

typedef struct
{
  const char *variable;
  const char *adverb_option;
  const char *separators;
} PvPreloadVariable;

extern const PvPreloadVariable pv_preload_variables[2];

#define PV_UNSPECIFIED_ABI (G_MAXSIZE)

typedef struct
{
  char *name;
  /* Common suffix to be prepended to each non-%NULL item in @per_abi_prefixes */
  char *common_suffix;
  /* Where to find each architecture's version of @name, or %NULL if not found */
  gchar *per_abi_prefixes[PV_N_SUPPORTED_ARCHITECTURES];
  /* Really a PvPreloadVariableIndex */
  gsize index_in_preload_variables;
  /* An index in pv_multiarch_details, or PV_UNSPECIFIED_ABI if unspecified */
  gsize abi_index;
} PvAdverbPreloadModule;

#define PV_ADVERB_PRELOAD_MODULE_INIT \
{ \
  .name = NULL, \
  .index_in_preload_variables = PV_PRELOAD_VARIABLE_INDEX_NONE, \
  .abi_index = PV_UNSPECIFIED_ABI, \
}

static inline void
pv_adverb_preload_module_clear (gpointer p)
{
  PvAdverbPreloadModule *self = p;
  PvAdverbPreloadModule blank = PV_ADVERB_PRELOAD_MODULE_INIT;
  gsize i;

  for (i = 0; i < G_N_ELEMENTS (self->per_abi_prefixes); i++)
    g_free (self->per_abi_prefixes[i]);

  g_free (self->common_suffix);
  g_free (self->name);
  *self = blank;
}

G_DEFINE_AUTO_CLEANUP_CLEAR_FUNC (PvAdverbPreloadModule, pv_adverb_preload_module_clear)

typedef struct
{
  gchar *paths[PV_N_SUPPORTED_ARCHITECTURES];
  /* Borrowed from one of the @paths, or %NULL */
  const char *common_basename;
  gsize n_found;
  gsize index_in_preload_variables;
} PvPerArchPreloadDetails;

#define PV_PER_ARCH_PRELOAD_DETAILS_INIT \
{ \
  .paths = { NULL }, \
  .common_basename = NULL, \
  .n_found = 0, \
  .index_in_preload_variables = PV_PRELOAD_VARIABLE_INDEX_NONE, \
}

static inline void
pv_per_arch_preload_details_clear (gpointer p)
{
  PvPerArchPreloadDetails *self = p;
  PvPerArchPreloadDetails blank = PV_PER_ARCH_PRELOAD_DETAILS_INIT;
  gsize i;

  for (i = 0; i < G_N_ELEMENTS (self->paths); i++)
    g_clear_pointer (&self->paths[i], g_free);

  *self = blank;
}

G_DEFINE_AUTO_CLEANUP_CLEAR_FUNC (PvPerArchPreloadDetails, pv_per_arch_preload_details_clear)

gchar *pv_adverb_preload_module_to_adverb_cli (PvAdverbPreloadModule *self);

gboolean pv_adverb_preload_module_parse_adverb_cli (PvAdverbPreloadModule *self,
                                                    const char *option,
                                                    PvPreloadVariableIndex which,
                                                    const char *value,
                                                    GError **error);

gboolean pv_adverb_preload_module_find_common_suffix (PvAdverbPreloadModule *self,
                                                      const char *original_path,
                                                      gchar *per_arch_paths[PV_N_SUPPORTED_ARCHITECTURES]);

gboolean pv_adverb_set_up_preload_modules (FlatpakBwrap *wrapped_command,
                                           PvPerArchDirs *lib_temp_dirs,
                                           const PvAdverbPreloadModule *preload_modules,
                                           gsize n_preload_modules,
                                           GError **error);
