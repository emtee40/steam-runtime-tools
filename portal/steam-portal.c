/*
 * Copyright © 2022 Collabora Ltd.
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

#include <sys/prctl.h>

#include <libglnx.h>

#include <gio/gio.h>

#include <steam-runtime-tools/steam-runtime-tools.h>

#include "steam-runtime-tools/glib-backports-internal.h"
#include "steam-runtime-tools/log-internal.h"
#include "steam-runtime-tools/utils-internal.h"

#include "portal1.h"

#define PORTAL_BUS_NAME "org.freedesktop.portal.Steam"
#define PORTAL_PATH "/com/valvesoftware/Steam/Portal1"

static gboolean exit_with_parent = FALSE;
static gboolean replace = FALSE;

static GOptionEntry entries[] =
{
  { "exit-with-parent", '\0', G_OPTION_FLAG_NONE, G_OPTION_ARG_NONE,
    &exit_with_parent,
    "Exit immediately when the parent process does", NULL },
  { "replace", 'r', G_OPTION_FLAG_NONE, G_OPTION_ARG_NONE, &replace,
    "Replace an existing instance", NULL },
  G_OPTION_ENTRY_NULL
};

typedef struct
{
  GError *error;
  SteamPortal1 *skeleton;
  gboolean got_bus;
  gboolean got_name;
  gboolean exiting;
} PortalData;

static gboolean
handle_open_keyboard_cb (SteamPortal1 *skeleton,
                         GDBusMethodInvocation *invocation)
{
  static const char *url = "steam://open/keyboard";
  g_autoptr(GError) error = NULL;

  if (!_srt_steam_command_via_pipe ((const gchar **) &url, 1, &error))
    {
      g_warning ("%s", error->message);
      g_dbus_method_invocation_return_gerror (invocation, error);
      return G_DBUS_METHOD_INVOCATION_HANDLED;
    }

  steam_portal1_complete_open_keyboard (skeleton, invocation);
  return G_DBUS_METHOD_INVOCATION_HANDLED;
}

static void
bus_acquired_cb (GDBusConnection *connection,
                 const char *name,
                 gpointer user_data)
{
  PortalData *data = user_data;

  data->got_bus = TRUE;
  data->skeleton = steam_portal1_skeleton_new ();
  steam_portal1_set_version (data->skeleton, 0);
  g_signal_connect (data->skeleton, "handle-open-keyboard",
                    G_CALLBACK (handle_open_keyboard_cb), NULL);

  g_dbus_interface_skeleton_export (G_DBUS_INTERFACE_SKELETON (data->skeleton),
                                    connection,
                                    PORTAL_PATH,
                                    &data->error);
}

static void
name_acquired_cb (GDBusConnection *connection,
                  const char *name,
                  gpointer user_data)
{
  PortalData *data = user_data;

  data->got_name = TRUE;
}

static void
name_lost_cb (GDBusConnection *connection,
              const char *name,
              gpointer user_data)
{
  PortalData *data = user_data;

  if (data->error == NULL && !data->got_bus)
    g_set_error (&data->error, G_IO_ERROR, G_IO_ERROR_FAILED,
                 "Unable to connect to D-Bus");

  if (data->error == NULL && !data->got_name)
    g_set_error (&data->error, G_IO_ERROR, G_IO_ERROR_FAILED,
                 "Unable to acquire bus name %s", name);

  data->exiting = TRUE;
}

static gboolean
run (int argc,
     char **argv,
     GError **error)
{
  g_autoptr(GOptionContext) context = NULL;
  GBusNameOwnerFlags own_flags = G_BUS_NAME_OWNER_FLAGS_ALLOW_REPLACEMENT;
  guint own_id;
  gboolean ret = FALSE;
  PortalData data = { NULL };

  context = g_option_context_new (" - bridge between D-Bus and Steam");
  g_option_context_add_main_entries (context, entries, NULL);

  if (!g_option_context_parse (context, &argc, &argv, error))
    return FALSE;

  if (exit_with_parent)
    {
      if (prctl (PR_SET_PDEATHSIG, SIGTERM, 0, 0, 0) != 0)
        {
          g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno),
                       "Failed to set up parent-death signal: %s",
                       g_strerror (errno));
          return FALSE;
        }
    }

  if (replace)
    own_flags |= G_BUS_NAME_OWNER_FLAGS_REPLACE;

  own_id = g_bus_own_name (G_BUS_TYPE_SESSION,
                           PORTAL_BUS_NAME,
                           own_flags,
                           bus_acquired_cb,
                           name_acquired_cb,
                           name_lost_cb,
                           &data,
                           NULL);

  while (!data.exiting && data.error == NULL)
    g_main_context_iteration (NULL, TRUE);

  if (data.error != NULL)
    g_propagate_error (error, g_steal_pointer (&data.error));
  else
    ret = TRUE;

  g_bus_unown_name (own_id);
  return ret;
}

int
main (int argc,
      char **argv)
{
  g_autoptr(GError) error = NULL;

  _srt_util_set_up_logging ("steam-portal");

  if (!run (argc, argv, &error))
    {
      g_printerr ("%s: %s\n", g_get_prgname (), error->message);

      if (error->domain == G_OPTION_ERROR)
        return 2;
      else
        return 1;
    }

  return 0;
}
