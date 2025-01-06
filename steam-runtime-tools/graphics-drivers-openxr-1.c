/*
 * Copyright © 2019-2025 Collabora Ltd.
 *
 * SPDX-License-Identifier: MIT
 *
 * Permission is hereby granted, free of charge, to any person obtaining
 * a copy of this software and associated documentation files (the
 * "Software"), to deal in the Software without restriction, including
 * without limitation the rights to use, copy, modify, merge, publish,
 * distribute, sublicense, and/or sell copies of the Software, and to
 * permit persons to whom the Software is furnished to do so, subject to
 * the following conditions:
 *
 * The above copyright notice and this permission notice shall be included
 * in all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
 * EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
 * IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
 * CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
 * TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
 * SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 */

#include "architecture-internal.h"
#include "glib-object.h"
#include "glib.h"
#include "steam-runtime-tools.h"
#include "steam-runtime-tools/graphics.h"

#include "steam-runtime-tools/glib-backports-internal.h"
#include "steam-runtime-tools/graphics-drivers-json-based-internal.h"
#include "steam-runtime-tools/graphics-internal.h"
#include "steam-runtime-tools/json-glib-backports-internal.h"

#include "steam-runtime-tools/graphics-drivers-internal.h"

/**
 * SECTION:graphics-drivers-openxr-1
 * @title: OpenXR 1 runtime and layer enumeration
 * @short_description: Get information about the system's OpenXR runtimes
 * @include: steam-runtime-tools/steam-runtime-tools.h
 *
 * #SrtOpenXr1Runtime is an opaque object representing the metadata describing
 * an OpenXR runtime.
 * This is a reference-counted object: use g_object_ref() and
 * g_object_unref() to manage its lifecycle.
 */

/**
 * SrtOpenXr1Runtime:
 *
 * Opaque object representing an OpenXR runtime.
 */

struct _SrtOpenXr1RuntimeClass
{
  /*< private >*/
  SrtBaseJsonGraphicsModuleClass parent_class;
};

struct _SrtOpenXr1Runtime
{
  /*< private >*/
  SrtBaseJsonGraphicsModule parent;

  char *openxr_arch;
};

enum
{
  OPENXR_1_RUNTIME_PROP_0,
  OPENXR_1_RUNTIME_PROP_NAME,
  OPENXR_1_RUNTIME_PROP_INFERRED_ARCH,
  N_OPENXR_1_RUNTIME_PROPERTIES
};

G_DEFINE_TYPE (SrtOpenXr1Runtime, srt_openxr_1_runtime, SRT_TYPE_BASE_JSON_GRAPHICS_MODULE)

static void
srt_openxr_1_runtime_init (SrtOpenXr1Runtime *self)
{
}

static void
srt_openxr_1_runtime_get_property (GObject *object,
                                   guint prop_id,
                                   GValue *value,
                                   GParamSpec *pspec)
{
  SrtOpenXr1Runtime *self = SRT_OPENXR_1_RUNTIME (object);

  switch (prop_id)
    {
      case OPENXR_1_RUNTIME_PROP_NAME:
        g_value_set_string (value, self->parent.name);
        break;

      case OPENXR_1_RUNTIME_PROP_INFERRED_ARCH:
        g_value_set_string (value, self->openxr_arch);
        break;

      default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
    }
}

static void
srt_openxr_1_runtime_set_property (GObject *object,
                             guint prop_id,
                             const GValue *value,
                             GParamSpec *pspec)
{
  SrtOpenXr1Runtime *self = SRT_OPENXR_1_RUNTIME (object);

  switch (prop_id)
    {
      case OPENXR_1_RUNTIME_PROP_NAME:
        g_return_if_fail (self->parent.name == NULL);
        self->parent.name = g_value_dup_string (value);
        break;

      case OPENXR_1_RUNTIME_PROP_INFERRED_ARCH:
        /* This is set inside 'constructed' */
        g_warn_if_reached ();
        break;

      default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
    }
}

#define ACTIVE_RUNTIME_PREFIX "active_runtime"
#define ACTIVE_RUNTIME_SUFFIX ".json"
#define ACTIVE_RUNTIME_FILENAME_NOARCH (ACTIVE_RUNTIME_PREFIX ACTIVE_RUNTIME_SUFFIX)

static gboolean
parse_active_runtime_filename (const char *filename,
                               char **out_arch)
{
  filename = glnx_basename (filename);

  if (!g_str_has_prefix (filename, ACTIVE_RUNTIME_PREFIX)
      || !g_str_has_suffix (filename, ACTIVE_RUNTIME_SUFFIX))
    return FALSE;

  /* We already confirmed both sides of the string match, so if the whole
     thing is prefix + suffix, then we're done. */
  if (filename[strlen (ACTIVE_RUNTIME_FILENAME_NOARCH)] == '\0')
    {
      *out_arch = NULL;
      return TRUE;
    }

  if (filename[strlen (ACTIVE_RUNTIME_PREFIX)] != '.')
    return FALSE;

  if (out_arch != NULL)
    {
      const char *filename_arch_start;
      gsize filename_arch_len;

      filename_arch_start = filename + strlen (ACTIVE_RUNTIME_PREFIX) + 1;
      filename_arch_len = strlen (filename_arch_start) - strlen (ACTIVE_RUNTIME_SUFFIX);

      *out_arch = g_strndup (filename_arch_start, filename_arch_len);
    }

  return TRUE;
}

static void
srt_openxr_1_runtime_constructed (GObject *object)
{
  SrtOpenXr1Runtime *self = SRT_OPENXR_1_RUNTIME (object);
  SrtBaseGraphicsModule *base = SRT_BASE_GRAPHICS_MODULE (object);

  G_OBJECT_CLASS (srt_openxr_1_runtime_parent_class)->constructed (object);

  if (base->error != NULL)
    g_return_if_fail (base->library_path == NULL);
  else
    g_return_if_fail (base->library_path != NULL);

  parse_active_runtime_filename (self->parent.json_path, &self->openxr_arch);
}

