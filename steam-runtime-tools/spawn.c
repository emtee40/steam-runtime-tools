/*
 * Copyright © 2019-2023 Collabora Ltd.
 * SPDX-License-Identifier: MIT
 */

#include "steam-runtime-tools/spawn-internal.h"
#include "steam-runtime-tools/utils-internal.h"

/* Enabling debug logging for this is rather too verbose, so only
 * enable it when actively debugging this module */
#if 0
#define trace(...) g_debug (__VA_ARGS__)
#else
#define trace(...) do { } while (0)
#endif

struct _SrtSubprocess
{
  GObject parent;

  /* Set once during setup, and not altered after that as long as the
   * refcount is positive. May be read by any thread that holds a
   * reference. */
  struct
  {
    GMainContext *context;
    GPid pid;
  } write_once;

  /* Must only be accessed by the thread that is iterating @context */
  GSource *stdout_source;
  GSource *stderr_source;
  GSource *sigterm_source;
  GSource *sigkill_source;
  GThread *waitid_thread;
  GString *out;
  GString *err;
  SrtHelperFlags flags;
  SrtSubprocessOutput out_mode;
  SrtSubprocessOutput err_mode;
  int wait_status;
  unsigned sigterm_seconds;
  unsigned sigkill_seconds;
  int stdout_fd;
  int stderr_fd;
  unsigned exited : 1;
  unsigned timed_out : 1;
};

struct _SrtSubprocessClass
{
  GObjectClass parent_class;
};

G_DEFINE_TYPE (SrtSubprocess, _srt_subprocess, G_TYPE_OBJECT)

static void
_srt_subprocess_init (SrtSubprocess *self)
{
  self->wait_status = -1;
}

static void
gstring_free0 (GString *str)
{
  if (str != NULL)
    g_string_free (str, TRUE);
}

static void
_srt_subprocess_cancel_timeout (SrtSubprocess *self)
{
  if (self->sigterm_source != NULL)
    g_source_destroy (self->sigterm_source);

  if (self->sigkill_source != NULL)
    g_source_destroy (self->sigkill_source);

  g_clear_pointer (&self->sigterm_source, g_source_unref);
  g_clear_pointer (&self->sigkill_source, g_source_unref);
}

static void
_srt_subprocess_dispose (GObject *object)
{
  SrtSubprocess *self = SRT_SUBPROCESS (object);

  _srt_subprocess_cancel_timeout (self);

  if (self->stdout_source != NULL)
    g_source_destroy (self->stdout_source);

  if (self->stderr_source != NULL)
    g_source_destroy (self->stderr_source);

  g_clear_pointer (&self->stdout_source, g_source_unref);
  g_clear_pointer (&self->stderr_source, g_source_unref);
  g_clear_pointer (&self->waitid_thread, g_thread_join);
  g_clear_pointer (&self->write_once.context, g_main_context_unref);

  glnx_close_fd (&self->stdout_fd);
  glnx_close_fd (&self->stderr_fd);

  G_OBJECT_CLASS (_srt_subprocess_parent_class)->dispose (object);
}

static void
_srt_subprocess_finalize (GObject *object)
{
  SrtSubprocess *self = SRT_SUBPROCESS (object);

  gstring_free0 (self->out);
  gstring_free0 (self->err);

  G_OBJECT_CLASS (_srt_subprocess_parent_class)->finalize (object);
}

static void
_srt_subprocess_class_init (SrtSubprocessClass *cls)
{
  GObjectClass *object_class = G_OBJECT_CLASS (cls);

  object_class->dispose = _srt_subprocess_dispose;
  object_class->finalize = _srt_subprocess_finalize;
}

static void
_srt_subprocess_dump (SrtSubprocess *self)
{
  if ((self->out_mode == SRT_SUBPROCESS_OUTPUT_CAPTURE_DEBUG)
      && self->out != NULL
      && self->out->len > 0)
    g_debug ("stdout: %s", self->out->str);

  if ((self->err_mode == SRT_SUBPROCESS_OUTPUT_CAPTURE_DEBUG)
      && self->err != NULL
      && self->err->len > 0)
    g_debug ("stderr: %s", self->err->str);

  g_debug ("Wait status %d", self->wait_status);
}

