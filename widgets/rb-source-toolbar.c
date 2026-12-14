/* -*- Mode: C; tab-width: 8; indent-tabs-mode: t; c-basic-offset: 8 -*-
 *
 *  Copyright (C) 2011 Jonathan Matthew <jonathan@d14n.org>
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  The Rhythmbox authors hereby grant permission for non-GPL compatible
 *  GStreamer plugins to be used and distributed together with GStreamer
 *  and Rhythmbox. This permission is above and beyond the permissions granted
 *  by the GPL license by which Rhythmbox is covered. If you modify this code
 *  you may extend this exception to your version of the code, but you are not
 *  obligated to do so. If you do not wish to do so, delete this exception
 *  statement from your version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301  USA.
 *
 */

#include <config.h>

#include <widgets/rb-source-toolbar.h>
#include <widgets/rb-button-bar.h>
#include <lib/rb-util.h>

static void rb_source_toolbar_class_init (RBSourceToolbarClass *klass);
static void rb_source_toolbar_init (RBSourceToolbar *toolbar);

struct _RBSourceToolbarPrivate
{
#if GTK_MAJOR_VERSION < 4
	GtkAccelGroup *accel_group;
#endif
	RBDisplayPage *page;
	RBSearchEntry *search_entry;
	GtkWidget *search_popup;
	GtkWidget *button_bar;
#if GTK_MAJOR_VERSION >= 4
	GtkWidget *flow;
	GtkWidget *end_box;
#endif
	char *popup_path;

	/* search state */
	int search_value;
	gulong search_change_cb_id;
	RBSourceSearch *active_search;
	char *search_text;

	GAction *search_action;
};

G_DEFINE_TYPE (RBSourceToolbar, rb_source_toolbar, GTK_TYPE_GRID)

/**
 * SECTION:rbsourcetoolbar
 * @short_description: toolbar+search entry for sources
 *
 * This class combines a toolbar for custom source actions with a
 * search entry.  The toolbar content is specified using a UI path.
 * The #RBSourceToolbar takes care of preserving search state when
 * the selected page changes, and performs searches when the user
 * selects a new search type or changes the search text.
 */

enum
{
	PROP_0,
	PROP_PAGE,
#if GTK_MAJOR_VERSION < 4
	PROP_ACCEL_GROUP,
#endif
};

static void
source_selected_cb (GObject *object, GParamSpec *pspec, RBSourceToolbar *toolbar)
{
	gboolean selected;

	g_object_get (object, "selected", &selected, NULL);

#if GTK_MAJOR_VERSION >= 4
	if (toolbar->priv->search_entry != NULL)
		rb_search_entry_set_mnemonic (toolbar->priv->search_entry, selected);
	if (toolbar->priv->button_bar != NULL)
		rb_button_bar_set_shortcuts_enabled (RB_BUTTON_BAR (toolbar->priv->button_bar), selected);
#else
	if (selected) {
		if (toolbar->priv->search_entry != NULL) {
			rb_search_entry_set_mnemonic (toolbar->priv->search_entry, TRUE);

			gtk_widget_add_accelerator (GTK_WIDGET (toolbar->priv->search_entry),
						    "grab-focus",
						    toolbar->priv->accel_group,
						    gdk_unicode_to_keyval ('f'),
						    GDK_CONTROL_MASK,
						    0);
		}

		if (toolbar->priv->button_bar != NULL) {
			rb_button_bar_add_accelerators (RB_BUTTON_BAR (toolbar->priv->button_bar),
							toolbar->priv->accel_group);
		}
	} else {
		if (toolbar->priv->search_entry != NULL) {
			rb_search_entry_set_mnemonic (toolbar->priv->search_entry, FALSE);

			gtk_widget_remove_accelerator (GTK_WIDGET (toolbar->priv->search_entry),
						       toolbar->priv->accel_group,
						       gdk_unicode_to_keyval ('f'),
						       GDK_CONTROL_MASK);
		}

		if (toolbar->priv->button_bar != NULL) {
			rb_button_bar_remove_accelerators (RB_BUTTON_BAR (toolbar->priv->button_bar),
							   toolbar->priv->accel_group);
		}
	}
#endif
}

