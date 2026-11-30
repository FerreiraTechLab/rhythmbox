/* -*- Mode: C; tab-width: 8; indent-tabs-mode: t; c-basic-offset: 8 -*- */
/* rbcellrendererpixbuf.c
 *
 * Copyright (C) 2000  Red Hat, Inc.,  Jonathan Blandford <jrb@redhat.com>
 * Copyright (C) 2002  Jorn Baayen <jorn@nl.linux.org>
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public
 * License along with this library; if not, write to the
 * Free Software Foundation, Inc., 51 Franklin St, Fifth Floor,
 * Boston, MA 02110-1301  USA.
 */

#include <config.h>

#include <stdlib.h>
#include <glib/gi18n.h>
#include <gtk/gtk.h>

#include "rb-cell-renderer-pixbuf.h"
#include "rb-cut-and-paste-code.h"

static void rb_cell_renderer_pixbuf_init       (RBCellRendererPixbuf      *celltext);
static void rb_cell_renderer_pixbuf_class_init (RBCellRendererPixbufClass *class);
static gboolean rb_cell_renderer_pixbuf_activate (GtkCellRenderer     *cell,
						  GdkEvent            *event,
						  GtkWidget           *widget,
						  const gchar         *path,
						  const GdkRectangle  *background_area,
						  const GdkRectangle  *cell_area,
						  GtkCellRendererState flags);

enum
{
	PIXBUF_CLICKED,
	LAST_SIGNAL
};

#if GTK_MAJOR_VERSION >= 4
G_DEFINE_TYPE (RBCellRendererPixbuf, rb_cell_renderer_pixbuf, GTK_TYPE_CELL_RENDERER)
#else
G_DEFINE_TYPE (RBCellRendererPixbuf, rb_cell_renderer_pixbuf, GTK_TYPE_CELL_RENDERER_PIXBUF)
#endif

/**
 * SECTION:rbcellrendererpixbuf
 * @short_description: #GtkCellRenderer for displaying pixbufs in tree views
 *
 * This is similar to #GtkCellRendererPixbuf, except that it also emits a signal
 * when the pixbuf is clicked on, and it can only use pixbuf objects.
 */

static guint rb_cell_renderer_pixbuf_signals [LAST_SIGNAL] = { 0 };

#if GTK_MAJOR_VERSION >= 4
enum {
	PROP_0,
	PROP_ICON_NAME
};