gboolean
_srt_subprocess_check (SrtSubprocess *self,
                       GError **error)
{
  gboolean ret;

  g_return_val_if_fail (self->exited, FALSE);

  _srt_subprocess_dump (self);
  ret = g_spawn_check_wait_status (self->wait_status, error);

  if (error != NULL
      && *error != NULL
      && self->err != NULL
      && self->err->len > 0)
    {
      g_autoptr(GError) original = g_steal_pointer (error);

      g_set_error (error, original->domain, original->code,
                   "%s: %s", original->message, self->err->str);
    }

  return ret;
}

gboolean
_srt_subprocess_report (SrtSubprocess *self,
                        int *wait_status_out,
                        int *exit_status_out,
                        int *terminating_signal_out,
                        gboolean *timed_out_out)
{
  g_return_val_if_fail (self->exited, FALSE);

  if (wait_status_out != NULL)
    *wait_status_out = self->wait_status;

  if (exit_status_out != NULL)
    *exit_status_out = -1;

  if (terminating_signal_out != NULL)
    *terminating_signal_out = 0;

  if (timed_out_out != NULL)
    *timed_out_out = self->timed_out;

  _srt_subprocess_dump (self);

  if (WIFEXITED (self->wait_status))
    {
      int exit_status = WEXITSTATUS (self->wait_status);

      if (exit_status_out != NULL)
        *exit_status_out = exit_status;

      if ((self->flags & SRT_HELPER_FLAGS_SHELL_EXIT_STATUS)
          && exit_status > 128
          && exit_status <= 128 + SIGRTMAX)
        {
          g_debug ("-> subprocess killed by signal %d", (exit_status - 128));

          if (terminating_signal_out != NULL)
            *terminating_signal_out = (exit_status - 128);
        }
      else if ((self->flags & SRT_HELPER_FLAGS_TIME_OUT)
               && self->sigkill_seconds == 0
               && self->sigterm_seconds == 0
               && exit_status == 124)
        {
          g_debug ("-> timed out");

          if (timed_out_out != NULL)
            *timed_out_out = TRUE;
        }
      else
        {
          g_debug ("-> exit status %d", exit_status);
        }
    }
  else if (WIFSIGNALED (self->wait_status))
    {
      g_debug ("-> killed by signal %d", WTERMSIG (self->wait_status));

      if (terminating_signal_out != NULL)
        *terminating_signal_out = WTERMSIG (self->wait_status);
    }
  else
    {
      g_critical ("Somehow got a wait_status that was neither exited nor signaled");
      g_return_val_if_reached (FALSE);
    }

  return self->wait_status == 0;
}

gboolean
_srt_subprocess_timed_out (SrtSubprocess *self)
{
  gboolean ret = FALSE;

  _srt_subprocess_report (self, NULL, NULL, NULL, &ret);
  return ret;
}

const char *
_srt_subprocess_get_stdout (SrtSubprocess *self)
{
  if (self->out != NULL)
    return self->out->str;

  return NULL;
}

const char *
_srt_subprocess_get_stderr (SrtSubprocess *self)
{
  if (self->err != NULL)
    return self->err->str;

  return NULL;
}

gchar *
_srt_subprocess_steal_stdout (SrtSubprocess *self)
{
  if (self->out != NULL)
    return g_string_free (g_steal_pointer (&self->out), FALSE);

  return NULL;
}

gchar *
_srt_subprocess_steal_stderr (SrtSubprocess *self)
{
  if (self->err != NULL)
    return g_string_free (g_steal_pointer (&self->err), FALSE);

  return NULL;
}

static void
_srt_subprocess_update_status (SrtSubprocess *self)
{
  /* TODO: When we implement async operations, finish them if appropriate */
}