static void
search_cb (RBSearchEntry *search_entry, const char *text, RBSourceToolbar *toolbar)
{
	g_return_if_fail (RB_IS_SOURCE (toolbar->priv->page));

	rb_source_search (RB_SOURCE (toolbar->priv->page), toolbar->priv->active_search, toolbar->priv->search_text, text);

	g_free (toolbar->priv->search_text);
	toolbar->priv->search_text = NULL;
	if (text != NULL) {
		toolbar->priv->search_text = g_strdup (text);
	}
}

static void
show_popup_cb (RBSearchEntry *search_entry, RBSourceToolbar *toolbar)
{
#if GTK_MAJOR_VERSION >= 4
	gtk_popover_popup (GTK_POPOVER (toolbar->priv->search_popup));
#else
	gtk_menu_popup (GTK_MENU (toolbar->priv->search_popup),
			NULL, NULL, NULL, NULL, 3,
			gtk_get_current_event_time ());
#endif
}


static void
impl_finalize (GObject *object)
{
	RBSourceToolbar *toolbar = RB_SOURCE_TOOLBAR (object);

	g_free (toolbar->priv->search_text);
	g_free (toolbar->priv->popup_path);

	G_OBJECT_CLASS (rb_source_toolbar_parent_class)->finalize (object);
}

static void
impl_dispose (GObject *object)
{
	RBSourceToolbar *toolbar = RB_SOURCE_TOOLBAR (object);

#if GTK_MAJOR_VERSION >= 4
	if (toolbar->priv->search_popup != NULL) {
		gtk_widget_unparent (toolbar->priv->search_popup);
		toolbar->priv->search_popup = NULL;
	}
#else
	g_clear_object (&toolbar->priv->accel_group);
	g_clear_object (&toolbar->priv->search_popup);
#endif
	g_clear_object (&toolbar->priv->search_action);

	G_OBJECT_CLASS (rb_source_toolbar_parent_class)->dispose (object);
}

static void
impl_constructed (GObject *object)
{
	RBSourceToolbar *toolbar;
#if GTK_MAJOR_VERSION < 4
	GtkWidget *blank;
#endif
	GMenuModel *toolbar_menu;

	RB_CHAIN_GOBJECT_METHOD (rb_source_toolbar_parent_class, constructed, object);

	toolbar = RB_SOURCE_TOOLBAR (object);
#if GTK_MAJOR_VERSION >= 4
	gtk_widget_add_css_class (GTK_WIDGET (toolbar), "source-toolbar");
	toolbar->priv->flow = gtk_flow_box_new ();
	gtk_flow_box_set_selection_mode (GTK_FLOW_BOX (toolbar->priv->flow), GTK_SELECTION_NONE);
	gtk_flow_box_set_min_children_per_line (GTK_FLOW_BOX (toolbar->priv->flow), 1);
	gtk_flow_box_set_max_children_per_line (GTK_FLOW_BOX (toolbar->priv->flow), 2);
	gtk_flow_box_set_column_spacing (GTK_FLOW_BOX (toolbar->priv->flow), 8);
	gtk_flow_box_set_row_spacing (GTK_FLOW_BOX (toolbar->priv->flow), 4);
	gtk_widget_set_hexpand (toolbar->priv->flow, TRUE);
	gtk_grid_attach (GTK_GRID (toolbar), toolbar->priv->flow, 0, 0, 1, 1);
#endif

	g_object_get (toolbar->priv->page,
		      "toolbar-menu", &toolbar_menu,
		      NULL);
	if (toolbar_menu != NULL) {
		toolbar->priv->button_bar = rb_button_bar_new (toolbar_menu, G_OBJECT (toolbar->priv->page));
#if GTK_MAJOR_VERSION >= 4
		{
			/* scrolls sideways instead of setting the window's minimum width */
			GtkWidget *scroll = gtk_scrolled_window_new ();

			gtk_widget_add_css_class (scroll, "button-bar-scroll");
			gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroll), GTK_POLICY_AUTOMATIC, GTK_POLICY_NEVER);
			gtk_scrolled_window_set_propagate_natural_width (GTK_SCROLLED_WINDOW (scroll), TRUE);
			gtk_scrolled_window_set_propagate_natural_height (GTK_SCROLLED_WINDOW (scroll), TRUE);
			gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scroll), toolbar->priv->button_bar);
			gtk_flow_box_append (GTK_FLOW_BOX (toolbar->priv->flow), scroll);
		}
