/*
 * Copyright © 2019-2024 Collabora Ltd.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#pragma once

#include <sys/wait.h>

#include <glib.h>
#include "libglnx.h"

#include "steam-runtime-tools/file-lock-internal.h"

int _srt_wait_status_to_exit_status (int wait_status);

gboolean _srt_wait_for_child_processes (pid_t main_process,
                                        int *wait_status_out,
                                        GError **error);

gboolean _srt_subreaper_terminate_all_child_processes (GTimeSpan wait_period,
                                                       GTimeSpan grace_period,
                                                       GError **error);

typedef struct
{
  int target;
  int source;
} AssignFd;

typedef struct
{
  /* Used internally */
  struct
    {
      const char *prgname;
      size_t n_assign_fds;
      const AssignFd *assign_fds;
      size_t n_pass_fds;
      const int *pass_fds;
    } priv;

  /* File descriptors to assign to other file descriptors, for example
   * { .target = 2, .source = 1 } is equivalent to 2>&1 in the shell */
  GArray *assign_fds;
  /* Exceptions to close_all_fds */
  GArray *pass_fds;
  /* Array of SrtFileLock */
  GPtrArray *locks;

  /* If greater than 0, wait this many microseconds after the main child
   * process has exited before terminating remaining child processes.
   * Must be non-negative. */
  GTimeSpan terminate_wait_usec;
  /* If greater than 0, after @terminate_wait_usec plus this many
   * microseconds, use `SIGKILL` instead of `SIGTERM`. If 0, proceed
   * directly to sending `SIGKILL`. */
  GTimeSpan terminate_grace_usec;

  int exit_status;

  /* If true, all fds not mentioned in @pass_fds or @assign_fds will be
   * closed, except for stdin, stdout and stderr. */
  unsigned close_fds : 1;
  /* If true, log the arguments and environment before launching the
   * child process. */
  unsigned dump_parameters : 1;
  /* If true, send SIGTERM to the process manager when its parent exits.
   * This will be forwarded to the child if @forward_signals is also true. */
  unsigned exit_with_parent : 1;
  /* If true, forward SIGTERM and similar signals from the process manager
   * to the main child process. */
  unsigned forward_signals : 1;
  /* If true, wait for all descendant processes to exit.
   * Must be true if using @terminate_wait_usec or @terminate_grace_usec. */
  unsigned subreaper : 1;
} SrtProcessManager;

#define SRT_PROCESS_MANAGER_INIT \
{ \
  .exit_status = -1, \
  .terminate_grace_usec = -1, \
}

gboolean _srt_process_manager_init_single_threaded (GError **error);

void _srt_process_manager_take_fd_assignment (SrtProcessManager *self,
                                              int target,
                                              int source);
void _srt_process_manager_take_original_stdout_stderr (SrtProcessManager *self,
                                                       int original_stdout,
                                                       int original_stderr);
gboolean _srt_process_manager_assign_fd_cli (SrtProcessManager *self,
                                             const char *name,
                                             const char *value,
                                             GError **error);
gboolean _srt_process_manager_lock_fd_cli (SrtProcessManager *self,
                                           const char *name,
                                           const char *value,
                                           GError **error);
gboolean _srt_process_manager_pass_fd_cli (SrtProcessManager *self,
                                           const char *name,
                                           const char *value,
                                           GError **error);
void _srt_process_manager_take_lock (SrtProcessManager *self,
                                     SrtFileLock *lock);

GOptionGroup *_srt_process_manager_get_option_group (SrtProcessManager *self,
                                                     GError **error);

gboolean _srt_process_manager_setup (SrtProcessManager *self,
                                     GError **error);

gboolean _srt_process_manager_run (SrtProcessManager *self,
                                   const char * const *argv,
                                   const char * const *envp,
                                   GError **error);

void _srt_process_manager_clear (SrtProcessManager *self);
G_DEFINE_AUTO_CLEANUP_CLEAR_FUNC (SrtProcessManager, _srt_process_manager_clear)
