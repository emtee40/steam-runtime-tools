/*
 * Copyright © 2017-2025 Collabora Ltd.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "wrap-preload.h"

#include "steam-runtime-tools/architecture-internal.h"
#include "steam-runtime-tools/glib-backports-internal.h"
#include "steam-runtime-tools/libdl-internal.h"
#include "libglnx.h"

#include <string.h>

#include "flatpak-utils-private.h"

#include "adverb-preload.h"
#include "exports.h"
#include "supported-architectures.h"
#include "utils.h"

/*
 * export_path_for_preload:
 * @context: Context we are running in
 * @path: Absolute path to a LD_PRELOAD or LD_AUDIT module
 *
 * Return the path that we would need to add to `context->exports`
 * to make this module available to the container, or %NULL if no path
 * should be added.
 *
 * Returns: (transfer full) (nullable): Path to export, or %NULL
 */
static gchar *
export_path_for_preload (PvWrapContext *context,
                         const char *path)
{
  g_autofree gchar *parent = NULL;
  glnx_autofd int parent_fd = -1;
  FlatpakExports *exports = context->exports;

  if (exports == NULL)
    return NULL;

  /* Normally we export the directory containing the LD_PRELOAD module,
   * and not the module itself. For example, if we're going to load
   * /home/me/.local/lib64/mangohud/libMangoHud_shim.so,
   * we want to share /home/me/.local/lib64/mangohud with the
   * container, so that libMangoHud_shim.so can dlopen
   * libMangoHud_opengl.so in the same directory, as expected.
   * This is a compromise between exporting too much (which we
   * could easily do if we walked further up the directory tree,
   * for example undoing the effect of --unshare-home)
   * and exporting too little (just libMangoHud_shim.so, which
   * doesn't do anything useful on its own). */
  parent = g_path_get_dirname (path);
  parent_fd = _srt_sysroot_open (context->current_root,
                                 parent,
                                 SRT_RESOLVE_FLAGS_MUST_BE_DIRECTORY,
                                 NULL,
                                 NULL);

  /* Special case: we don't want to export all of $HOME if we are doing
   * --unshare-home, so override that to only exporting the minimum
   *  that we can: the module itself. */
  if (context->current_home_fd >= 0
      && parent_fd >= 0
      && _srt_fstatat_is_same_file (context->current_home_fd, "",
                                    parent_fd, ""))
    {
      g_debug ("Not exporting parent of \"%s\" because it is $HOME",
               path);
      return g_strdup (path);
    }

  g_debug ("Exporting parent of \"%s\" -> \"%s\"", path, parent);
  return g_steal_pointer (&parent);
}

/*
 * remap_preload_for_runtime:
 * @path_location: (inout): Path to a LD_PRELOAD or similar module
 * @context: Context to use to check environment variables and
 *  export the module if necessary
 * @export_path: Path to use if `*path_location` needs to be exported
 *  via @exports (for example if it contains `$LIB` or `$PLATFORM`,
 *  then the @export_path will be truncated before that point)
 * @flags: Flags to adjust behaviour
 *
 * Given a path in the graphics stack provider, replace it with a
 * corresponding path in the final container: if it will appear in
 * /run/host or similar, add that prefix, or if it is in a shareable
 * location such as /home, ensure that it is included in @exports.
 */
