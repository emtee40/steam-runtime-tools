/*
 * Copyright © 2023 Collabora Ltd.
 * SPDX-License-Identifier: MIT
 */

#include "wrap-launcher.h"

#include <sysexits.h>

#include "steam-runtime-tools/log-internal.h"
#include "steam-runtime-tools/utils-internal.h"

#include "flatpak-utils-base-private.h"

typedef enum
{
  EXEC_STEP_UNSPECIFIED = 0,
  EXEC_STEP_PDEATHSIG,
  EXEC_STEP_CHDIR_HOME,
  EXEC_STEP_DUP2,
  EXEC_STEP_EXECVE,
} ExecStep;

static const char *
exec_step_to_error (ExecStep step)
{
  switch (step)
    {
      case EXEC_STEP_PDEATHSIG:
        return "Unable to set up parent process exit notification";

      case EXEC_STEP_CHDIR_HOME:
        /* Will be displayed with ': "/home/me"' appended */
        return "Unable to change to home directory";

      case EXEC_STEP_DUP2:
        return "Unable to duplicate stdout fd";

      case EXEC_STEP_EXECVE:
        /* Will be displayed with ': "/path/to/s-r-l-service"' appended */
        return "Unable to run service";

      case EXEC_STEP_UNSPECIFIED:
      default:
        g_return_val_if_reached ("Unknown internal error");
    }
}

typedef struct
{
  guint32 step;
  guint32 saved_errno;
} ExecError;

static void report_error (int error_report_write_end,
                          ExecStep step,
                          int saved_errno,
                          int exit_status) G_GNUC_NORETURN;

static void
report_error (int error_report_write_end,
              ExecStep step,
              int saved_errno,
              int exit_status)
{
  ExecError error = {
      .step = step,
      .saved_errno = saved_errno,
  };

  if (write (error_report_write_end, &error, sizeof (error)) < 0)
    _srt_async_signal_safe_error ("Internal error: unable to report "
                                  "exec failure\n",
                                  exit_status);

  _exit (exit_status);
}

static void exec_launcher (const char * const *,
                           const char * const *,
                           const char *,
                           int,
                           int) G_GNUC_NORETURN;
static void
exec_launcher (const char * const *argv,
               const char * const *envp,
               const char *home,
               int stdout_write_end,
               int error_report_write_end)
{
  /* Terminate the launcher service when pv-wrap or bwrap exits, even if
   * it hasn't got far enough in its startup to set up its own
   * PDEATHSIG yet. */
  if (!_srt_raise_on_parent_death (SIGTERM, NULL))
    report_error (error_report_write_end, EXEC_STEP_PDEATHSIG, errno,
                  EX_SOFTWARE);

  flatpak_close_fds_workaround (3);

  /* Change to the home directory, to avoid developers assuming that the
   * default working directory is game-specific and then having that
   * assumption break if we switch to a single global launcher-service
   * across all of Steam. */
  if (chdir (home) != 0)
    report_error (error_report_write_end, EXEC_STEP_CHDIR_HOME, errno,
                  EX_OSERR);

  if (dup2 (stdout_write_end, STDOUT_FILENO) != STDOUT_FILENO)
    report_error (error_report_write_end, EXEC_STEP_DUP2, errno,
                  EX_SOFTWARE);

  execve (argv[0], (char **) argv, (char **) envp);
  /* If we get here, execve() must have failed */
  report_error (error_report_write_end, EXEC_STEP_EXECVE, errno,
                EX_SOFTWARE);
  __builtin_unreachable ();
}

/*
 * @tools_dir: The pressure-vessel/bin directory
 * @original_environ: The environment with which pv-wrap was invoked
 *
 * Start an instance of steam-runtime-launcher-service that is labelled as
 * being suitable for running processes outside the pressure-vessel container.
 *
 * Returns: a non-negative file descriptor, or -1 on error
 */
