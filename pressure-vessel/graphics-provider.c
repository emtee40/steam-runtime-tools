/*
 * Copyright © 2020-2021 Collabora Ltd.
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library. If not, see <http://www.gnu.org/licenses/>.
 */

#include "graphics-provider.h"

#include "steam-runtime-tools/profiling-internal.h"
#include "steam-runtime-tools/resolve-in-sysroot-internal.h"
#include "steam-runtime-tools/system-info-internal.h"
#include "steam-runtime-tools/utils-internal.h"

#include "enumtypes.h"
#include "utils.h"

static SrtSystemInfo *pv_graphics_provider_create_system_info (PvGraphicsProvider *self,
                                                               const GQuark *tuples,
                                                               gsize n_tuples);

enum {
  PROP_0,
  PROP_FLAGS,
  PROP_IN_CURRENT_NS,
  PROP_PATH_IN_CONTAINER_NS,
  N_PROPERTIES
};

typedef struct
{
  SrtSystemInfo *system_info;
  GCancellable *cancellable;
  PvRuntimeFlags runtime_flags;
  PvGraphicsProviderFlags provider_flags;
} EnumerationThreadInputs;

/* Called in main thread */
static EnumerationThreadInputs *
enumeration_thread_inputs_new (const GQuark *tuples,
                               gsize n_tuples,
                               PvRuntimeFlags runtime_flags,
                               PvGraphicsProvider *provider,
                               GCancellable *cancellable)
{
  EnumerationThreadInputs *self = g_new0 (EnumerationThreadInputs, 1);

  g_return_val_if_fail (n_tuples >= 1, NULL);

  self->runtime_flags = runtime_flags;
  self->provider_flags = provider->flags;
  self->system_info = pv_graphics_provider_create_system_info (provider, tuples, n_tuples);
  self->cancellable = g_object_ref (cancellable);
  return self;
}

/* Called in enumeration thread */
static void
enumeration_thread_inputs_free (EnumerationThreadInputs *self)
{
  g_object_unref (self->cancellable);
  g_clear_object (&self->system_info);
  g_free (self);
}

/* Called in enumeration thread */
static gpointer
enumerate_arch (gpointer data)
{
  EnumerationThreadInputs *inputs = data;
  const char *tuple;
  g_autoptr(SrtProfilingTimer) timer = NULL;
  g_autoptr(SrtSystemInfo) system_info = g_steal_pointer (&inputs->system_info);

  tuple = srt_system_info_get_primary_multiarch_tuple (system_info);
  g_return_val_if_fail (tuple != NULL, NULL);
  timer = _srt_profiling_start ("Enumerating %s drivers in thread", tuple);

  if (g_cancellable_is_cancelled (inputs->cancellable))
    goto out;

  /* At the moment the real host is included only when FEX emulator is in use.
   * Skipping VDPAU until there is a real use case for it, because
   * it only supports one search path entry, which is problematic for us. */
  if (!(inputs->provider_flags & PV_GRAPHICS_PROVIDER_FLAGS_INTERPRETER_HOST))
    {
      G_GNUC_UNUSED g_autoptr(SrtProfilingTimer) part_timer =
        _srt_profiling_start ("Enumerating %s VDPAU drivers in thread",
                              tuple);
      G_GNUC_UNUSED g_autoptr(SrtObjectList) drivers = NULL;

      /* We ignore the results. system_info will cache them for later
       * calls, so when we're doing the actual work, redoing this call
       * will just retrieve them */
      drivers = srt_system_info_list_vdpau_drivers (system_info,
                                                    tuple,
                                                    SRT_DRIVER_FLAGS_NONE);
    }

  if (g_cancellable_is_cancelled (inputs->cancellable))
    goto out;

  if (TRUE)
    {
      G_GNUC_UNUSED g_autoptr(SrtProfilingTimer) part_timer =
        _srt_profiling_start ("Enumerating %s DRI drivers in thread",
                              tuple);
      G_GNUC_UNUSED g_autoptr(SrtObjectList) drivers = NULL;

      drivers = srt_system_info_list_dri_drivers (system_info,
                                                  tuple,
                                                  SRT_DRIVER_FLAGS_NONE);
    }

  if (g_cancellable_is_cancelled (inputs->cancellable))
    goto out;

  if (TRUE)
    {
      G_GNUC_UNUSED g_autoptr(SrtProfilingTimer) part_timer =
        _srt_profiling_start ("Enumerating %s VA-API drivers in thread",
                              tuple);
      G_GNUC_UNUSED g_autoptr(SrtObjectList) drivers = NULL;

      drivers = srt_system_info_list_va_api_drivers (system_info,
                                                     tuple,
                                                     SRT_DRIVER_FLAGS_NONE);
    }

  if (g_cancellable_is_cancelled (inputs->cancellable))
    goto out;

  g_free (srt_system_info_dup_libdl_platform (system_info, tuple, NULL));

out:
  enumeration_thread_inputs_free (inputs);
  return g_steal_pointer (&system_info);
}

