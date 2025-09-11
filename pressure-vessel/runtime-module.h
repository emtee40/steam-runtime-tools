/*
 * Copyright © 2020-2025 Collabora Ltd.
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#pragma once

#include "steam-runtime-tools/glib-backports-internal.h"
#include "libglnx.h"

#include <steam-runtime-tools/steam-runtime-tools.h>

#include "graphics-provider.h"
#include "runtime-flags.h"
#include "supported-architectures.h"

/*
 * IcdKind:
 * @ICD_KIND_NONEXISTENT: The module doesn't exist on this architecture.
 * @ICD_KIND_ABSOLUTE: The module is an absolute path (possibly containing
 *  libdl dynamic string tokens such as `${LIB}`) which can be resolved
 *  to a library suitable for this architecture.
 * @ICD_KIND_SONAME: The module is a basename such as
 *  `libVkLayer_MESA_device_select.so` which can be resolved to a library
 *  suitable for this architecture.
 * @ICD_KIND_META_LAYER: The module is a Vulkan meta-layer or similar,
 *  and therefore is not backed by a single library (although it might
 *  point to concrete layers that are, themselves, backed by libraries).
 *
 * The disposition of a specific driver/layer on a specific architecture.
 */
typedef enum
{
  ICD_KIND_NONEXISTENT,
  ICD_KIND_ABSOLUTE,
  ICD_KIND_SONAME,
  ICD_KIND_META_LAYER,
} IcdKind;

const char *icd_kind_to_string (IcdKind kind);

/*
 * PvModulePerArch:
 * @resolved_library: The resolved name or path of the library
 *  for this architecture. Depends on the @kind:
 *  for %ICD_KIND_SONAME it is the basename of the library,
 *  for %ICD_KIND_ABSOLUTE it is the absolute path in the provider's
 *  namespace (but possibly contains libdl dynamic string tokens),
 *  and for other kinds it is %NULL.
 * @path_in_container: If the @kind is %ICD_KIND_ABSOLUTE, then this is
 *  a concrete, absolute path accessible in the container from which the
 *  library will be loadable, with no libdl dynamic string tokens,
 *  for example "/run/host/usr/lib/.../libfoo.so" or
 *  "/overrides/lib/.../libfoo.so". Otherwise it is %NULL.
 * @kind: The disposition of this library on this architecture.
 *
 * Details of a driver, Vulkan layer or similar thing discovered in a
 * graphics provider, for one specific architecture.
 * ```
 */
typedef struct
{
  gchar *resolved_library;
  gchar *path_in_container;
  GQuark tuple;
  IcdKind kind;
} PvModulePerArch;

static inline void
pv_module_per_arch_init (PvModulePerArch *self,
                         GQuark tuple)
{
  self->resolved_library = NULL;
  self->path_in_container = NULL;
  self->tuple = tuple;
  self->kind = ICD_KIND_NONEXISTENT;
}

static inline void
pv_module_per_arch_clear (gpointer p)
{
  PvModulePerArch *self = p;

  g_clear_pointer (&self->resolved_library, g_free);
  g_clear_pointer (&self->path_in_container, g_free);
  self->tuple = 0;
  self->kind = ICD_KIND_NONEXISTENT;
}

G_DEFINE_AUTO_CLEANUP_CLEAR_FUNC (PvModulePerArch, pv_module_per_arch_clear)