static gboolean
_srt_subprocess_read (SrtSubprocess *self,
                      const char *label,
                      GString *string,
                      int *fd_p,
                      GSource **source_p)
{
  char buf[1024];
  ssize_t len;

  trace ("Data available on process %d %s", self->write_once.pid, label);
  g_assert (g_main_context_is_owner (self->write_once.context));

  len = read (*fd_p, buf, sizeof (buf));

  if (len < 0)
    {
      if (errno == EAGAIN)
        return G_SOURCE_CONTINUE;

      g_debug ("Error reading from subprocess %d %s: %s",
               self->write_once.pid, label, g_strerror (errno));
      g_clear_pointer (source_p, g_source_unref);
      glnx_close_fd (fd_p);
      _srt_subprocess_update_status (self);
      return G_SOURCE_REMOVE;   /* Destroys what used to be in *source_p */
    }
  else if (len == 0)
    {
      trace ("EOF reading from subprocess %d %s", self->write_once.pid, label);
      g_clear_pointer (source_p, g_source_unref);
      glnx_close_fd (fd_p);
      _srt_subprocess_update_status (self);
      return G_SOURCE_REMOVE;   /* Destroys what used to be in *source_p */
    }
  else
    {
      trace ("%zd bytes from subprocess %d %s",
             len, self->write_once.pid, label);
      g_string_append_len (string, buf, len);
      return G_SOURCE_CONTINUE;
    }
}

static gboolean
_srt_subprocess_read_stdout_cb (int fd,
                                GIOCondition condition,
                                void *user_data)
{
  SrtSubprocess *self = user_data;

  return _srt_subprocess_read (self, "stdout", self->out,
                               &self->stdout_fd, &self->stdout_source);
}

static gboolean
_srt_subprocess_read_stderr_cb (int fd,
                                GIOCondition condition,
                                void *user_data)
{
  SrtSubprocess *self = user_data;

  return _srt_subprocess_read (self, "stderr", self->err,
                               &self->stderr_fd, &self->stderr_source);
}

static gboolean
_srt_subprocess_child_exited_cb (void *user_data)
{
  g_autoptr(SrtSubprocess) self = user_data;

  trace ("Notified that process %d has exited", self->write_once.pid);
  g_assert (g_main_context_is_owner (self->write_once.context));

  self->exited = 1;
  _srt_subprocess_cancel_timeout (self);

  if (TEMP_FAILURE_RETRY (waitpid (self->write_once.pid, &self->wait_status,
                                   WNOHANG)) < 0)
    {
      g_warning ("Failed to get exit status of process %d: %s",
                 self->write_once.pid, g_strerror (errno));
      self->wait_status = -1;
    }

  trace ("Process %d wait status %d", self->write_once.pid, self->wait_status);

  _srt_subprocess_update_status (self);
  return G_SOURCE_REMOVE;
}

static gboolean
_srt_subprocess_child_wait_error_cb (void *user_data)
{
  g_autoptr(SrtSubprocess) self = user_data;

  g_assert (g_main_context_is_owner (self->write_once.context));

  /* There isn't much we can do about this other than see what happens
   * when we waitpid() for it */
  g_warning ("Failed to wait for process %d", self->write_once.pid);
  return _srt_subprocess_child_exited_cb (g_steal_pointer (&self));
}

/* Called in a background thread, must not access fields other than the
 * refcount and self->write_once */
static void *
_srt_subprocess_waitid_in_thread (void *user_data)
{
  g_autoptr(GMainContext) context = g_main_context_new ();
  g_autoptr(SrtSubprocess) self = user_data;
  siginfo_t info = { .si_pid = 0 };

  g_main_context_push_thread_default (context);
    {
      if (TEMP_FAILURE_RETRY (waitid (P_PID, self->write_once.pid, &info,
                                      WEXITED|WNOWAIT)) == 0)
        {
          trace ("Process %d code %d, status %d: waking up main loop",
                 info.si_pid, info.si_code, info.si_status);
          /* Transfer ownership of the ref back to the main thread to make
           * sure that last-unref happens over there */
          g_main_context_invoke (self->write_once.context,
                                 _srt_subprocess_child_exited_cb,
                                 g_steal_pointer (&self));
        }
      else
        {
          trace ("Process %d waitid() error, waking up main loop: %s",
                 self->write_once.pid, g_strerror (errno));
          g_main_context_invoke (self->write_once.context,
                                 _srt_subprocess_child_wait_error_cb,
                                 g_steal_pointer (&self));
        }
    }
  g_main_context_pop_thread_default (context);
  g_assert (self == NULL);
  return NULL;
}