static void
remap_preload_for_runtime (gchar **path_location,
                           PvWrapContext *context,
                           const char *export_path,
                           PvAppendPreloadFlags flags)
{
  const char *original_path = *path_location;
  gboolean flatpak_subsandbox = ((flags & PV_APPEND_PRELOAD_FLAGS_FLATPAK_SUBSANDBOX) != 0);

  if (context->runtime != NULL
      && (g_str_has_prefix (original_path, "/usr/")
          || g_str_has_prefix (original_path, "/lib")
          || (flatpak_subsandbox && g_str_has_prefix (original_path, "/app/"))))
    {
      g_autofree gchar *replacement = NULL;
      const char *target = flatpak_subsandbox ? "/run/parent" : "/run/host";

      replacement = g_build_filename (target, original_path, NULL);
      g_debug ("%s -> %s", original_path, replacement);
      g_free (*path_location);
      *path_location = g_steal_pointer (&replacement);
    }
  else
    {
      g_debug ("%s -> unmodified", original_path);

      if (context->exports != NULL && export_path != NULL && export_path[0] == '/')
        {
          const gchar *steam_path = g_environ_getenv (context->original_environ, "STEAM_COMPAT_CLIENT_INSTALL_PATH");

          if (steam_path != NULL
              && flatpak_has_path_prefix (export_path, steam_path))
            {
              g_debug ("Skipping exposing \"%s\" because it is located "
                       "under the Steam client install path that we "
                       "bind by default", export_path);
            }
          else
            {
              g_debug ("%s needs adding to exports", export_path);
              pv_exports_expose_or_log (context->exports,
                                        FLATPAK_FILESYSTEM_MODE_READ_ONLY,
                                        export_path);
            }
        }
    }
}

static void
append_preload_internal (PvWrapContext *context,
                         GArray *modules,
                         PvPreloadVariableIndex which,
                         gsize abi_index,
                         const char *export_path,
                         const char *original_path,
                         PvAppendPreloadFlags flags)
{
  PvAdverbPreloadModule blank = PV_ADVERB_PRELOAD_MODULE_INIT;
  PvAdverbPreloadModule *module;

  /* Append a new, blank module and point to it */
  g_array_append_vals (modules, &blank, 1);
  module = &g_array_index (modules, PvAdverbPreloadModule, modules->len - 1);

  module->index_in_preload_variables = which;
  module->abi_index = abi_index;
  /* Initially this is a path that is valid in the original execution
   * context */
  module->name = g_strdup (original_path);

  /* We might have to rewrite the module name, or export it */
  remap_preload_for_runtime (&module->name, context, export_path, flags);
}

/*
 * Deal with a LD_PRELOAD or LD_AUDIT module that contains tokens whose
 * expansion we can't control or predict, such as ${ORIGIN} or future
 * additions. We can't do much with these, because we can't assume that
 * the dynamic string tokens will expand in the same way for us as they
 * will for other programs.
 *
 * We mostly have to pass them into the container and hope for the best.
 * We can rewrite a /usr/, /lib or /app/ prefix, and we can export the
 * directory containing the first path component that has a dynamic
 * string token: for example, /opt/plat-${PLATFORM}/preload.so or
 * /opt/$PLATFORM/preload.so both have to be exported as /opt.
 *
 * Arguments are the same as for pv_wrap_append_preload().
 */
static void
append_preload_unsupported_token (PvWrapContext *context,
                                  GArray *modules,
                                  PvPreloadVariableIndex which,
                                  const char *preload,
                                  PvAppendPreloadFlags flags)
{
  g_autofree gchar *export_path = NULL;
  char *dollar;
  char *slash;

  g_debug ("Found $ORIGIN or unsupported token in \"%s\"",
           preload);

  if (preload[0] == '/')
    {
      export_path = g_strdup (preload);
      dollar = strchr (export_path, '$');
      g_assert (dollar != NULL);
      /* Truncate before '$' */
      dollar[0] = '\0';
      slash = strrchr (export_path, '/');
      /* It's an absolute path, so there is definitely a '/' before '$' */
      g_assert (slash != NULL);
      /* Truncate before last '/' before '$' */
      slash[0] = '\0';

      /* If that truncation leaves it empty, don't try to expose
       * the whole root filesystem */
      if (export_path[0] != '/')
        {
          g_debug ("Not exporting root filesystem for \"%s\"",
                   preload);
          g_clear_pointer (&export_path, g_free);
        }
      else
        {
          g_debug ("Exporting \"%s\" for \"%s\"",
                   export_path, preload);
        }
    }
  else
    {
      /* Original path was relative and contained an unsupported
       * token like $ORIGIN. Pass it through as-is, without any extra
       * exports (because we don't know what the token means!), and
       * hope for the best. export_path stays NULL. */
      g_debug ("Not exporting \"%s\": not an absolute path, or starts "
               "with $ORIGIN",
               preload);
    }

  append_preload_internal (context,
                           modules,
                           which,
                           PV_UNSPECIFIED_ABI,
                           export_path,
                           preload,
                           flags);
}