static void
cache_indep_graphics_stack (SrtSystemInfo *system_info,
                            PvRuntimeFlags flags,
                            GCancellable *cancellable)
{
  if (g_cancellable_is_cancelled (cancellable))
    return;

  if (TRUE)
    {
      G_GNUC_UNUSED g_autoptr(SrtProfilingTimer) part_timer =
        _srt_profiling_start ("Enumerating EGL ICDs in thread");
      G_GNUC_UNUSED g_autoptr(SrtObjectList) drivers = NULL;

      drivers = srt_system_info_list_egl_icds (system_info, NULL);
    }

  if (g_cancellable_is_cancelled (cancellable))
    return;

  if (TRUE)
    {
      G_GNUC_UNUSED g_autoptr(SrtProfilingTimer) part_timer =
        _srt_profiling_start ("Enumerating EGL external platforms in thread");
      G_GNUC_UNUSED g_autoptr(SrtObjectList) drivers = NULL;

      drivers = srt_system_info_list_egl_external_platforms (system_info, NULL);
    }

  if (g_cancellable_is_cancelled (cancellable))
    return;

  if (TRUE)
    {
      G_GNUC_UNUSED g_autoptr(SrtProfilingTimer) part_timer =
        _srt_profiling_start ("Enumerating Vulkan ICDs in thread");
      G_GNUC_UNUSED g_autoptr(SrtObjectList) drivers = NULL;

      drivers = srt_system_info_list_vulkan_icds (system_info, NULL);
    }

  if (g_cancellable_is_cancelled (cancellable))
    return;

  if (flags & PV_RUNTIME_FLAGS_IMPORT_VULKAN_LAYERS)
    {
      G_GNUC_UNUSED g_autoptr(SrtProfilingTimer) part_timer =
        _srt_profiling_start ("Enumerating Vulkan layers in thread");
      G_GNUC_UNUSED g_autoptr(SrtObjectList) exp_layers = NULL;
      G_GNUC_UNUSED g_autoptr(SrtObjectList) imp_layers = NULL;

      exp_layers = srt_system_info_list_explicit_vulkan_layers (system_info);
      imp_layers = srt_system_info_list_implicit_vulkan_layers (system_info);
    }
}

/* Called in enumeration thread */
static gpointer
enumerate_indep (gpointer data)
{
  EnumerationThreadInputs *inputs = data;
  G_GNUC_UNUSED g_autoptr(SrtProfilingTimer) timer =
    _srt_profiling_start ("Enumerating cross-architecture ICDs in thread");
  g_autoptr(SrtSystemInfo) system_info = g_steal_pointer (&inputs->system_info);

  cache_indep_graphics_stack (system_info,
                              inputs->runtime_flags,
                              inputs->cancellable);

  enumeration_thread_inputs_free (inputs);
  return g_steal_pointer (&system_info);
}

typedef struct
{
  GQuark arch_tuple;
  GCancellable *cancellable;
  GThread *thread;
  SrtSystemInfo *system_info;
} EnumerationThread;

