/*
 * Copyright © 2024 Collabora Ltd.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "steam-runtime-tools/fdwalk-internal.h"

#include <fcntl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

#ifdef HAVE_LINUX_CLOSE_RANGE_H
#include <linux/close_range.h>
#endif

#include <glib.h>
#include <glib/gstdio.h>

#include "steam-runtime-tools/glib-backports-internal.h"
#include "steam-runtime-tools/missing-internal.h"

/* Implementation extracted from GLib's gspawn.c */
#include "steam-runtime-tools/fdwalk-impl-internal.h"

int
_srt_closefrom (int lowfd)
{
  return safe_closefrom (lowfd);
}

int
_srt_fdwalk_set_cloexec (int lowfd)
{
  return safe_fdwalk_set_cloexec (lowfd);
}