static gboolean
_srt_subprocess_sigkill_cb (void *user_data)
{
  SrtSubprocess *self = user_data;

  g_assert (g_main_context_is_owner (self->write_once.context));
  trace ("Process %d SIGKILL timeout reached", self->write_once.pid);

  self->timed_out = 1;
  g_clear_pointer (&self->sigkill_source, g_source_unref);

  if (!self->exited)
    {
      g_debug ("Process %d timed out, sending SIGKILL", self->write_once.pid);
      kill (self->write_once.pid, SIGKILL);
      kill (self->write_once.pid, SIGCONT);
    }

  return G_SOURCE_REMOVE;
}

static void
_srt_subprocess_schedule_sigkill (SrtSubprocess *self)
{
  trace ("Scheduling SIGKILL after %u seconds", self->sigkill_seconds);
  self->sigkill_source = g_timeout_source_new_seconds (self->sigkill_seconds);
  g_source_set_callback (self->sigkill_source, _srt_subprocess_sigkill_cb, self, NULL);
  g_source_set_name (self->sigkill_source, "send SIGKILL to timed-out child");
  g_source_attach (self->sigkill_source, self->write_once.context);
}

static gboolean
_srt_subprocess_sigterm_cb (void *user_data)
{
  SrtSubprocess *self = user_data;

  g_assert (g_main_context_is_owner (self->write_once.context));
  trace ("Process %d SIGTERM timeout reached", self->write_once.pid);

  self->timed_out = 1;
  g_clear_pointer (&self->sigterm_source, g_source_unref);

  if (!self->exited)
    {
      g_debug ("Process %d timed out, sending SIGTERM", self->write_once.pid);
      kill (self->write_once.pid, SIGTERM);

      _srt_subprocess_schedule_sigkill (self);
    }

  return G_SOURCE_REMOVE;
}

static void
_srt_subprocess_schedule_sigterm (SrtSubprocess *self)
{
  trace ("Scheduling SIGTERM after %u seconds", self->sigterm_seconds);
  self->sigterm_source = g_timeout_source_new_seconds (self->sigterm_seconds);
  g_source_set_callback (self->sigterm_source, _srt_subprocess_sigterm_cb, self, NULL);
  g_source_set_name (self->sigterm_source, "send SIGTERM to timed-out child");
  g_source_attach (self->sigterm_source, self->write_once.context);
}

static void
_srt_subprocess_setup_take (SrtSubprocess *self,
                            GPid pid,
                            SrtHelperFlags flags,
                            SrtSubprocessOutput stdout_mode,
                            int stdout_fd,
                            SrtSubprocessOutput stderr_mode,
                            int stderr_fd,
                            unsigned sigterm_seconds,
                            unsigned sigkill_seconds)
{
  self->write_once.context = g_main_context_ref_thread_default ();
  self->write_once.pid = pid;
  self->sigterm_seconds = sigterm_seconds;
  self->sigkill_seconds = sigkill_seconds;
  self->flags = flags;
  self->out_mode = stdout_mode;
  self->err_mode = stderr_mode;
  self->stdout_fd = stdout_fd;
  self->stderr_fd = stderr_fd;

  if (stdout_fd >= 0)
    {
      self->out = g_string_new ("");
      self->stdout_source = g_unix_fd_source_new (stdout_fd, G_IO_IN);
      g_source_set_callback (self->stdout_source,
                             G_SOURCE_FUNC (_srt_subprocess_read_stdout_cb),
                             self, NULL);
      g_source_set_name (self->stdout_source, "read child process stdout");
      g_source_attach (self->stdout_source, self->write_once.context);
    }

  if (stderr_fd >= 0)
    {
      self->err = g_string_new ("");
      self->stderr_source = g_unix_fd_source_new (stderr_fd, G_IO_IN);
      g_source_set_callback (self->stderr_source,
                             G_SOURCE_FUNC (_srt_subprocess_read_stderr_cb),
                             self, NULL);
      g_source_set_name (self->stderr_source, "read child process stderr");
      g_source_attach (self->stderr_source, self->write_once.context);
    }

  if (sigterm_seconds > 0)
    _srt_subprocess_schedule_sigterm (self);
  else if (sigkill_seconds > 0)
    _srt_subprocess_schedule_sigkill (self);

  self->waitid_thread = g_thread_new ("srt-waitid",
                                      _srt_subprocess_waitid_in_thread,
                                      g_object_ref (self));
}

