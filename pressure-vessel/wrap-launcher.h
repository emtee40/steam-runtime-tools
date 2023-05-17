/*<private_header>*/
/*
 * Copyright © 2023 Collabora Ltd.
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "libglnx.h"

#include "steam-runtime-tools/log-internal.h"

#include "bwrap.h"
#include "environ.h"

G_BEGIN_DECLS

int pv_wrap_run_launcher_outside (SrtLogFlags log_flags,
                                  const char *home,
                                  const char *tools_dir,
                                  GStrv original_environ,
                                  GError **error);

gboolean pv_wrap_advertise_launcher (int fd,
                                     FlatpakBwrap *bwrap,
                                     PvEnviron *container_env,
                                     GError **error);

G_END_DECLS
