/*
 * Copyright © 2019-2023 Collabora Ltd.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "config.h"
#include "adverb-preload.h"

#include "steam-runtime-tools/utils-internal.h"

#include "supported-architectures.h"
#include "utils.h"

const PvPreloadVariable pv_preload_variables[] =
{
  [PV_PRELOAD_VARIABLE_INDEX_LD_AUDIT] = {
      .variable = "LD_AUDIT",
      .adverb_option = "--ld-audit",
      /* "The items in the list are colon-separated, and there is no support
       * for escaping the separator." —ld.so(8) */
      .separators = ":",
  },
  [PV_PRELOAD_VARIABLE_INDEX_LD_PRELOAD] = {
      .variable = "LD_PRELOAD",
      .adverb_option = "--ld-preload",
      /* "The items of the list can be separated by spaces or colons, and
       * there is no support for escaping either separator." —ld.so(8) */
      .separators = ": ",
  },
};

static gpointer
generic_strdup (gpointer p)
{
  return g_strdup (p);
}

static void
ptr_array_add_unique (GPtrArray *arr,
                      const void *item,
                      GEqualFunc equal_func,
                      GBoxedCopyFunc copy_func)
{
  if (!g_ptr_array_find_with_equal_func (arr, item, equal_func, NULL))
    g_ptr_array_add (arr, copy_func ((gpointer) item));
}

static void
append_to_search_path (const gchar *item, GString *search_path)
{
  pv_search_path_append (search_path, item);
}

static void
do_one_preload_module (const PvAdverbPreloadModule *module,
                       const char *preload,
                       gsize abi_index,
                       GPtrArray *search_path,
                       PvPerArchDirs *lib_temp_dirs)
{
  const PvPreloadVariable *which;
  const char *base;

  g_assert (preload != NULL);

  if (*preload == '\0')
    return;

  base = glnx_basename (preload);

  /* If we were not able to create the temporary library
   * directories, we simply avoid any adjustment and try to continue */
  if (lib_temp_dirs == NULL)
    {
      g_ptr_array_add (search_path, g_strdup (preload));
      return;
    }

  which = &pv_preload_variables[module->index_in_preload_variables];

  if (abi_index == PV_UNSPECIFIED_ABI
      && module->index_in_preload_variables == PV_PRELOAD_VARIABLE_INDEX_LD_PRELOAD
      && strcmp (base, "gameoverlayrenderer.so") == 0)
    {
      for (gsize abi = 0; abi < PV_N_SUPPORTED_ARCHITECTURES; abi++)
        {
          g_autofree gchar *expected_suffix = g_strdup_printf ("/%s/gameoverlayrenderer.so",
                                                               pv_multiarch_details[abi].gameoverlayrenderer_dir);

          if (g_str_has_suffix (preload, expected_suffix))
            {
              abi_index = abi;
              break;
            }
        }

      if (abi_index == PV_UNSPECIFIED_ABI)
        {
          g_debug ("Preloading %s from an unexpected path \"%s\", "
                   "just leave it as is without adjusting",
                   base, preload);
        }
    }

  if (abi_index != PV_UNSPECIFIED_ABI)
    {
      g_autofree gchar *link = NULL;
      g_autofree gchar *platform_path = NULL;
      int saved_errno;

      g_debug ("Module %s is for %s",
               preload, pv_multiarch_details[abi_index].tuple);
      platform_path = g_build_filename (lib_temp_dirs->libdl_token_path,
                                        base, NULL);
      link = g_build_filename (lib_temp_dirs->abi_paths[abi_index],
                               base, NULL);

      if (symlink (preload, link) == 0)
        {
          g_debug ("created symlink %s -> %s", link, preload);
          g_debug ("%s will include %s", which->variable, platform_path);
          ptr_array_add_unique (search_path, platform_path,
                                g_str_equal, generic_strdup);
          return;
        }

      saved_errno = errno;

      if (saved_errno == EEXIST)
        {
          g_autofree gchar *found = NULL;

          found = glnx_readlinkat_malloc (-1, link, NULL, NULL);

          if (g_strcmp0 (found, preload) == 0)
            {
              g_debug ("Already created symlink %s -> %s", link, preload);
              g_debug ("%s will include %s", which->variable, platform_path);
              ptr_array_add_unique (search_path, platform_path,
                                    g_str_equal, generic_strdup);
              return;
            }
        }

      /* Use the object as-is instead of trying to do anything clever */
      g_debug ("Unable to create symlink %s -> %s: %s",
               link, preload, g_strerror (saved_errno));
      g_debug ("%s will include %s", which->variable, preload);
      g_ptr_array_add (search_path, g_strdup (preload));
    }
  else
    {
      g_debug ("Module %s is for all architectures", preload);
      g_debug ("%s will include %s", which->variable, preload);
      g_ptr_array_add (search_path, g_strdup (preload));
    }
}