/*
 * Must be called from same thread as enumeration_thread_start_arch()
 * or enumeration_thread_start_indep().
 *
 * Returns: (transfer none):
 */
static SrtSystemInfo *
enumeration_thread_join (EnumerationThread *self)
{
  if (self->thread != NULL)
    {
      g_assert (self->system_info == NULL);
      g_cancellable_cancel (self->cancellable);
      self->system_info = g_thread_join (g_steal_pointer (&self->thread));
    }

  return self->system_info;
}

static void
enumeration_thread_clear (EnumerationThread *self)
{
  enumeration_thread_join (self);
  g_clear_object (&self->system_info);
  g_clear_object (&self->cancellable);
}

static void
enumeration_threads_clear (EnumerationThread **arr,
                           gsize n)
{
  EnumerationThread *threads = *arr;
  gsize i;

  *arr = NULL;

  if (threads == NULL)
    return;

  for (i = 0; i < n; i++)
    enumeration_thread_clear (threads + i);

  g_free (threads);
}

/* Must be called in main thread */
static void
enumeration_thread_start_arch (EnumerationThread *self,
                               GQuark tuple,
                               PvRuntimeFlags flags,
                               PvGraphicsProvider *provider)
{
  g_return_if_fail (self->cancellable == NULL);
  g_return_if_fail (self->system_info == NULL);
  g_return_if_fail (self->thread == NULL);
  g_return_if_fail (tuple != 0);

  self->arch_tuple = tuple;
  self->cancellable = g_cancellable_new ();
  self->thread = g_thread_new (g_quark_to_string (tuple), enumerate_arch,
                               enumeration_thread_inputs_new (&self->arch_tuple,
                                                              1,
                                                              flags,
                                                              provider,
                                                              self->cancellable));
}

/* Must be called in main thread */
static void
enumeration_thread_start_indep (EnumerationThread *self,
                                const GQuark *tuples,
                                gsize n_tuples,
                                PvRuntimeFlags flags,
                                PvGraphicsProvider *provider,
                                const gchar *thread_name)
{
  g_return_if_fail (self->cancellable == NULL);
  g_return_if_fail (self->system_info == NULL);
  g_return_if_fail (self->thread == NULL);

  self->cancellable = g_cancellable_new ();
  self->thread = g_thread_new (thread_name == NULL ? "cross-architecture" : thread_name,
                               enumerate_indep,
                               enumeration_thread_inputs_new (tuples,
                                                              n_tuples,
                                                              flags,
                                                              provider,
                                                              self->cancellable));
}

typedef struct
{
  GThread *main_thread;
  SrtSystemInfo *system_info;
  GArray *tuples;
  EnumerationThread *arch_threads;
  EnumerationThread indep_thread;
  gsize n_arch_threads;
} PvGraphicsProviderPrivate;

static GParamSpec *properties[N_PROPERTIES] = { NULL };

G_DEFINE_TYPE_WITH_CODE (PvGraphicsProvider,
                         pv_graphics_provider,
                         G_TYPE_OBJECT,
                         G_ADD_PRIVATE (PvGraphicsProvider))

static void
pv_graphics_provider_init (PvGraphicsProvider *self)
{
  PvGraphicsProviderPrivate *priv = pv_graphics_provider_get_instance_private (self);

  priv->main_thread = g_thread_self ();
  priv->tuples = g_array_new (TRUE, TRUE, sizeof (GQuark));
}

static void
pv_graphics_provider_get_property (GObject *object,
                                   guint prop_id,
                                   GValue *value,
                                   GParamSpec *pspec)
{
  PvGraphicsProvider *self = PV_GRAPHICS_PROVIDER (object);

  switch (prop_id)
    {
      case PROP_FLAGS:
        g_value_set_flags (value, self->flags);
        break;

      case PROP_IN_CURRENT_NS:
        g_value_set_object (value, self->in_current_ns);
        break;

      case PROP_PATH_IN_CONTAINER_NS:
        g_value_set_string (value, self->path_in_container_ns);
        break;

      default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
    }
}