static void
rb_cell_renderer_pixbuf_set_property (GObject *object, guint prop_id, const GValue *value, GParamSpec *pspec)
{
	RBCellRendererPixbuf *renderer = RB_CELL_RENDERER_PIXBUF (object);

	if (prop_id == PROP_ICON_NAME)
		g_object_set_property (G_OBJECT (renderer->icon_renderer), "icon-name", value);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
rb_cell_renderer_pixbuf_get_property (GObject *object, guint prop_id, GValue *value, GParamSpec *pspec)
{
	RBCellRendererPixbuf *renderer = RB_CELL_RENDERER_PIXBUF (object);

	if (prop_id == PROP_ICON_NAME)
		g_object_get_property (G_OBJECT (renderer->icon_renderer), "icon-name", value);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
rb_cell_renderer_pixbuf_dispose (GObject *object)
{
	RBCellRendererPixbuf *renderer = RB_CELL_RENDERER_PIXBUF (object);

	g_clear_object (&renderer->icon_renderer);
	G_OBJECT_CLASS (rb_cell_renderer_pixbuf_parent_class)->dispose (object);
}

static void
rb_cell_renderer_pixbuf_get_width (GtkCellRenderer *cell, GtkWidget *widget, int *minimum, int *natural)
{
	gtk_cell_renderer_get_preferred_width (RB_CELL_RENDERER_PIXBUF (cell)->icon_renderer, widget, minimum, natural);
}

static void
rb_cell_renderer_pixbuf_get_height (GtkCellRenderer *cell, GtkWidget *widget, int *minimum, int *natural)
{
	gtk_cell_renderer_get_preferred_height (RB_CELL_RENDERER_PIXBUF (cell)->icon_renderer, widget, minimum, natural);
}

static void
rb_cell_renderer_pixbuf_snapshot (GtkCellRenderer *cell, GtkSnapshot *snapshot, GtkWidget *widget,
				 const GdkRectangle *background_area, const GdkRectangle *cell_area,
				 GtkCellRendererState flags)
{
	gtk_cell_renderer_snapshot (RB_CELL_RENDERER_PIXBUF (cell)->icon_renderer, snapshot, widget,
				    background_area, cell_area, flags);
}
#endif

static void
rb_cell_renderer_pixbuf_init (RBCellRendererPixbuf *cellpixbuf)
{
#if GTK_MAJOR_VERSION >= 4
	cellpixbuf->icon_renderer = g_object_ref_sink (gtk_cell_renderer_pixbuf_new ());
#endif
	/* set the renderer able to be activated */
	g_object_set (cellpixbuf,
		      "mode", GTK_CELL_RENDERER_MODE_ACTIVATABLE,
		      NULL);
}

static void
rb_cell_renderer_pixbuf_class_init (RBCellRendererPixbufClass *class)
{
	GObjectClass *object_class = G_OBJECT_CLASS (class);
	GtkCellRendererClass *cell_class = GTK_CELL_RENDERER_CLASS (class);

	cell_class->activate = rb_cell_renderer_pixbuf_activate;
#if GTK_MAJOR_VERSION >= 4
	object_class->set_property = rb_cell_renderer_pixbuf_set_property;
	object_class->get_property = rb_cell_renderer_pixbuf_get_property;
	object_class->dispose = rb_cell_renderer_pixbuf_dispose;
	cell_class->get_preferred_width = rb_cell_renderer_pixbuf_get_width;
	cell_class->get_preferred_height = rb_cell_renderer_pixbuf_get_height;
	cell_class->snapshot = rb_cell_renderer_pixbuf_snapshot;

	g_object_class_install_property (object_class, PROP_ICON_NAME,
		g_param_spec_string ("icon-name", "Icon name", "Name of the icon to render", NULL,
				     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
#endif

	/**
	 * RBCellRendererPixbuf::pixbuf-clicked:
	 * @renderer: the #RBCellRendererPixbuf
	 * @path: the path string of the row that was clicked
	 *
	 * Emitted when the user clicks on the pixbuf cell.
	 */
	rb_cell_renderer_pixbuf_signals[PIXBUF_CLICKED] =
		g_signal_new ("pixbuf-clicked",
			      G_OBJECT_CLASS_TYPE (object_class),
			      G_SIGNAL_RUN_FIRST,
			      G_STRUCT_OFFSET (RBCellRendererPixbufClass, pixbuf_clicked),
			      NULL, NULL,
			      NULL,
			      G_TYPE_NONE,
			      1,
			      G_TYPE_STRING);
}

/**
 * rb_cell_renderer_pixbuf_new:
 *
 * Creates a new #RBCellRendererPixbuf.
 *
 * Return value: the new cell renderer
 **/
GtkCellRenderer *
rb_cell_renderer_pixbuf_new (void)
{
  return GTK_CELL_RENDERER (g_object_new (rb_cell_renderer_pixbuf_get_type (), NULL, NULL));
}

static gboolean
rb_cell_renderer_pixbuf_activate (GtkCellRenderer *cell,
				  GdkEvent *event,
				  GtkWidget *widget,
				  const gchar *path,
				  const GdkRectangle *background_area,
				  const GdkRectangle *cell_area,
				  GtkCellRendererState flags)
{
  int mouse_x, mouse_y;
  RBCellRendererPixbuf *cellpixbuf = (RBCellRendererPixbuf *) cell;

  g_return_val_if_fail (RB_IS_CELL_RENDERER_PIXBUF (cellpixbuf), FALSE);

  if (event == NULL) {
    return FALSE;
  }
  /* only handle mouse events */
#if GTK_MAJOR_VERSION >= 4
  {
    GtkNative *native = gtk_widget_get_native (widget);
    graphene_point_t point;
    double surface_x, surface_y, offset_x, offset_y;

    if (gdk_event_get_event_type (event) != GDK_BUTTON_PRESS &&
        gdk_event_get_event_type (event) != GDK_BUTTON_RELEASE)
      return FALSE;
    if (native == NULL || !gdk_event_get_position (event, &surface_x, &surface_y))
      return FALSE;

    gtk_native_get_surface_transform (native, &offset_x, &offset_y);
    point = GRAPHENE_POINT_INIT (surface_x + offset_x, surface_y + offset_y);
    if (!gtk_widget_compute_point (GTK_WIDGET (native), widget, &point, &point))
      return FALSE;

    mouse_x = point.x;
    mouse_y = point.y;
  }
#else
  switch (event->type) {
    case GDK_BUTTON_PRESS:
    case GDK_BUTTON_RELEASE:
      break;
    default:
      return FALSE;
  }

  gdk_window_get_device_position (gtk_widget_get_window (widget),
				  gdk_event_get_device (event),
				  &mouse_x,
				  &mouse_y,
				  NULL);
#endif
  gtk_tree_view_convert_widget_to_bin_window_coords (GTK_TREE_VIEW (widget),
						     mouse_x, mouse_y,
						     &mouse_x, &mouse_y);

  /* ensure the user clicks within the good cell */
  if (mouse_x - cell_area->x >= 0
      && mouse_x - cell_area->x <= cell_area->width) {
    g_signal_emit (G_OBJECT (cellpixbuf), rb_cell_renderer_pixbuf_signals [PIXBUF_CLICKED], 0, path);
  }
  return TRUE;
}