/*
 * @module: The module we are setting up
 * @search_path: A list of items to be joined with the separator to
 *  form LD_AUDIT or LD_PRELOAD
 * @lib_temp_dirs: A temporary directory with subdirectories per ABI
 * @disambiguator: A sequence number used to create unique symlinks
 *
 * Attempt to set up a batch of related LD_PRELOAD modules taking advantage
 * of a common suffix.
 *
 * For example, if we have a common suffix of foo/libpreload.so
 * and architecture-specific prefixes /usr/lib32 and /usr/lib64,
 * and disambiguator is 1, then we should create for example:
 *
 * /tmp/libs-123456/i686/1 -> /usr/lib32
 * /tmp/libs-123456/xeon_phi/1 -> /usr/lib64
 *
 * and then add /tmp/libs-123456/${PLATFORM}/1/foo/libpreload.so
 * to LD_PRELOAD. This ensures that libpreload.so can resolve its
 * dependencies even if they use relative paths like ${ORIGIN}/libfoo.so
 * or ${ORIGIN}/../libfoo.so.1, as long as they do not escape from the
 * architecture-specific library directory.
 *
 * Return TRUE if we were able to set up all the required symlinks,
 * FALSE if we need to fall back to break_up_preload_modules().
 */
static gboolean
do_common_suffix (const PvAdverbPreloadModule *module,
                  GPtrArray *search_path,
                  PvPerArchDirs *lib_temp_dirs,
                  gsize disambiguator)
{
  g_autofree gchar *subdir = g_strdup_printf ("%zu", disambiguator);
  g_autofree gchar *platform_path = NULL;
  gsize i;
  int saved_errno;

  if (lib_temp_dirs == NULL)
    return FALSE;

  g_debug ("Module %s is for multiple architectures with common suffix \"%s\"",
           module->name, module->common_suffix);
  platform_path = g_build_filename (lib_temp_dirs->libdl_token_path,
                                    subdir, module->common_suffix, NULL);

  for (i = 0; i < G_N_ELEMENTS (module->per_abi_prefixes); i++)
    {
      const char *target = module->per_abi_prefixes[i];

      if (target != NULL)
        {
          g_autofree gchar *link = g_build_filename (lib_temp_dirs->abi_paths[i],
                                                     subdir, NULL);

          if (symlink (target, link) == 0)
            {
              g_debug ("created symlink %s -> %s", link, target);
            }
          else
            {
              saved_errno = errno;
              g_debug ("Unable to create symlink %s -> %s: %s",
                       link, target, g_strerror (saved_errno));
              return FALSE;
            }
        }
    }

  ptr_array_add_unique (search_path, platform_path,
                        g_str_equal, generic_strdup);
  return TRUE;
}

/*
 * @module: The module we are setting up, which must have a @common_suffix
 *  and one or more @per_abi_prefixes
 * @search_path: A list of items to be joined with the separator to
 *  form LD_AUDIT or LD_PRELOAD
 * @lib_temp_dirs: A temporary directory with subdirectories per ABI
 *
 * Combine the @common_suffix in @module with each prefix in @per_abi_prefixes
 * and handle them as though they were a separate item per architecture/ABI.
 */
static void
break_up_preload_modules (const PvAdverbPreloadModule *module,
                          GPtrArray *search_path,
                          PvPerArchDirs *lib_temp_dirs)
{
  gsize j;

  g_return_if_fail (module->common_suffix != NULL);

  for (j = 0; j < G_N_ELEMENTS (module->per_abi_prefixes); j++)
    {
      if (module->per_abi_prefixes[j] != NULL)
        {
          g_autofree gchar *path = g_build_filename (module->per_abi_prefixes[j],
                                                     module->common_suffix,
                                                     NULL);

          do_one_preload_module (module, path, j, search_path, lib_temp_dirs);
        }
    }
}