static void
pv_graphics_provider_set_property (GObject *object,
                                   guint prop_id,
                                   const GValue *value,
                                   GParamSpec *pspec)
{
  PvGraphicsProvider *self = PV_GRAPHICS_PROVIDER (object);

  switch (prop_id)
    {
      case PROP_FLAGS:
        self->flags = g_value_get_flags (value);
        break;

      case PROP_IN_CURRENT_NS:
        /* Construct-only */
        g_return_if_fail (self->in_current_ns == NULL);
        self->in_current_ns = g_value_dup_object (value);
        break;

      case PROP_PATH_IN_CONTAINER_NS:
        /* Construct-only */
        g_return_if_fail (self->path_in_container_ns == NULL);
        self->path_in_container_ns = g_value_dup_string (value);
        break;

      default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
    }
}

static void
pv_graphics_provider_constructed (GObject *object)
{
  PvGraphicsProvider *self = PV_GRAPHICS_PROVIDER (object);

  G_OBJECT_CLASS (pv_graphics_provider_parent_class)->constructed (object);

  g_return_if_fail (SRT_IS_SYSROOT (self->in_current_ns));
  g_return_if_fail (self->in_current_ns->path != NULL);
  g_return_if_fail (self->in_current_ns->fd >= 0);
  g_return_if_fail (self->path_in_container_ns != NULL);

  /* Path that, when resolved in the host namespace, points to us */
  self->path_in_host_ns = pv_current_namespace_path_to_host_path (self->in_current_ns->path);
}

static void
pv_graphics_provider_dispose (GObject *object)
{
  PvGraphicsProvider *self = PV_GRAPHICS_PROVIDER (object);
  PvGraphicsProviderPrivate *priv = pv_graphics_provider_get_instance_private (self);

  enumeration_threads_clear (&priv->arch_threads, priv->n_arch_threads);
  priv->n_arch_threads = 0;
  enumeration_thread_clear (&priv->indep_thread);
  g_clear_object (&priv->system_info);

  g_clear_object (&self->in_current_ns);

  G_OBJECT_CLASS (pv_graphics_provider_parent_class)->dispose (object);
}

static void
pv_graphics_provider_finalize (GObject *object)
{
  PvGraphicsProvider *self = PV_GRAPHICS_PROVIDER (object);
  PvGraphicsProviderPrivate *priv = pv_graphics_provider_get_instance_private (self);

  g_clear_pointer (&priv->tuples, g_array_unref);
  g_free (self->path_in_host_ns);
  g_free (self->path_in_container_ns);

  G_OBJECT_CLASS (pv_graphics_provider_parent_class)->finalize (object);
}

static void
pv_graphics_provider_class_init (PvGraphicsProviderClass *cls)
{
  GObjectClass *object_class = G_OBJECT_CLASS (cls);

  object_class->get_property = pv_graphics_provider_get_property;
  object_class->set_property = pv_graphics_provider_set_property;
  object_class->constructed = pv_graphics_provider_constructed;
  object_class->dispose = pv_graphics_provider_dispose;
  object_class->finalize = pv_graphics_provider_finalize;

  properties[PROP_FLAGS] =
    g_param_spec_flags ("flags", "Flags",
                        "Flags describing this graphics provider",
                        PV_TYPE_GRAPHICS_PROVIDER_FLAGS,
                        PV_GRAPHICS_PROVIDER_FLAGS_NONE,
                        G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                        G_PARAM_STATIC_STRINGS);

  properties[PROP_IN_CURRENT_NS] =
    g_param_spec_object ("in-current-ns", "Representation in current namespace",
                         ("Path and file descriptor for this provider in the "
                          "current execution environment"),
                         SRT_TYPE_SYSROOT,
                         (G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                          G_PARAM_STATIC_STRINGS));

  properties[PROP_PATH_IN_CONTAINER_NS] =
    g_param_spec_string ("path-in-container-ns", "Path in container namespace",
                         ("Path to the graphics provider in the container "
                          "namespace, typically /run/host"),
                         NULL,
                         (G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                          G_PARAM_STATIC_STRINGS));

  g_object_class_install_properties (object_class, N_PROPERTIES, properties);
}