struct _SrtSubprocessRunner
{
  GObject parent;
  /* Environment */
  GStrv envp;
  /* Path to find helper executables, or %NULL to use $SRT_HELPERS_PATH
   * or the installed helpers */
  gchar *helpers_path;
  SrtTestFlags test_flags;
  unsigned can_use_waitid : 1;
};

struct _SrtSubprocessRunnerClass
{
  GObjectClass parent_class;
};

G_DEFINE_TYPE (SrtSubprocessRunner, _srt_subprocess_runner, G_TYPE_OBJECT)

enum
{
  PROP_0,
  PROP_ENVIRON,
  PROP_HELPERS_PATH,
  N_PROPERTIES
};

static GParamSpec *properties[N_PROPERTIES] = { NULL };

static void
_srt_subprocess_runner_init (SrtSubprocessRunner *self)
{
  siginfo_t siginfo = {};

  errno = 0;
  waitid (P_PID, getpid (), &siginfo, WEXITED|WNOHANG|WNOWAIT);

  if (errno == ECHILD)
    {
      g_debug ("WNOWAIT is supported, no need to use timeout(1)");
      self->can_use_waitid = 1;
    }
  else
    {
      g_warning ("WNOWAIT not supported, falling back to timeout(1)");
    }
}

static void
_srt_subprocess_runner_get_property (GObject *object,
                                     guint prop_id,
                                     GValue *value,
                                     GParamSpec *pspec)
{
  SrtSubprocessRunner *self = SRT_SUBPROCESS_RUNNER (object);

  switch (prop_id)
    {
      case PROP_ENVIRON:
        g_value_set_boxed (value, self->envp);
        break;

      case PROP_HELPERS_PATH:
        g_value_set_string (value, self->helpers_path);
        break;

      default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
    }
}

static void
_srt_subprocess_runner_set_property (GObject *object,
                                     guint prop_id,
                                     const GValue *value,
                                     GParamSpec *pspec)
{
  SrtSubprocessRunner *self = SRT_SUBPROCESS_RUNNER (object);

  switch (prop_id)
    {
      case PROP_ENVIRON:
        _srt_subprocess_runner_set_environ (self, g_value_get_boxed (value));
        break;

      case PROP_HELPERS_PATH:
        _srt_subprocess_runner_set_helpers_path (self, g_value_get_string (value));
        break;

      default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
    }
}

static void
_srt_subprocess_runner_finalize (GObject *object)
{
  SrtSubprocessRunner *self = SRT_SUBPROCESS_RUNNER (object);

  g_strfreev (self->envp);
  g_free (self->helpers_path);

  G_OBJECT_CLASS (_srt_subprocess_runner_parent_class)->finalize (object);
}

static void
_srt_subprocess_runner_class_init (SrtSubprocessRunnerClass *cls)
{
  GObjectClass *object_class = G_OBJECT_CLASS (cls);

  object_class->get_property = _srt_subprocess_runner_get_property;
  object_class->set_property = _srt_subprocess_runner_set_property;
  object_class->finalize = _srt_subprocess_runner_finalize;

  properties[PROP_ENVIRON] =
    g_param_spec_boxed ("environ", NULL, NULL, G_TYPE_STRV,
                        G_PARAM_READWRITE | G_PARAM_CONSTRUCT |
                        G_PARAM_STATIC_STRINGS);
  properties[PROP_HELPERS_PATH] =
    g_param_spec_string ("helpers-path", NULL, NULL, NULL,
                         G_PARAM_READWRITE | G_PARAM_CONSTRUCT |
                         G_PARAM_STATIC_STRINGS);

  g_object_class_install_properties (object_class, N_PROPERTIES, properties);
}

/*
 * Returns: The environment. Never %NULL unless a programming error occurs.
 */
