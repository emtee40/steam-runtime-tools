/*<private_header>*/
/*
 * Copyright © 2023 Collabora Ltd.
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <steam-runtime-tools/macros.h>
#include <steam-runtime-tools/glib-backports-internal.h>

#include "steam-runtime-tools/system-info.h"

typedef struct _SrtSubprocess SrtSubprocess;
typedef struct _SrtSubprocessClass SrtSubprocessClass;

#define SRT_TYPE_SUBPROCESS (_srt_subprocess_get_type ())
#define SRT_SUBPROCESS(o) (G_TYPE_CHECK_INSTANCE_CAST ((o), SRT_TYPE_SUBPROCESS, SrtSubprocess))
#define SRT_IS_SUBPROCESS(o) (G_TYPE_CHECK_INSTANCE_TYPE ((o), SRT_TYPE_SUBPROCESS))
#define SRT_SUBPROCESS_GET_CLASS(o) (G_TYPE_INSTANCE_GET_CLASS ((o), SRT_TYPE_SUBPROCESS, SrtSubprocessClass))
#define SRT_SUBPROCESS_CLASS(c) (G_TYPE_CHECK_CLASS_CAST ((c), SRT_TYPE_SUBPROCESS, SrtSubprocessClass))
#define SRT_IS_SUBPROCESS_CLASS(c) (G_TYPE_CHECK_CLASS_TYPE ((c), SRT_TYPE_SUBPROCESS))

GType _srt_subprocess_get_type (void);
G_DEFINE_AUTOPTR_CLEANUP_FUNC (SrtSubprocess, g_object_unref)

gboolean _srt_subprocess_check (SrtSubprocess *self,
                                GError **error);
gboolean _srt_subprocess_report (SrtSubprocess *self,
                                 int *wait_status_out,
                                 int *exit_status_out,
                                 int *terminating_signal_out,
                                 gboolean *timed_out_out);
gboolean _srt_subprocess_timed_out (SrtSubprocess *self);
const char *_srt_subprocess_get_stdout (SrtSubprocess *self);
const char *_srt_subprocess_get_stderr (SrtSubprocess *self);
gchar *_srt_subprocess_steal_stdout (SrtSubprocess *self);
gchar *_srt_subprocess_steal_stderr (SrtSubprocess *self);

typedef struct _SrtSubprocessRunner SrtSubprocessRunner;
typedef struct _SrtSubprocessRunnerClass SrtSubprocessRunnerClass;

#define SRT_TYPE_SUBPROCESS_RUNNER (_srt_subprocess_runner_get_type ())
#define SRT_SUBPROCESS_RUNNER(o) (G_TYPE_CHECK_INSTANCE_CAST ((o), SRT_TYPE_SUBPROCESS_RUNNER, SrtSubprocessRunner))
#define SRT_IS_SUBPROCESS_RUNNER(o) (G_TYPE_CHECK_INSTANCE_TYPE ((o), SRT_TYPE_SUBPROCESS_RUNNER))
#define SRT_SUBPROCESS_RUNNER_GET_CLASS(o) (G_TYPE_INSTANCE_GET_CLASS ((o), SRT_TYPE_SUBPROCESS_RUNNER, SrtSubprocessRunnerClass))
#define SRT_SUBPROCESS_RUNNER_CLASS(c) (G_TYPE_CHECK_CLASS_CAST ((c), SRT_TYPE_SUBPROCESS_RUNNER, SrtSubprocessRunnerClass))
#define SRT_IS_SUBPROCESS_RUNNER_CLASS(c) (G_TYPE_CHECK_CLASS_TYPE ((c), SRT_TYPE_SUBPROCESS_RUNNER))

GType _srt_subprocess_runner_get_type (void);
G_DEFINE_AUTOPTR_CLEANUP_FUNC (SrtSubprocessRunner, g_object_unref)

static inline SrtSubprocessRunner *
_srt_subprocess_runner_new (void)
{
  return g_object_new (SRT_TYPE_SUBPROCESS_RUNNER,
                       NULL);
}

const char * const *_srt_subprocess_runner_get_environ (SrtSubprocessRunner *self);
const char *_srt_subprocess_runner_getenv (SrtSubprocessRunner *self, const char *var);
void _srt_subprocess_runner_set_environ (SrtSubprocessRunner *self,
                                         const char * const *envp);

const char *_srt_subprocess_runner_get_helpers_path (SrtSubprocessRunner *self);
void _srt_subprocess_runner_set_helpers_path (SrtSubprocessRunner *self,
                                              const char *helpers_path);

SrtTestFlags _srt_subprocess_runner_get_test_flags (SrtSubprocessRunner *self);
void _srt_subprocess_runner_set_test_flags (SrtSubprocessRunner *self,
                                            SrtTestFlags test_flags);

typedef enum
{
  SRT_HELPER_FLAGS_SEARCH_PATH = (1 << 0),
  SRT_HELPER_FLAGS_TIME_OUT = (1 << 1),
  SRT_HELPER_FLAGS_LIBGL_VERBOSE = (1 << 2),
  SRT_HELPER_FLAGS_SHELL_EXIT_STATUS = (1 << 3),
  SRT_HELPER_FLAGS_NONE = 0
} SrtHelperFlags;

typedef enum
{
  SRT_SUBPROCESS_OUTPUT_CAPTURE = 0,
  SRT_SUBPROCESS_OUTPUT_CAPTURE_DEBUG,
  SRT_SUBPROCESS_OUTPUT_INHERIT,
  SRT_SUBPROCESS_OUTPUT_SILENCE
} SrtSubprocessOutput;

GPtrArray *_srt_subprocess_runner_get_helper (SrtSubprocessRunner *self,
                                              const char *multiarch,
                                              const char *base,
                                              SrtHelperFlags flags,
                                              GError **error);
SrtSubprocess *_srt_subprocess_runner_spawn_sync (SrtSubprocessRunner *self,
                                                  SrtHelperFlags flags,
                                                  const char * const *argv,
                                                  SrtSubprocessOutput stdout_mode,
                                                  SrtSubprocessOutput stderr_mode,
                                                  GError **error);
