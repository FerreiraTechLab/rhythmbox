/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "rb-plugin-configurable.h"

G_DEFINE_INTERFACE (RBPluginConfigurable, rb_plugin_configurable, G_TYPE_OBJECT)

static void
rb_plugin_configurable_default_init (RBPluginConfigurableInterface *iface)
{
}

/**
 * rb_plugin_configurable_create_configure_widget:
 * @configurable: the plugin's configuration extension
 *
 * Creates the contents of a plugin's configuration window.
 *
 * Returns: (transfer full) (nullable): the unparented configuration widget
 */
GtkWidget *
rb_plugin_configurable_create_configure_widget (RBPluginConfigurable *configurable)
{
	RBPluginConfigurableInterface *iface;

	g_return_val_if_fail (RB_IS_PLUGIN_CONFIGURABLE (configurable), NULL);
	iface = RB_PLUGIN_CONFIGURABLE_GET_IFACE (configurable);

	return iface->create_configure_widget != NULL ? iface->create_configure_widget (configurable) : NULL;
}