const char * const *
_srt_subprocess_runner_get_environ (SrtSubprocessRunner *self)
{
  g_return_val_if_fail (SRT_IS_SUBPROCESS_RUNNER (self), NULL);
  return (const char * const *) self->envp;
}

/*
 * Returns: The value of environment variable @var, or %NULL if unset.
 */
const char *
_srt_subprocess_runner_getenv (SrtSubprocessRunner *self,
                               const char *var)
{
  g_return_val_if_fail (SRT_IS_SUBPROCESS_RUNNER (self), NULL);
  return g_environ_getenv (self->envp, var);
}

/*
 * @envp: The environment block to use, or %NULL to return to using the
 *  real environment.
 */
void
_srt_subprocess_runner_set_environ (SrtSubprocessRunner *self,
                                    const char * const *envp)
{
  g_return_if_fail (SRT_IS_SUBPROCESS_RUNNER (self));

  g_strfreev (self->envp);

  if (envp != NULL)
    self->envp = _srt_filter_gameoverlayrenderer_from_envp (envp);
  else
    self->envp = _srt_filter_gameoverlayrenderer_from_envp (_srt_peek_environ_nonnull ());
}

/*
 * Returns: The path to `x86_64-linux-gnu-check-gl` and so on,
 *  or %NULL to use a default.
 */
const char *
_srt_subprocess_runner_get_helpers_path (SrtSubprocessRunner *self)
{
  g_return_val_if_fail (SRT_IS_SUBPROCESS_RUNNER (self), NULL);
  return self->helpers_path;
}

/*
 * @helpers_path: The path to `x86_64-linux-gnu-check-gl` and so on,
 *  or %NULL to use a default.
 */
void
_srt_subprocess_runner_set_helpers_path (SrtSubprocessRunner *self,
                                         const char *helpers_path)
{
  g_return_if_fail (SRT_IS_SUBPROCESS_RUNNER (self));

  g_free (self->helpers_path);
  self->helpers_path = g_strdup (helpers_path);
}

SrtTestFlags
_srt_subprocess_runner_get_test_flags (SrtSubprocessRunner *self)
{
  g_return_val_if_fail (SRT_IS_SUBPROCESS_RUNNER (self), SRT_TEST_FLAGS_NONE);
  return self->test_flags;
}

void
_srt_subprocess_runner_set_test_flags (SrtSubprocessRunner *self,
                                       SrtTestFlags test_flags)
{
  g_return_if_fail (SRT_IS_SUBPROCESS_RUNNER (self));
  self->test_flags = test_flags;
}

/*
 * _srt_subprocess_runner_get_helper:
 * @runner: The execution environment
 * @multiarch: (nullable): A multiarch tuple like %SRT_ABI_I386 to prefix
 *  to the executable name, or %NULL
 * @base: (not nullable): Base name of the executable
 * @flags: Flags affecting how we set up the helper
 * @error: Used to raise an error if %NULL is returned
 *
 * Find a helper executable. We return an array of arguments so that the
 * helper can be wrapped by an "adverb" like `env`, `timeout` or a
 * specific `ld.so` implementation if required.
 *
 * Returns: (nullable) (element-type filename) (transfer container): The
 *  initial `argv` for the helper, with g_free() set as the free-function, and
 *  no %NULL terminator. Free with g_ptr_array_unref() or g_ptr_array_free().
 */