gboolean
pv_adverb_set_up_preload_modules (FlatpakBwrap *wrapped_command,
                                  PvPerArchDirs *lib_temp_dirs,
                                  const PvAdverbPreloadModule *preload_modules,
                                  gsize n_preload_modules,
                                  GError **error)
{
  GPtrArray *preload_search_paths[G_N_ELEMENTS (pv_preload_variables)] = { NULL };
  gsize i;

  /* Iterate through all modules, populating preload_search_paths */
  for (i = 0; i < n_preload_modules; i++)
    {
      const PvAdverbPreloadModule *module = preload_modules + i;
      GPtrArray *search_path = preload_search_paths[module->index_in_preload_variables];

      if (search_path == NULL)
        {
          preload_search_paths[module->index_in_preload_variables]
            = search_path
            = g_ptr_array_new_full (n_preload_modules, g_free);
        }

      if (module->common_suffix != NULL)
        {
          if (!do_common_suffix (module, search_path, lib_temp_dirs, i))
            break_up_preload_modules (module, search_path, lib_temp_dirs);
        }
      else
        {
          do_one_preload_module (module, module->name, module->abi_index,
                                 search_path, lib_temp_dirs);
        }
    }

  /* Serialize search_paths[PRELOAD_VARIABLE_INDEX_LD_AUDIT] into
   * LD_AUDIT, etc. */
  for (i = 0; i < G_N_ELEMENTS (pv_preload_variables); i++)
    {
      GPtrArray *search_path = preload_search_paths[i];
      g_autoptr(GString) buffer = g_string_new ("");
      const char *variable = pv_preload_variables[i].variable;

      if (search_path != NULL)
        g_ptr_array_foreach (search_path, (GFunc) append_to_search_path, buffer);

      if (buffer->len != 0)
        flatpak_bwrap_set_env (wrapped_command, variable, buffer->str, TRUE);

      g_clear_pointer (&preload_search_paths[i], g_ptr_array_unref);
    }

  return TRUE;
}

/*
 * pv_adverb_preload_module_parse_adverb_cli:
 * @self: The module, which must be initialized
 *  to %PV_ADVERB_PRELOAD_MODULE_INIT
 * @option: The command-line option that we are parsing, for
 *  example `--ld-preload`
 * @which: The corresponding type of module
 * @value: The argument to the command-line option
 * @error: Used to report an error if unsuccessful
 *
 * Parse the `--ld-preload` or `--ld-audit` option of `pv-adverb`.
 *
 * Returns: %TRUE if the argument was parsed successfully
 */
