/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef RB_PLUGIN_CONFIGURE_COMPAT_H
#define RB_PLUGIN_CONFIGURE_COMPAT_H

#include <gtk/gtk.h>

#if GTK_MAJOR_VERSION >= 4
#include "rb-plugin-configurable.h"
#define PLUGIN_CONFIGURABLE_TYPE RB_TYPE_PLUGIN_CONFIGURABLE
typedef RBPluginConfigurable PluginConfigurable;
typedef RBPluginConfigurableInterface PluginConfigurableInterface;
#else
#include <libpeas-gtk/peas-gtk.h>
#define PLUGIN_CONFIGURABLE_TYPE PEAS_GTK_TYPE_CONFIGURABLE
typedef PeasGtkConfigurable PluginConfigurable;
typedef PeasGtkConfigurableInterface PluginConfigurableInterface;
#endif

#endif