GPtrArray *
_srt_subprocess_runner_get_helper (SrtSubprocessRunner *self,
                                   const char *multiarch,
                                   const char *base,
                                   SrtHelperFlags flags,
                                   GError **error)
{
  const char *helpers_path;
  GPtrArray *argv = NULL;
  gchar *path;
  gchar *prefixed;

  g_return_val_if_fail (_srt_check_not_setuid (), NULL);
  g_return_val_if_fail (base != NULL, NULL);
  g_return_val_if_fail (error == NULL || *error == NULL, NULL);

  argv = g_ptr_array_new_with_free_func (g_free);

  if (self->can_use_waitid)
    {
      trace ("WNOWAIT is supported, no need to use timeout(1)");
    }
  else if (g_getenv ("SNAP_DESKTOP_RUNTIME") != NULL)
    {
      g_debug ("Working around https://github.com/canonical/steam-snap/issues/17 by not using timeout(1)");
    }
  else if (flags & SRT_HELPER_FLAGS_TIME_OUT)
    {
      g_ptr_array_add (argv, g_strdup ("timeout"));
      g_ptr_array_add (argv, g_strdup ("-s"));
      g_ptr_array_add (argv, g_strdup ("TERM"));

      /* Keep this in sync with _srt_subprocess_runner_spawn_sync() */
      if (self->test_flags & SRT_TEST_FLAGS_TIME_OUT_SOONER)
        {
          /* Speed up the failing case in automated testing */
          g_ptr_array_add (argv, g_strdup ("-k"));
          g_ptr_array_add (argv, g_strdup ("1"));
          g_ptr_array_add (argv, g_strdup ("1"));
        }
      else
        {
          /* Kill the helper (if still running) 3 seconds after the TERM
           * signal */
          g_ptr_array_add (argv, g_strdup ("-k"));
          g_ptr_array_add (argv, g_strdup ("3"));
          /* Send TERM signal after 10 seconds */
          g_ptr_array_add (argv, g_strdup ("10"));
        }
    }

  helpers_path = self->helpers_path;

  if (helpers_path == NULL)
    helpers_path = g_getenv ("SRT_HELPERS_PATH");

  if (helpers_path == NULL
      && _srt_find_myself (&helpers_path, error) == NULL)
    {
      g_ptr_array_unref (argv);
      return NULL;
    }

  /* Prefer a helper from ${SRT_HELPERS_PATH} or
   * ${libexecdir}/steam-runtime-tools-${_SRT_API_MAJOR}
   * if it exists */
  path = g_strdup_printf ("%s/%s%s%s",
                          helpers_path,
                          multiarch == NULL ? "" : multiarch,
                          multiarch == NULL ? "" : "-",
                          base);

  g_debug ("Looking for %s", path);

  if (g_file_test (path, G_FILE_TEST_IS_EXECUTABLE))
    {
      g_ptr_array_add (argv, g_steal_pointer (&path));
      return argv;
    }

  if ((flags & SRT_HELPER_FLAGS_SEARCH_PATH) == 0)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                   "%s not found", path);
      g_free (path);
      g_ptr_array_unref (argv);
      return NULL;
    }

  /* For helpers that are not part of steam-runtime-tools
   * (historically this included *-wflinfo), we fall back to searching $PATH */
  g_free (path);

  if (multiarch == NULL)
    prefixed = g_strdup (base);
  else
    prefixed = g_strdup_printf ("%s-%s", multiarch, base);

  g_ptr_array_add (argv, g_steal_pointer (&prefixed));
  return argv;
}