/*
 * @per_arch: (out): Must be initially empty
 *
 * Deal with a LD_PRELOAD or LD_AUDIT module that contains tokens whose
 * expansion is ABI-dependent but otherwise fixed. We do these by
 * breaking it up into several ABI-dependent LD_PRELOAD modules, which
 * are recombined by pv-adverb. We have to do this because the expansion
 * of the ABI-dependent tokens could be different in the container, due
 * to using a different glibc.
 */
static void
split_preload_per_architecture (PvPerArchPreloadDetails *per_arch,
                                const char *preload,
                                PvAppendPreloadFlags flags)
{
  g_autoptr(SrtSystemInfo) system_info = srt_system_info_new (NULL);
  gsize n_supported_architectures = PV_N_SUPPORTED_ARCHITECTURES;
  gsize i;

  g_return_if_fail (per_arch->n_found == 0);

  if (flags & PV_APPEND_PRELOAD_FLAGS_ONE_ARCHITECTURE)
    {
      G_STATIC_ASSERT (PV_N_SUPPORTED_ARCHITECTURES >= 1);
      n_supported_architectures = 1;
    }

  for (i = 0; i < n_supported_architectures; i++)
    {
      const gchar *multiarch_tuple = pv_multiarch_details[i].tuple;

      g_assert (per_arch->paths[i] == NULL);

      if (!(flags & PV_APPEND_PRELOAD_FLAGS_IN_UNIT_TESTS))
        {
          g_autoptr(SrtLibrary) details = NULL;

          srt_system_info_check_library (system_info,
                                         multiarch_tuple,
                                         preload,
                                         &details);
          per_arch->paths[i] = g_strdup (srt_library_get_absolute_path (details));
        }
      else
        {
          /* Use mock results to get predictable behaviour in the unit
           * tests. This avoids needing to have real libraries in place
           * when we do unit testing.
           *
           * tests/pressure-vessel/wrap-setup.c is the other side of this. */
          g_autoptr(GString) mock_path = NULL;
          g_autofree gchar *lib = NULL;
          const char *platform = NULL;

#if defined(__i386__) || defined(__x86_64__)
          /* As a mock ${PLATFORM}, use the first one listed. */
          platform = pv_multiarch_details[i].platforms[0];
#else
          platform = "mock";
#endif
          /* As a mock ${LIB}, behave like Debian or the fdo SDK. */
          lib = g_strdup_printf ("lib/%s", multiarch_tuple);

          mock_path = g_string_new (preload);

          if (strchr (preload, '/') == NULL)
            {
              g_string_printf (mock_path, "/path/to/%s/%s", lib, preload);
            }
          else
            {
              g_string_replace (mock_path, "$LIB", lib, 0);
              g_string_replace (mock_path, "${LIB}", lib, 0);
              g_string_replace (mock_path, "$PLATFORM", platform, 0);
              g_string_replace (mock_path, "${PLATFORM}", platform, 0);
            }

          /* As a special case, pretend one 64-bit library failed to load,
           * so we can exercise what happens when there's only a 32-bit
           * library available. */
          if (strstr (mock_path->str, "only-32-bit") != NULL
              && strcmp (multiarch_tuple, SRT_ABI_I386) != 0)
            per_arch->paths[i] = NULL;
          else
            per_arch->paths[i] = g_string_free (g_steal_pointer (&mock_path), FALSE);
        }

      if (per_arch->paths[i] != NULL)
        per_arch->n_found++;
    }
}