/*
 * search_paths (nullable): List of colon separated paths where the program
 *  should be searched into, in addition to the hardcoded common directories.
 */
gchar *
pv_graphics_provider_search_in_path_and_bin (PvGraphicsProvider *self,
                                             const gchar *search_paths,
                                             const gchar *program_name)
{
  g_autofree gchar *cwd = g_get_current_dir ();
  g_autoptr(GPtrArray) paths_array = NULL;
  g_auto(GStrv) paths = NULL;
  gsize i;

  g_return_val_if_fail (PV_IS_GRAPHICS_PROVIDER (self), NULL);
  g_return_val_if_fail (program_name != NULL, NULL);
  g_return_val_if_fail (strchr (program_name, G_DIR_SEPARATOR) == NULL, NULL);

  /* Start with a large enough array to avoid frequent reallocations */
  paths_array = g_ptr_array_sized_new (16);

  if (search_paths != NULL)
    {
      paths = g_strsplit (search_paths, ":", -1);
      for (i = 0; paths[i] != NULL; i++)
        g_ptr_array_add (paths_array, (gpointer) paths[i]);
    }

  /* Hardcoded common binary paths */
  g_ptr_array_add (paths_array, (gpointer) "/usr/bin");
  g_ptr_array_add (paths_array, (gpointer) "/bin");
  g_ptr_array_add (paths_array, (gpointer) "/usr/sbin");
  g_ptr_array_add (paths_array, (gpointer) "/sbin");

  for (i = 0; i < paths_array->len; i++)
    {
      g_autofree gchar *test_path = NULL;
      const gchar *path = g_ptr_array_index(paths_array, i);
      if (strstr (path, "/.linuxbrew/") != NULL)
        {
          g_debug ("Skipping over Homebrew's \"%s\" from PATH", path);
          continue;
        }

      if (!g_path_is_absolute (path))
        test_path = g_build_filename (cwd, path, program_name, NULL);
      else
        test_path = g_build_filename (path, program_name, NULL);

      if (_srt_sysroot_test (self->in_current_ns, test_path,
                             SRT_RESOLVE_FLAGS_MUST_BE_EXECUTABLE, NULL))
        return g_steal_pointer (&test_path);
    }

  return NULL;
}

PvGraphicsProvider *
pv_graphics_provider_new (const char *path_in_current_ns,
                          const char *path_in_container_ns,
                          PvGraphicsProviderFlags flags,
                          GError **error)
{
  g_autoptr(SrtSysroot) sysroot = NULL;

  g_return_val_if_fail (path_in_current_ns != NULL, NULL);
  g_return_val_if_fail (path_in_container_ns != NULL, NULL);
  g_return_val_if_fail (error == NULL || *error == NULL, NULL);

  if (g_str_equal (path_in_current_ns, "/"))
    sysroot = _srt_sysroot_new_direct (error);
  else
    sysroot = _srt_sysroot_new (path_in_current_ns, error);

  if (sysroot == NULL)
    return NULL;

  return g_object_new (PV_TYPE_GRAPHICS_PROVIDER,
                       "in-current-ns", sysroot,
                       "path-in-container-ns", path_in_container_ns,
                       "flags", flags,
                       NULL);
}

/*
 * Create a new SrtSystemInfo, suitable for use in a separate thread.
 */