static SrtSubprocess *
_srt_subprocess_runner_spawn (SrtSubprocessRunner *self,
                              SrtHelperFlags flags,
                              const char * const *argv,
                              SrtSubprocessOutput stdout_mode,
                              SrtSubprocessOutput stderr_mode,
                              GError **error)
{
  g_autoptr(SrtSubprocess) subprocess = NULL;
  g_auto(GStrv) my_environ = NULL;
  GSpawnFlags spawn_flags = G_SPAWN_DO_NOT_REAP_CHILD;
  GPid child_pid = 0;
  glnx_autofd int stdout_fd = -1;
  glnx_autofd int stderr_fd = -1;
  int *stdout_fdp = NULL;
  int *stderr_fdp = NULL;
  unsigned sigterm_seconds = 0;
  unsigned sigkill_seconds = 0;

  if (flags & SRT_HELPER_FLAGS_LIBGL_VERBOSE)
    {
      if (my_environ == NULL)
        my_environ = g_strdupv (self->envp);

      my_environ = g_environ_setenv (my_environ, "LIBGL_DEBUG", "verbose", TRUE);
    }

  if (flags & SRT_HELPER_FLAGS_SEARCH_PATH)
    spawn_flags |= G_SPAWN_SEARCH_PATH;

  if ((flags & SRT_HELPER_FLAGS_TIME_OUT) == 0)
    {
      trace ("Unlimited timeout");
    }
  else if (self->can_use_waitid)
    {
      trace ("Implementing timeout with waitid()");

      /* Keep this in sync with _srt_subprocess_runner_get_helper() */
      if (self->test_flags & SRT_TEST_FLAGS_TIME_OUT_SOONER)
        {
          /* Speed up the failing case in automated testing */
          sigterm_seconds = sigkill_seconds = 1;
        }
      else
        {
          /* Send SIGTERM after 10 seconds. If still running 3 seconds later,
           * send SIGKILL */
          sigterm_seconds = 10;
          sigkill_seconds = 3;
        }
    }
  else
    {
      trace ("Implementing timeout with timeout(1)");
      /* timeout(1) produces shell-style exit statuses like 130 for SIGINT */
      flags |= SRT_HELPER_FLAGS_SHELL_EXIT_STATUS;
      /* We need to find timeout(1) in the PATH */
      spawn_flags |= G_SPAWN_SEARCH_PATH;
    }

  switch (stdout_mode)
    {
      case SRT_SUBPROCESS_OUTPUT_CAPTURE:
      case SRT_SUBPROCESS_OUTPUT_CAPTURE_DEBUG:
        stdout_fdp = &stdout_fd;
        break;

      case SRT_SUBPROCESS_OUTPUT_INHERIT:
        break;

      case SRT_SUBPROCESS_OUTPUT_SILENCE:
        spawn_flags |= G_SPAWN_STDOUT_TO_DEV_NULL;
        break;

      default:
        g_return_val_if_reached (NULL);
    }

  switch (stderr_mode)
    {
      case SRT_SUBPROCESS_OUTPUT_CAPTURE:
      case SRT_SUBPROCESS_OUTPUT_CAPTURE_DEBUG:
        stderr_fdp = &stderr_fd;
        break;

      case SRT_SUBPROCESS_OUTPUT_INHERIT:
        break;

      case SRT_SUBPROCESS_OUTPUT_SILENCE:
        spawn_flags |= G_SPAWN_STDERR_TO_DEV_NULL;
        break;

      default:
        g_return_val_if_reached (NULL);
    }

  g_debug ("Running subprocess: %s [ARGS...]", (char *) argv[0]);

  if (!g_spawn_async_with_pipes (NULL,        /* working directory */
                                 (gchar **) argv,
                                 my_environ != NULL ? my_environ : self->envp,
                                 spawn_flags,
                                 _srt_child_setup_unblock_signals,
                                 NULL,        /* user data */
                                 &child_pid,
                                 NULL,
                                 stdout_fdp,
                                 stderr_fdp,
                                 error))
    return FALSE;

  subprocess = g_object_new (SRT_TYPE_SUBPROCESS, NULL);
  _srt_subprocess_setup_take (subprocess, child_pid, flags,
                              stdout_mode, glnx_steal_fd (&stdout_fd),
                              stderr_mode, glnx_steal_fd (&stderr_fd),
                              sigterm_seconds,
                              sigkill_seconds);

  return g_steal_pointer (&subprocess);
}

SrtSubprocess *
_srt_subprocess_runner_spawn_sync (SrtSubprocessRunner *self,
                                   SrtHelperFlags flags,
                                   const char * const *argv,
                                   SrtSubprocessOutput stdout_mode,
                                   SrtSubprocessOutput stderr_mode,
                                   GError **error)
{
  g_autoptr(GMainContext) context = g_main_context_new ();
  g_autoptr(SrtSubprocess) subprocess = NULL;

  g_main_context_push_thread_default (context);
    {
      subprocess = _srt_subprocess_runner_spawn (self, flags, argv,
                                                 stdout_mode, stderr_mode,
                                                 error);

      if (subprocess == NULL)
        goto out;

      /* This is basically g_subprocess_communicate() and g_subprocess_wait()
       * in one loop */
      while (!subprocess->exited
             || subprocess->stdout_source != NULL
             || subprocess->stderr_source != NULL)
        g_main_context_iteration (context, TRUE);
    }
out:
  g_main_context_pop_thread_default (context);
  return g_steal_pointer (&subprocess);
}
