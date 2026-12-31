/*
 *      pcmanfm.h
 *
 *      Copyright 2010 Hong Jen Yee (PCMan) <pcman.tw@gmail.com>
 *
 *      This program is free software; you can redistribute it and/or modify
 *      it under the terms of the GNU General Public License as published by
 *      the Free Software Foundation; either version 2 of the License, or
 *      (at your option) any later version.
 *
 *      This program is distributed in the hope that it will be useful,
 *      but WITHOUT ANY WARRANTY; without even the implied warranty of
 *      MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *      GNU General Public License for more details.
 *
 *      You should have received a copy of the GNU General Public License
 *      along with this program; if not, write to the Free Software
 *      Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston,
 *      MA 02110-1301, USA.
 */

#ifndef __PCMANFM_H__
#define __PCMANFM_H__

#include <gtk/gtk.h>
#include <libfm/fm.h>

G_BEGIN_DECLS

/* The FM_CHECK_VERSION macro is defined in libfm >= 1.0.2 */
#ifndef FM_CHECK_VERSION
#  define FM_CHECK_VERSION(...) 0
#endif

/* After opening any window/dialog/tool, this should be called. */
void pcmanfm_ref();

/* After closing any window/dialog/tool, this should be called.
 * If the last window is closed and we are not a deamon, pcmanfm will quit.
 */
void pcmanfm_unref();

gboolean pcmanfm_open_folder(GAppLaunchContext* ctx, GList* folder_infos, gpointer user_data, GError** err);

/* the folder below ~/.config that holds this fork's settings */
#define PCMANFM_CONFIG_SUBDIR "pcmanfm_a"

char* pcmanfm_get_profile_dir(gboolean create);
void pcmanfm_save_config(gboolean immediate);

/* Preferences > Themes: apply fm_theme_name (app-config.c). FALSE only
 * when a theme was asked for but its stylesheet was not found. */
gboolean pcmanfm_apply_theme(void);
const char* pcmanfm_theme_css_path(void); /* stylesheet in use, or NULL */
/* gtk-theme-name as the desktop set it, also while a bundled theme
 * has replaced it. Owned by pcmanfm.c. */
const char* pcmanfm_system_theme_name(void);

/* CSS provider priorities, lowest first. All are above the user's
 * gtk.css, which would otherwise make a bundled theme look different
 * from one computer to the next. */
#define FM_CSS_PRIORITY_BASE  (GTK_STYLE_PROVIDER_PRIORITY_USER + 1) /* colors derived from a bundled theme */
#define FM_CSS_PRIORITY_THEME (GTK_STYLE_PROVIDER_PRIORITY_USER + 2) /* the bundled theme itself */
#define FM_CSS_PRIORITY_APP   (GTK_STYLE_PROVIDER_PRIORITY_USER + 3) /* this program's own rules, +1, +2 */
/* Preferences > Themes > White-ish foreground color: apply fm_fg_mode and
 * fm_fg_rgb (app-config.c) */
void pcmanfm_apply_fg_color(void);
/* Preferences > Display > Hover Popup: apply fm_hover_popup_font and
 * fm_hover_popup_pad_vertical / _horizontal (app-config.c) to the
 * tooltip */
void pcmanfm_apply_hover_popup(void);
/* Installed GTK3 theme names, sorted; scans the theme folders, so
 * call only when the Themes tab is shown. Caller unrefs. */
GPtrArray* pcmanfm_list_system_themes(void);
/* Preferences > Themes > Icon theme: apply fm_icon_theme_name
 * (app-config.c). FALSE only when a bundled icon theme was
 * asked for but not found. */
gboolean pcmanfm_apply_icon_theme(void);
const char* pcmanfm_icon_theme_dir(void); /* bundled dir in use, or NULL */
const char* pcmanfm_system_icon_theme_name(void); /* desktop's, or NULL */

gboolean pcmanfm_can_open_path_in_terminal(FmPath* dir);
void pcmanfm_open_folder_in_terminal(GtkWindow* parent, FmPath* dir);

/* Preferences > General: the "New default location" as a new reference,
 * or NULL when that option is off or the folder is gone */
FmPath* pcmanfm_alternative_opening_path(void);

G_END_DECLS

#endif