static void
append_preload_per_architecture (PvWrapContext *context,
                                 GArray *modules,
                                 PvPerArchPreloadDetails *per_arch,
                                 PvPreloadVariableIndex which,
                                 const char *preload,
                                 PvAppendPreloadFlags flags)
{
  gsize i;

  if (per_arch->n_found == 0)
    {
      g_info ("Unable to load any per-architecture version of %s", preload);
      return;
    }

  if (per_arch->n_found > 1)
    {
      PvAdverbPreloadModule blank = PV_ADVERB_PRELOAD_MODULE_INIT;
      PvAdverbPreloadModule *module;

      /* Append a new, blank module and point to it */
      g_array_append_vals (modules, &blank, 1);
      module = &g_array_index (modules, PvAdverbPreloadModule, modules->len - 1);

      /* This will be used if we can find a common suffix */
      module->index_in_preload_variables = which;

      if (pv_adverb_preload_module_find_common_suffix (module, preload,
                                                       per_arch->paths))
        {
          g_assert (module->name != NULL);
          g_assert (module->common_suffix != NULL);
          g_assert (module->abi_index == PV_UNSPECIFIED_ABI);

          for (i = 0; i < PV_N_SUPPORTED_ARCHITECTURES; i++)
            {
              const char *prefix = module->per_abi_prefixes[i];
              g_autofree gchar *composed_path = NULL;
              g_autofree gchar *export_path = NULL;

              if (prefix == NULL)
                continue;

              composed_path = g_build_filename (prefix, module->common_suffix, NULL);
              export_path = export_path_for_preload (context, composed_path);

              remap_preload_for_runtime (&module->per_abi_prefixes[i],
                                         context,
                                         export_path,
                                         flags);
            }

          return;
        }
      else
        {
          /* We can't find a common suffix, so undo the temporary addition
           * and fall back to using a separate PvAdverbPreloadModule
           * for each architecture */
          g_array_remove_index (modules, modules->len - 1);
        }
    }

  for (i = 0; i < PV_N_SUPPORTED_ARCHITECTURES; i++)
    {
      const char *multiarch_tuple = pv_multiarch_details[i].tuple;
      const char *path = per_arch->paths[i];

      if (path != NULL)
        {
          g_autofree gchar *export_path = export_path_for_preload (context, path);

          g_debug ("Found %s version of %s at %s",
                   multiarch_tuple, preload, path);
          append_preload_internal (context,
                                   modules,
                                   which,
                                   i,
                                   export_path,
                                   path,
                                   flags);
        }
      else if (per_arch->common_basename != NULL)
        {
          g_debug ("Didn't find a %s version of %s in this part of the list",
                   multiarch_tuple, per_arch->common_basename);
        }
      else
        {
          g_info ("Unable to load %s version of %s",
                  multiarch_tuple, preload);
        }
    }
}

static void
append_preload_split_per_architecture (PvWrapContext *context,
                                       GArray *modules,
                                       PvPreloadVariableIndex which,
                                       const char *preload,
                                       PvAppendPreloadFlags flags)
{
  g_auto(PvPerArchPreloadDetails) per_arch = PV_PER_ARCH_PRELOAD_DETAILS_INIT;

  split_preload_per_architecture (&per_arch, preload, flags);
  append_preload_per_architecture (context, modules, &per_arch, which,
                                   preload, flags);
}

static void
append_preload_basename (PvWrapContext *context,
                         GArray *modules,
                         PvPreloadVariableIndex which,
                         const char *preload,
                         PvAppendPreloadFlags flags)
{
  gboolean runtime_has_library = FALSE;

  if (context->runtime != NULL)
    runtime_has_library = pv_runtime_has_library (context->runtime, preload);

  if (flags & PV_APPEND_PRELOAD_FLAGS_IN_UNIT_TESTS)
    {
      /* Mock implementation for unit tests: behave as though the
       * container has everything except libfakeroot/libfakechroot. */
      if (g_str_has_prefix (preload, "libfake"))
        runtime_has_library = FALSE;
      else
        runtime_has_library = TRUE;
    }

  if (runtime_has_library)
    {
      /* If the library exists in the container runtime or in the
       * stack we imported from the graphics provider, e.g.
       * LD_PRELOAD=libpthread.so.0, then we certainly don't want
       * to be loading it from the current namespace: that would
       * bypass our logic for comparing library versions and picking
       * the newest. Just pass through the LD_PRELOAD item into the
       * container, and let the dynamic linker in the container choose
       * what it means (container runtime or graphics provider as
       * appropriate). */
      g_debug ("Found \"%s\" in runtime or graphics stack provider, "
               "passing %s through as-is",
               preload,
               pv_preload_variables[which].variable);
      append_preload_internal (context,
                               modules,
                               which,
                               PV_UNSPECIFIED_ABI,
                               NULL,  /* don't export anything */
                               preload,
                               flags);
    }
  else
    {
      /* There's no such library in the container runtime or in the
       * graphics provider, so it's OK to inject the version from the
       * current namespace. Use the same trick as for ${PLATFORM} to
       * turn it into (up to) one absolute path per ABI. */
      g_debug ("Did not find \"%s\" in runtime or graphics stack provider, "
               "splitting architectures",
               preload);
      append_preload_split_per_architecture (context,
                                             modules,
                                             which,
                                             preload,
                                             flags);
    }
}