int
pv_wrap_run_launcher_outside (SrtLogFlags log_flags,
                              const char *home,
                              const char *tools_dir,
                              GStrv original_environ,
                              GError **error)
{
  const char *argv[] =
  {
    NULL,
    "--alongside-steam",
    "--info-fd=" G_STRINGIFY (STDOUT_FILENO),
    "--no-stop-on-name-loss",
    "--replace",
    "--session",
    "--stop-on-parent-exit",
    NULL,   /* placeholder for --verbose */
    NULL
  };
  g_autofree gchar *argv0 = g_build_filename (tools_dir,
                                              "steam-runtime-launcher-service",
                                              NULL);
  g_auto(SrtPipe) stdout_pipe = _SRT_PIPE_INIT;
  g_auto(SrtPipe) error_pipe = _SRT_PIPE_INIT;
  pid_t pid;
  ExecError exec_error;
  ssize_t n;

  g_return_val_if_fail (home != NULL, FALSE);
  g_return_val_if_fail (tools_dir != NULL, FALSE);
  g_return_val_if_fail (original_environ != NULL, FALSE);
  g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

  argv[0] = argv0;

  if (log_flags & SRT_LOG_FLAGS_DEBUG)
    argv[G_N_ELEMENTS (argv) - 2] = "--verbose";

  if (!_srt_pipe_open (&stdout_pipe, error))
    return -1;

  if (!_srt_pipe_open (&error_pipe, error))
    return -1;

  /* This is implemented directly with fork/exec instead of using GLib,
   * to get full control over the behaviour of the subprocess, so that
   * we can be sure that PR_SET_PDEATHSIG will do the right thing.
   *
   * If the child exits immediately, it will briefly become a zombie -
   * but only until pv-wrap either exits (which it will do promptly on
   * failure), or execs bwrap (which waits for all children).
   * So that's harmless. */

  pid = fork ();

  if (pid == 0)   /* child, function never returns */
    {
      glnx_close_fd (&stdout_pipe.fds[_SRT_PIPE_END_READ]);
      glnx_close_fd (&error_pipe.fds[_SRT_PIPE_END_READ]);
      exec_launcher (argv, (const char * const *) original_environ, home,
                     _srt_pipe_get (&stdout_pipe, _SRT_PIPE_END_WRITE),
                     _srt_pipe_get (&error_pipe, _SRT_PIPE_END_WRITE));
      __builtin_unreachable ();
    }

  /* parent */

  if (pid < 0)
    {
      glnx_throw_errno_prefix (error,
                               "Unable to fork steam-runtime-launcher-service subprocess");
      return -1;
    }

  glnx_close_fd (&stdout_pipe.fds[_SRT_PIPE_END_WRITE]);
  glnx_close_fd (&error_pipe.fds[_SRT_PIPE_END_WRITE]);

  /* Small writes to a pipe are atomic, so we will get all 8 bytes at once */
  n = TEMP_FAILURE_RETRY (read (_srt_pipe_get (&error_pipe, _SRT_PIPE_END_READ),
                                &exec_error, sizeof (exec_error)));

  if (n == sizeof (exec_error))
    {
      errno = exec_error.saved_errno;

      if (exec_error.step == EXEC_STEP_CHDIR_HOME)
        glnx_throw_errno_prefix (error, "%s \"%s\"",
                                 exec_step_to_error (exec_error.step), home);
      else if (exec_error.step == EXEC_STEP_EXECVE)
        glnx_throw_errno_prefix (error, "%s \"%s\"",
                                 exec_step_to_error (exec_error.step), argv[0]);
      else
        glnx_throw_errno_prefix (error, "%s", exec_step_to_error (exec_error.step));

      return -1;
    }
  else if (n > 0)
    {
      glnx_throw (error, "Unexpected number of bytes from status pipe (%zd)", n);
      return -1;
    }
  else if (n < 0)
    {
      glnx_throw_errno_prefix (error,
                               "Could not read steam-runtime-launcher-service status");
      return -1;
    }
  /* else we read 0 bytes and reached EOF, which indicates success: the pipe
   * is closed during a successful exec */

  return _srt_pipe_steal (&stdout_pipe, _SRT_PIPE_END_READ);
}

/*
 * Read from @fd until end-of-file or an error.
 *
 * Returns: the bus name
 */
static gchar *
wait_for_ready (int fd,
                GError **error)
{
  g_autoptr(GIOChannel) channel = g_io_channel_unix_new (fd);
  g_autoptr(GString) buf = g_string_new ("");
  g_autofree char *ret = NULL;
  GIOStatus status;
  gsize newline_pos;

  do
    {
      status = g_io_channel_read_line_string (channel, buf, &newline_pos, error);

      if (status == G_IO_STATUS_ERROR)
        return NULL;

      if (status == G_IO_STATUS_NORMAL)
        {
          g_string_truncate (buf, newline_pos);
          g_debug ("from s-r-launcher-service: %s", buf->str);

          if (g_str_has_prefix (buf->str, "bus_name="))
            {
              if (ret == NULL)
                ret = g_strdup (buf->str + strlen ("bus_name="));
              else
                g_warning ("s-r-launcher-service reported two bus names");
            }
        }
    }
  while (status != G_IO_STATUS_EOF);

  if (ret == NULL)
    return glnx_null_throw (error, "No bus_name found in s-r-launcher-service output");

  return g_steal_pointer (&ret);
}

/*
 * Wait for the launcher to be ready to receive commands before
 * exec'ing the actual game, and get its bus name so we can put it
 * in the execution environment.
 */
gboolean
pv_wrap_advertise_launcher (int fd,
                            FlatpakBwrap *bwrap,
                            PvEnviron *container_env,
                            GError **error)
{
  g_autofree char *bus_name = NULL;

  g_return_val_if_fail (fd >= 0, FALSE);
  g_return_val_if_fail (bwrap == NULL || !pv_bwrap_was_finished (bwrap), FALSE);
  g_return_val_if_fail (container_env != NULL, FALSE);
  g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

  bus_name = wait_for_ready (fd, error);

  if (bus_name == NULL)
    return FALSE;

  pv_environ_setenv (container_env, "SRT_LAUNCHER_SERVICE_ALONGSIDE_STEAM", bus_name);
  return TRUE;
}
