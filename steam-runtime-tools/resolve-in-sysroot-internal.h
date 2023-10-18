/*<private_header>*/
/*
 * Copyright © 2020 Collabora Ltd.
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this library; if not, see <http://www.gnu.org/licenses/>.
 */

#pragma once

#include <glib.h>
#include <libglnx.h>
#include <steam-runtime-tools/glib-backports-internal.h>

/*
 * SrtResolveFlags:
 * @SRT_RESOLVE_FLAGS_MKDIR_P: Create the filename to be resolved and
 *  all of its ancestors as directories. If any already exist, they
 *  must be directories or symlinks to directories.
 * @SRT_RESOLVE_FLAGS_KEEP_FINAL_SYMLINK: If the last component of
 *  the path is a symlink, return a fd pointing to the symlink itself.
 * @SRT_RESOLVE_FLAGS_REJECT_SYMLINKS: If any component of
 *  the path is a symlink, fail with %G_IO_ERROR_TOO_MANY_LINKS.
 * @SRT_RESOLVE_FLAGS_MUST_BE_DIRECTORY: The last component of the path
 *  must be a directory or a symlink to a directory.
 * @SRT_RESOLVE_FLAGS_MUST_BE_REGULAR: The last component of the path
 *  must be a regular file or a symlink to a regular file.
 * @SRT_RESOLVE_FLAGS_READABLE: Open the last component of the path
 *  for reading, instead of just as `O_PATH`.
 *  With @SRT_RESOLVE_FLAGS_MUST_BE_DIRECTORY, it will be opened as
 *  if via opendir(). Otherwise, it will be opened as if via open(),
 *  with `O_RDONLY` and `O_NOCTTY`.
 * @SRT_RESOLVE_FLAGS_RETURN_ABSOLUTE: Prefix `/` to @real_path_out.
 * @SRT_RESOLVE_FLAGS_NONE: No special behaviour.
 *
 * Flags affecting how _srt_resolve_in_sysroot() behaves.
 */
typedef enum
{
  SRT_RESOLVE_FLAGS_MKDIR_P = (1 << 0),
  SRT_RESOLVE_FLAGS_KEEP_FINAL_SYMLINK = (1 << 1),
  SRT_RESOLVE_FLAGS_REJECT_SYMLINKS = (1 << 2),
  SRT_RESOLVE_FLAGS_READABLE = (1 << 3),
  SRT_RESOLVE_FLAGS_MUST_BE_DIRECTORY = (1 << 4),
  SRT_RESOLVE_FLAGS_MUST_BE_REGULAR = (1 << 5),
  SRT_RESOLVE_FLAGS_RETURN_ABSOLUTE = (1 << 6),
  SRT_RESOLVE_FLAGS_NONE = 0
} SrtResolveFlags;

G_GNUC_INTERNAL
int _srt_resolve_in_sysroot (int sysroot,
                             const char *descendant,
                             SrtResolveFlags flags,
                             gchar **real_path_out,
                             GError **error) G_GNUC_WARN_UNUSED_RESULT;

/* TODO: should be library code */
static inline int
open_maybe_in_sysroot (const char *sysroot,
                       int sysroot_fd,
                       const char *path,
                       SrtResolveFlags flags,
                       gchar **resolved,
                       GError **error)
{
  glnx_autofd int fd = -1;

  /*
   * Only a subset of flags are supported here:
   * MKDIR_P is unimplemented
   * REJECT_SYMLINKS is unimplemented
   * MUST_BE_REGULAR is unimplemented
   */
  g_return_val_if_fail ((flags & ~(SRT_RESOLVE_FLAGS_MUST_BE_DIRECTORY
                                   | SRT_RESOLVE_FLAGS_READABLE
                                   | SRT_RESOLVE_FLAGS_KEEP_FINAL_SYMLINK
                                   | SRT_RESOLVE_FLAGS_RETURN_ABSOLUTE)) == 0,
                        -1);

  if (g_str_equal (sysroot, "/"))
    {
      /* Workaround for https://github.com/FEX-Emu/FEX/issues/3204 */
      if (path[0] == '/')
        sysroot_fd = AT_FDCWD;

      if (flags & SRT_RESOLVE_FLAGS_READABLE)
        {
          if (flags & SRT_RESOLVE_FLAGS_MUST_BE_DIRECTORY)
            {
              if (!glnx_opendirat (sysroot_fd, path, TRUE, &fd, error))
                return -1;
            }
          else
            {
              if (!glnx_openat_rdonly (sysroot_fd, path, TRUE, &fd, error))
                return -1;
            }
        }
      else
        {
          int open_flags = O_CLOEXEC;

          if (flags & SRT_RESOLVE_FLAGS_MUST_BE_DIRECTORY)
            open_flags |= O_DIRECTORY;

          if (flags & SRT_RESOLVE_FLAGS_KEEP_FINAL_SYMLINK)
            open_flags |= O_NOFOLLOW;

          fd = TEMP_FAILURE_RETRY (openat (AT_FDCWD, path, open_flags));

          if (fd < 0)
            {
              glnx_throw_errno_prefix (error, "Unable to open \"%s\"", path);
              return -1;
            }
        }

      if (resolved != NULL)
        {
          g_autofree gchar *proc_path = NULL;

          proc_path = g_strdup_printf ("/proc/self/fd/%d", fd);
          *resolved = glnx_readlinkat_malloc (AT_FDCWD, proc_path, NULL, error);

          if (*resolved == NULL)
            return -1;

          if (!(flags & SRT_RESOLVE_FLAGS_RETURN_ABSOLUTE))
            memmove (*resolved, (*resolved) + 1, strlen (*resolved));
        }
    }
  else
    {
      g_debug ("Loading %s in sysroot %s", path, sysroot);

      fd = _srt_resolve_in_sysroot (sysroot_fd, path, flags, resolved, error);

      if (fd < 0)
        return -1;
    }

  g_assert (fd >= 0);
  return g_steal_fd (&fd);
}

/* TODO: should be library code */
static inline gboolean
load_maybe_in_sysroot (const char *sysroot,
                       int sysroot_fd,
                       const char *path,
                       SrtResolveFlags flags,
                       gchar **resolved,
                       gchar **contents_out,
                       gsize *len_out,
                       GError **error)
{
  glnx_autofd int fd = -1;

  if (contents_out != NULL || len_out != NULL)
    flags |= SRT_RESOLVE_FLAGS_READABLE;

  fd = open_maybe_in_sysroot (sysroot, sysroot_fd, path, flags, resolved, error);

  if (fd < 0)
    return FALSE;

  if (contents_out != NULL || len_out != NULL)
    {
      g_autoptr(GBytes) bytes = NULL;
      gsize len;

      bytes = glnx_fd_readall_bytes (fd, NULL, error);

      if (bytes == NULL)
        return FALSE;

      len = g_bytes_get_size (bytes);

      if (contents_out != NULL)
        {
          *contents_out = g_new0 (char, len + 1);

          if (len > 0)
            memcpy (*contents_out, g_bytes_get_data (bytes, NULL), len);
        }

      if (len_out != NULL)
        *len_out = len;
    }

  return TRUE;
}