static void
append_preload_simple_path (PvWrapContext *context,
                            GArray *modules,
                            PvPreloadVariableIndex which,
                            gsize abi_index,
                            const char *preload,
                            PvAppendPreloadFlags flags)
{
  g_autofree gchar *export_path = export_path_for_preload (context, preload);

  append_preload_internal (context, modules, which, abi_index,
                           export_path, preload, flags);
}

static void
defer_simple_path (PvPerArchPreloadDetails *simple_paths,
                   gsize abi_index,
                   const char *preload)
{
  g_assert (simple_paths->paths[abi_index] == NULL);
  g_assert (simple_paths->index_in_preload_variables != PV_PRELOAD_VARIABLE_INDEX_NONE);

  simple_paths->n_found++;
  simple_paths->paths[abi_index] = g_strdup (preload);

  /* preload could go out of scope, so we need to make this point into
   * the copy that will remain valid */
  if (simple_paths->common_basename == NULL)
    simple_paths->common_basename = glnx_basename (simple_paths->paths[abi_index]);
}

/*
 * Resume handling of any modules that were previously deferred in order
 * to try to collect similar modules from other architectures.
 */
static void
handle_deferred_simple_paths (PvWrapContext *context,
                              GArray *modules,
                              PvPerArchPreloadDetails *simple_paths,
                              PvAppendPreloadFlags flags)
{
  if (simple_paths->common_basename != NULL)
    {
      /* @preload does not match the items previously stored in
       * @simple_paths, so to preserve order, we need to process those
       * before proceeding to the next item. */
      g_assert (simple_paths->n_found != 0);
      g_debug ("%zu implementation(s) of %s emitted as a group",
               simple_paths->n_found, simple_paths->common_basename);
      append_preload_per_architecture (context,
                                       modules,
                                       simple_paths,
                                       simple_paths->index_in_preload_variables,
                                       simple_paths->common_basename,
                                       flags);
      pv_per_arch_preload_details_clear (simple_paths);
    }
}

/**
 * pv_wrap_append_preload:
 * @context: Context we are running in
 * @modules: (element-type PvAdverbPreloadModule): Array of LD_PRELOAD-like
 *  modules to populate
 * @simple_paths: Array of per-architecture paths of %SRT_LOADABLE_KIND_PATH
 *  that were previously seen and have not yet been processed
 * @which: Either `LD_AUDIT` or `LD_PRELOAD`
 * @preload: (type filename): Path of preloadable module in current
 *  namespace, possibly including special ld.so tokens such as `$LIB`,
 *  or basename of a preloadable module to be found in the standard
 *  library search path
 * @flags: Flags to adjust behaviour
 *
 * Adjust @preload to be valid for the container and append it
 * to @modules.
 */
