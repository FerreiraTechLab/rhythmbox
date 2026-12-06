/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef RB_PLUGIN_CONFIGURABLE_H
#define RB_PLUGIN_CONFIGURABLE_H

#include <gtk/gtk.h>

G_BEGIN_DECLS

#define RB_TYPE_PLUGIN_CONFIGURABLE (rb_plugin_configurable_get_type ())
G_DECLARE_INTERFACE (RBPluginConfigurable, rb_plugin_configurable, RB, PLUGIN_CONFIGURABLE, GObject)

struct _RBPluginConfigurableInterface
{
	GTypeInterface parent_iface;

	GtkWidget *(*create_configure_widget) (RBPluginConfigurable *configurable);
};

GtkWidget *rb_plugin_configurable_create_configure_widget (RBPluginConfigurable *configurable);

G_END_DECLS

#endif