gboolean
pv_adverb_preload_module_parse_adverb_cli (PvAdverbPreloadModule *self,
                                           const char *option,
                                           PvPreloadVariableIndex which,
                                           const char *value,
                                           GError **error)
{
  g_auto(GStrv) parts = NULL;
  const char *prefixes[PV_N_SUPPORTED_ARCHITECTURES] = { NULL };
  const char *architecture = NULL;
  gsize abi_index = PV_UNSPECIFIED_ABI;
  const char *suffix = NULL;
  gsize abi;

  g_return_val_if_fail (self->name == NULL, FALSE);
  g_return_val_if_fail (self->abi_index == PV_UNSPECIFIED_ABI, FALSE);
  g_return_val_if_fail (self->common_suffix == NULL, FALSE);
  /* Assume that if the first one is null then they all are */
  g_return_val_if_fail (self->per_abi_prefixes[0] == NULL, FALSE);

  parts = g_strsplit (value, ":", 0);

  if (parts[0] != NULL)
    {
      gsize i;

      for (i = 1; parts[i] != NULL; i++)
        {
          if (g_str_has_prefix (parts[i], "abi="))
            {
              architecture = parts[i] + strlen ("abi=");

              for (abi = 0; abi < PV_N_SUPPORTED_ARCHITECTURES; abi++)
                {
                  if (strcmp (architecture, pv_multiarch_tuples[abi]) == 0)
                    {
                      abi_index = abi;
                      break;
                    }
                }

              if (abi_index == PV_UNSPECIFIED_ABI)
                {
                  g_set_error (error, G_OPTION_ERROR, G_OPTION_ERROR_BAD_VALUE,
                               "Unsupported ABI %s",
                               architecture);
                  return FALSE;
                }

              continue;
            }

          if (g_str_has_prefix (parts[i], "suffix="))
            {
              suffix = parts[i] + sizeof ("suffix=") - 1;
              continue;
            }

          if (g_str_has_prefix (parts[i], "prefix-"))
            {
              architecture = parts[i] + sizeof ("prefix-") - 1;

              for (abi = 0; abi < PV_N_SUPPORTED_ARCHITECTURES; abi++)
                {
                  const char *tuple = pv_multiarch_tuples[abi];
                  const size_t len = strlen (tuple);

                  if (strncmp (architecture, tuple, len) == 0
                      && architecture[len] == '=')
                    {
                      prefixes[abi] = architecture + len + 1;
                      break;
                    }
                }

              continue;
            }

          g_set_error (error, G_OPTION_ERROR, G_OPTION_ERROR_BAD_VALUE,
                       "Unexpected option in %s=\"%s\": %s",
                       option, value, parts[i]);
          return FALSE;
        }

      value = parts[0];
    }

  self->index_in_preload_variables = which;
  self->name = g_strdup (value);
  self->common_suffix = g_strdup (suffix);
  self->abi_index = abi_index;

  for (abi = 0; abi < PV_N_SUPPORTED_ARCHITECTURES; abi++)
    self->per_abi_prefixes[abi] = g_strdup (prefixes[abi]);

  return TRUE;
}

gchar *
pv_adverb_preload_module_to_adverb_cli (PvAdverbPreloadModule *self)
{
  g_autoptr(GString) buf = NULL;
  const PvPreloadVariable *variable;

  g_return_val_if_fail (self->index_in_preload_variables < G_N_ELEMENTS (pv_preload_variables), NULL);
  g_return_val_if_fail (self->name != NULL, NULL);
  g_return_val_if_fail (self->abi_index == PV_UNSPECIFIED_ABI
                        || self->abi_index < PV_N_SUPPORTED_ARCHITECTURES,
                        NULL);

  variable = &pv_preload_variables[self->index_in_preload_variables];
  buf = g_string_new (variable->adverb_option);
  g_string_append_c (buf, '=');
  g_string_append (buf, self->name);

  if (self->abi_index != PV_UNSPECIFIED_ABI)
    {
      g_string_append (buf, ":abi=");
      g_string_append (buf, pv_multiarch_tuples[self->abi_index]);
    }

  if (self->common_suffix != NULL)
    {
      gsize i;

      for (i = 0; i < PV_N_SUPPORTED_ARCHITECTURES; i++)
        {
          if (self->per_abi_prefixes[i] != NULL)
            {
              g_string_append (buf, ":prefix-");
              g_string_append (buf, pv_multiarch_tuples[i]);
              g_string_append_c (buf, '=');
              g_string_append (buf, self->per_abi_prefixes[i]);
            }
        }

      g_string_append (buf, ":suffix=");
      g_string_append (buf, self->common_suffix);
    }

  return g_string_free (g_steal_pointer (&buf), FALSE);
}

/*
 * pv_adverb_preload_module_find_common_suffix:
 * @self: Structure representing a LD_PRELOAD or similar module.
 *  Its @index_in_preload_variables member must already be set.
 *  On success, its @name, @per_abi_prefixes and @common_suffix will be
 *  filled in.
 * @original_path: A LD_PRELOAD or similar module, possibly containing
 *  dynamic string tokens
 * @per_arch_paths: For each architecture, either the architecture's
 *  expansion of @original_path, or %NULL
 *
 * If possible, populate @self with a common suffix and a series of
 * per-architecture prefixes and return true.
 * Otherwise return false.
 */