static void
pv_wrap_append_preload (PvWrapContext *context,
                        GArray *modules,
                        PvPerArchPreloadDetails *simple_paths,
                        PvPreloadVariableIndex which,
                        const char *preload,
                        PvAppendPreloadFlags flags)
{
  SrtLoadableKind kind;
  SrtLoadableFlags loadable_flags;

  kind = _srt_loadable_classify (preload, &loadable_flags);

  if (kind == SRT_LOADABLE_KIND_PATH
      && !(loadable_flags & (SRT_LOADABLE_FLAGS_ORIGIN
                             | SRT_LOADABLE_FLAGS_DYNAMIC_TOKENS
                             | SRT_LOADABLE_FLAGS_UNKNOWN_TOKENS
                             | SRT_LOADABLE_FLAGS_ABI_DEPENDENT)))
    {
      /* The module is a simple path with no dynamic string tokens.
       * Use @simple_paths to collect as many consecutive modules of
       * the same basename, but different architectures, as possible.
       * In particular we expect to be able to combine
       * ~/.steam/root/ubuntu12_32/gameoverlayrenderer.so and
       * ~/.steam/root/ubuntu12_64/gameoverlayrenderer.so into a single
       * logical unit. */
      const char *base = glnx_basename (preload);
      const char *multiarch_tuple;
      gsize pv_arch_index;

      multiarch_tuple = _srt_architecture_guess_from_elf (AT_FDCWD, preload, NULL);

      if (flags & PV_APPEND_PRELOAD_FLAGS_IN_UNIT_TESTS)
        {
          /* For unit testing purposes, we pretend that libraries with
           * these strings in their path have their well-known architecture,
           * rather than setting up a fully realistic ELF shared library. */
          if (strstr (preload, "ubuntu12_32") != NULL)
            multiarch_tuple = SRT_ABI_I386;
          else if (strstr (preload, "ubuntu12_64") != NULL)
            multiarch_tuple = SRT_ABI_X86_64;
        }

      pv_arch_index = pv_supported_architectures_find_tuple (multiarch_tuple);

      if (base != NULL
          && pv_arch_index < PV_N_SUPPORTED_ARCHITECTURES
          && simple_paths->paths[pv_arch_index] == NULL
          && simple_paths->index_in_preload_variables == which
          && g_str_equal (base, simple_paths->common_basename))
        {
          /* This module is similar to the previous one we looked at,
           * and there is a slot available to store it as a new
           * per-architecture path, so save it until we have checked
           * whether it's followed by additional similar modules
           * (in practice that can't happen because we only support
           * two architectures at a time, but if we supported a third
           * architecture, it could) */
          defer_simple_path (simple_paths, pv_arch_index, preload);
          return;
        }

      /* We can't defer the current module until we have finished dealing
       * with a previous set of modules (different basename or variables,
       * or architecture already in use) so to preserve relative order,
       * we have to do that first. */
      handle_deferred_simple_paths (context, modules, simple_paths, flags);
      g_assert (simple_paths->n_found == 0);
      g_assert (simple_paths->common_basename == NULL);
      g_assert (simple_paths->index_in_preload_variables == PV_PRELOAD_VARIABLE_INDEX_NONE);

      /* Now that simple_paths is empty, we can probably defer the current
       * module, starting a new set of modules */
      if (base != NULL
          && pv_arch_index < PV_N_SUPPORTED_ARCHITECTURES)
        {
          simple_paths->index_in_preload_variables = which;
          defer_simple_path (simple_paths, pv_arch_index, preload);
          return;
        }
    }
  else
    {
      /* Before handling a module that cannot be deferred (for example
       * if it contains dynamic string tokens), to preserve relative order
       * we need to finish dealing with anything we previously deferred. */
      handle_deferred_simple_paths (context, modules, simple_paths, flags);
    }

  switch (kind)
    {
      case SRT_LOADABLE_KIND_BASENAME:
        /* Basenames can't have dynamic string tokens. */
        g_warn_if_fail ((loadable_flags & SRT_LOADABLE_FLAGS_DYNAMIC_TOKENS) == 0);
        append_preload_basename (context,
                                 modules,
                                 which,
                                 preload,
                                 flags);
        break;

      case SRT_LOADABLE_KIND_PATH:
        /* Paths can have dynamic string tokens. */
        if (loadable_flags & (SRT_LOADABLE_FLAGS_ORIGIN
                              | SRT_LOADABLE_FLAGS_UNKNOWN_TOKENS))
          {
            append_preload_unsupported_token (context,
                                              modules,
                                              which,
                                              preload,
                                              flags);
          }
        else if (loadable_flags & SRT_LOADABLE_FLAGS_ABI_DEPENDENT)
          {
            g_debug ("Found $LIB or $PLATFORM in \"%s\", splitting architectures",
                     preload);
            append_preload_split_per_architecture (context,
                                                   modules,
                                                   which,
                                                   preload,
                                                   flags);
          }
        else
          {
            /* All dynamic tokens should be handled above, so we can
             * assume that preload is a concrete filename */
            g_warn_if_fail ((loadable_flags & SRT_LOADABLE_FLAGS_DYNAMIC_TOKENS) == 0);
            append_preload_simple_path (context, modules, which,
                                        PV_UNSPECIFIED_ABI, preload, flags);
          }
        break;

      case SRT_LOADABLE_KIND_ERROR:
      default:
        /* Empty string or similar syntactically invalid token:
         * ignore with a warning. Since steam-runtime-tools!352 and
         * steamlinuxruntime!64, the wrapper scripts don't give us
         * an empty argument any more. */
        g_warning ("Ignoring invalid loadable module \"%s\"", preload);

        break;
    }
}

