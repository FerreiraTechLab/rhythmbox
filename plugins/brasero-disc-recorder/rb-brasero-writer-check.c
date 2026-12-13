/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <brasero-media.h>
#include <brasero-medium-monitor.h>
#include <gtk/gtk.h>

int
main (void)
{
	BraseroMediumMonitor *monitor;
	GSList *drives;
	gboolean has_writer;
	gint64 deadline;

	if (!gtk_init_check (NULL, NULL))
		return 1;

	brasero_media_library_start ();
	monitor = brasero_medium_monitor_get_default ();
	deadline = g_get_monotonic_time () + 5 * G_TIME_SPAN_SECOND;
	while (brasero_medium_monitor_is_probing (monitor) && g_get_monotonic_time () < deadline) {
		while (g_main_context_iteration (NULL, FALSE))
			;
		g_usleep (50000);
	}

	drives = brasero_medium_monitor_get_drives (monitor, BRASERO_DRIVE_TYPE_WRITER);
	has_writer = (drives != NULL);
	g_slist_free_full (drives, g_object_unref);
	g_object_unref (monitor);
	brasero_media_library_stop ();

	return has_writer ? 0 : 1;
}