gboolean
pv_adverb_preload_module_find_common_suffix (PvAdverbPreloadModule *self,
                                             const char *original_path,
                                             gchar *per_arch_paths[PV_N_SUPPORTED_ARCHITECTURES])
{
  g_autoptr(GString) common_suffix = NULL;
  GString *prefixes[PV_N_SUPPORTED_ARCHITECTURES] = { NULL };
  gsize first = PV_UNSPECIFIED_ABI;
  gsize other = PV_UNSPECIFIED_ABI;
  gsize abi_index;
  GString *first_path;
  gboolean result;

  g_return_val_if_fail (self->name == NULL, FALSE);
  g_return_val_if_fail (self->common_suffix == NULL, FALSE);
  /* Assume that if the first one is null then they all are */
  g_return_val_if_fail (self->per_abi_prefixes[0] == NULL, FALSE);
  g_return_val_if_fail (self->index_in_preload_variables < G_N_ELEMENTS (pv_preload_variables), FALSE);
  g_return_val_if_fail (self->abi_index == PV_UNSPECIFIED_ABI, FALSE);

  for (abi_index = 0; abi_index < PV_N_SUPPORTED_ARCHITECTURES; abi_index++)
    {
      if (per_arch_paths[abi_index] != NULL)
        {
          if (first == PV_UNSPECIFIED_ABI)
            first = abi_index;
          else
            other = abi_index;
        }
    }

  /* Trivial case: we can only have a common suffix if there are at least
   * two architectures' implementations to look at. */
  if (first == PV_UNSPECIFIED_ABI || other == PV_UNSPECIFIED_ABI)
    return FALSE;

  for (abi_index = 0; abi_index < PV_N_SUPPORTED_ARCHITECTURES; abi_index++)
    {
      if (per_arch_paths[abi_index] != NULL)
        prefixes[abi_index] = g_string_new (per_arch_paths[abi_index]);
    }

  first_path = prefixes[first];
  common_suffix = g_string_new ("");

  while (TRUE)
    {
      gsize tail_pos;
      const char *tail;
      gsize tail_len;

      /* Remove any trailing slashes */
      for (abi_index = first; abi_index < PV_N_SUPPORTED_ARCHITECTURES; abi_index++)
        {
          if (prefixes[abi_index] != NULL)
            _srt_string_rstrip (prefixes[abi_index], '/');
        }

      tail_pos = _srt_string_rindex (first_path, '/');

      if (tail_pos == G_MAXSIZE)
        break;

      tail = first_path->str + tail_pos;
      tail_len = first_path->len - tail_pos;

      /* tail points to a path separator followed by a non-empty path element,
       * for example /foo */

      for (abi_index = first + 1; abi_index < PV_N_SUPPORTED_ARCHITECTURES; abi_index++)
        {
          if (prefixes[abi_index] != NULL
              && !_srt_string_ends_with_len (prefixes[abi_index], tail, tail_len))
            {
              /* Not every prefix ends with /foo, so we have already
               * removed all of the common suffix. */
              tail = NULL;
              break;
            }
        }

      if (tail == NULL)
        break;

      /* Now every prefix ends with /foo.
       * Prepend it to the common suffix... */
      g_string_prepend (common_suffix, tail);

      /* ... and delete it from each prefix. */
      for (abi_index = first; abi_index < PV_N_SUPPORTED_ARCHITECTURES; abi_index++)
        {
          if (prefixes[abi_index] != NULL)
            g_string_truncate (prefixes[abi_index],
                               prefixes[abi_index]->len - tail_len);
        }
    }

  if (common_suffix->len > 0)
    {
      self->name = g_strdup (original_path);
      _srt_string_lstrip (common_suffix, '/');
      self->common_suffix = _srt_string_steal (&common_suffix);

      for (abi_index = 0; abi_index < PV_N_SUPPORTED_ARCHITECTURES; abi_index++)
        {
          if (prefixes[abi_index] != NULL)
            self->per_abi_prefixes[abi_index] = _srt_string_steal (&prefixes[abi_index]);
        }

      result = TRUE;
    }
  else
    {
      result = FALSE;
    }

  for (abi_index = 0; abi_index < PV_N_SUPPORTED_ARCHITECTURES; abi_index++)
    {
      if (prefixes[abi_index] != NULL)
        g_string_free (prefixes[abi_index], TRUE);
    }

  return result;
}