#else
		gtk_widget_show_all (toolbar->priv->button_bar);
		gtk_grid_attach (GTK_GRID (toolbar), toolbar->priv->button_bar, 0, 0, 2 ,1);
#endif
		g_object_unref (toolbar_menu);
#if GTK_MAJOR_VERSION < 4
	} else {
		blank = gtk_toolbar_new ();
		gtk_toolbar_set_style (GTK_TOOLBAR (blank), GTK_TOOLBAR_TEXT);
		gtk_widget_set_hexpand (blank, TRUE);
		gtk_grid_attach (GTK_GRID (toolbar), blank, 0, 0, 2 ,1);
#endif
	}

	/* search entry gets created later if required */

	g_signal_connect_object (toolbar->priv->page, "notify::selected", G_CALLBACK (source_selected_cb), toolbar, 0);
#if GTK_MAJOR_VERSION >= 4
	source_selected_cb (G_OBJECT (toolbar->priv->page), NULL, toolbar);
#endif
}

static void
impl_get_property (GObject *object, guint prop_id, GValue *value, GParamSpec *pspec)
{
	RBSourceToolbar *toolbar = RB_SOURCE_TOOLBAR (object);

	switch (prop_id) {
	case PROP_PAGE:
		g_value_set_object (value, toolbar->priv->page);
		break;
#if GTK_MAJOR_VERSION < 4
	case PROP_ACCEL_GROUP:
		g_value_set_object (value, toolbar->priv->accel_group);
		break;
#endif
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
impl_set_property (GObject *object, guint prop_id, const GValue *value, GParamSpec *pspec)
{
	RBSourceToolbar *toolbar = RB_SOURCE_TOOLBAR (object);

	switch (prop_id) {
	case PROP_PAGE:
		toolbar->priv->page = g_value_get_object (value);	/* don't take a ref */
		break;
#if GTK_MAJOR_VERSION < 4
	case PROP_ACCEL_GROUP:
		toolbar->priv->accel_group = g_value_dup_object (value);
		break;
#endif
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
rb_source_toolbar_init (RBSourceToolbar *toolbar)
{
	toolbar->priv = G_TYPE_INSTANCE_GET_PRIVATE (toolbar, RB_TYPE_SOURCE_TOOLBAR, RBSourceToolbarPrivate);

	toolbar->priv->search_value = -1;
}

static void
rb_source_toolbar_class_init (RBSourceToolbarClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->constructed = impl_constructed;
	object_class->dispose = impl_dispose;
	object_class->finalize = impl_finalize;
	object_class->set_property = impl_set_property;
	object_class->get_property = impl_get_property;

	/**
	 * RBSourceToolbar:page:
	 *
	 * The #RBDisplayPage the toolbar is associated with
	 */
	g_object_class_install_property (object_class,
					 PROP_PAGE,
					 g_param_spec_object ("page",
							      "page",
							      "RBDisplayPage instance",
							      RB_TYPE_DISPLAY_PAGE,
							      G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY));
#if GTK_MAJOR_VERSION < 4
	/**
	 * RBSourceToolbar:accel-group:
	 *
	 * The #GtkAccelGroup to add accelerators to
	 */
	g_object_class_install_property (object_class,
					 PROP_ACCEL_GROUP,
					 g_param_spec_object ("accel-group",
							      "accel group",
							      "GtkAccelGroup instance",
							      GTK_TYPE_ACCEL_GROUP,
							      G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY));
#endif
	g_type_class_add_private (klass, sizeof (RBSourceToolbarPrivate));
}

/**
 * rb_source_toolbar_new:
 * @page: a #RBDisplayPage
 * @accel_group: a #GtkAccelGroup to add accelerators to
 *
 * Creates a new source toolbar for @page.  The toolbar does not
 * initially include a search entry.  Call #rb_source_toolbar_add_search_entry
 * to add one.  The toolbar content comes from the @RBSource:toolbar-menu property.
 *
 * Return value: the #RBSourceToolbar
 */
RBSourceToolbar *
#if GTK_MAJOR_VERSION >= 4
rb_source_toolbar_new (RBDisplayPage *page)
#else
rb_source_toolbar_new (RBDisplayPage *page, GtkAccelGroup *accel_group)
#endif
{
	GObject *object;
	object = g_object_new (RB_TYPE_SOURCE_TOOLBAR,
			       "page", page,
#if GTK_MAJOR_VERSION < 4
			       "accel-group", accel_group,
			       "column-homogeneous", TRUE,
#endif
			       "column-spacing", 6,
			       "row-spacing", 6,
			       "row-homogeneous", TRUE,
			       "margin-start", 6,
			       "margin-end", 6,
			       NULL);
	return RB_SOURCE_TOOLBAR (object);
}

static void
search_state_notify_cb (GObject *action, GParamSpec *pspec, RBSourceToolbar *toolbar)
{
	GVariant *state;

	/* get search for current state */
	state = g_action_get_state (G_ACTION (action));
	toolbar->priv->active_search = rb_source_search_get_by_name (g_variant_get_string (state, NULL));
	g_variant_unref (state);

	if (toolbar->priv->search_text != NULL) {
		rb_source_search (RB_SOURCE (toolbar->priv->page), toolbar->priv->active_search, NULL, toolbar->priv->search_text);
	}

	if (toolbar->priv->active_search != NULL) {
		rb_search_entry_set_placeholder (toolbar->priv->search_entry, rb_source_search_get_description (toolbar->priv->active_search));
	} else {
		rb_search_entry_set_placeholder (toolbar->priv->search_entry, NULL);	/* ? */
	}
}

#if GTK_MAJOR_VERSION >= 4
static gboolean
focus_toolbar_search (GtkWidget *widget, GVariant *args, gpointer data)
{
	RBSourceToolbar *toolbar = RB_SOURCE_TOOLBAR (widget);
	gboolean selected;

	g_object_get (toolbar->priv->page, "selected", &selected, NULL);
	return selected && gtk_widget_grab_focus (GTK_WIDGET (toolbar->priv->search_entry));
}
#endif

#if GTK_MAJOR_VERSION >= 4
/* the search entry and any extra widgets share one flow box child,
 * so they wrap to the next line together when space runs out.
 */
static GtkWidget *
get_end_box (RBSourceToolbar *toolbar)
{
	if (toolbar->priv->end_box == NULL) {
		toolbar->priv->end_box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
		gtk_widget_set_hexpand (toolbar->priv->end_box, TRUE);
		gtk_widget_set_halign (toolbar->priv->end_box, GTK_ALIGN_END);
		gtk_widget_set_valign (toolbar->priv->end_box, GTK_ALIGN_CENTER);
		gtk_flow_box_append (GTK_FLOW_BOX (toolbar->priv->flow), toolbar->priv->end_box);
	}
	return toolbar->priv->end_box;
}

static GtkWidget *
find_bound_button (GtkWidget *widget, const char *key, const char *name)
{
	GtkWidget *child;

	if (g_strcmp0 (g_object_get_data (G_OBJECT (widget), key), name) == 0)
		return widget;

	for (child = gtk_widget_get_first_child (widget); child != NULL; child = gtk_widget_get_next_sibling (child)) {
		GtkWidget *found = find_bound_button (child, key, name);
		if (found != NULL)
			return found;
	}
	return NULL;
}

GtkWidget *
rb_source_toolbar_find_bound_button (RBSourceToolbar *toolbar, const char *key, const char *name)
{
	if (toolbar->priv->button_bar == NULL)
		return NULL;
	return find_bound_button (toolbar->priv->button_bar, key, name);
}

/**
 * rb_source_toolbar_add_end_widget:
 * @toolbar: a #RBSourceToolbar
 * @widget: the widget to add
 *
 * Adds a widget at the end of the toolbar, after the search entry.
 */
void
rb_source_toolbar_add_end_widget (RBSourceToolbar *toolbar, GtkWidget *widget)
{
	gtk_box_append (GTK_BOX (get_end_box (toolbar)), widget);
}

void
rb_source_toolbar_add_view_switcher (RBSourceToolbar *toolbar,
				    GtkStack *stack,
				    GtkStackPage *grid,
				    GtkStackPage *list)
{
	GtkWidget *switcher = gtk_stack_switcher_new ();

	gtk_stack_page_set_icon_name (grid, "view-grid-symbolic");
	gtk_stack_page_set_icon_name (list, "view-list-symbolic");
	gtk_stack_switcher_set_stack (GTK_STACK_SWITCHER (switcher), stack);
	gtk_widget_add_css_class (switcher, "linked");
	gtk_widget_add_css_class (switcher, "view-switcher");
	gtk_widget_set_valign (switcher, GTK_ALIGN_CENTER);
	rb_source_toolbar_add_end_widget (toolbar, switcher);
}
#endif

static void
add_search_entry (RBSourceToolbar *toolbar, gboolean menu)
{
	g_assert (toolbar->priv->search_entry == NULL);

	toolbar->priv->search_entry = rb_search_entry_new (menu);
#if GTK_MAJOR_VERSION >= 4
	gtk_box_prepend (GTK_BOX (get_end_box (toolbar)), GTK_WIDGET (toolbar->priv->search_entry));
#else
	gtk_grid_attach (GTK_GRID (toolbar), GTK_WIDGET (toolbar->priv->search_entry), 2, 0, 1, 1);
#endif

	g_signal_connect (toolbar->priv->search_entry, "search", G_CALLBACK (search_cb), toolbar);
#if GTK_MAJOR_VERSION >= 4
	{
		GtkShortcutController *controller = GTK_SHORTCUT_CONTROLLER (gtk_shortcut_controller_new ());
		GtkShortcut *shortcut = gtk_shortcut_new (gtk_keyval_trigger_new (GDK_KEY_f, GDK_CONTROL_MASK),
							 gtk_callback_action_new (focus_toolbar_search, NULL, NULL));

		gtk_shortcut_controller_set_scope (controller, GTK_SHORTCUT_SCOPE_GLOBAL);
		gtk_shortcut_controller_add_shortcut (controller, shortcut);
		gtk_widget_add_controller (GTK_WIDGET (toolbar), GTK_EVENT_CONTROLLER (controller));
	}
	source_selected_cb (G_OBJECT (toolbar->priv->page), NULL, toolbar);
#endif
}

/**
 * rb_source_toolbar_add_search_entry_menu:
 * @toolbar: a #RBSourceToolbar
 * @search_menu: a #GMenu containing search items
 * @search_action: the #GAction for search state
 *
 * Adds a search entry to the toolbar.
 */
void
rb_source_toolbar_add_search_entry_menu (RBSourceToolbar *toolbar, GMenuModel *search_menu, GAction *search_action)
{
	g_return_if_fail (search_menu != NULL);
	g_return_if_fail (search_action != NULL);

	add_search_entry (toolbar, TRUE);

#if GTK_MAJOR_VERSION >= 4
	toolbar->priv->search_popup = gtk_popover_menu_new_from_model (search_menu);
	gtk_widget_set_parent (toolbar->priv->search_popup, GTK_WIDGET (toolbar->priv->search_entry));
#else
	toolbar->priv->search_popup = gtk_menu_new_from_model (search_menu);
	gtk_menu_attach_to_widget (GTK_MENU (toolbar->priv->search_popup), GTK_WIDGET (toolbar), NULL);
	g_object_ref_sink (toolbar->priv->search_popup);
#endif
	toolbar->priv->search_action = g_object_ref (search_action);

	g_signal_connect (toolbar->priv->search_entry, "show-popup", G_CALLBACK (show_popup_cb), toolbar);
	g_signal_connect_object (toolbar->priv->search_action, "notify::state", G_CALLBACK (search_state_notify_cb), toolbar, 0);
	search_state_notify_cb (G_OBJECT (toolbar->priv->search_action), NULL, toolbar);
}

/**
 * rb_source_toolbar_add_search_entry:
 * @toolbar: a #RBSourceToolbar
 * @placeholder: the placeholder text for the search entry (or NULL)
 *
 * Adds a search entry with no search type menu.
 */
void
rb_source_toolbar_add_search_entry (RBSourceToolbar *toolbar, const char *placeholder)
{
	add_search_entry (toolbar, FALSE);
	rb_search_entry_set_placeholder (toolbar->priv->search_entry, placeholder);
}

/**
 * rb_source_toolbar_clear_search_entry:
 * @toolbar: a #RBSourceToolbar
 *
 * Clears the search entry text.  Call this from RBSource:reset_filters.
 */
void
rb_source_toolbar_clear_search_entry (RBSourceToolbar *toolbar)
{
	g_assert (toolbar->priv->search_entry != NULL);
	rb_search_entry_clear (toolbar->priv->search_entry);
	g_free (toolbar->priv->search_text);
	toolbar->priv->search_text = NULL;
}