/*
 * IcdDetails:
 * @icd: (type SrtBaseGraphicsModule): The module object.
 *  Its type can be any of:
 *  #SrtEglIcd, #SrtEglExternalPlatform,
 *  #SrtVulkanIcd, #SrtVulkanLayer,
 *  #SrtDriDriver, #SrtVaApiDriver, #SrtVdpauDriver,
 *  #SrtOpenxr1Runtime
 * @debug_name: Some sort of name for the module, to be used in diagnostic
 *  messages only. Assumed to be owned by @icd.
 * @provider: The graphics stack provider where we found this driver
 * @archs: (element-type PvDriverPerArch): A per-architecture array of details
 *
 * Details of a driver, Vulkan layer or similar thing discovered in a
 * graphics provider.
 *
 * For modules that are described by a JSON manifest, such as Vulkan
 * drivers and layers, the same JSON manifest may serve multiple
 * architectures. For example,
 * `/usr/share/vulkan/implicit_layer.d/VkLayer_MESA_device_select.json`
 * typically describes `libVkLayer_MESA_device_select.so`, which can
 * be found at a different path in each architecture's library directory,
 * while `/usr/share/vulkan/implicit_layer.d/MangoHud.json` might describe
 * `/usr/$LIB/mangohud/libMangoHud.so`, which resolves to a different path
 * for each architecture when the `$LIB` dynamic string token is expanded.
 *
 * If `libVkLayer_MESA_device_select.so` exists for both x86_64 and i386,
 * `libMangoHud.so` only exists for x86_64, and nothing exists on aarch64,
 * then we might represent that situation as:
 *
 * ```
 * {
 *   icd: <SrtVulkanLayer for libVkLayer_MESA_device_select.so>,
 *   debug_name: ".../VkLayer_MESA_device_select.json",
 *   archs: [
 *     [x86_64]: {
 *       resolved_library: "libVkLayer...",
 *       path_in_container: NULL,
 *       kind: ICD_KIND_SONAME,
 *     },
 *     [i386]: {
 *       resolved_library: "libVkLayer...",
 *       path_in_container: NULL,
 *       kind: ICD_KIND_SONAME,
 *     },
 *     [aarch64]: {
 *       resolved_library: NULL,
 *       path_in_container: NULL,
 *       kind: ICD_KIND_NONEXISTENT,
 *     },
 *   ],
 * },
 * {
 *   icd: <SrtVulkanLayer for libMangoHud.so>,
 *   debug_name: ".../MangoHud.json",
 *   archs: [
 *     [x86_64]: {
 *       resolved_library: "/usr/lib/$LIB/mangohud/libMangoHud.so",
 *       path_in_container: "/run/host/usr/lib/x86_64-.../libMangoHud.so",
 *       kind: ICD_KIND_ABSOLUTE,
 *     },
 *     [i386]: {
 *       resolved_library: NULL,
 *       path_in_container: NULL,
 *       kind: ICD_KIND_NONEXISTENT,
 *     },
 *     [aarch64]: {
 *       resolved_library: NULL,
 *       path_in_container: NULL,
 *       kind: ICD_KIND_NONEXISTENT,
 *     },
 *   ],
 * },
 * ```
 */
typedef struct
{
  gpointer icd;
  const char *debug_name;
  PvGraphicsProvider *provider;
  GArray *archs;
} IcdDetails;

void icd_details_free (IcdDetails *self);

static inline PvModulePerArch *
icd_details_get_nth_architecture (const IcdDetails *self,
                                  gsize n)
{
  return &g_array_index (self->archs, PvModulePerArch, n);
}

static inline PvModulePerArch *
icd_details_get_architecture_by_tuple (const IcdDetails *self,
                                       GQuark tuple)
{
  gsize i;

  for (i = 0; i < self->archs->len; i++)
    {
      PvModulePerArch *m = icd_details_get_nth_architecture (self, i);

      if (m->tuple == tuple)
        return m;
    }

  return NULL;
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC (IcdDetails, icd_details_free)

/*
 * icd_details_array_sized_new:
 * @n: Number of entries to allocate space for. This is only an
 *  optimization and it's safe to pass 0.
 *
 * Returns: (transfer container) (element-type IcdDetails): An empty array of
 *  representations of drivers, to which more can be added
 */
static inline GPtrArray *
icd_details_array_sized_new (gsize n)
{
  return g_ptr_array_new_full (n, (GDestroyNotify) G_CALLBACK (icd_details_free));
}

void icd_details_fill_array_single_arch (GPtrArray *details_arr,
                                         GQuark single_arch,
                                         PvGraphicsProvider *provider,
                                         const GList *drivers);

/*
 * IcdStack:
 * @egl_icd_details: (element-type IcdDetails): Array of details each
 *  based on a #SrtEglIcd
 * @egl_ext_platform_details: (element-type IcdDetails): Array of details each
 *  based on a #SrtEglExternalPlatform
 * @vulkan_icd_details: (element-type IcdDetails): Array of details each
 *  based on a #SrtVulkanIcd
 * @vulkan_exp_layer_details: (element-type IcdDetails): Array of details each
 *  based on a #SrtVulkanLayer representing an explicit layer
 * @vulkan_imp_layer_details: (element-type IcdDetails): Array of details each
 *  based on a #SrtVulkanLayer representing an implicit layer
 * @openxr_1_runtime_details: (element-type utf8 IcdDetails): Map with
 *  owned string multiarch tuples as keys and owned IcdDetails as values
 *
 * Details of all drivers, Vulkan layers or similar things discovered in the
 * graphics provider via a JSON manifest.
 */
typedef struct
{
  GPtrArray *egl_icd_details;
  GPtrArray *egl_ext_platform_details;
  GPtrArray *vulkan_icd_details;
  GPtrArray *vulkan_exp_layer_details;
  GPtrArray *vulkan_imp_layer_details;
  GHashTable *openxr_1_runtime_details;
} IcdStack;

IcdStack *icd_stack_new (void);

void icd_stack_enumerate (IcdStack *self,
                          PvRuntimeFlags runtime_flags,
                          PvGraphicsProvider *provider,
                          const char *which_system);

void icd_stack_free (IcdStack *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (IcdStack, icd_stack_free)