static SrtSystemInfo *
pv_graphics_provider_create_system_info (PvGraphicsProvider *self,
                                         const GQuark *tuples,
                                         gsize n_tuples)
{
  g_autoptr(SrtSystemInfo) system_info = NULL;
  SrtCheckFlags flags = SRT_CHECK_FLAGS_SKIP_SLOW_CHECKS
                        | SRT_CHECK_FLAGS_SKIP_EXTRAS;

  g_return_val_if_fail (PV_IS_GRAPHICS_PROVIDER (self), NULL);
  g_return_val_if_fail (tuples != NULL, NULL);
  g_return_val_if_fail (n_tuples > 0, NULL);

  /* If we're an x86_64 copy of pressure-vessel running under
   * FEX emulation, we can't expect to have aarch64-linux-gnu-inspect-library,
   * etc. available, so we can't use them to inspect graphics drivers. */
  if (self->flags & PV_GRAPHICS_PROVIDER_FLAGS_INTERPRETER_HOST)
    flags |= SRT_CHECK_FLAGS_NO_HELPERS;

  system_info = srt_system_info_new (NULL);
  _srt_system_info_set_sysroot (system_info, self->in_current_ns);
  _srt_system_info_set_multiarch_quarks (system_info, tuples, n_tuples);
  _srt_system_info_set_check_flags (system_info, flags);
  return g_steal_pointer (&system_info);
}

/*
 * pv_graphics_provider_start_enumeration:
 * @self: The graphics provider
 * @flags: Flags affecting the information that will be collected
 * @label: (nullable): An arbitrary string
 *
 * Start gathering system information in several background threads.
 * This can be used to speed up container runtime setup, especially
 * if it is I/O-bound.
 *
 * To collect the results, call pv_graphics_provider_dup_system_info().
 *
 * This function must be called in the main thread.
 * Calling this function more than once is not useful.
 */
void
pv_graphics_provider_start_enumeration (PvGraphicsProvider *self,
                                        PvRuntimeFlags flags,
                                        const char *label)
{
  PvGraphicsProviderPrivate *priv = pv_graphics_provider_get_instance_private (self);
  gsize i;

  g_return_if_fail (g_thread_self () == priv->main_thread);

  /* If asked to run single-threaded (for more deterministic output),
   * defer enumeration until pv_graphics_provider_dup_system_info(). */
  if (flags & PV_RUNTIME_FLAGS_SINGLE_THREAD)
    return;

  /* If we already called pv_graphics_provider_dup_system_info(),
   * it's too late to pre-fill the cache */
  if (priv->system_info != NULL)
    return;

  /* If we already called pv_graphics_provider_start_enumeration(),
   * it's too late to change our minds about what we will pre-cache;
   * just keep going with the previous attempt */
  if (priv->arch_threads != NULL
      || priv->n_arch_threads != 0
      || priv->indep_thread.thread != NULL
      || priv->indep_thread.system_info != NULL)
    return;

  if (priv->tuples->len > 0)
    {
      enumeration_thread_start_indep (&priv->indep_thread,
                                      (const GQuark *) priv->tuples->data,
                                      priv->tuples->len,
                                      flags,
                                      self,
                                      label);

      priv->n_arch_threads = priv->tuples->len;
      priv->arch_threads = g_new0 (EnumerationThread, priv->n_arch_threads);

      for (i = 0; i < priv->n_arch_threads; i++)
        enumeration_thread_start_arch (&priv->arch_threads[i],
                                       g_array_index (priv->tuples, GQuark, i),
                                       flags,
                                       self);
    }
}

/*
 * pv_graphics_provider_get_system_info:
 * @self: The graphics provider
 * @tuple: (nullable): An architecture or %NULL
 *
 * Return a system information object describing @self.
 *
 * If pv_graphics_provider_start_enumeration() was previously called,
 * the returned object may contain pre-cached information about @tuple,
 * or if @tuple is %NULL, pre-cached non-architecture-specific information.
 * This improves performance but should not alter the results.
 *
 * If @tuple is %NULL, then the returned #SrtSystemInfo will list at least
 * the same supported architectures as @self, allowing functions like
 * srt_system_info_list_vulkan_icds() to be used without specifying a
 * list of multiarch tuples.
 *
 * The returned object is owned by @self and must not be freed.
 *
 * This function must be called in the main thread.
 *
 * Returns: (transfer none): Information about @self
 */