/*
 * pv_wrap_append_preloads:
 * @context: Context we are running in
 * @argv: (element-type filename): Array of command-line options to populate
 * @inputs: (array length=n_inputs): Array of LD_PRELOAD or similar modules
 * @n_inputs: Number of items in @inputs
 * @flags: Flags to adjust behaviour
 *
 * Adjust each module in @inputs to be valid for the container and append it
 * to @argv.
 */
void
pv_wrap_append_preloads (PvWrapContext *context,
                         GPtrArray *argv,
                         WrapPreloadModule *inputs,
                         gsize n_inputs,
                         PvAppendPreloadFlags flags)
{
  /* (element-type PvAdverbPreloadModule) */
  g_autoptr(GArray) modules = NULL;
  g_auto(PvPerArchPreloadDetails) simple_paths = PV_PER_ARCH_PRELOAD_DETAILS_INIT;
  gsize i;

  g_return_if_fail (PV_IS_WRAP_CONTEXT (context));
  g_return_if_fail (argv != NULL);

  if (n_inputs == 0)
    return;

  g_return_if_fail (inputs != NULL);

  g_debug ("Adjusting LD_AUDIT/LD_PRELOAD modules...");

  modules = g_array_sized_new (FALSE,   /* not zero-terminated */
                               TRUE,    /* zero-fill new items */
                               sizeof (PvAdverbPreloadModule),
                               n_inputs);
  g_array_set_clear_func (modules, pv_adverb_preload_module_clear);

  for (i = 0; i < n_inputs; i++)
    {
      const WrapPreloadModule *input = inputs + i;
      const char *preload = input->preload;
      PvPreloadVariableIndex which = input->which;
      const char *variable;

      g_return_if_fail (preload != NULL);
      g_return_if_fail (which >= 0);
      g_return_if_fail (which < G_N_ELEMENTS (pv_preload_variables));

      variable = pv_preload_variables[which].variable;

      if (strstr (preload, "gtk3-nocsd") != NULL)
        {
          g_warning ("Disabling gtk3-nocsd %s: it is known to cause crashes.",
                     variable);
          continue;
        }

      if (context->options.remove_game_overlay
          && g_str_has_suffix (preload, "/gameoverlayrenderer.so"))
        {
          g_info ("Disabling Steam Overlay: %s", preload);
          continue;
        }

      pv_wrap_append_preload (context,
                              modules,
                              &simple_paths,
                              which,
                              preload,
                              flags);
    }

  /* When we reach the end of the list, we might still be collecting
   * modules that are simple paths, which we need to finish processing. */
  handle_deferred_simple_paths (context, modules, &simple_paths, flags);

  for (i = 0; i < modules->len; i++)
    {
      g_autofree gchar *arg = NULL;
      PvAdverbPreloadModule *module;

      module = &g_array_index (modules, PvAdverbPreloadModule, i);
      arg = pv_adverb_preload_module_to_adverb_cli (module);
      g_return_if_fail (arg != NULL);
      g_ptr_array_add (argv, g_steal_pointer (&arg));
    }
}