static void
srt_openxr_1_runtime_finalize (GObject *object)
{
  SrtOpenXr1Runtime *self = SRT_OPENXR_1_RUNTIME (object);

  G_OBJECT_CLASS (srt_openxr_1_runtime_parent_class)->constructed (object);

  g_clear_pointer (&self->openxr_arch, g_free);
}

static GParamSpec *openxr_1_runtime_properties[N_OPENXR_1_RUNTIME_PROPERTIES] = { NULL };

static void
srt_openxr_1_runtime_class_init (SrtOpenXr1RuntimeClass *cls)
{
  GObjectClass *object_class = G_OBJECT_CLASS (cls);

  object_class->get_property = srt_openxr_1_runtime_get_property;
  object_class->set_property = srt_openxr_1_runtime_set_property;
  object_class->constructed = srt_openxr_1_runtime_constructed;
  object_class->finalize = srt_openxr_1_runtime_finalize;

  openxr_1_runtime_properties[OPENXR_1_RUNTIME_PROP_NAME] =
    g_param_spec_string ("name", "name",
                         "A user-facing name for this runtime.",
                         NULL,
                         G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                         G_PARAM_STATIC_STRINGS);

  openxr_1_runtime_properties[OPENXR_1_RUNTIME_PROP_INFERRED_ARCH] =
    g_param_spec_string ("inferred-arch", "Inferred architecture",
                         "Architecture of the library implementing this runtime. "
                         "This should be one of the 'Architecture/ABI Identifiers'"
                         " in the OpenXR Loader design document, or %NULL if the"
                         " archictecture is unknown.",
                         NULL,
                         G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

  g_object_class_install_properties (object_class, N_OPENXR_1_RUNTIME_PROPERTIES,
                                     openxr_1_runtime_properties);
}

/*
 * srt_openxr_1_runtime_new:
 * @json_path: (transfer none): the absolute path to the JSON file
 * @library_path: (transfer none): the path to the library
 * @issues: problems with this runtime
 *
 * Returns: (transfer full): a new runtime
 */
SrtOpenXr1Runtime *
srt_openxr_1_runtime_new (const gchar *json_path,
                          const gchar *name,
                          const gchar *library_path,
                          SrtLoadableIssues issues)
{
  g_return_val_if_fail (json_path != NULL, NULL);
  g_return_val_if_fail (library_path != NULL, NULL);

  return g_object_new (SRT_TYPE_OPENXR_1_RUNTIME,
                       "name", name,
                       "json-path", json_path,
                       "library-path", library_path,
                       "issues", issues,
                       NULL);
}

/*
 * srt_openxr_1_runtime_new_error:
 * @issues: problems with this runtime
 * @error: (transfer none): Error that occurred when loading the runtime
 *
 * Returns: (transfer full): a new runtime
 */
SrtOpenXr1Runtime *
srt_openxr_1_runtime_new_error (const gchar *json_path,
                                SrtLoadableIssues issues,
                                const GError *error)
{
  return (SrtOpenXr1Runtime *) _srt_base_json_graphics_module_new_error (SRT_TYPE_OPENXR_1_RUNTIME,
                                                                         json_path,
                                                                         issues,
                                                                         error);
}

/**
 * srt_openxr_1_runtime_check_error:
 * @self: The runtime
 * @error: Used to return details if the runtime description could not be loaded
 *
 * Check whether we failed to load the JSON describing this OpenXR runtime.
 * Note that this does not actually `dlopen()` the runtime itself.
 *
 * Returns: %TRUE if the JSON was loaded successfully
 */
gboolean
srt_openxr_1_runtime_check_error (SrtOpenXr1Runtime *self,
                                  GError **error)
{
  g_return_val_if_fail (SRT_IS_OPENXR_1_RUNTIME (self), FALSE);
  g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
  return _srt_base_graphics_module_check_error (SRT_BASE_GRAPHICS_MODULE (self), error);
}

/**
 * srt_openxr_1_runtime_get_json_path:
 * @self: The runtime
 *
 * Return the absolute path to the JSON file representing this runtime.
 *
 * Returns: (type filename) (transfer none): #SrtOpenXr1Runtime:json-path
 */
const gchar *
srt_openxr_1_runtime_get_json_path (SrtOpenXr1Runtime *self)
{
  g_return_val_if_fail (SRT_IS_OPENXR_1_RUNTIME (self), NULL);
  return self->parent.json_path;
}

/**
 * srt_openxr_1_runtime_get_library_path:
 * @self: The runtime
 *
 * Return the library path for this runtime. It is either an absolute path,
 * a path relative to srt_openxr_1_runtime_get_json_path() containing at least one
 * directory separator (slash), or a basename to be loaded from the
 * shared library search path.
 *
 * If the JSON description for this runtime could not be loaded, return %NULL
 * instead.
 *
 * Returns: (type filename) (transfer none) (nullable): #SrtOpenXr1Runtime:library-path
 */
const gchar *
srt_openxr_1_runtime_get_library_path (SrtOpenXr1Runtime *self)
{
  g_return_val_if_fail (SRT_IS_OPENXR_1_RUNTIME (self), NULL);
  return SRT_BASE_GRAPHICS_MODULE (self)->library_path;
}

/**
 * srt_openxr_1_runtime_get_inferred_arch:
 * @self: The runtime
 *
 * Return a string that describes the architecture of this runtime, derived
 * from the JSON filename. The value will be one of the 'Architecture/ABI
 * Identifiers' in the OpenXR Loader design document.
 *
 * This is an optional value, so if it was not actually in the filename,
 * or if the runtime could not be loaded, %NULL will be returned.
 *
 * Returns: (type filename) (transfer none) (nullable): #SrtOpenXr1Runtime:library-arch
 */
const gchar *
srt_openxr_1_runtime_get_inferred_arch (SrtOpenXr1Runtime *self)
{
  g_return_val_if_fail (SRT_IS_OPENXR_1_RUNTIME (self), NULL);

  return self->openxr_arch;
}

/**
 * srt_openxr_1_runtime_get_issues:
 * @self: The runtime
 *
 * Return the problems found when parsing and loading @self.
 *
 * Returns: A bitfield containing problems, or %SRT_LOADABLE_ISSUES_NONE
 *  if no problems were found
 */
SrtLoadableIssues
srt_openxr_1_runtime_get_issues (SrtOpenXr1Runtime *self)
{
  g_return_val_if_fail (SRT_IS_OPENXR_1_RUNTIME (self), SRT_LOADABLE_ISSUES_UNKNOWN);
  return SRT_BASE_GRAPHICS_MODULE (self)->issues;
}

/**
 * srt_openxr_1_runtime_resolve_library_path:
 * @self: A runtime
 *
 * Return the path that can be passed to `dlopen()` for this runtime.
 *
 * If srt_openxr_1_runtime_get_library_path() is a relative path, return the
 * absolute path that is the result of interpreting it relative to
 * srt_openxr_1_runtime_get_json_path(). Otherwise return a copy of
 * srt_openxr_1_runtime_get_library_path().
 *
 * The result is either the basename of a shared library (to be found
 * relative to some directory listed in `$LD_LIBRARY_PATH`, `/etc/ld.so.conf`,
 * `/etc/ld.so.conf.d` or the hard-coded library search path), or an
 * absolute path.
 *
 * Returns: (transfer full) (type filename) (nullable): A copy
 *  of #SrtOpenXr1Runtime:resolved-library-path. Free with g_free().
 */
gchar *
srt_openxr_1_runtime_resolve_library_path (SrtOpenXr1Runtime *self)
{
  g_return_val_if_fail (SRT_IS_OPENXR_1_RUNTIME (self), NULL);
  return _srt_base_graphics_module_resolve_library_path (SRT_BASE_GRAPHICS_MODULE (self));
}

/**
 * srt_openxr_1_runtime_write_to_file:
 * @self: A runtime
 * @path: (type filename): A filename
 * @error: Used to describe the error on failure
 *
 * Serialize @self to the given JSON file.
 *
 * Returns: %TRUE on success
 */
gboolean
srt_openxr_1_runtime_write_to_file (SrtOpenXr1Runtime *self,
                              const char *path,
                              GError **error)
{
  g_return_val_if_fail (SRT_IS_OPENXR_1_RUNTIME (self), FALSE);
  g_return_val_if_fail (path != NULL, FALSE);
  g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
  return _srt_base_json_graphics_module_write_to_file (&self->parent,
                                                       path,
                                                       SRT_TYPE_OPENXR_1_RUNTIME,
                                                       error);
}

/**
 * srt_openxr_1_runtime_new_replace_library_path:
 * @self: A runtime
 * @path: (type filename) (transfer none): A path
 *
 * Return a copy of @self with the srt_openxr_1_runtime_get_library_path()
 * changed to @path. For example, this is useful when setting up a
 * container where the underlying shared object will be made available
 * at a different absolute path.
 *
 * If @self is in an error state, this returns a new reference to @self.
 *
 * Note that @self issues are copied to the new #SrtOpenXr1Runtime copy, including
 * the eventual %SRT_LOADABLE_ISSUES_DUPLICATED.
 *
 * Returns: (transfer full): A new reference to a #SrtOpenXr1Runtime. Free with
 *  g_object_unref().
 */
SrtOpenXr1Runtime *
srt_openxr_1_runtime_new_replace_library_path (SrtOpenXr1Runtime *self,
                                               const char *path)
{
  SrtBaseGraphicsModule *base;
  g_return_val_if_fail (SRT_IS_OPENXR_1_RUNTIME (self), NULL);

  base = SRT_BASE_GRAPHICS_MODULE (self);

  if (base->error != NULL)
    return g_object_ref (self);

  return srt_openxr_1_runtime_new (self->parent.json_path,
                                   self->parent.name,
                                   path,
                                   base->issues);
}

static GHashTable *
load_functions_from_json (JsonObject *object)
{
  GHashTable *functions = g_hash_table_new_full (g_str_hash, g_str_equal,
                                                 g_free, g_free);
  g_autoptr(GList) members = NULL;
  GList *member = NULL;

  members = json_object_get_members (object);
  for (member = members; member != NULL; member = member->next)
    {
      const char *key = member->data;
      const char *value;

      value = json_object_get_string_member (object, key);
      g_warn_if_fail (value != NULL);

      g_hash_table_insert (functions, g_strdup (key), g_strdup (value));
    }

  return functions;
}

SrtOpenXr1Runtime *
srt_openxr_1_runtime_load_json (const gchar *json_path,
                                const gchar *library_path,
                                JsonObject *runtime_object,
                                SrtLoadableIssues issues)
{
  SrtOpenXr1Runtime *rt = NULL;
  JsonObject *functions_obj = NULL;
  const char *name;

  name = json_object_get_string_member_with_default (runtime_object, "name", NULL);

  rt = srt_openxr_1_runtime_new (json_path, name, library_path, issues);

  if (json_object_has_member (runtime_object, "functions"))
    functions_obj = json_object_get_object_member (runtime_object, "functions");
  if (functions_obj != NULL)
    rt->parent.functions = load_functions_from_json (functions_obj);

  return g_steal_pointer (&rt);
}

static void
add_xdg_home_dir_to_search_paths (GPtrArray *search_paths,
                                  const char * const *envp,
                                  const char *var,
                                  const char *home,
                                  const char *default_home_subdir,
                                  const char *suffix)
{
  const char *value = _srt_environ_getenv (envp, var);
  if (value != NULL)
    g_ptr_array_add (search_paths, g_build_filename (value, suffix, NULL));
  else if (home != NULL)
    g_ptr_array_add (search_paths,
                     g_build_filename (home, default_home_subdir, suffix, NULL));
}

static void
split_into_search_paths (GPtrArray *search_paths,
                         const char *value,
                         const char *suffix)
{
  g_auto(GStrv) dirs = NULL;
  int i;

  dirs = g_strsplit (value, G_SEARCHPATH_SEPARATOR_S, -1);
  for (i = 0; dirs[i] != NULL; i++)
    g_ptr_array_add (search_paths, g_build_filename (dirs[i], suffix, NULL));
}

static void
split_env_path_into_search_paths (GPtrArray *search_paths,
                                  const char * const *envp,
                                  const char *var,
                                  const char *default_value,
                                  const char *suffix)
{
  const char *value;

  value = _srt_environ_getenv (envp, var) ?: default_value;
  split_into_search_paths (search_paths, value, suffix);
}

static char **
get_runtime_search_paths (SrtSysroot *sysroot,
                          SrtSubprocessRunner *runner)
{
  GPtrArray *search_paths = g_ptr_array_new_with_free_func (g_free);
  const char * const *envp;
  const gchar *home;

  envp = _srt_subprocess_runner_get_environ (runner);

  home = _srt_environ_getenv (envp, "HOME") ?: g_get_home_dir();

  add_xdg_home_dir_to_search_paths (search_paths, envp,
                                    "XDG_CONFIG_HOME", home, ".config",
                                    _SRT_GRAPHICS_OPENXR_1_RUNTIME_SUFFIX);
  split_env_path_into_search_paths (search_paths, envp,
                                    "XDG_CONFIG_DIRS", "/etc/xdg",
                                    _SRT_GRAPHICS_OPENXR_1_RUNTIME_SUFFIX);

  g_ptr_array_add (search_paths, NULL);
  return (char **) g_ptr_array_free (search_paths, FALSE);
}

/* Like _srt_indirect_strcmp0, but always sorts the runtime filenames *without*
 * an architecture *after* all other filenames. */
static int
compare_runtime_filenames (gconstpointer left,
                           gconstpointer right)
{
  const gchar * const *l = left;
  const gchar * const *r = right;
  gboolean noarch_left = FALSE;
  gboolean noarch_right = FALSE;

  g_return_val_if_fail (l != NULL, 0);
  g_return_val_if_fail (r != NULL, 0);

  noarch_left = g_str_equal (*l, ACTIVE_RUNTIME_FILENAME_NOARCH);
  noarch_right = g_str_equal (*r, ACTIVE_RUNTIME_FILENAME_NOARCH);

  if (noarch_left || noarch_right)
    return noarch_left - noarch_right;
  else
    return g_strcmp0 (*l, *r);
}

typedef struct {
  GList **list;
  const char * const *multiarch_tuples;
} LoadJsonData;

static void
load_runtime_from_json (SrtSysroot *sysroot,
                        const char *filename,
                        GList **list)
{
  load_manifest_from_json (SRT_TYPE_OPENXR_1_RUNTIME, sysroot, filename,
                           _SRT_GRAPHICS_MANIFEST_MEMBER_OPENXR_1_RUNTIME, list);
}

static void
openxr_1_runtime_load_json_cb (SrtSysroot *sysroot,
                               const char *filename,
                               void *user_data)
{
  LoadJsonData *data = user_data;
  g_autofree char *arch = NULL;

  if (!parse_active_runtime_filename (filename, &arch))
    return;

  if (arch != NULL && data->multiarch_tuples != NULL)
    {
      const SrtKnownArchitecture *architectures = _srt_architecture_get_known ();
      gboolean found = FALSE;

      for (; architectures->multiarch_tuple != NULL; architectures++)
        {
          if (g_str_equal (architectures->openxr_1_architecture, arch))
            {
              found = g_strv_contains (data->multiarch_tuples,
                                       architectures->multiarch_tuple);
              break;
            }
        }

      if (!found)
        return;
    }

  load_runtime_from_json (sysroot, filename, data->list);
}

// https://registry.khronos.org/OpenXR/specs/1.1/loader.html#active-runtime-information
GList *
_srt_load_openxr_1_runtimes (SrtSysroot *sysroot,
                             SrtSubprocessRunner *runner,
                             const char * const *multiarch_tuples,
                             SrtCheckFlags check_flags)
{
  g_auto(GStrv) search_paths = NULL;
  /* To avoid O(n**2) performance, we build this list in reverse order,
   * then reverse it at the end. */
  GList *ret = NULL;
  const char * const *envp;
  const gchar *value;
  LoadJsonData data;

  g_return_val_if_fail (_srt_check_not_setuid (), NULL);
  g_return_val_if_fail (SRT_IS_SYSROOT (sysroot), NULL);
  g_return_val_if_fail (SRT_IS_SUBPROCESS_RUNNER (runner), NULL);

  envp = _srt_subprocess_runner_get_environ (runner);
  value = _srt_environ_getenv (envp, "XR_RUNTIME_JSON");
  if (value != NULL)
    {
      load_runtime_from_json (sysroot, value, &ret);
      return ret;
    }

  data = (LoadJsonData){
    .list = &ret,
    .multiarch_tuples = multiarch_tuples,
  };

  search_paths = get_runtime_search_paths (sysroot, runner);
  load_json_dirs (sysroot, search_paths, NULL, compare_runtime_filenames,
                  openxr_1_runtime_load_json_cb, &data);

  for (GList *l = ret; l != NULL; l = l->next) {
    g_debug ("%s", SRT_OPENXR_1_RUNTIME (l->data)->parent.json_path);
  }

  if (!(check_flags & SRT_CHECK_FLAGS_SKIP_SLOW_CHECKS))
    _srt_loadable_flag_duplicates (SRT_TYPE_OPENXR_1_RUNTIME, runner,
                                   multiarch_tuples, ret);

  return g_list_reverse (ret);
}

/**
 * SrtOpenXr1Layer:
 *
 * Opaque object representing an OpenXR layer.
 */

struct _SrtOpenXr1LayerClass
{
  /*< private >*/
  SrtBaseJsonGraphicsModuleClass parent_class;
};

struct _SrtOpenXr1Layer
{
  /*< private >*/
  SrtBaseJsonGraphicsModule parent;
};

enum
{
  OPENXR_1_LAYER_PROP_0,
  OPENXR_1_LAYER_PROP_NAME,
  OPENXR_1_LAYER_PROP_API_VERSION,
  OPENXR_1_LAYER_PROP_IMPLEMENTATION_VERSION,
  OPENXR_1_LAYER_PROP_DESCRIPTION,
  OPENXR_1_LAYER_PROP_ENABLE_ENVIRONMENT,
  OPENXR_1_LAYER_PROP_DISABLE_ENVIRONMENT,
  N_OPENXR_1_LAYER_PROPERTIES
};

G_DEFINE_TYPE (SrtOpenXr1Layer, srt_openxr_1_layer, SRT_TYPE_BASE_JSON_GRAPHICS_MODULE)

static void
srt_openxr_1_layer_init (SrtOpenXr1Layer *self)
{
}

static void
srt_openxr_1_layer_get_property (GObject *object,
                                 guint prop_id,
                                 GValue *value,
                                 GParamSpec *pspec)
{
  SrtOpenXr1Layer *self = SRT_OPENXR_1_LAYER (object);

  switch (prop_id)
    {
      case OPENXR_1_LAYER_PROP_NAME:
        g_value_set_string (value, self->parent.name);
        break;

      case OPENXR_1_LAYER_PROP_API_VERSION:
        g_value_set_string (value, self->parent.api_version);
        break;

      case OPENXR_1_LAYER_PROP_IMPLEMENTATION_VERSION:
        g_value_set_string (value, self->parent.implementation_version);
        break;

      case OPENXR_1_LAYER_PROP_DESCRIPTION:
        g_value_set_string (value, self->parent.description);
        break;

      case OPENXR_1_LAYER_PROP_ENABLE_ENVIRONMENT:
        g_value_set_string (value, self->parent.enable_env_var.name);
        break;

      case OPENXR_1_LAYER_PROP_DISABLE_ENVIRONMENT:
        g_value_set_string (value, self->parent.disable_env_var.name);
        break;

      default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
    }
}

static void
srt_openxr_1_layer_set_property (GObject *object,
                                 guint prop_id,
                                 const GValue *value,
                                 GParamSpec *pspec)
{
  SrtOpenXr1Layer *self = SRT_OPENXR_1_LAYER (object);

  switch (prop_id)
    {
      case OPENXR_1_LAYER_PROP_NAME:
        g_return_if_fail (self->parent.name == NULL);
        self->parent.name = g_value_dup_string (value);
        break;

      case OPENXR_1_LAYER_PROP_API_VERSION:
        g_return_if_fail (self->parent.api_version == NULL);
        self->parent.api_version = g_value_dup_string (value);
        break;

      case OPENXR_1_LAYER_PROP_IMPLEMENTATION_VERSION:
        g_return_if_fail (self->parent.implementation_version == NULL);
        self->parent.implementation_version = g_value_dup_string (value);
        break;

      case OPENXR_1_LAYER_PROP_DESCRIPTION:
        g_return_if_fail (self->parent.description == NULL);
        self->parent.description = g_value_dup_string (value);
        break;

      case OPENXR_1_LAYER_PROP_ENABLE_ENVIRONMENT:
        g_return_if_fail (self->parent.enable_env_var.name == NULL);
        self->parent.enable_env_var.name = g_value_dup_string (value);
        break;

      case OPENXR_1_LAYER_PROP_DISABLE_ENVIRONMENT:
        g_return_if_fail (self->parent.disable_env_var.name == NULL);
        self->parent.disable_env_var.name = g_value_dup_string (value);
        break;

      default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
    }
}

static void
srt_openxr_1_layer_constructed (GObject *object)
{
  SrtOpenXr1Layer *self = SRT_OPENXR_1_LAYER (object);
  SrtBaseGraphicsModule *base = SRT_BASE_GRAPHICS_MODULE (object);

  G_OBJECT_CLASS (srt_openxr_1_layer_parent_class)->constructed (object);

  if (base->error != NULL)
    {
      g_return_if_fail (self->parent.name == NULL);
      g_return_if_fail (self->parent.api_version == NULL);
      g_return_if_fail (self->parent.implementation_version == NULL);
      g_return_if_fail (self->parent.description == NULL);
    }
  else
    {
      g_return_if_fail (self->parent.name != NULL);
      g_return_if_fail (self->parent.api_version != NULL);
      g_return_if_fail (self->parent.implementation_version != NULL);
      g_return_if_fail (self->parent.description != NULL);

      if (base->library_path == NULL)
        g_return_if_fail (self->parent.component_layers != NULL && self->parent.component_layers[0] != NULL);
      else if (self->parent.component_layers == NULL || self->parent.component_layers[0] == NULL)
        g_return_if_fail (base->library_path != NULL);
      else
        g_return_if_reached ();
    }}

static GParamSpec *openxr_1_layer_properties[N_OPENXR_1_LAYER_PROPERTIES] = { NULL };

static void
srt_openxr_1_layer_class_init (SrtOpenXr1LayerClass *cls)
{
  GObjectClass *object_class = G_OBJECT_CLASS (cls);

  object_class->get_property = srt_openxr_1_layer_get_property;
  object_class->set_property = srt_openxr_1_layer_set_property;
  object_class->constructed = srt_openxr_1_layer_constructed;

  openxr_1_layer_properties[OPENXR_1_LAYER_PROP_NAME] =
    g_param_spec_string ("name", "name",
                         "The name that uniquely identify this layer to "
                         "applications.",
                         NULL,
                         G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                         G_PARAM_STATIC_STRINGS);

  openxr_1_layer_properties[OPENXR_1_LAYER_PROP_API_VERSION] =
    g_param_spec_string ("api-version", "API version",
                         "The version number of the OpenXR API that the "
                         "shared library was built against.",
                         NULL,
                         G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                         G_PARAM_STATIC_STRINGS);

  openxr_1_layer_properties[OPENXR_1_LAYER_PROP_IMPLEMENTATION_VERSION] =
    g_param_spec_string ("implementation-version", "Implementation version",
                         "Version of the implemented layer.",
                         NULL,
                         G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                         G_PARAM_STATIC_STRINGS);

  openxr_1_layer_properties[OPENXR_1_LAYER_PROP_DESCRIPTION] =
    g_param_spec_string ("description", "Description",
                         "Brief description of the layer.",
                         NULL,
                         G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                         G_PARAM_STATIC_STRINGS);

  openxr_1_layer_properties[OPENXR_1_LAYER_PROP_ENABLE_ENVIRONMENT] =
    g_param_spec_string ("enable-environment", "Enable by environment variable",
                         "Environment variable that enables an implicit layer.",
                         NULL,
                         G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                         G_PARAM_STATIC_STRINGS);

  openxr_1_layer_properties[OPENXR_1_LAYER_PROP_DISABLE_ENVIRONMENT] =
    g_param_spec_string ("disable-environment", "Disable by environment variable",
                         "Environment variable that disables an implicit layer.",
                         NULL,
                         G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                         G_PARAM_STATIC_STRINGS);

  g_object_class_install_properties (object_class, N_OPENXR_1_LAYER_PROPERTIES,
                                     openxr_1_layer_properties);
}

/*
 * srt_openxr_1_layer_new:
 * @json_path: (transfer none): the absolute path to the JSON file
 * @library_path: (transfer none): the path to the library
 * @library_arch: (transfer none) (nullable): the architecture of
 *  @library_path
 * @issues: problems with this layer
 * TODO
 *
 * Returns: (transfer full): a new layer
 */
SrtOpenXr1Layer *
srt_openxr_1_layer_new (const gchar *json_path,
                        const gchar *name,
                        const gchar *library_path,
                        const gchar *api_version,
                        const gchar *implementation_version,
                        const gchar *description,
                        const gchar *enable_environment,
                        const gchar *disable_environment,
                        SrtLoadableIssues issues)
{
  g_return_val_if_fail (json_path != NULL, NULL);
  g_return_val_if_fail (library_path != NULL, NULL);

  return g_object_new (SRT_TYPE_OPENXR_1_LAYER,
                       "json-path", json_path,
                       "name", name,
                       "library-path", library_path,
                       "api-version", api_version,
                       "implementation-version", implementation_version,
                       "description", description,
                       "enable-environment", enable_environment,
                       "disable-environment", disable_environment,
                       "issues", issues,
                       NULL);
}

/*
 * srt_openxr_1_layer_new_error:
 * @issues: problems with this layer
 * @error: (transfer none): Error that occurred when loading the layer
 *
 * Returns: (transfer full): a new layer
 */
SrtOpenXr1Layer *
srt_openxr_1_layer_new_error (const gchar *json_path,
                              SrtLoadableIssues issues,
                              const GError *error)
{
  return (SrtOpenXr1Layer *) _srt_base_json_graphics_module_new_error (SRT_TYPE_OPENXR_1_LAYER,
                                                                       json_path,
                                                                       issues,
                                                                       error);
}

/**
 * srt_openxr_1_layer_check_error:
 * @self: The layer
 * @error: Used to return details if the layer description could not be loaded
 *
 * Check whether we failed to load the JSON describing this OpenXR layer.
 * Note that this does not actually `dlopen()` the layer itself.
 *
 * Returns: %TRUE if the JSON was loaded successfully
 */
gboolean
srt_openxr_1_layer_check_error (SrtOpenXr1Layer *self,
                                GError **error)
{
  g_return_val_if_fail (SRT_IS_OPENXR_1_LAYER (self), FALSE);
  g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
  return _srt_base_graphics_module_check_error (SRT_BASE_GRAPHICS_MODULE (self), error);
}

/**
 * srt_openxr_1_layer_get_json_path:
 * @self: The layer
 *
 * Return the absolute path to the JSON file representing this layer.
 *
 * Returns: (type filename) (transfer none): #SrtOpenXr1Layer:json-path
 */
const gchar *
srt_openxr_1_layer_get_json_path (SrtOpenXr1Layer *self)
{
  g_return_val_if_fail (SRT_IS_OPENXR_1_LAYER (self), NULL);
  return self->parent.json_path;
}

/**
 * srt_openxr_1_layer_get_library_path:
 * @self: The layer
 *
 * Return the library path for this layer. It is either an absolute path,
 * a path relative to srt_openxr_1_layer_get_json_path() containing at least one
 * directory separator (slash), or a basename to be loaded from the
 * shared library search path.
 *
 * If the JSON description for this layer could not be loaded, return %NULL
 * instead.
 *
 * Returns: (type filename) (transfer none) (nullable): #SrtOpenXr1Layer:library-path
 */
const gchar *
srt_openxr_1_layer_get_library_path (SrtOpenXr1Layer *self)
{
  g_return_val_if_fail (SRT_IS_OPENXR_1_LAYER (self), NULL);
  return SRT_BASE_GRAPHICS_MODULE (self)->library_path;
}

/**
 * srt_openxr_1_layer_get_name:
 * @self: The Vulkan layer
 *
 * Return the name that uniquely identify this layer.
 *
 * If the JSON description for this layer could not be loaded, return %NULL
 * instead.
 *
 * Returns: (type utf8) (transfer none) (nullable): #SrtOpenXr1Layer:name
 */
const gchar *
srt_openxr_1_layer_get_name (SrtOpenXr1Layer *self)
{
  g_return_val_if_fail (SRT_IS_OPENXR_1_LAYER (self), NULL);
  return self->parent.name;
}

/**
 * srt_openxr_1_layer_get_description:
 * @self: The Vulkan layer
 *
 * Return the description of this layer.
 *
 * If the JSON description for this layer could not be loaded, return %NULL
 * instead.
 *
 * Returns: (type utf8) (transfer none) (nullable): #SrtOpenXr1Layer:description
 */
const gchar *
srt_openxr_1_layer_get_description (SrtOpenXr1Layer *self)
{
  g_return_val_if_fail (SRT_IS_OPENXR_1_LAYER (self), NULL);
  return self->parent.description;
}

/**
 * srt_openxr_1_layer_get_api_version:
 * @self: The Vulkan layer
 *
 * Return the Vulkan API version of this layer.
 *
 * If the JSON description for this layer could not be loaded, return %NULL
 * instead.
 *
 * Returns: (type utf8) (transfer none) (nullable): #SrtOpenXr1Layer:api_version
 */
const gchar *
srt_openxr_1_layer_get_api_version (SrtOpenXr1Layer *self)
{
  g_return_val_if_fail (SRT_IS_OPENXR_1_LAYER (self), NULL);
  return self->parent.api_version;
}

/**
 * srt_openxr_1_layer_get_implementation_version:
 * @self: The Vulkan layer
 *
 * Return the version of the implemented layer.
 *
 * If the JSON description for this layer could not be loaded, return %NULL
 * instead.
 *
 * Returns: (type utf8) (transfer none) (nullable):
 *  #SrtOpenXr1Layer:implementation_version
 */
const gchar *
srt_openxr_1_layer_get_implementation_version (SrtOpenXr1Layer *self)
{
  g_return_val_if_fail (SRT_IS_OPENXR_1_LAYER (self), NULL);
  return self->parent.implementation_version;
}

/**
 * srt_openxr_1_layer_get_issues:
 * @self: The layer
 *
 * Return the problems found when parsing and loading @self.
 *
 * Returns: A bitfield containing problems, or %SRT_LOADABLE_ISSUES_NONE
 *  if no problems were found
 */
SrtLoadableIssues
srt_openxr_1_layer_get_issues (SrtOpenXr1Layer *self)
{
  g_return_val_if_fail (SRT_IS_OPENXR_1_LAYER (self), SRT_LOADABLE_ISSUES_UNKNOWN);
  return SRT_BASE_GRAPHICS_MODULE (self)->issues;
}

/**
 * srt_openxr_1_layer_resolve_library_path:
 * @self: A layer
 *
 * Return the path that can be passed to `dlopen()` for this layer.
 *
 * If srt_openxr_1_layer_get_library_path() is a relative path, return the
 * absolute path that is the result of interpreting it relative to
 * srt_openxr_1_layer_get_json_path(). Otherwise return a copy of
 * srt_openxr_1_layer_get_library_path().
 *
 * The result is either the basename of a shared library (to be found
 * relative to some directory listed in `$LD_LIBRARY_PATH`, `/etc/ld.so.conf`,
 * `/etc/ld.so.conf.d` or the hard-coded library search path), or an
 * absolute path.
 *
 * Returns: (transfer full) (type filename) (nullable): A copy
 *  of #SrtOpenXr1Layer:resolved-library-path. Free with g_free().
 */
gchar *
srt_openxr_1_layer_resolve_library_path (SrtOpenXr1Layer *self)
{
  g_return_val_if_fail (SRT_IS_OPENXR_1_LAYER (self), NULL);
  return _srt_base_graphics_module_resolve_library_path (SRT_BASE_GRAPHICS_MODULE (self));
}

/**
 * srt_openxr_1_layer_write_to_file:
 * @self: A layer
 * @path: (type filename): A filename
 * @error: Used to describe the error on failure
 *
 * Serialize @self to the given JSON file.
 *
 * Returns: %TRUE on success
 */
gboolean
srt_openxr_1_layer_write_to_file (SrtOpenXr1Layer *self,
                              const char *path,
                              GError **error)
{
  g_return_val_if_fail (SRT_IS_OPENXR_1_LAYER (self), FALSE);
  g_return_val_if_fail (path != NULL, FALSE);
  g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
  return _srt_base_json_graphics_module_write_to_file (&self->parent,
                                                       path,
                                                       SRT_TYPE_OPENXR_1_LAYER,
                                                       error);
}

/**
 * srt_openxr_1_layer_new_replace_library_path:
 * @self: A layer
 * @path: (type filename) (transfer none): A path
 *
 * Return a copy of @self with the srt_openxr_1_layer_get_library_path()
 * changed to @path. For example, this is useful when setting up a
 * container where the underlying shared object will be made available
 * at a different absolute path.
 *
 * If @self is in an error state, this returns a new reference to @self.
 *
 * Note that @self issues are copied to the new #SrtOpenXr1Layer copy, including
 * the eventual %SRT_LOADABLE_ISSUES_DUPLICATED.
 *
 * Returns: (transfer full): A new reference to a #SrtOpenXr1Layer. Free with
 *  g_object_unref().
 */
SrtOpenXr1Layer *
srt_openxr_1_layer_new_replace_library_path (SrtOpenXr1Layer *self,
                                             const char *path)
{
  SrtBaseGraphicsModule *base;
  g_return_val_if_fail (SRT_IS_OPENXR_1_LAYER (self), NULL);

  base = SRT_BASE_GRAPHICS_MODULE (self);

  if (base->error != NULL)
    return g_object_ref (self);

  return srt_openxr_1_layer_new (self->parent.json_path,
                                 self->parent.name,
                                 path,
                                 self->parent.api_version,
                                 self->parent.implementation_version,
                                 self->parent.description,
                                 self->parent.enable_env_var.name,
                                 self->parent.disable_env_var.name,
                                 base->issues);
}

static GList *
load_instance_extensions_from_json (JsonArray *array)
{
  GList *instance_extensions = NULL;
  guint len = json_array_get_length (array);
  guint i;

  for (i = 0; i < len; i++)
    {
      InstanceExtension *ie = g_new0 (InstanceExtension, 1);
      JsonObject *ie_obj = json_array_get_object_element (array, i);
      ie->name = g_strdup (json_object_get_string_member_with_default (ie_obj,
                                                                       "name", NULL));
      ie->spec_version = g_strdup (json_object_get_string_member_with_default (ie_obj,
                                                                               "extension_name",
                                                                               NULL));

      if (ie->name == NULL || ie->spec_version == NULL)
        {
          g_debug ("The OpenXR layer property 'instance_extensions' is "
                   "missing some expected values, trying to continue...");
          instance_extension_free (ie);
          continue;
        }

      instance_extensions = g_list_prepend (instance_extensions, ie);
    }
        
  return g_list_reverse (instance_extensions);
}

SrtOpenXr1Layer *
srt_openxr_1_layer_load_json (const gchar *json_path,
                              const gchar *library_path,
                              const gchar *api_version,
                              JsonObject *layer_object,
                              SrtLoadableIssues issues)
{
  SrtOpenXr1Layer *layer = NULL;
  JsonObject *functions_obj = NULL;
  JsonNode *instance_extensions_node = NULL;
  const gchar *name = NULL;
  const gchar *description = NULL;
  const gchar *implementation_version = NULL;
  const gchar *enable_environment = NULL;
  const gchar *disable_environment = NULL;
  int i;

  const struct {
    const gchar *field;
    const gchar **target;
  } required_fields[] = {
    { .field = "name", .target = &name },
    { .field = "description", .target = &description },
    { .field = "implementation_version", .target = &implementation_version },
  };

  for (i = 0; i < G_N_ELEMENTS (required_fields); i++)
    {
      const gchar *field = required_fields[i].field;
      const gchar *value = json_object_get_string_member_with_default (layer_object,
                                                                       field,
                                                                       NULL);
      if (value == NULL)
        {
          g_autoptr(GError) error = NULL;
          g_set_error (&error, G_IO_ERROR, G_IO_ERROR_FAILED,
                       "%s.%s in \"%s\" is either missing or not a string",
                       _SRT_GRAPHICS_MANIFEST_MEMBER_OPENXR_1_LAYER, field, json_path); 
          return srt_openxr_1_layer_new_error (json_path,
                                               SRT_LOADABLE_ISSUES_CANNOT_LOAD,
                                               error);
        }

      *required_fields[i].target = value;
    }

  enable_environment = json_object_get_string_member_with_default (layer_object,
                                                                   "enable_environment",
                                                                   NULL);
  disable_environment = json_object_get_string_member_with_default (layer_object,
                                                                    "disable_environment",
                                                                    NULL);

  layer = srt_openxr_1_layer_new (json_path,
                                  name,
                                  library_path,
                                  api_version,
                                  implementation_version,
                                  description,
                                  enable_environment,
                                  disable_environment,
                                  issues);

  if (json_object_has_member (layer_object, "functions"))
    functions_obj = json_object_get_object_member (layer_object, "functions");
  if (functions_obj != NULL)
    layer->parent.functions = load_functions_from_json (functions_obj);

  instance_extensions_node = json_object_get_member (layer_object,
                                                     "instance_extensions");
  if (instance_extensions_node != NULL
      && JSON_NODE_HOLDS_ARRAY (instance_extensions_node))
    {
      JsonArray *array = json_node_get_array (instance_extensions_node);
      layer->parent.instance_extensions = load_instance_extensions_from_json (array);
    }

  return layer;
}

static char **
get_layer_search_paths (SrtSysroot *sysroot,
                        SrtSubprocessRunner *runner,
                        const char *suffix)
{
  GPtrArray *search_paths = g_ptr_array_new_with_free_func (g_free);
  const char * const *envp;
  const gchar *home;

  envp = _srt_subprocess_runner_get_environ (runner);

  home = _srt_environ_getenv (envp, "HOME") ?: g_get_home_dir();

  split_env_path_into_search_paths (search_paths, envp,
                                    "XDG_CONFIG_DIRS", "/etc/xdg",
                                    suffix);
  g_ptr_array_add (search_paths,
                   g_build_filename ("/usr/local/etc", suffix, NULL));
  g_ptr_array_add (search_paths,
                   g_build_filename ("/etc", suffix, NULL));
  split_env_path_into_search_paths (search_paths, envp,
                                    "XDG_DATA_DIRS",
                                    "/usr/local/share" G_SEARCHPATH_SEPARATOR_S "/usr/share",
                                    suffix);
  add_xdg_home_dir_to_search_paths (search_paths, envp,
                                    "XDG_DATA_HOME", home, ".local/share",
                                    suffix);

  g_ptr_array_add (search_paths, NULL);
  return (char **) g_ptr_array_free (search_paths, FALSE);
}

static void
openxr_1_layer_load_json_cb (SrtSysroot *sysroot,
                             const char *filename,
                             void *user_data)
{
  GList **list = user_data;
  load_manifest_from_json (SRT_TYPE_OPENXR_1_LAYER, sysroot, filename,
                           _SRT_GRAPHICS_MANIFEST_MEMBER_OPENXR_1_LAYER, list);
}

// https://registry.khronos.org/OpenXR/specs/1.1/loader.html#active-layer-information
GList *
_srt_load_openxr_1_layers (SrtSysroot *sysroot,
                           SrtSubprocessRunner *runner,
                           gboolean explicit,
                           SrtCheckFlags check_flags)
{
  g_auto(GStrv) search_paths = NULL;
  /* To avoid O(n**2) performance, we build this list in reverse order,
   * then reverse it at the end. */
  GList *ret = NULL;
  const char * const *envp;
  const gchar *value;
  const gchar *suffix;

  g_return_val_if_fail (_srt_check_not_setuid (), NULL);
  g_return_val_if_fail (SRT_IS_SYSROOT (sysroot), NULL);
  g_return_val_if_fail (SRT_IS_SUBPROCESS_RUNNER (runner), NULL);

  suffix = explicit ? _SRT_GRAPHICS_EXPLICIT_OPENXR_1_LAYER_SUFFIX
                    : _SRT_GRAPHICS_IMPLICIT_OPENXR_1_LAYER_SUFFIX;

  envp = _srt_subprocess_runner_get_environ (runner);

  value = explicit ? _srt_environ_getenv (envp, "XR_API_LAYER_PATH") : NULL;
  if (value != NULL)
    {
      search_paths = g_strsplit (value, G_SEARCHPATH_SEPARATOR_S, -1);
      load_json_dirs (sysroot, search_paths, suffix, _srt_indirect_strcmp0,
                      openxr_1_layer_load_json_cb, &ret);
    }
  else
    {
      search_paths = get_layer_search_paths (sysroot, runner, suffix);
      load_json_dirs (sysroot, search_paths, NULL, _srt_indirect_strcmp0,
                      openxr_1_layer_load_json_cb, &ret);
    }

  if (!(check_flags & SRT_CHECK_FLAGS_SKIP_SLOW_CHECKS))
    _srt_loadable_flag_duplicates (SRT_TYPE_OPENXR_1_LAYER, runner, NULL, ret);

  return g_list_reverse (ret);
}