SrtSystemInfo *
pv_graphics_provider_get_system_info (PvGraphicsProvider *self,
                                      const char *tuple)
{
  PvGraphicsProviderPrivate *priv = pv_graphics_provider_get_instance_private (self);
  GQuark quark = g_quark_from_string (tuple);
  gsize i;

  g_return_val_if_fail (g_thread_self () == priv->main_thread, NULL);

  if (priv->system_info == NULL)
    {
      const GQuark *tuples;
      gsize n;

      /* If we already started enumerating Vulkan drivers, etc.,
       * finish doing that now, so that subsequent requests will just
       * read from the cache. Otherwise create a new, blank
       * SrtSystemInfo. */
      if (priv->indep_thread.thread != NULL
          || priv->indep_thread.system_info != NULL)
        priv->system_info = g_object_ref (enumeration_thread_join (&priv->indep_thread));
      else
        priv->system_info = pv_graphics_provider_create_system_info (self,
                                                                     (const GQuark *) priv->tuples->data,
                                                                     priv->tuples->len);

      tuples = _srt_system_info_get_multiarch_quarks (priv->system_info, &n);
      g_return_val_if_fail (n == priv->tuples->len, NULL);

      for (i = 0; i < n; i++)
        g_return_val_if_fail (tuples[i] == g_array_index (priv->tuples, GQuark, i), NULL);
    }

  g_return_val_if_fail (SRT_IS_SYSTEM_INFO (priv->system_info), NULL);

  if (tuple != NULL)
    {
      /* If we already started enumerating Mesa DRI drivers, etc. for the
       * requested architecture, finish doing that now. */
      for (i = 0; i < priv->n_arch_threads; i++)
        {
          EnumerationThread *thread = &priv->arch_threads[i];

          g_assert (thread->arch_tuple != 0);

          if (thread->arch_tuple == quark)
            return enumeration_thread_join (thread);
        }

      /* Otherwise fall back to the "main" SrtSystemInfo. */
    }

  return priv->system_info;
}

const GQuark *
pv_graphics_provider_get_architectures (PvGraphicsProvider *self,
                                        gsize *n)
{
  PvGraphicsProviderPrivate *priv = pv_graphics_provider_get_instance_private (self);

  if (n != NULL)
    *n = priv->tuples->len;

  return (const GQuark *) priv->tuples->data;
}

void
pv_graphics_provider_add_architecture (PvGraphicsProvider *self,
                                       GQuark tuple)
{
  PvGraphicsProviderPrivate *priv = pv_graphics_provider_get_instance_private (self);
  gsize i;

  g_return_if_fail (PV_IS_GRAPHICS_PROVIDER (self));
  g_return_if_fail (priv->arch_threads == NULL);
  g_return_if_fail (priv->indep_thread.thread == NULL);
  g_return_if_fail (priv->indep_thread.system_info == NULL);

  for (i = 0; i < priv->tuples->len; i++)
    {
      GQuark other = g_array_index (priv->tuples, GQuark, i);

      if (tuple == other)
        return;
    }

  g_array_append_val (priv->tuples, tuple);
}

gchar *
pv_graphics_provider_choose_mount_point (const char *path_in_current_ns,
                                         const char *specific_tuple,
                                         PvRuntimeFlags flags,
                                         GError **error)
{
  if (flags & PV_RUNTIME_FLAGS_FLATPAK_SUBSANDBOX)
    {
      if (g_strcmp0 (path_in_current_ns, "/") == 0)
        return g_strdup ("/run/parent");

      if (g_strcmp0 (path_in_current_ns, "/run/host") == 0)
        {
          g_warning ("Using host graphics drivers in a Flatpak subsandbox "
                     "probably won't work");
          return g_strdup ("/run/host");
        }

      return glnx_null_throw (error,
                              "Flatpak subsandboxing can only use / or "
                              "/run/host to provide graphics drivers");
    }

  if (flags & PV_RUNTIME_FLAGS_INTERPRETER_ROOT)
    {
      /* When using an interpreter root, avoid /run/gfx and instead use a
       * directory in /var. As much as possible we want each top-level
       * directory to be either in the rootfs or in the real host system,
       * not some mixture of the two, and the majority of /run needs to
       * come from the real host system, for sockets and so on; but when
       * the rootfs contains a symlink, FEX-Emu interprets it as though
       * chrooted into the rootfs, so we have to mount the graphics
       * provider inside the rootfs instead of in the real root. */
      if (specific_tuple != NULL)
        return g_strdup_printf ("/var/pressure-vessel/gfx/%s", specific_tuple);

      return g_strdup ("/var/pressure-vessel/gfx/main");
    }

  if (g_strcmp0 (path_in_current_ns, "/") == 0)
    return g_strdup ("/run/host");

  if (specific_tuple != NULL)
    return g_strdup_printf ("/run/gfx/%s", specific_tuple);

  return g_strdup ("/run/gfx/main");
}

GPtrArray *
pv_graphics_provider_build_array (const char *provider_path,
                                  const SrtKnownArchitecture *host_machine,
                                  PvRuntimeFlags flags,
                                  GError **error)
{
  g_autoptr(GPtrArray) ret = g_ptr_array_new_with_free_func (g_object_unref);
  g_autoptr(PvGraphicsProvider) graphics_provider = NULL;
  g_autofree gchar *mount_point = NULL;
  gsize i;

  mount_point = pv_graphics_provider_choose_mount_point (provider_path,
                                                         NULL,
                                                         flags,
                                                         error);

  if (mount_point == NULL)
    return NULL;

  graphics_provider = pv_graphics_provider_new (provider_path,
                                                mount_point,
                                                PV_GRAPHICS_PROVIDER_FLAGS_NONE,
                                                error);

  if (graphics_provider == NULL)
    return NULL;

  for (i = 0; i < G_N_ELEMENTS (pv_multiarch_details); i++)
    {
      const char *tuple = pv_multiarch_details[i].tuple;

      g_debug ("Architecture %s graphics stack provided by %s",
               tuple, provider_path);

      pv_graphics_provider_add_architecture (graphics_provider,
                                             g_quark_from_static_string (tuple));

      if (host_machine != NULL
          && g_str_equal (tuple, host_machine->multiarch_tuple))
        {
          g_debug ("Will not enumerate drivers for interpreter host %s "
                   "because it duplicates supported architecture %s",
                   host_machine->multiarch_tuple, tuple);
          host_machine = NULL;
        }
    }

  /* Enumerating the graphics provider's drivers only requires things
   * we already know, so start this first, and let it run in parallel
   * with other setup. The results go in the SrtSystemInfo's cache
   * for future use. */
  pv_graphics_provider_start_enumeration (graphics_provider, flags, NULL);
  g_ptr_array_add (ret, g_steal_pointer (&graphics_provider));

  if (flags & PV_RUNTIME_FLAGS_INTERPRETER_ROOT)
    {
      /* Also include the real host graphics stack to allow thunking.
       * To avoid enumerating the same DRIs/layers twice, we only do
       * this if the host is not a supported architecture. */
      if (host_machine != NULL)
        {
          g_debug ("Interpreter host %s graphics stack provided by /proc/self/root",
                   host_machine->multiarch_tuple);

          /* The trailing slash is needed to allow open(2) to work even if
           * it's using the O_NOFOLLOW flag. */
          graphics_provider = pv_graphics_provider_new ("/proc/self/root/",
                                                        "/proc/self/root/",
                                                        PV_GRAPHICS_PROVIDER_FLAGS_INTERPRETER_HOST,
                                                        error);

          if (graphics_provider == NULL)
            return NULL;

          pv_graphics_provider_add_architecture (graphics_provider,
                                                 g_quark_from_static_string (host_machine->multiarch_tuple));
          /* As with the graphics providers for the runtime's architectures,
           * we can start enumeration immediately and let it run in
           * parallel .*/
          pv_graphics_provider_start_enumeration (graphics_provider,
                                                  flags,
                                                  "real-host");
          g_ptr_array_add (ret, g_steal_pointer (&graphics_provider));
        }
    }

  return g_steal_pointer (&ret);
}
