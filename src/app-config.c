/*
 *      app-config.c
 *
 *      Copyright 2010 PCMan <pcman.tw@gmail.com>
 *      Copyright 2012-2014 Andriy Grytsenko (LStranger) <andrej@rep.kiev.ua>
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

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include "app-config.h"
#include "pcmanfm.h" /* pcmanfm_get_profile_dir() */

/* "Startup flicker mitigation" (Preferences > Advanced): keep the first file
 * view invisible until it has settled, see the startup veil in tab-page.c */
gboolean fm_startup_veil = TRUE;
gint fm_startup_veil_settle_ms = 10; /* quiet time before the veiled view is shown, ms */
gboolean fm_folder_veil = TRUE;          /* hide + fade in the view on every folder change / reload */
gboolean fm_folder_veil_wait_settle = TRUE; /* wait for the settle time; off = fade in as soon as loaded */
gint fm_folder_veil_settle_ms = 0;
gint fm_folder_veil_ms = 150;
gint fm_startup_veil_ms = 300; /* fade-in time of the veiled view in ms; 0 = show it at once */
gboolean fm_drop_rebuild = TRUE;      /* refresh the file view after a drag and drop ends (tab-page.c) */
gboolean fm_drop_complete_failed = TRUE; /* key drop_complete_failed: do a drop the system cancelled with an error (tab-page.c) */
gboolean fm_sel_size_staged = TRUE; /* key sel_size_staged: above the limit, the size of a selection is added up once the program has been idle for a moment (tab-page.c) */
gboolean fm_edit_desktop_files = FALSE; /* key edit_desktop_files: opening a local .desktop file opens it in the application for application/x-desktop and does not run it (pcmanfm.c) */
gboolean fm_classic_context_menu = FALSE; /* key classic_context_menu: right click shows libfm's own file and folder menus instead of ours (main-win.c) */
int fm_open_confirm_limit = 10; /* key open_confirm_limit: Enter on more selected files than this asks first, 0 = never asks (tab-page.c) */
int fm_sel_size_limit = 500; /* key sel_size_limit: the statusbar shows the size of a selection of up to this many files, 0 = never (tab-page.c) */
gboolean fm_rubber_ramp = FALSE; /* keys rubber_ramp, rubber_ramp_factor, rubber_ramp_seconds: after that many seconds of uninterrupted autoscrolling the speed is multiplied by the factor (tab-page.c) */
int fm_rubber_ramp_factor = 3;   /* 2 - 10 */
int fm_rubber_ramp_secs = 5;     /* 3 - 20 */
gboolean fm_tame_thumbnailers = TRUE; /* key tame_thumbnailers: start no thumbnailers during a rubber band autoscroll or a scrollbar drag, and do not retry failed ones (tab-page.c) */
gboolean fm_rubber_scroll_sync = TRUE; /* key rubber_scroll_sync: the autoscroll steps once per frame of the display (GDK frame clock) and ignores the rate below (tab-page.c) */
int fm_rubber_scroll_rate = 200; /* key rubber_scroll_rate: steps per second of the rubber band autoscroll, 10 - 500 (tab-page.c) */
int fm_rubber_scroll_speed = 500; /* key rubber_scroll_speed: pixels per second the view scrolls while the rubber band is at its edge, 0 = not (tab-page.c) */
int fm_search_strip_width = 18; /* key search_strip_width: width in pixels of the empty margin strip left of the search results, under 5 = no strip (tab-page.c) */
gboolean fm_catfish_on_ctrl_f = FALSE; /* key catfish_ctrl_f: Ctrl+F opens Catfish and Ctrl+J Find Files, instead of the other way round (main-win.c) */
gboolean fm_drop_rebuild_full = TRUE;  /* key drop_rebuild_view: make a new view widget (thumbnails kept) instead of the light refresh */
gboolean fm_fixed_new_tab = TRUE; /* key fixed_new_tab: New Tab opens fm_new_tab_location instead of the current folder (main-win.c) */
char* fm_new_tab_location = NULL; /* key new_tab_location: that folder; NULL or empty = the home folder, so the default needs no path in the config */
gboolean fm_alternative_opening_location = FALSE; /* key alternative_opening_location: opening with no folder argument from the home folder opens fm_opening_location instead of home; from elsewhere, that folder (pcmanfm.c) */
char* fm_opening_location = NULL; /* key opening_location: that folder; NULL or empty = ~/Downloads, so the default needs no path in the config */

/* Preferences > Display: icon pixel sizes of the S / M / XL / XXL buttons,
 * font ("Family Style Size", NULL = system font at 9 pt) and height in
 * pixels (0 = as small as the font allows) of the status bar */
gint fm_zoom_sizes[4] = { 24, 64, 128, 192 };
gint fm_view_column_gap = 0; /* keys view_column_gap, view_row_gap: extra pixels between the */
gint fm_view_row_gap = 0;    /* columns and rows of the icon views (tab-page.c) */
gboolean fm_video_labels = TRUE; /* key video_labels: episode and size on video thumbnails */
gint fm_video_labels_max = 100;  /* key video_labels_max: none in folders with more items */
gboolean fm_square_icons = FALSE; /* key square_icons (was thumbnail_bars): every icon and */
guint fm_square_bg_rgb = 0x333a47; /* thumbnail is drawn on a square of this color, 0xRRGGBB,
                                    * key square_bg_color; #333A47 by default (tab-page.c) */
const guint fm_square_bg_default_rgb = 0x333a47; /* that #333A47 */
gboolean fm_square_bg_auto = TRUE; /* keys square_bg_auto, icon_label_background_auto: take */
gboolean fm_icon_label_bg_auto = TRUE; /* that color from the theme instead (tab-page.c) */
gint fm_fg_mode = 0; /* key fg_color_mode in [ui], "White-ish foreground color" of
                      * Preferences > Themes: 0 the theme's foreground color,
                      * 1 white, 2 the color below (pcmanfm.c) */
guint fm_fg_rgb = 0xd8dee9; /* key fg_color, 0xRRGGBB, the custom color */
const guint fm_fg_default_rgb = 0xd8dee9;
char* fm_theme_name = NULL; /* key theme in [ui]: "nordic-darker" (bundled,
                             * the default when NULL), "nordic" (Nordic
                             * Bluish), "breeze", "breeze-dark" (also
                             * bundled), "system", or "gtk:<name>" for
                             * an installed GTK3 theme (pcmanfm.c,
                             * pref.c) */
char* fm_icon_theme_name = NULL; /* key icon_theme in [ui]:
                                  * "pcmanfm_a_dark_theme" (the
                                  * default when NULL),
                                  * "pcmanfm_a_somewhat_lighter_theme"
                                  * (both bundled in icons/<name>),
                                  * or "system" (pcmanfm.c, pref.c) */
gint fm_side_pane_padding = 0; /* key side_pane_padding in [ui]: extra
                                * vertical padding above and below
                                * each Places / Directory Tree row,
                                * 0..50, 0 keeps libfm's spacing
                                * (tab-page.c, pref.c) */
/* keys square_bg_auto_delta, icon_label_background_auto_delta: levels
 * added to that theme color, -50..50 (tab-page.c) */
gint fm_square_bg_auto_delta = 6;
gint fm_icon_label_bg_auto_delta = -5;
gboolean fm_icon_label_bg = FALSE; /* key icon_label_background: a background under
                                    * the icon label too, of this color: */
guint fm_icon_label_bg_rgb = 0x292f3a; /* key icon_label_background_color, 0xRRGGBB,
                                    * #292F3A by default (tab-page.c) */
const guint fm_icon_label_bg_default_rgb = 0x292f3a; /* that #292F3A */
gint fm_icon_label_bg_ext_left = 3; /* keys icon_label_background_ext_left, _right, _top and */
gint fm_icon_label_bg_ext_right = 0; /* _bottom: pixels the label background extends past */
gint fm_icon_label_bg_ext_top = -2; /* the label hitbox on each side, -10..50; negative */
gint fm_icon_label_bg_ext_bottom = 1; /* shrinks it (tab-page.c) */
char* fm_statusbar_font = NULL;
gint fm_statusbar_height = 0;
char* fm_location_font = NULL; /* font of the location bar; NULL = the theme's */
gint fm_toolbar_icon_size = 0; /* pixel size of the toolbar icons and size buttons; 0 = the theme's */
gint fm_side_pane_icon_size = 18; /* key side_pane_icon_size: side pane icons, stored here instead of libfm.conf; mirrored into FmConfig pane_icon_size at runtime for libfm's side pane (pref.c) */
gint fm_location_text_offset = 0; /* key location_text_offset: pixels the location bar text is pushed down, -10..10; negative up (main-win.c) */
gint fm_zoom_text_offset = 0; /* key zoom_text_offset: same, for the S/M/L/H button text */
char* fm_tabs_font = NULL; /* font of the tab labels; NULL = the theme's */
gint fm_menu_item_gap = 2; /* space between the entries of the popup menus, in pixels (main-win.c) */
gint fm_menubar_pad_top = 2; /* room around each title of the menu bar, in pixels (main-win.c) */
gint fm_menubar_pad_bottom = 2;
gint fm_menubar_pad_left = 8;
gint fm_menubar_pad_right = 8;
gint fm_mark_strip_width = 132; /* width of the color strips in View > Marks, in pixels (main-win.c) */
gint fm_tab_height = 0; /* height of the tabs in pixels; 0 = the theme's */
gint fm_tab_pad_left = 6; /* padding of the tab handles in pixels (main-win.c) */
gint fm_tab_pad_right = 3;
gint fm_tab_pad_top = 2;
gint fm_tab_pad_bottom = 2;
gint fm_tab_close_pad_left = 0; /* room between a tab label and its close X */
char* fm_ctxmenu_font = NULL; /* font of the right click menu of the file view; NULL = the theme's font, at fm_ctxmenu_default_pt */
const int fm_ctxmenu_default_pt = 8; /* the size of that menu while no font is chosen */
char* fm_menubar_font = NULL; /* font of the menu titles (File, Edit, ...); NULL = the theme's */
char* fm_pref_font = NULL; /* font of the Preferences window */
char* fm_hover_popup_font = NULL; /* font of the hover popup (the tooltip); NULL = the theme's */
gint fm_hover_popup_pad_vertical = 4; /* room above and below the hover popup text, in pixels (pcmanfm.c) */
gint fm_hover_popup_pad_horizontal = 6; /* room to the left and right of it */

/* The shipped fonts, as set in the default pcmanfm.conf. These are the
 * built-in defaults of the nine font settings and what their Default
 * buttons in Preferences reset to (pref.c), not the system font. */
const char* const fm_default_view_font = "FiraCode Nerd Font Propo Bold 11";
const char* const fm_default_side_pane_font = "FiraCode Nerd Font Propo Bold 8";
const char* const fm_default_statusbar_font = "SauceCodePro Nerd Font 8";
const char* const fm_default_tab_font = "FiraCode Nerd Font Propo Bold 10";
const char* const fm_default_location_font = "FiraCode Nerd Font Bold 8";
const char* const fm_default_menubar_font = "SauceCodePro Nerd Font Bold 8";
const char* const fm_default_ctxmenu_font = "SauceCodePro Nerd Font Bold 8";
const char* const fm_default_pref_font = "SauceCodePro Nerd Font Bold 8";
const char* const fm_default_hover_popup_font = "SauceCodePro Nerd Font 8"; /* Regular */

guint fm_cut_label_rgb = 0x000000; /* label color of files that are cut (waiting to be pasted), 0xRRGGBB */
guint fm_copy_label_rgb = 0x98d8a0; /* the same for copied files, pastel green */
gboolean fm_cut_label_on = TRUE, fm_copy_label_on = TRUE; /* whether these colors are used */
gboolean fm_color_marks_on_selected = TRUE; /* folder/file mark colors on selected rows too */

#include <libfm/fm-gtk.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "tab-page.h"

#if !FM_CHECK_VERSION(1, 2, 0)
typedef struct
{
    GKeyFile *kf;
    char *group; /* allocated if not in cache */
    char *filepath; /* NULL if in cache */
    gboolean changed;
} FmFolderConfig;

static GKeyFile *fc_cache = NULL;

static gboolean dir_cache_changed = FALSE;

static FmFolderConfig *fm_folder_config_open(FmPath *path)
{
    FmFolderConfig *fc = g_slice_new(FmFolderConfig);
    FmPath *sub_path;

    fc->changed = FALSE;
    /* clear .directory file first */
    sub_path = fm_path_new_child(path, ".directory");
    fc->filepath = fm_path_to_str(sub_path);
    fm_path_unref(sub_path);
    if (g_file_test(fc->filepath, G_FILE_TEST_EXISTS))
    {
        fc->kf = g_key_file_new();
        if (g_key_file_load_from_file(fc->kf, fc->filepath,
                                      G_KEY_FILE_KEEP_COMMENTS | G_KEY_FILE_KEEP_TRANSLATIONS,
                                      NULL) &&
            g_key_file_has_group(fc->kf, "File Manager"))
        {
            fc->group = "File Manager";
            return fc;
        }
        g_key_file_free(fc->kf);
    }
    g_free(fc->filepath);
    fc->filepath = NULL;
    fc->group = fm_path_to_str(path);
    fc->kf = fc_cache;
    return fc;
}

static gboolean fm_folder_config_close(FmFolderConfig *fc, GError **error)
{
    gboolean ret = TRUE;

    if (fc->filepath)
    {
        if (fc->changed)
        {
            char *out;
            gsize len;

            out = g_key_file_to_data(fc->kf, &len, error);
            if (!out || !g_file_set_contents(fc->filepath, out, len, error))
                ret = FALSE;
            g_free(out);
        }
        g_free(fc->filepath);
        g_key_file_free(fc->kf);
    }
    else
    {
        if (fc->changed)
        {
            /* raise 'changed' flag and schedule config save */
            dir_cache_changed = TRUE;
            pcmanfm_save_config(FALSE);
        }
        g_free(fc->group);
    }

    g_slice_free(FmFolderConfig, fc);
    return ret;
}

static gboolean fm_folder_config_is_empty(FmFolderConfig *fc)
{
    return !g_key_file_has_group(fc->kf, fc->group);
}

static gboolean fm_folder_config_get_integer(FmFolderConfig *fc, const char *key,
                                             gint *val)
{
    return fm_key_file_get_int(fc->kf, fc->group, key, val);
}

static gboolean fm_folder_config_get_boolean(FmFolderConfig *fc, const char *key,
                                             gboolean *val)
{
    return fm_key_file_get_bool(fc->kf, fc->group, key, val);
}

#if FM_CHECK_VERSION(1, 0, 2)
static char *fm_folder_config_get_string(FmFolderConfig *fc, const char *key)
{
    return g_key_file_get_string(fc->kf, fc->group, key, NULL);
}

static char **fm_folder_config_get_string_list(FmFolderConfig *fc,
                                               const char *key, gsize *length)
{
    return g_key_file_get_string_list(fc->kf, fc->group, key, length, NULL);
}

#else
static void fm_folder_config_set_integer(FmFolderConfig *fc, const char *key,
                                         gint val)
{
    fc->changed = TRUE;
    g_key_file_set_integer(fc->kf, fc->group, key, val);
}
#endif

static void fm_folder_config_set_boolean(FmFolderConfig *fc, const char *key,
                                         gboolean val)
{
    fc->changed = TRUE;
    g_key_file_set_boolean(fc->kf, fc->group, key, val);
}

#if FM_CHECK_VERSION(1, 0, 2)
static void fm_folder_config_set_string(FmFolderConfig *fc, const char *key,
                                        const char *string)
{
    fc->changed = TRUE;
    g_key_file_set_string(fc->kf, fc->group, key, string);
}

static void fm_folder_config_set_string_list(FmFolderConfig *fc, const char *key,
                                             const gchar * const list[],
                                             gsize length)
{
    fc->changed = TRUE;
    g_key_file_set_string_list(fc->kf, fc->group, key, list, length);
}

static void fm_folder_config_remove_key(FmFolderConfig *fc, const char *key)
{
    fc->changed = TRUE;
    g_key_file_remove_key(fc->kf, fc->group, key, NULL);
}
#endif

static void fm_folder_config_purge(FmFolderConfig *fc)
{
    fc->changed = TRUE;
    g_key_file_remove_group(fc->kf, fc->group, NULL);
}

static void fm_folder_config_save_cache(const char *dir_path)
{
    char *path, *path2, *path3;
    char *out;
    gsize len;

    /* if per-directory cache was changed since last invocation then save it */
    if (dir_cache_changed)
    {
        out = g_key_file_to_data(fc_cache, &len, NULL);
        if (out)
        {
            /* create temp file with settings */
            path = g_build_filename(dir_path, "dir-settings.conf", NULL);
            path2 = g_build_filename(dir_path, "dir-settings.tmp", NULL);
            path3 = g_build_filename(dir_path, "dir-settings.backup", NULL);
            /* do safe replace now, the file is important enough to be lost */
            if (g_file_set_contents(path2, out, len, NULL))
            {
                /* backup old cache file */
                g_unlink(path3);
                if (!g_file_test(path, G_FILE_TEST_EXISTS) ||
                    g_rename(path, path3) == 0)
                {
                    /* rename temp file */
                    if (g_rename(path2, path) == 0)
                    {
                        /* success! remove the old cache file */
                        g_unlink(path3);
                        /* reset the 'changed' flag */
                        dir_cache_changed = FALSE;
                    }
                    else
                        g_warning("cannot rename %s to %s", path2, path);
                }
                else
                    g_warning("cannot rename %s to %s", path, path3);
            }
            else
                g_warning("cannot save %s", path2);
            g_free(path);
            g_free(path2);
            g_free(path3);
            g_free(out);
        }
    }
}
#endif /* LibFM < 1.2.0 */

#if FM_CHECK_VERSION(1, 0, 2)
static void _parse_sort(GKeyFile *kf, const char *group, FmSortMode *mode,
                        FmFolderModelCol *col)
{
    int tmp_int;
    char **sort;

    /* parse "sort" strings list first */
    sort = g_key_file_get_string_list(kf, group, "sort", NULL, NULL);
    if (sort)
    {
        FmSortMode tmp_mode = 0;
        FmFolderModelCol tmp_col = FM_FOLDER_MODEL_COL_DEFAULT;

        for (tmp_int = 0; sort[tmp_int]; tmp_int++)
        {
            if (tmp_int == 0) /* column should be first! */
                tmp_col = fm_folder_model_get_col_by_name(sort[tmp_int]);
            else if (strcmp(sort[tmp_int], "ascending") == 0)
                tmp_mode = (tmp_mode & ~FM_SORT_ORDER_MASK) | FM_SORT_ASCENDING;
            else if (strcmp(sort[tmp_int], "descending") == 0)
                tmp_mode = (tmp_mode & ~FM_SORT_ORDER_MASK) | FM_SORT_DESCENDING;
            else if (strcmp(sort[tmp_int], "case") == 0)
                tmp_mode |= FM_SORT_CASE_SENSITIVE;
#if FM_CHECK_VERSION(1, 2, 0)
            else if (strcmp(sort[tmp_int], "mingle") == 0)
                tmp_mode |= FM_SORT_NO_FOLDER_FIRST;
#endif
        }
        *mode = tmp_mode;
        if (tmp_col != FM_FOLDER_MODEL_COL_DEFAULT)
            *col = tmp_col;
        g_strfreev(sort);
        return;
    }
    /* parse fallback old style sort config */
    if(fm_key_file_get_int(kf, group, "sort_type", &tmp_int) &&
       tmp_int == GTK_SORT_DESCENDING)
        *mode = FM_SORT_DESCENDING;
    else
        *mode = FM_SORT_ASCENDING;
    if(fm_key_file_get_int(kf, group, "sort_by", &tmp_int) &&
#if FM_CHECK_VERSION(1, 2, 0)
       fm_folder_model_col_is_valid((guint)tmp_int))
#else
       FM_FOLDER_MODEL_COL_IS_VALID((guint)tmp_int))
#endif
        *col = tmp_int;
}
#else /* < 1.0.2 */
static void _parse_sort(GKeyFile *kf, const char *group, GtkSortType *mode,
                        int *col)
{
    int tmp_int;

    if(fm_key_file_get_int(kf, group, "sort_type", &tmp_int) &&
       tmp_int == GTK_SORT_DESCENDING)
        *mode = GTK_SORT_DESCENDING;
    else
        *mode = GTK_SORT_ASCENDING;
    if(fm_key_file_get_int(kf, group, "sort_by", &tmp_int) &&
       FM_FOLDER_MODEL_COL_IS_VALID((guint)tmp_int))
        *col = tmp_int;
}
#endif

#if FM_CHECK_VERSION(1, 0, 2)
static void _save_sort(GString *buf, FmSortMode mode, FmFolderModelCol col)
{
    const char *name = fm_folder_model_col_get_name(col);

    if (name == NULL) /* FM_FOLDER_MODEL_COL_NAME is always valid */
        name = fm_folder_model_col_get_name(FM_FOLDER_MODEL_COL_NAME);
    g_string_append_printf(buf, "sort=%s;%s;", name,
                           FM_SORT_IS_ASCENDING(mode) ? "ascending" : "descending");
    if (mode & FM_SORT_CASE_SENSITIVE)
        g_string_append(buf, "case;");
#if FM_CHECK_VERSION(1, 2, 0)
    if (mode & FM_SORT_NO_FOLDER_FIRST)
        g_string_append(buf, "mingle;");
#endif
    g_string_append_c(buf, '\n');
}
#else
static void _save_sort(GString *buf, GtkSortType type, int col)
{
    g_string_append_printf(buf, "sort_type=%d\n", type);
    g_string_append_printf(buf, "sort_by=%d\n", col);
}
#endif

/* we use capitalized keys here because it is de-facto standard for
   desktop entry files and we use those keys in '.directory' as well */
#if FM_CHECK_VERSION(1, 0, 2)
static gboolean _parse_config_for_path(FmFolderConfig *fc,
                                       FmSortMode *mode, FmFolderModelCol *by,
#else
static gboolean _parse_config_for_path(FmFolderConfig *fc,
                                       GtkSortType *mode, gint *by,
#endif
                                       FmStandardViewMode *view_mode,
                                       gboolean *show_hidden, char ***columns)
{
    int tmp_int;
    /* we cannot use _parse_sort() here because we have no access to GKeyFile */
#if FM_CHECK_VERSION(1, 0, 2)
    char *tmp;
    char **sort;

    /* parse "sort" strings list first */
    sort = fm_folder_config_get_string_list(fc, "Sort", NULL);
    if (sort)
    {
        FmSortMode tmp_mode = 0;
        FmFolderModelCol tmp_col = FM_FOLDER_MODEL_COL_DEFAULT;

        for (tmp_int = 0; sort[tmp_int]; tmp_int++)
        {
            if (tmp_int == 0) /* column should be first! */
                tmp_col = fm_folder_model_get_col_by_name(sort[tmp_int]);
            else if (strcmp(sort[tmp_int], "ascending") == 0)
                tmp_mode = (tmp_mode & ~FM_SORT_ORDER_MASK) | FM_SORT_ASCENDING;
            else if (strcmp(sort[tmp_int], "descending") == 0)
                tmp_mode = (tmp_mode & ~FM_SORT_ORDER_MASK) | FM_SORT_DESCENDING;
            else if (strcmp(sort[tmp_int], "case") == 0)
                tmp_mode |= FM_SORT_CASE_SENSITIVE;
#if FM_CHECK_VERSION(1, 2, 0)
            else if (strcmp(sort[tmp_int], "mingle") == 0)
                tmp_mode |= FM_SORT_NO_FOLDER_FIRST;
#endif
        }
        *mode = tmp_mode;
        if (tmp_col != FM_FOLDER_MODEL_COL_DEFAULT)
            *by = tmp_col;
        g_strfreev(sort);
    }
    else
    {
        /* parse fallback old style sort config */
        if(fm_folder_config_get_integer(fc, "sort_type", &tmp_int) &&
           tmp_int == GTK_SORT_DESCENDING)
            *mode = FM_SORT_DESCENDING;
        else
            *mode = FM_SORT_ASCENDING;
        if(fm_folder_config_get_integer(fc, "sort_by", &tmp_int) &&
#if FM_CHECK_VERSION(1, 2, 0)
           fm_folder_model_col_is_valid((guint)tmp_int))
#else
           FM_FOLDER_MODEL_COL_IS_VALID((guint)tmp_int))
#endif
            *by = tmp_int;
    }
#else /* < 1.0.2 */
    if(fm_folder_config_get_integer(fc, "sort_type", &tmp_int) &&
       tmp_int == GTK_SORT_DESCENDING)
        *mode = GTK_SORT_DESCENDING;
    else
        *mode = GTK_SORT_ASCENDING;
    if(fm_folder_config_get_integer(fc, "sort_by", &tmp_int) &&
       FM_FOLDER_MODEL_COL_IS_VALID((guint)tmp_int))
        *by = tmp_int;
#endif
#if FM_CHECK_VERSION(1, 0, 2)
    if (view_mode && (tmp = fm_folder_config_get_string(fc, "ViewMode")))
    {
        *view_mode = fm_standard_view_mode_from_str(tmp);
        g_free(tmp);
    }
#else
    if (view_mode && fm_folder_config_get_integer(fc, "ViewMode", &tmp_int) &&
        FM_STANDARD_VIEW_MODE_IS_VALID(tmp_int))
        *view_mode = tmp_int;
#endif
    if (show_hidden)
        fm_folder_config_get_boolean(fc, "ShowHidden", show_hidden);
#if FM_CHECK_VERSION(1, 0, 2)
    if (columns)
        *columns = fm_folder_config_get_string_list(fc, "Columns", NULL);
#endif
    return TRUE;
}


static void fm_app_config_finalize              (GObject *object);

G_DEFINE_TYPE(FmAppConfig, fm_app_config, FM_CONFIG_TYPE);


static void fm_app_config_class_init(FmAppConfigClass *klass)
{
    GObjectClass *g_object_class;
    g_object_class = G_OBJECT_CLASS(klass);
    g_object_class->finalize = fm_app_config_finalize;
}


static void fm_app_config_finalize(GObject *object)
{
    FmAppConfig *cfg;

    g_return_if_fail(object != NULL);
    g_return_if_fail(IS_FM_APP_CONFIG(object));

    cfg = (FmAppConfig*)object;
#if FM_CHECK_VERSION(1, 0, 2)
    g_strfreev(cfg->columns);
#endif
    if (cfg->desktop_section.configured)
    {
      if(cfg->desktop_section.wallpapers_configured > 0)
      {
        int i;

        for(i = 0; i < cfg->desktop_section.wallpapers_configured; i++)
            g_free(cfg->desktop_section.wallpapers[i]);
        g_free(cfg->desktop_section.wallpapers);
      }
      g_free(cfg->desktop_section.wallpaper);
      g_free(cfg->desktop_section.desktop_font);
      g_free(cfg->desktop_section.folder);
    }
    /*g_free(cfg->su_cmd);*/
    g_hash_table_unref(cfg->autorun_choices);

#if !FM_CHECK_VERSION(1, 2, 0)
    g_key_file_free(fc_cache);
    fc_cache = NULL;
#endif

#if FM_CHECK_VERSION(1, 2, 0)
    g_free(cfg->home_path);
#endif
    g_free(cfg->view_font);
    g_free(cfg->side_pane_font);

    G_OBJECT_CLASS(fm_app_config_parent_class)->finalize(object);
}

static void _free_archoice(gpointer data)
{
    FmAutorunChoice *choice = data;

    g_free(choice->last_used);
    g_slice_free(FmAutorunChoice, choice);
}

static void fm_app_config_init(FmAppConfig *cfg)
{
    /* load libfm config file */
    fm_config_load_from_file((FmConfig*)cfg, NULL);
    
    /* Forced preferences: not exposed in the UI anymore (see pref.c).
     * - use_trash = FALSE:    right-click shows "Delete" instead of "Move to Trash"
     * - confirm_del = TRUE:   still confirm permanent deletion (libfm default)
     * - confirm_trash = FALSE: moot with use_trash off, but set for consistency
     * - no_usb_trash = TRUE:  erase files on removable media instead of trashing
     * - places_trash = TRUE:  keep the Trash entry in the sidebar
     */
    {
        FmConfig *base = (FmConfig*)cfg;

        base->use_trash = FALSE;
        base->confirm_del = TRUE;
#if FM_CHECK_VERSION(1, 0, 2)
        base->no_usb_trash = TRUE;
#endif
#if FM_CHECK_VERSION(1, 2, 0)
        base->confirm_trash = FALSE;
        base->places_trash = TRUE;
#endif
    }

    cfg->bm_open_method = FM_OPEN_IN_CURRENT_TAB;

    cfg->mount_on_startup = TRUE;
    cfg->mount_removable = TRUE;
    cfg->autorun = TRUE;

    cfg->desktop_section.desktop_fg.red = cfg->desktop_section.desktop_fg.green = cfg->desktop_section.desktop_fg.blue = 65535;
    cfg->default_win_width = 1000;
    cfg->default_win_height = 600;
    fm_startup_veil = TRUE;
    fm_startup_veil_ms = 300;
    fm_startup_veil_settle_ms = 10;
    fm_folder_veil = TRUE;
    fm_folder_veil_wait_settle = TRUE;
    fm_folder_veil_ms = 150;
    fm_folder_veil_settle_ms = 0;
    fm_drop_rebuild = TRUE;
    fm_drop_rebuild_full = TRUE;
    fm_catfish_on_ctrl_f = FALSE;
    fm_fixed_new_tab = TRUE;
    g_free(fm_new_tab_location);
    fm_new_tab_location = NULL; /* the home folder */
    fm_alternative_opening_location = FALSE;
    g_free(fm_opening_location);
    fm_opening_location = NULL; /* ~/Downloads */
    fm_rubber_scroll_speed = 500;
    fm_search_strip_width = 18;
    fm_rubber_scroll_rate = 200;
    fm_rubber_scroll_sync = TRUE;
    fm_tame_thumbnailers = TRUE;
    fm_sel_size_limit = 500;
    fm_open_confirm_limit = 10;
    fm_classic_context_menu = FALSE;
    fm_edit_desktop_files = FALSE;
    fm_sel_size_staged = TRUE;
    fm_rubber_ramp = FALSE;
    fm_rubber_ramp_factor = 3;
    fm_rubber_ramp_secs = 5;
    fm_drop_complete_failed = TRUE;
    fm_view_column_gap = fm_view_row_gap = 0;
    fm_side_pane_padding = 0;
    fm_fg_mode = 0;
    fm_fg_rgb = fm_fg_default_rgb;
    fm_square_icons = FALSE;
    fm_video_labels = TRUE;
    fm_video_labels_max = 100;
    fm_icon_label_bg = FALSE;
    fm_square_bg_auto = fm_icon_label_bg_auto = TRUE;
    fm_square_bg_rgb = fm_square_bg_default_rgb;
    fm_icon_label_bg_rgb = fm_icon_label_bg_default_rgb;
    fm_icon_label_bg_ext_left = 3;
    fm_icon_label_bg_ext_right = 0;
    fm_icon_label_bg_ext_top = -2;
    fm_icon_label_bg_ext_bottom = 1;
    fm_zoom_sizes[0] = 24; fm_zoom_sizes[1] = 64; fm_zoom_sizes[2] = 128; fm_zoom_sizes[3] = 192;
    g_free(fm_statusbar_font);
    fm_statusbar_font = g_strdup(fm_default_statusbar_font);
    fm_statusbar_height = 0;
    g_free(fm_menubar_font);
    fm_menubar_font = g_strdup(fm_default_menubar_font);
    g_free(fm_ctxmenu_font);
    fm_ctxmenu_font = g_strdup(fm_default_ctxmenu_font);
    g_free(fm_pref_font);
    fm_pref_font = g_strdup(fm_default_pref_font);
    g_free(fm_hover_popup_font);
    fm_hover_popup_font = g_strdup(fm_default_hover_popup_font);
    fm_hover_popup_pad_vertical = 4;
    fm_hover_popup_pad_horizontal = 6;
    g_free(fm_location_font);
    fm_location_font = g_strdup(fm_default_location_font);
    fm_toolbar_icon_size = 0;
    fm_side_pane_icon_size = 18;
    fm_location_text_offset = fm_zoom_text_offset = 0;
    g_free(fm_tabs_font);
    fm_tabs_font = g_strdup(fm_default_tab_font);
    fm_tab_height = 0;
    fm_tab_pad_left = 6;
    fm_tab_pad_right = 3;
    fm_tab_pad_top = 2;
    fm_tab_pad_bottom = 2;
    fm_tab_close_pad_left = 0;
    fm_menu_item_gap = 2;
    fm_menubar_pad_top = 2;
    fm_menubar_pad_bottom = 2;
    fm_menubar_pad_left = 8;
    fm_menubar_pad_right = 8;
    fm_mark_strip_width = 132;
    fm_cut_label_rgb = 0x000000;
    fm_copy_label_rgb = 0x98d8a0;
    fm_cut_label_on = fm_copy_label_on = TRUE;
    fm_color_marks_on_selected = TRUE;
    cfg->splitter_pos = 123; /* width of the side pane, Preferences > Display */
    cfg->max_tab_chars = 32;
    g_free(cfg->view_font);
    cfg->view_font = g_strdup(fm_default_view_font);
    g_free(cfg->side_pane_font);
    cfg->side_pane_font = g_strdup(fm_default_side_pane_font);
    cfg->media_in_new_tab = FALSE;
    cfg->desktop_folder_new_win = FALSE;

    cfg->side_pane_mode = FM_SP_PLACES;

    cfg->view_mode = FM_FV_ICON_VIEW;
    cfg->show_hidden = FALSE;
#if FM_CHECK_VERSION(1, 0, 2)
    cfg->sort_type = FM_SORT_ASCENDING;
    cfg->sort_by = FM_FOLDER_MODEL_COL_NAME;
#if FM_CHECK_VERSION(1, 2, 0)
    cfg->desktop_section.desktop_sort_type = FM_SORT_ASCENDING | FM_SORT_NO_FOLDER_FIRST;
#else
    cfg->desktop_section.desktop_sort_type = FM_SORT_ASCENDING;
#endif
    cfg->desktop_section.desktop_sort_by = FM_FOLDER_MODEL_COL_MTIME;
#else
    cfg->sort_type = GTK_SORT_ASCENDING;
    cfg->sort_by = COL_FILE_NAME;
    cfg->desktop_section.desktop_sort_type = GTK_SORT_ASCENDING;
    cfg->desktop_section.desktop_sort_by = COL_FILE_MTIME;
#endif
    cfg->desktop_section.wallpaper_common = TRUE;
#if FM_CHECK_VERSION(1, 2, 0)
    cfg->desktop_section.show_documents = FALSE;
    cfg->desktop_section.show_trash = TRUE;
    cfg->desktop_section.show_mounts = FALSE;
#endif
    cfg->desktop_section.folder = NULL;
    cfg->tb.visible = cfg->tb.new_tab = cfg->tb.nav = cfg->tb.home = TRUE;
    cfg->tb.new_win = FALSE;
    cfg->autorun_choices = g_hash_table_new_full(g_str_hash, g_str_equal,
                                                 g_free, _free_archoice);
    cfg->show_statusbar = TRUE;
#if FM_CHECK_VERSION(1, 2, 0)
    cfg->home_path = NULL;
    cfg->focus_previous = FALSE;
#endif
    cfg->change_tab_on_drop = TRUE;
    cfg->close_on_unmount = TRUE;
    cfg->pathbar_mode_buttons = FALSE;
}


FmConfig *fm_app_config_new(void)
{
    return (FmConfig*)g_object_new(FM_APP_CONFIG_TYPE, NULL);
}

void fm_app_config_load_desktop_config(GKeyFile *kf, const char *group, FmDesktopConfig *cfg)
{
    char* tmp;

    if (!g_key_file_has_group(kf, group))
        return;

    /* set some defaults, assuming config is zeroed now */
    cfg->desktop_fg.red = cfg->desktop_fg.green = cfg->desktop_fg.blue = 65535;
#if FM_CHECK_VERSION(1, 0, 2)
#if FM_CHECK_VERSION(1, 2, 0)
    cfg->desktop_sort_type = FM_SORT_ASCENDING | FM_SORT_NO_FOLDER_FIRST;
#else
    cfg->desktop_sort_type = FM_SORT_ASCENDING;
#endif
    cfg->desktop_sort_by = FM_FOLDER_MODEL_COL_MTIME;
#else
    cfg->desktop_sort_type = GTK_SORT_ASCENDING;
    cfg->desktop_sort_by = COL_FILE_MTIME;
#endif
    cfg->wallpaper_common = TRUE;
#if FM_CHECK_VERSION(1, 2, 0)
    cfg->show_trash = TRUE;
#endif
    cfg->configured = TRUE;
    tmp = g_key_file_get_string(kf, group, "wallpaper_mode", NULL);
    if (tmp)
    {
        if (tmp[0] >= '0' && tmp[0] <= '4') /* backward compatibility */
            cfg->wallpaper_mode = tmp[0] - '0';
        else
            cfg->wallpaper_mode = fm_app_wallpaper_get_mode_by_name(tmp);
        if (cfg->wallpaper_mode == (FmWallpaperMode)-1)
            cfg->wallpaper_mode = FM_WP_COLOR; /* fallback */
        g_free(tmp);
    }

    if(cfg->wallpapers_configured > 0)
    {
        int i;

        for(i = 0; i < cfg->wallpapers_configured; i++)
            g_free(cfg->wallpapers[i]);
        g_free(cfg->wallpapers);
    }
    g_free(cfg->wallpaper);
    cfg->wallpaper = NULL;
    fm_key_file_get_int(kf, group, "wallpapers_configured", &cfg->wallpapers_configured);
    if(cfg->wallpapers_configured > 0)
    {
        char wpn_buf[32];
        int i;

        cfg->wallpapers = g_malloc(cfg->wallpapers_configured * sizeof(char *));
        for(i = 0; i < cfg->wallpapers_configured; i++)
        {
            snprintf(wpn_buf, sizeof(wpn_buf), "wallpaper%d", i);
            tmp = g_key_file_get_string(kf, group, wpn_buf, NULL);
            cfg->wallpapers[i] = tmp;
        }
    }
    fm_key_file_get_bool(kf, group, "wallpaper_common", &cfg->wallpaper_common);
    if (cfg->wallpaper_common)
    {
        tmp = g_key_file_get_string(kf, group, "wallpaper", NULL);
        if (tmp && tmp[0] == '\0') /* ignore empty string */
        {
            g_free(tmp);
            tmp = NULL;
        }
        g_free(cfg->wallpaper);
        cfg->wallpaper = tmp;
    }

    tmp = g_key_file_get_string(kf, group, "desktop_bg", NULL);
    if(tmp)
    {
        gdk_color_parse(tmp, &cfg->desktop_bg);
        g_free(tmp);
    }
    tmp = g_key_file_get_string(kf, group, "desktop_fg", NULL);
    if(tmp)
    {
        gdk_color_parse(tmp, &cfg->desktop_fg);
        g_free(tmp);
    }
    tmp = g_key_file_get_string(kf, group, "desktop_shadow", NULL);
    if(tmp)
    {
        gdk_color_parse(tmp, &cfg->desktop_shadow);
        g_free(tmp);
    }

    tmp = g_key_file_get_string(kf, group, "desktop_font", NULL);
    g_free(cfg->desktop_font);
    cfg->desktop_font = tmp;

    g_free(cfg->folder);
    cfg->folder = g_key_file_get_string(kf, group, "folder", NULL);

    fm_key_file_get_bool(kf, group, "show_wm_menu", &cfg->show_wm_menu);
    _parse_sort(kf, group, &cfg->desktop_sort_type, &cfg->desktop_sort_by);
#if FM_CHECK_VERSION(1, 2, 0)
    fm_key_file_get_bool(kf, group, "show_documents", &cfg->show_documents);
    fm_key_file_get_bool(kf, group, "show_trash", &cfg->show_trash);
    fm_key_file_get_bool(kf, group, "show_mounts", &cfg->show_mounts);
#endif
}

void fm_app_config_load_from_key_file(FmAppConfig* cfg, GKeyFile* kf)
{
    char *tmp;
    char **tmpv;
    int tmp_int, i;

    /* behavior */
    fm_key_file_get_int(kf, "config", "bm_open_method", &cfg->bm_open_method);
    /*tmp = g_key_file_get_string(kf, "config", "su_cmd", NULL);
    g_free(cfg->su_cmd);
    cfg->su_cmd = tmp;*/
#if FM_CHECK_VERSION(1, 2, 0)
    g_free(cfg->home_path);
    cfg->home_path = g_key_file_get_string(kf, "config", "home_path", NULL);
#endif

    /* volume management */
    fm_key_file_get_bool(kf, "volume", "mount_on_startup", &cfg->mount_on_startup);
    fm_key_file_get_bool(kf, "volume", "mount_removable", &cfg->mount_removable);
    fm_key_file_get_bool(kf, "volume", "autorun", &cfg->autorun);

    /* [desktop] section */
    fm_app_config_load_desktop_config(kf, "desktop", &cfg->desktop_section);

    /* ui */
    fm_key_file_get_bool(kf, "ui", "always_show_tabs", &cfg->always_show_tabs);
    fm_key_file_get_int(kf, "ui", "hide_close_btn", &cfg->hide_close_btn);
    fm_key_file_get_int(kf, "ui", "max_tab_chars", &cfg->max_tab_chars);

    fm_key_file_get_int(kf, "ui", "default_win_width", &cfg->default_win_width);
    fm_key_file_get_int(kf, "ui", "default_win_height", &cfg->default_win_height);
    cfg->default_win_width = CLAMP(cfg->default_win_width, 200, 9999);
    cfg->default_win_height = CLAMP(cfg->default_win_height, 200, 9999);

    fm_key_file_get_int(kf, "ui", "splitter_pos", &cfg->splitter_pos);
    fm_key_file_get_bool(kf, "ui", "startup_veil", &fm_startup_veil);
    fm_key_file_get_int(kf, "ui", "startup_veil_ms", &fm_startup_veil_ms);
    fm_startup_veil_ms = CLAMP(fm_startup_veil_ms, 0, 2000);
    fm_key_file_get_int(kf, "ui", "startup_veil_settle_ms", &fm_startup_veil_settle_ms);
    fm_startup_veil_settle_ms = CLAMP(fm_startup_veil_settle_ms, 0, 2000);
    fm_key_file_get_bool(kf, "ui", "folder_veil", &fm_folder_veil);
    fm_key_file_get_bool(kf, "ui", "folder_veil_wait_settle", &fm_folder_veil_wait_settle);
    fm_key_file_get_int(kf, "ui", "folder_veil_ms", &fm_folder_veil_ms);
    fm_folder_veil_ms = CLAMP(fm_folder_veil_ms, 0, 2000);
    fm_key_file_get_int(kf, "ui", "folder_veil_settle_ms", &fm_folder_veil_settle_ms);
    fm_folder_veil_settle_ms = CLAMP(fm_folder_veil_settle_ms, 0, 2000);
    fm_key_file_get_bool(kf, "ui", "drop_rebuild", &fm_drop_rebuild);
    fm_key_file_get_bool(kf, "ui", "drop_rebuild_view", &fm_drop_rebuild_full);
    fm_key_file_get_bool(kf, "ui", "drop_complete_failed", &fm_drop_complete_failed);
    fm_key_file_get_bool(kf, "ui", "catfish_ctrl_f", &fm_catfish_on_ctrl_f);
    fm_key_file_get_bool(kf, "ui", "fixed_new_tab", &fm_fixed_new_tab);
    tmp = g_key_file_get_string(kf, "ui", "new_tab_location", NULL);
    if (tmp) /* a file without the key must not reset what an earlier file set */
    {
        g_free(fm_new_tab_location);
        fm_new_tab_location = tmp[0] ? tmp : NULL; /* empty = the home folder */
        if (!tmp[0])
            g_free(tmp);
        tmp = NULL;
    }
    fm_key_file_get_bool(kf, "ui", "alternative_opening_location", &fm_alternative_opening_location);
    tmp = g_key_file_get_string(kf, "ui", "opening_location", NULL);
    if (tmp) /* a file without the key must not reset what an earlier file set */
    {
        g_free(fm_opening_location);
        fm_opening_location = tmp[0] ? tmp : NULL; /* empty = ~/Downloads */
        if (!tmp[0])
            g_free(tmp);
        tmp = NULL;
    }
    fm_key_file_get_int(kf, "ui", "rubber_scroll_speed", &fm_rubber_scroll_speed);
    fm_rubber_scroll_speed = CLAMP(fm_rubber_scroll_speed, 0, 1000);
    fm_key_file_get_int(kf, "ui", "search_strip_width", &fm_search_strip_width);
    fm_search_strip_width = CLAMP(fm_search_strip_width, 0, 100);
    fm_key_file_get_int(kf, "ui", "rubber_scroll_rate", &fm_rubber_scroll_rate);
    fm_rubber_scroll_rate = CLAMP(fm_rubber_scroll_rate, 10, 500);
    fm_key_file_get_bool(kf, "ui", "rubber_scroll_sync", &fm_rubber_scroll_sync);
    fm_key_file_get_bool(kf, "ui", "tame_thumbnailers", &fm_tame_thumbnailers);
    fm_key_file_get_int(kf, "ui", "sel_size_limit", &fm_sel_size_limit);
    fm_sel_size_limit = CLAMP(fm_sel_size_limit, 0, 1000000);
    fm_key_file_get_int(kf, "ui", "open_confirm_limit", &fm_open_confirm_limit);
    fm_key_file_get_bool(kf, "ui", "classic_context_menu", &fm_classic_context_menu);
    fm_key_file_get_bool(kf, "ui", "edit_desktop_files", &fm_edit_desktop_files);
    fm_open_confirm_limit = CLAMP(fm_open_confirm_limit, 0, 1000000);
    fm_key_file_get_bool(kf, "ui", "sel_size_staged", &fm_sel_size_staged);
    fm_key_file_get_bool(kf, "ui", "rubber_ramp", &fm_rubber_ramp);
    fm_key_file_get_int(kf, "ui", "rubber_ramp_factor", &fm_rubber_ramp_factor);
    fm_key_file_get_int(kf, "ui", "rubber_ramp_seconds", &fm_rubber_ramp_secs);
    fm_rubber_ramp_factor = CLAMP(fm_rubber_ramp_factor, 2, 10);
    fm_rubber_ramp_secs = CLAMP(fm_rubber_ramp_secs, 3, 20);
    fm_key_file_get_int(kf, "ui", "view_column_gap", &fm_view_column_gap);
    fm_key_file_get_int(kf, "ui", "view_row_gap", &fm_view_row_gap);
    fm_key_file_get_bool(kf, "ui", "thumbnail_bars", &fm_square_icons); /* the old name */
    fm_key_file_get_bool(kf, "ui", "square_icons", &fm_square_icons);
    fm_key_file_get_bool(kf, "ui", "video_labels", &fm_video_labels);
    fm_key_file_get_int(kf, "ui", "video_labels_max", &fm_video_labels_max);
    fm_video_labels_max = CLAMP(fm_video_labels_max, 1, 100000);
    fm_key_file_get_bool(kf, "ui", "icon_label_background", &fm_icon_label_bg);
    fm_key_file_get_bool(kf, "ui", "square_bg_auto", &fm_square_bg_auto);
    fm_key_file_get_bool(kf, "ui", "icon_label_background_auto", &fm_icon_label_bg_auto);
    fm_key_file_get_int(kf, "ui", "fg_color_mode", &fm_fg_mode);
    fm_fg_mode = CLAMP(fm_fg_mode, 0, 2);
    tmp = g_key_file_get_string(kf, "ui", "fg_color", NULL);
    if (tmp)
    {
        GdkRGBA rgba;

        if (gdk_rgba_parse(&rgba, tmp))
            fm_fg_rgb = (((guint)(rgba.red * 255.0 + 0.5) & 0xff) << 16)
                      | (((guint)(rgba.green * 255.0 + 0.5) & 0xff) << 8)
                      |  ((guint)(rgba.blue * 255.0 + 0.5) & 0xff);
        g_free(tmp);
    }
    tmp = g_key_file_get_string(kf, "ui", "theme", NULL); /* Preferences > Themes */
    if (tmp)
    {
        g_free(fm_theme_name);
        fm_theme_name = tmp;
    }
    tmp = g_key_file_get_string(kf, "ui", "icon_theme", NULL);
    if (tmp)
    {
        g_free(fm_icon_theme_name);
        fm_icon_theme_name = tmp;
    }
    fm_key_file_get_int(kf, "ui", "side_pane_padding", &fm_side_pane_padding);
    fm_side_pane_padding = CLAMP(fm_side_pane_padding, 0, 50);
    fm_key_file_get_int(kf, "ui", "square_bg_auto_delta", &fm_square_bg_auto_delta);
    fm_key_file_get_int(kf, "ui", "icon_label_background_auto_delta",
                        &fm_icon_label_bg_auto_delta);
    fm_square_bg_auto_delta = CLAMP(fm_square_bg_auto_delta, -50, 50);
    fm_icon_label_bg_auto_delta = CLAMP(fm_icon_label_bg_auto_delta, -50, 50);
    fm_key_file_get_int(kf, "ui", "icon_label_background_ext_left", &fm_icon_label_bg_ext_left);
    fm_key_file_get_int(kf, "ui", "icon_label_background_ext_right", &fm_icon_label_bg_ext_right);
    fm_key_file_get_int(kf, "ui", "icon_label_background_ext_top", &fm_icon_label_bg_ext_top);
    fm_key_file_get_int(kf, "ui", "icon_label_background_ext_bottom", &fm_icon_label_bg_ext_bottom);
    fm_icon_label_bg_ext_left = CLAMP(fm_icon_label_bg_ext_left, -10, 50);
    fm_icon_label_bg_ext_right = CLAMP(fm_icon_label_bg_ext_right, -10, 50);
    fm_icon_label_bg_ext_top = CLAMP(fm_icon_label_bg_ext_top, -10, 50);
    fm_icon_label_bg_ext_bottom = CLAMP(fm_icon_label_bg_ext_bottom, -10, 50);
    fm_view_column_gap = CLAMP(fm_view_column_gap, 0, 100);
    fm_view_row_gap = CLAMP(fm_view_row_gap, 0, 100);
    {
        static const char* const zkeys[4] = { "icon_size_s", "icon_size_m", "icon_size_xl", "icon_size_xxl" };
        char* sf;
        int zi;

        for (zi = 0; zi < 4; zi++)
        {
            fm_key_file_get_int(kf, "ui", zkeys[zi], &fm_zoom_sizes[zi]);
            fm_zoom_sizes[zi] = CLAMP(fm_zoom_sizes[zi], 16, 512);
        }
        fm_key_file_get_int(kf, "ui", "statusbar_height", &fm_statusbar_height);
        fm_statusbar_height = CLAMP(fm_statusbar_height, 0, 100);
        sf = g_key_file_get_string(kf, "ui", "tab_font", NULL);
        if (sf)
        {
            g_free(fm_tabs_font);
            fm_tabs_font = sf[0] ? sf : NULL;
            if (!sf[0])
                g_free(sf);
        }
        fm_key_file_get_int(kf, "ui", "tab_height", &fm_tab_height);
        fm_tab_height = CLAMP(fm_tab_height, 0, 100);
        fm_key_file_get_int(kf, "ui", "tab_pad_left", &fm_tab_pad_left);
        fm_tab_pad_left = CLAMP(fm_tab_pad_left, -10, 30);
        fm_key_file_get_int(kf, "ui", "tab_pad_right", &fm_tab_pad_right);
        fm_tab_pad_right = CLAMP(fm_tab_pad_right, -10, 30);
        fm_key_file_get_int(kf, "ui", "tab_pad_top", &fm_tab_pad_top);
        fm_tab_pad_top = CLAMP(fm_tab_pad_top, -10, 30);
        fm_key_file_get_int(kf, "ui", "tab_pad_bottom", &fm_tab_pad_bottom);
        fm_tab_pad_bottom = CLAMP(fm_tab_pad_bottom, -10, 30);
        fm_key_file_get_int(kf, "ui", "tab_close_pad_left", &fm_tab_close_pad_left);
        fm_tab_close_pad_left = CLAMP(fm_tab_close_pad_left, -10, 30);
        fm_key_file_get_int(kf, "ui", "menu_item_gap", &fm_menu_item_gap);
        fm_menu_item_gap = CLAMP(fm_menu_item_gap, 0, 20);
        fm_key_file_get_int(kf, "ui", "menubar_pad_top", &fm_menubar_pad_top);
        fm_menubar_pad_top = CLAMP(fm_menubar_pad_top, -10, 30);
        fm_key_file_get_int(kf, "ui", "menubar_pad_bottom", &fm_menubar_pad_bottom);
        fm_menubar_pad_bottom = CLAMP(fm_menubar_pad_bottom, -10, 30);
        fm_key_file_get_int(kf, "ui", "menubar_pad_left", &fm_menubar_pad_left);
        fm_menubar_pad_left = CLAMP(fm_menubar_pad_left, 0, 30);
        fm_key_file_get_int(kf, "ui", "menubar_pad_right", &fm_menubar_pad_right);
        fm_menubar_pad_right = CLAMP(fm_menubar_pad_right, 0, 30);
        fm_key_file_get_int(kf, "ui", "mark_strip_width", &fm_mark_strip_width);
        fm_mark_strip_width = CLAMP(fm_mark_strip_width, 24, 400);
        sf = g_key_file_get_string(kf, "ui", "location_font", NULL);
        if (sf)
        {
            g_free(fm_location_font);
            fm_location_font = sf[0] ? sf : NULL;
            if (!sf[0])
                g_free(sf);
        }
        sf = g_key_file_get_string(kf, "ui", "cut_label_color", NULL);
        if (sf)
        {
            GdkRGBA rgba;

            if (gdk_rgba_parse(&rgba, sf))
                fm_cut_label_rgb = (((guint)(rgba.red * 255.0 + 0.5) & 0xff) << 16)
                                 | (((guint)(rgba.green * 255.0 + 0.5) & 0xff) << 8)
                                 |  ((guint)(rgba.blue * 255.0 + 0.5) & 0xff);
            g_free(sf);
        }
        sf = g_key_file_get_string(kf, "ui", "copy_label_color", NULL);
        if (sf)
        {
            GdkRGBA rgba;

            if (gdk_rgba_parse(&rgba, sf))
                fm_copy_label_rgb = (((guint)(rgba.red * 255.0 + 0.5) & 0xff) << 16)
                                 | (((guint)(rgba.green * 255.0 + 0.5) & 0xff) << 8)
                                 |  ((guint)(rgba.blue * 255.0 + 0.5) & 0xff);
            g_free(sf);
        }
        if (g_key_file_has_key(kf, "ui", "cut_label_color_on", NULL))
            fm_cut_label_on = g_key_file_get_integer(kf, "ui", "cut_label_color_on", NULL) != 0;
        if (g_key_file_has_key(kf, "ui", "copy_label_color_on", NULL))
            fm_copy_label_on = g_key_file_get_integer(kf, "ui", "copy_label_color_on", NULL) != 0;
        if (g_key_file_has_key(kf, "ui", "color_marks_on_selected", NULL))
            fm_color_marks_on_selected = g_key_file_get_integer(kf, "ui", "color_marks_on_selected", NULL) != 0;
        sf = g_key_file_get_string(kf, "ui", "square_bg_color", NULL);
        if (sf)
        {
            GdkRGBA rgba;

            if (gdk_rgba_parse(&rgba, sf))
                fm_square_bg_rgb = (((guint)(rgba.red * 255.0 + 0.5) & 0xff) << 16)
                                 | (((guint)(rgba.green * 255.0 + 0.5) & 0xff) << 8)
                                 |  ((guint)(rgba.blue * 255.0 + 0.5) & 0xff);
            g_free(sf);
        }
        sf = g_key_file_get_string(kf, "ui", "icon_label_background_color", NULL);
        if (sf)
        {
            GdkRGBA rgba;

            if (gdk_rgba_parse(&rgba, sf))
                fm_icon_label_bg_rgb = (((guint)(rgba.red * 255.0 + 0.5) & 0xff) << 16)
                                     | (((guint)(rgba.green * 255.0 + 0.5) & 0xff) << 8)
                                     |  ((guint)(rgba.blue * 255.0 + 0.5) & 0xff);
            g_free(sf);
        }
        fm_key_file_get_int(kf, "ui", "toolbar_icon_size", &fm_toolbar_icon_size);
        fm_toolbar_icon_size = CLAMP(fm_toolbar_icon_size, 0, 64);
        fm_key_file_get_int(kf, "ui", "side_pane_icon_size", &fm_side_pane_icon_size);
        fm_side_pane_icon_size = CLAMP(fm_side_pane_icon_size, 8, 64);
        fm_key_file_get_int(kf, "ui", "location_text_offset", &fm_location_text_offset);
        fm_location_text_offset = CLAMP(fm_location_text_offset, -10, 10);
        fm_key_file_get_int(kf, "ui", "zoom_text_offset", &fm_zoom_text_offset);
        fm_zoom_text_offset = CLAMP(fm_zoom_text_offset, -10, 10);
        sf = g_key_file_get_string(kf, "ui", "menubar_font", NULL);
        if (sf)
        {
            g_free(fm_menubar_font);
            fm_menubar_font = sf[0] ? sf : NULL;
            if (!sf[0])
                g_free(sf);
        }
        sf = g_key_file_get_string(kf, "ui", "ctxmenu_font", NULL);
        if (sf)
        {
            g_free(fm_ctxmenu_font);
            fm_ctxmenu_font = sf[0] ? sf : NULL;
            if (!sf[0])
                g_free(sf);
        }
        sf = g_key_file_get_string(kf, "ui", "pref_font", NULL);
        if (sf)
        {
            g_free(fm_pref_font);
            fm_pref_font = sf[0] ? sf : NULL;
            if (!sf[0])
                g_free(sf);
        }
        sf = g_key_file_get_string(kf, "ui", "hover_popup_font", NULL);
        if (sf)
        {
            g_free(fm_hover_popup_font);
            fm_hover_popup_font = sf[0] ? sf : NULL;
            if (!sf[0])
                g_free(sf);
        }
        fm_key_file_get_int(kf, "ui", "hover_popup_pad_vertical", &fm_hover_popup_pad_vertical);
        fm_hover_popup_pad_vertical = CLAMP(fm_hover_popup_pad_vertical, -10, 30);
        fm_key_file_get_int(kf, "ui", "hover_popup_pad_horizontal", &fm_hover_popup_pad_horizontal);
        fm_hover_popup_pad_horizontal = CLAMP(fm_hover_popup_pad_horizontal, -10, 30);
        sf = g_key_file_get_string(kf, "ui", "statusbar_font", NULL);
        if (sf)
        {
            g_free(fm_statusbar_font);
            fm_statusbar_font = sf[0] ? sf : NULL;
            if (!sf[0])
                g_free(sf);
        }
    }

    fm_key_file_get_bool(kf, "ui", "media_in_new_tab", &cfg->media_in_new_tab);
    fm_key_file_get_bool(kf, "ui", "desktop_folder_new_win", &cfg->desktop_folder_new_win);
    fm_key_file_get_bool(kf, "ui", "change_tab_on_drop", &cfg->change_tab_on_drop);
    fm_key_file_get_bool(kf, "ui", "close_on_unmount", &cfg->close_on_unmount);
    /* font of the side pane labels, same as view_font below */
    tmp = g_key_file_get_string(kf, "ui", "side_pane_font", NULL);
    if (tmp)
    {
        g_free(cfg->side_pane_font);
        if (tmp[0])
            cfg->side_pane_font = tmp; /* owned by cfg now */
        else
        {
            cfg->side_pane_font = NULL;
            g_free(tmp);
        }
        tmp = NULL;
    }
    /* font of the file view labels, a Pango font description; none = system default */
    tmp = g_key_file_get_string(kf, "ui", "view_font", NULL);
    if (tmp) /* a file without the key must not reset what an earlier file set */
    {
        g_free(cfg->view_font);
        if (tmp[0])
            cfg->view_font = tmp; /* owned by cfg now */
        else
        {
            cfg->view_font = NULL;
            g_free(tmp);
        }
        tmp = NULL;
    }

#if FM_CHECK_VERSION(1, 2, 0)
    fm_key_file_get_bool(kf, "ui", "focus_previous", &cfg->focus_previous);
    tmp_int = FM_SP_NONE;
    tmpv = g_key_file_get_string_list(kf, "ui", "side_pane_mode", NULL, NULL);
    if (tmpv)
    {
        for (i = 0; tmpv[i]; i++)
        {
            tmp = tmpv[i];
            if (strcmp(tmp, "hidden") == 0)
                tmp_int |= FM_SP_HIDE;
            else
            {
                tmp_int &= ~FM_SP_MODE_MASK;
                if (tmp[0] >= '0' && tmp[0] <= '9') /* backward compatibility */
                    tmp_int |= atoi(tmp);
                else /* portable way */
                    tmp_int |= fm_side_pane_get_mode_by_name(tmp);
            }
        }
        g_strfreev(tmpv);
    }
    if ((tmp_int & FM_SP_MODE_MASK) != FM_SP_NONE)
#else
    if(fm_key_file_get_int(kf, "ui", "side_pane_mode", &tmp_int))
#endif
        cfg->side_pane_mode = (FmSidePaneMode)tmp_int;

    /* default values for folder views */
#if FM_CHECK_VERSION(1, 0, 2)
    tmp = g_key_file_get_string(kf, "ui", "view_mode", NULL);
    if (tmp)
    {
        if (tmp[0] >= '0' && tmp[0] <= '9') /* backward compatibility */
            tmp_int = atoi(tmp);
        else /* portable way */
            tmp_int = fm_standard_view_mode_from_str(tmp);
        g_free(tmp);
    }
    if (tmp &&
#else
    if(fm_key_file_get_int(kf, "ui", "view_mode", &tmp_int) &&
#endif
       FM_STANDARD_VIEW_MODE_IS_VALID(tmp_int))
        cfg->view_mode = tmp_int;
    fm_key_file_get_bool(kf, "ui", "show_hidden", &cfg->show_hidden);
    _parse_sort(kf, "ui", &cfg->sort_type, &cfg->sort_by);
#if FM_CHECK_VERSION(1, 0, 2)
    tmpv = g_key_file_get_string_list(kf, "ui", "columns", NULL, NULL);
    if (tmpv)
    {
        g_strfreev(cfg->columns);
        cfg->columns = tmpv;
    }
#endif
    tmpv = g_key_file_get_string_list(kf, "ui", "toolbar", NULL, NULL);
    if (tmpv)
    {
        /* reset defaults */
        cfg->tb.visible = TRUE;
        cfg->tb.new_win = cfg->tb.new_tab = cfg->tb.nav = cfg->tb.home = FALSE;
        /* parse the array */
        for (i = 0; tmpv[i]; i++)
        {
            tmp = tmpv[i];
            if (cfg->tb.visible && strcmp(tmp, "hidden") == 0)
                cfg->tb.visible = FALSE;
            else if (!cfg->tb.new_win && strcmp(tmp, "newwin") == 0)
                cfg->tb.new_win = TRUE;
            else if (!cfg->tb.new_tab && strcmp(tmp, "newtab") == 0)
                cfg->tb.new_tab = TRUE;
            else if (!cfg->tb.nav && strcmp(tmp, "navigation") == 0)
                cfg->tb.nav = TRUE;
            else if (!cfg->tb.home && strcmp(tmp, "home") == 0)
                cfg->tb.home = TRUE;
        }
        g_strfreev(tmpv);
    }
    fm_key_file_get_bool(kf, "ui", "show_statusbar", &cfg->show_statusbar);
    if (g_key_file_has_group(kf, "autorun"))
    {
        tmpv = g_key_file_get_keys(kf, "autorun", NULL, NULL);
        for (i = 0; tmpv[i]; i++)
        {
            tmp = g_key_file_get_string(kf, "autorun", tmpv[i], NULL);
            if (tmp && tmp[0])
            {
                if (tmp[0] == '*')
                    fm_app_config_set_autorun_choice(cfg, tmpv[i],
                                                     tmp[1] ? &tmp[1] : NULL,
                                                     TRUE);
                else
                    fm_app_config_set_autorun_choice(cfg, tmpv[i], tmp, FALSE);
            }
            g_free(tmp);
        }
        g_strfreev(tmpv);
    }
    fm_key_file_get_bool(kf, "ui", "pathbar_mode_buttons", &cfg->pathbar_mode_buttons);
}

/* First run of the default profile: if the user has no
 * conf yet (neither the profile one nor the old-style one
 * the migration below looks for), seed it from the bundled
 * PACKAGE_DATA_DIR/pcmanfm.conf, so a fresh install starts
 * with this fork's settings instead of the stock defaults.
 * An existing conf is never touched, so changes made later
 * persist, and deleting the conf reseeds it. Other
 * profiles are not seeded. A missing bundled file (running
 * uninstalled from the build tree) just means no seeding. */
static void seed_default_profile(const char* name, const char* old_name)
{
    char* user_path;
    char* old_path;
    char* contents = NULL;
    gsize length = 0;

    if(strcmp(name, "default") != 0)
        return;
    user_path = g_build_filename(g_get_user_config_dir(),
                                 PCMANFM_CONFIG_SUBDIR, name,
                                 "pcmanfm.conf", NULL);
    old_path = g_strconcat(g_get_user_config_dir(), "/",
                           PCMANFM_CONFIG_SUBDIR, "/", old_name,
                           ".conf", NULL);
    if(!g_file_test(user_path, G_FILE_TEST_EXISTS)
       && !g_file_test(old_path, G_FILE_TEST_EXISTS)
       && g_file_get_contents(PACKAGE_DATA_DIR "/pcmanfm.conf",
                              &contents, &length, NULL))
    {
        char* dir = g_path_get_dirname(user_path);
        if(g_mkdir_with_parents(dir, 0700) == 0)
            g_file_set_contents(user_path, contents, length, NULL);
        g_free(dir);
        g_free(contents);
    }
    g_free(old_path);
    g_free(user_path);
}

void fm_app_config_load_from_profile(FmAppConfig* cfg, const char* name)
{
    const gchar * const *dirs, * const *dir;
    char *path;
    GKeyFile* kf = g_key_file_new();
    const char* old_name = name;

    if(!name || !*name) /* if profile name is not provided, use 'default' */
    {
        name = "default";
        old_name = "pcmanfm"; /* for compatibility with old versions. */
    }

    seed_default_profile(name, old_name);

    /* load system-wide settings */
    dirs = g_get_system_config_dirs();
    for(dir=dirs;*dir;++dir)
    {
        path = g_build_filename(*dir, "pcmanfm", name, "pcmanfm.conf", NULL);
        if(g_key_file_load_from_file(kf, path, 0, NULL))
            fm_app_config_load_from_key_file(cfg, kf);
        g_free(path);
    }

    /* override system-wide settings with user-specific configuration */

    /* For backward compatibility, try to load old config file and
     * then migrate to new location */
    path = g_strconcat(g_get_user_config_dir(), "/" PCMANFM_CONFIG_SUBDIR "/", old_name, ".conf", NULL);
    if(G_UNLIKELY(g_key_file_load_from_file(kf, path, 0, NULL)))
    {
        char* new_dir;
        /* old config file is found, migrate to new profile format */
        fm_app_config_load_from_key_file(cfg, kf);

        /* create the profile dir */
        new_dir = g_build_filename(g_get_user_config_dir(), PCMANFM_CONFIG_SUBDIR, name, NULL);
        if(g_mkdir_with_parents(new_dir, 0700) == 0)
        {
            /* move the old config file to new location */
            char* new_path = g_build_filename(new_dir, "pcmanfm.conf", NULL);
            rename(path, new_path);
            g_free(new_path);
        }
        g_free(new_dir);
    }
    else
    {
        g_free(path);
        path = g_build_filename(g_get_user_config_dir(), PCMANFM_CONFIG_SUBDIR, name, "pcmanfm.conf", NULL);
        if(g_key_file_load_from_file(kf, path, 0, NULL))
            fm_app_config_load_from_key_file(cfg, kf);
    }
    g_free(path);
    g_key_file_free(kf);

    /* The file views take their size from the zoom levels (tab-page.c). The
     * libfm sizes are only what a view is first built with, so make that the
     * same as the default level: nothing is rebuilt for a size that differs. */
    ((FmConfig*)cfg)->big_icon_size = fm_zoom_sizes[1];
    ((FmConfig*)cfg)->small_icon_size = fm_zoom_sizes[1];
    ((FmConfig*)cfg)->thumbnail_size = fm_zoom_sizes[1];
    /* the side pane icon size is ours too (side_pane_icon_size above),
     * libfm only gets the runtime value its side pane reads */
    ((FmConfig*)cfg)->pane_icon_size = fm_side_pane_icon_size;

#if !FM_CHECK_VERSION(1, 2, 0)
    fc_cache = g_key_file_new();
    path = g_build_filename(g_get_user_config_dir(), PCMANFM_CONFIG_SUBDIR, name,
                            "dir-settings.conf", NULL);
    g_key_file_load_from_file(fc_cache, path, 0, NULL);
    g_free(path);
#endif
}

#if FM_CHECK_VERSION(1, 0, 2)
/* default columns of the search:// view: path of the containing folder as the
   last column (it is widened to fit the longest path once a search is done) */
static char *search_default_columns[] = {
    "name:448", "size:80", "mtime:150", "dirname:440", NULL
};

/* saved column lists from before that change (stock libfm set with
   "desc" and no "dirname", or none at all) are replaced by the default */
static gboolean _search_columns_outdated(char **columns)
{
    gboolean has_desc = FALSE, has_dirname = FALSE;

    for (; columns && *columns; columns++)
    {
        if (strncmp(*columns, "desc", 4) == 0 && ((*columns)[4] == '\0' || (*columns)[4] == ':'))
            has_desc = TRUE;
        else if (strncmp(*columns, "dirname", 7) == 0 && ((*columns)[7] == '\0' || (*columns)[7] == ':'))
            has_dirname = TRUE;
    }
    return has_desc || !has_dirname;
}
#endif

/**
 * fm_app_config_get_config_for_path
 * @path: path to get config
 * @mode: (allow-none) (out): location to save sort mode
 * @by: (allow-none) (out): location to save sort columns
 * @view_mode: (allow-none) (out): location to save view mode
 * @show_hidden: (allow-none) (out): location to save show hidden flag
 * @columns: (allow-none) (out) (transfer none): location to save columns list
 *
 * Returns: %TRUE if @path has individual configuration.
 */
#if FM_CHECK_VERSION(1, 0, 2)
gboolean fm_app_config_get_config_for_path(FmPath *path, FmSortMode *mode,
                                           FmFolderModelCol *by,
#else
gboolean fm_app_config_get_config_for_path(FmPath *path, GtkSortType *mode,
                                           gint *by,
#endif
                                           FmStandardViewMode *view_mode,
                                           gboolean *show_hidden,
                                           char ***columns)
{
    FmPath *sub_path;
    FmFolderConfig *fc;
    gboolean ret = TRUE;

    /* preload defaults */
    if (mode)
        *mode = app_config->sort_type;
    if (by)
        *by = app_config->sort_by;
    if (view_mode)
        *view_mode = app_config->view_mode;
    if (show_hidden)
        *show_hidden = app_config->show_hidden;
#if FM_CHECK_VERSION(1, 0, 2)
    if (columns)
        *columns = app_config->columns;
#endif
    fc = fm_folder_config_open(path);
    if (!fm_folder_config_is_empty(fc))
        _parse_config_for_path(fc, mode, by, view_mode, show_hidden, columns);
    else if (!fm_path_is_native(path))
    {
        /* if path is non-native then try the scheme */
#if FM_CHECK_VERSION(1, 2, 0)
        sub_path = fm_path_get_scheme_path(path);
#else
        for (sub_path = path; fm_path_get_parent(sub_path) != NULL; )
            sub_path = fm_path_get_parent(sub_path);
#endif
        fm_folder_config_close(fc, NULL);
        fc = fm_folder_config_open(sub_path);
        if (!fm_folder_config_is_empty(fc))
        {
            _parse_config_for_path(fc, mode, by, view_mode, show_hidden, columns);
#if FM_CHECK_VERSION(1, 0, 2)
            if (columns && strncmp(fm_path_get_basename(sub_path), "search:", 7) == 0
                && (*columns == NULL || _search_columns_outdated(*columns)))
                *columns = search_default_columns;
#endif
        }
        /* if path is search://... then use predefined values */
        else if (strncmp(fm_path_get_basename(sub_path), "search:", 7) == 0)
        {
            if (view_mode)
                *view_mode = FM_FV_LIST_VIEW;
            if (show_hidden)
                *show_hidden = TRUE;
#if FM_CHECK_VERSION(1, 0, 2)
            if (columns)
            {
                *columns = search_default_columns;
            }
#endif
        }
        else
            ret = FALSE;
    }
    else
        ret = FALSE;
    fm_folder_config_close(fc, NULL);
    return ret;
}

/**
 * @path, @mode, @by, @show_hidden are mandatory
 * @view_mode may be -1 to not change
 * @columns may be %NULL to not change
 */
#if FM_CHECK_VERSION(1, 0, 2)
void fm_app_config_save_config_for_path(FmPath *path, FmSortMode mode,
                                        FmFolderModelCol by,
#else
void fm_app_config_save_config_for_path(FmPath *path, GtkSortType mode, gint by,
#endif
                                        FmStandardViewMode view_mode,
                                        gboolean show_hidden, char **columns)
{
    FmPath *sub_path;
    FmFolderConfig *fc;
#if FM_CHECK_VERSION(1, 0, 2)
    char const *list[5];
    int n = 2;
#endif

    if (path == NULL) /* it seem called too early and folder isn't loaded yet */
        return;
    /* if path is search://... then use search: instead */
#if FM_CHECK_VERSION(1, 2, 0)
    sub_path = fm_path_get_scheme_path(path);
#else
    for (sub_path = path; fm_path_get_parent(sub_path) != NULL; )
        sub_path = fm_path_get_parent(sub_path);
#endif
    if (strncmp(fm_path_get_basename(sub_path), "search:", 7) == 0)
    {
        path = fm_path_new_for_uri("search:///");
        fc = fm_folder_config_open(path);
        fm_path_unref(path);
        /* allow to create new entry only if we got valid columns */
        if (fm_folder_config_is_empty(fc) && (columns != NULL && columns[0] != NULL))
        {
            fm_folder_config_close(fc, NULL);
            /* save columns is mandatory for search view */
            return;
        }
        view_mode = FM_FV_LIST_VIEW; /* search view mode should be immutable */
    }
    else
        fc = fm_folder_config_open(path);
#if FM_CHECK_VERSION(1, 0, 2)
    list[0] = fm_folder_model_col_get_name(by);
    if (list[0] == NULL) /* FM_FOLDER_MODEL_COL_NAME is always valid */
        list[0] = fm_folder_model_col_get_name(FM_FOLDER_MODEL_COL_NAME);
    list[1] = FM_SORT_IS_ASCENDING(mode) ? "ascending" : "descending";
    if (mode & FM_SORT_CASE_SENSITIVE)
        list[n++] = "case";
#if FM_CHECK_VERSION(1, 2, 0)
    if (mode & FM_SORT_NO_FOLDER_FIRST)
        list[n++] = "mingle";
#endif
    list[n] = NULL;
    fm_folder_config_set_string_list(fc, "Sort", list, n);
    if (FM_STANDARD_VIEW_MODE_IS_VALID(view_mode))
        fm_folder_config_set_string(fc, "ViewMode",
                                    fm_standard_view_mode_to_str(view_mode));
    if (columns && columns[0])
        fm_folder_config_set_string_list(fc, "Columns",
                                         (const char *const *)columns,
                                         g_strv_length(columns));
    else if (columns) /* empty list means we should reset columns */
        fm_folder_config_remove_key(fc, "Columns");
#else /* pre-1.0.2 */
    if (FM_FOLDER_VIEW_MODE_IS_VALID(view_mode))
        fm_folder_config_set_integer(fc, "ViewMode", view_mode);
    fm_folder_config_set_integer(fc, "sort_type", mode);
    fm_folder_config_set_integer(fc, "sort_by", by);
#endif
    fm_folder_config_set_boolean(fc, "ShowHidden", show_hidden);
    fm_folder_config_close(fc, NULL);
#if FM_CHECK_VERSION(1, 2, 0)
    /* raise 'changed' flag and schedule config save */
    pcmanfm_save_config(FALSE);
#endif
}

void fm_app_config_clear_config_for_path(FmPath *path)
{
    FmFolderConfig *fc = fm_folder_config_open(path);

    fm_folder_config_purge(fc);
    fm_folder_config_close(fc, NULL);
#if FM_CHECK_VERSION(1, 2, 0)
    /* raise 'changed' flag and schedule config save */
    pcmanfm_save_config(FALSE);
#endif
}

void fm_app_config_save_desktop_config(GString *buf, const char *group, FmDesktopConfig *cfg)
{
    g_string_append_printf(buf, "[%s]\n"
                                "wallpaper_mode=%s\n", group,
                           fm_app_wallpaper_get_mode_name(cfg->wallpaper_mode));
    g_string_append_printf(buf, "wallpaper_common=%d\n", cfg->wallpaper_common);
    if (cfg->wallpapers && cfg->wallpapers_configured > 0)
    {
        int i;

        g_string_append_printf(buf, "wallpapers_configured=%d\n", cfg->wallpapers_configured);
        for (i = 0; i < cfg->wallpapers_configured; i++)
            if (cfg->wallpapers[i])
                g_string_append_printf(buf, "wallpaper%d=%s\n", i, cfg->wallpapers[i]);
    }
    if (cfg->wallpaper_common && cfg->wallpaper)
        g_string_append_printf(buf, "wallpaper=%s\n", cfg->wallpaper);
    g_string_append_printf(buf, "desktop_bg=#%02x%02x%02x\n",
                           cfg->desktop_bg.red/257,
                           cfg->desktop_bg.green/257,
                           cfg->desktop_bg.blue/257);
    g_string_append_printf(buf, "desktop_fg=#%02x%02x%02x\n",
                           cfg->desktop_fg.red/257,
                           cfg->desktop_fg.green/257,
                           cfg->desktop_fg.blue/257);
    g_string_append_printf(buf, "desktop_shadow=#%02x%02x%02x\n",
                           cfg->desktop_shadow.red/257,
                           cfg->desktop_shadow.green/257,
                           cfg->desktop_shadow.blue/257);
    if(cfg->desktop_font && *cfg->desktop_font)
        g_string_append_printf(buf, "desktop_font=%s\n", cfg->desktop_font);
    if(cfg->folder)
        g_string_append_printf(buf, "folder=%s\n", cfg->folder);
    g_string_append_printf(buf, "show_wm_menu=%d\n", cfg->show_wm_menu);
    _save_sort(buf, cfg->desktop_sort_type, cfg->desktop_sort_by);
#if FM_CHECK_VERSION(1, 2, 0)
    g_string_append_printf(buf, "show_documents=%d\n", cfg->show_documents);
    g_string_append_printf(buf, "show_trash=%d\n", cfg->show_trash);
    g_string_append_printf(buf, "show_mounts=%d\n", cfg->show_mounts);
#endif
}

static void _save_choice(gpointer key, gpointer val, gpointer buf)
{
    FmAutorunChoice *choice = val;

    if (!choice->dont_ask && !choice->last_used)
        return;
    g_string_append_printf(buf, "%s=%s%s\n", (char*)key,
                           choice->dont_ask ? "*" : "",
                           choice->last_used ? choice->last_used : "");
}

void fm_app_config_save_profile(FmAppConfig* cfg, const char* name)
{
    char* path = NULL;;
    char* dir_path;

    if(!name || !*name)
        name = "default";

    dir_path = g_build_filename(g_get_user_config_dir(), PCMANFM_CONFIG_SUBDIR, name, NULL);
    if(g_mkdir_with_parents(dir_path, 0700) != -1)
    {
        GString* buf = g_string_sized_new(1024);

        g_string_append(buf, "[config]\n");
        g_string_append_printf(buf, "bm_open_method=%d\n", cfg->bm_open_method);
        /*if(cfg->su_cmd && *cfg->su_cmd)
            g_string_append_printf(buf, "su_cmd=%s\n", cfg->su_cmd);*/
#if FM_CHECK_VERSION(1, 2, 0)
        if (cfg->home_path && cfg->home_path[0]
            && strcmp(cfg->home_path, fm_get_home_dir()) != 0)
            g_string_append_printf(buf, "home_path=%s\n", cfg->home_path);
#endif

        g_string_append(buf, "\n[volume]\n");
        g_string_append_printf(buf, "mount_on_startup=%d\n", cfg->mount_on_startup);
        g_string_append_printf(buf, "mount_removable=%d\n", cfg->mount_removable);
        g_string_append_printf(buf, "autorun=%d\n", cfg->autorun);

        if (g_hash_table_size(cfg->autorun_choices) > 0)
        {
            g_string_append(buf, "\n[autorun]\n");
            g_hash_table_foreach(cfg->autorun_choices, _save_choice, buf);
        }

        g_string_append(buf, "\n[ui]\n");
        g_string_append_printf(buf, "always_show_tabs=%d\n", cfg->always_show_tabs);
        g_string_append_printf(buf, "max_tab_chars=%d\n", cfg->max_tab_chars);
        /* g_string_append_printf(buf, "hide_close_btn=%d\n", cfg->hide_close_btn); */
        g_string_append_printf(buf, "default_win_width=%d\n", cfg->default_win_width);
        g_string_append_printf(buf, "default_win_height=%d\n", cfg->default_win_height);
        g_string_append_printf(buf, "splitter_pos=%d\n", cfg->splitter_pos);
        g_string_append_printf(buf, "startup_veil=%d\nstartup_veil_ms=%d\nstartup_veil_settle_ms=%d\n", fm_startup_veil, fm_startup_veil_ms, fm_startup_veil_settle_ms);
        g_string_append_printf(buf, "folder_veil=%d\nfolder_veil_wait_settle=%d\nfolder_veil_ms=%d\nfolder_veil_settle_ms=%d\n",
                               fm_folder_veil, fm_folder_veil_wait_settle, fm_folder_veil_ms, fm_folder_veil_settle_ms);
        g_string_append_printf(buf, "drop_rebuild=%d\ndrop_rebuild_view=%d\ndrop_complete_failed=%d\n", fm_drop_rebuild, fm_drop_rebuild_full, fm_drop_complete_failed);
        g_string_append_printf(buf, "catfish_ctrl_f=%d\n", fm_catfish_on_ctrl_f);
        g_string_append_printf(buf, "fixed_new_tab=%d\n", fm_fixed_new_tab);
        if (fm_new_tab_location && fm_new_tab_location[0]
            && strcmp(fm_new_tab_location, fm_get_home_dir()) != 0)
            g_string_append_printf(buf, "new_tab_location=%s\n", fm_new_tab_location);
        g_string_append_printf(buf, "alternative_opening_location=%d\n", fm_alternative_opening_location);
        if (fm_opening_location && fm_opening_location[0]
            && strcmp(fm_opening_location, "~/Downloads") != 0)
            g_string_append_printf(buf, "opening_location=%s\n", fm_opening_location);
        g_string_append_printf(buf, "rubber_scroll_speed=%d\nrubber_scroll_rate=%d\nrubber_scroll_sync=%d\n", fm_rubber_scroll_speed, fm_rubber_scroll_rate, fm_rubber_scroll_sync);
        g_string_append_printf(buf, "tame_thumbnailers=%d\n", fm_tame_thumbnailers);
        g_string_append_printf(buf, "search_strip_width=%d\n", fm_search_strip_width);
        g_string_append_printf(buf, "sel_size_limit=%d\nsel_size_staged=%d\n", fm_sel_size_limit, fm_sel_size_staged);
        g_string_append_printf(buf, "open_confirm_limit=%d\nclassic_context_menu=%d\n", fm_open_confirm_limit, fm_classic_context_menu);
        g_string_append_printf(buf, "edit_desktop_files=%d\n", fm_edit_desktop_files);
        g_string_append_printf(buf, "rubber_ramp=%d\nrubber_ramp_factor=%d\nrubber_ramp_seconds=%d\n",
                               fm_rubber_ramp, fm_rubber_ramp_factor, fm_rubber_ramp_secs);
        g_string_append_printf(buf, "video_labels=%d\nvideo_labels_max=%d\n",
                               fm_video_labels, fm_video_labels_max);
        g_string_append_printf(buf, "square_icons=%d\nicon_label_background=%d\n"
                                    "square_bg_color=#%06X\n"
                                    "icon_label_background_color=#%06X\n"
                                    "icon_label_background_ext_left=%d\n"
                                    "icon_label_background_ext_right=%d\n"
                                    "icon_label_background_ext_top=%d\n"
                                    "icon_label_background_ext_bottom=%d\n",
                               fm_square_icons, fm_icon_label_bg,
                               fm_square_bg_rgb & 0xffffff,
                               fm_icon_label_bg_rgb & 0xffffff,
                               fm_icon_label_bg_ext_left, fm_icon_label_bg_ext_right,
                               fm_icon_label_bg_ext_top, fm_icon_label_bg_ext_bottom);
        g_string_append_printf(buf, "square_bg_auto=%d\nicon_label_background_auto=%d\n"
                                    "square_bg_auto_delta=%d\n"
                                    "icon_label_background_auto_delta=%d\n",
                               fm_square_bg_auto, fm_icon_label_bg_auto,
                               fm_square_bg_auto_delta, fm_icon_label_bg_auto_delta);
        g_string_append_printf(buf, "fg_color_mode=%d\nfg_color=#%06X\n",
                               fm_fg_mode, fm_fg_rgb & 0xffffff);
        g_string_append_printf(buf, "theme=%s\n", fm_theme_name ? fm_theme_name : "nordic-darker");
        g_string_append_printf(buf, "icon_theme=%s\n",
                               fm_icon_theme_name ? fm_icon_theme_name
                                                  : "pcmanfm_a_dark_theme");
        g_string_append_printf(buf, "side_pane_padding=%d\n", fm_side_pane_padding);
        g_string_append_printf(buf, "view_column_gap=%d\nview_row_gap=%d\n", fm_view_column_gap, fm_view_row_gap);
        g_string_append_printf(buf, "icon_size_s=%d\nicon_size_m=%d\nicon_size_xl=%d\nicon_size_xxl=%d\n",
                               fm_zoom_sizes[0], fm_zoom_sizes[1], fm_zoom_sizes[2], fm_zoom_sizes[3]);
        g_string_append_printf(buf, "statusbar_height=%d\n", fm_statusbar_height);
        if (fm_statusbar_font && fm_statusbar_font[0])
            g_string_append_printf(buf, "statusbar_font=%s\n", fm_statusbar_font);
        if (fm_tabs_font && fm_tabs_font[0])
            g_string_append_printf(buf, "tab_font=%s\n", fm_tabs_font);
        g_string_append_printf(buf, "tab_height=%d\ntab_pad_left=%d\ntab_pad_right=%d\n"
                                    "tab_pad_top=%d\ntab_pad_bottom=%d\n"
                                    "tab_close_pad_left=%d\n"
                                    "menu_item_gap=%d\nmark_strip_width=%d\n",
                               fm_tab_height, fm_tab_pad_left, fm_tab_pad_right,
                               fm_tab_pad_top, fm_tab_pad_bottom,
                               fm_tab_close_pad_left,
                               fm_menu_item_gap, fm_mark_strip_width);
        if (fm_location_font && fm_location_font[0])
            g_string_append_printf(buf, "location_font=%s\n", fm_location_font);
        g_string_append_printf(buf, "toolbar_icon_size=%d\n", fm_toolbar_icon_size);
        g_string_append_printf(buf, "side_pane_icon_size=%d\n", fm_side_pane_icon_size);
        g_string_append_printf(buf, "location_text_offset=%d\nzoom_text_offset=%d\n",
                               fm_location_text_offset, fm_zoom_text_offset);
        g_string_append_printf(buf, "cut_label_color=#%06X\n", fm_cut_label_rgb & 0xffffff);
        g_string_append_printf(buf, "copy_label_color=#%06X\n", fm_copy_label_rgb & 0xffffff);
        g_string_append_printf(buf, "cut_label_color_on=%d\ncopy_label_color_on=%d\n"
                                    "color_marks_on_selected=%d\n",
                               fm_cut_label_on, fm_copy_label_on,
                               fm_color_marks_on_selected);
        g_string_append_printf(buf, "menubar_pad_top=%d\nmenubar_pad_bottom=%d\n"
                               "menubar_pad_left=%d\nmenubar_pad_right=%d\n",
                               fm_menubar_pad_top, fm_menubar_pad_bottom,
                               fm_menubar_pad_left, fm_menubar_pad_right);
        if (fm_menubar_font && fm_menubar_font[0])
            g_string_append_printf(buf, "menubar_font=%s\n", fm_menubar_font);
        if (fm_ctxmenu_font && fm_ctxmenu_font[0])
            g_string_append_printf(buf, "ctxmenu_font=%s\n", fm_ctxmenu_font);
        if (fm_pref_font && fm_pref_font[0])
            g_string_append_printf(buf, "pref_font=%s\n", fm_pref_font);
        if (fm_hover_popup_font && fm_hover_popup_font[0])
            g_string_append_printf(buf, "hover_popup_font=%s\n", fm_hover_popup_font);
        g_string_append_printf(buf, "hover_popup_pad_vertical=%d\n"
                                    "hover_popup_pad_horizontal=%d\n",
                               fm_hover_popup_pad_vertical,
                               fm_hover_popup_pad_horizontal);
        g_string_append_printf(buf, "media_in_new_tab=%d\n", cfg->media_in_new_tab);
        g_string_append_printf(buf, "desktop_folder_new_win=%d\n", cfg->desktop_folder_new_win);
        g_string_append_printf(buf, "change_tab_on_drop=%d\n", cfg->change_tab_on_drop);
        g_string_append_printf(buf, "close_on_unmount=%d\n", cfg->close_on_unmount);
        if (cfg->view_font && cfg->view_font[0])
            g_string_append_printf(buf, "view_font=%s\n", cfg->view_font);
        if (cfg->side_pane_font && cfg->side_pane_font[0])
            g_string_append_printf(buf, "side_pane_font=%s\n", cfg->side_pane_font);
#if FM_CHECK_VERSION(1, 2, 0)
        g_string_append_printf(buf, "focus_previous=%d\n", cfg->focus_previous);
        g_string_append(buf, "side_pane_mode=");
        if (cfg->side_pane_mode & FM_SP_HIDE)
            g_string_append(buf, "hidden;");
        g_string_append_printf(buf, "%s\n",
                               fm_side_pane_get_mode_name(cfg->side_pane_mode & FM_SP_MODE_MASK));
#else
        g_string_append_printf(buf, "side_pane_mode=%d\n", cfg->side_pane_mode);
#endif
#if FM_CHECK_VERSION(1, 0, 2)
        g_string_append_printf(buf, "view_mode=%s\n", fm_standard_view_mode_to_str(cfg->view_mode));
#else
        g_string_append_printf(buf, "view_mode=%d\n", cfg->view_mode);
#endif
        g_string_append_printf(buf, "show_hidden=%d\n", cfg->show_hidden);
        _save_sort(buf, cfg->sort_type, cfg->sort_by);
#if FM_CHECK_VERSION(1, 0, 2)
        if (cfg->columns && cfg->columns[0])
        {
            char **colptr;

            g_string_append(buf, "columns=");
            for (colptr = cfg->columns; *colptr; colptr++)
                g_string_append_printf(buf, "%s;", *colptr);
            g_string_append_c(buf, '\n');
        }
#endif
        g_string_append(buf, "toolbar=");
        if (!cfg->tb.visible)
            g_string_append(buf, "hidden;");
        if (cfg->tb.new_win)
            g_string_append(buf, "newwin;");
        if (cfg->tb.new_tab)
            g_string_append(buf, "newtab;");
        if (cfg->tb.nav)
            g_string_append(buf, "navigation;");
        if (cfg->tb.home)
            g_string_append(buf, "home;");
        g_string_append_c(buf, '\n');
        g_string_append_printf(buf, "show_statusbar=%d\n", cfg->show_statusbar);
        g_string_append_printf(buf, "pathbar_mode_buttons=%d\n", cfg->pathbar_mode_buttons);

        path = g_build_filename(dir_path, "pcmanfm.conf", NULL);
        g_file_set_contents(path, buf->str, buf->len, NULL);
        g_free(path);
        g_string_free(buf, TRUE);

#if FM_CHECK_VERSION(1, 2, 0)
        /* libfm does not have any profile things */
        fm_folder_config_save_cache();
#else
        fm_folder_config_save_cache(dir_path);
#endif
    }
    g_free(dir_path);
}

void fm_app_config_set_autorun_choice(FmAppConfig *cfg,
                                      const char *content_type,
                                      const char *app, gboolean dont_ask)
{
    FmAutorunChoice *choice;

    if (content_type == NULL)
        return;
    choice = g_hash_table_lookup(cfg->autorun_choices, content_type);
    if (choice)
        g_free(choice->last_used);
    else
    {
        choice = g_slice_new(FmAutorunChoice);
        g_hash_table_insert(cfg->autorun_choices, g_strdup(content_type), choice);
    }
    choice->last_used = g_strdup(app);
    choice->dont_ask = dont_ask;
}

typedef struct
{
    const char *name;
    FmWallpaperMode mode;
} _WPModeDesc;

static const _WPModeDesc _wp_modes[] = {
    { "color", FM_WP_COLOR },
    { "stretch", FM_WP_STRETCH },
    { "fit", FM_WP_FIT },
    { "center", FM_WP_CENTER },
    { "tile", FM_WP_TILE },
    { "crop", FM_WP_CROP },
    { "screen", FM_WP_SCREEN }
};

FmWallpaperMode fm_app_wallpaper_get_mode_by_name(const char *name)
{
    guint i;
    if (name) for (i = 0; i < G_N_ELEMENTS(_wp_modes); i++)
        if (strcmp(_wp_modes[i].name, name) == 0)
            return _wp_modes[i].mode;
    return (FmWallpaperMode)-1;
}

const char *fm_app_wallpaper_get_mode_name(FmWallpaperMode mode)
{
    guint i;
    for (i = 0; i < G_N_ELEMENTS(_wp_modes); i++)
        if (_wp_modes[i].mode == mode)
            return _wp_modes[i].name;
    return NULL;
}

/* ---- User Commands ----
 * Kept in <profile dir>/user_commands.conf, groups [file1]..[file4] for the selected files
 * and folders and [folder1]..[folder4] for the current folder. */

static FmUserCommand user_cmds[FM_USER_CMDS];
static guint user_cmds_save_id = 0;

static char* user_commands_file(gboolean create_dir)
{
    char* dir = pcmanfm_get_profile_dir(create_dir);
    char* file = g_build_filename(dir, "user_commands.conf", NULL);

    g_free(dir);
    return file;
}

static void user_command_group(int i, char* buf, gsize len)
{
    g_snprintf(buf, len, "%s%d", i < FM_USER_CMDS_PER_KIND ? "file" : "folder",
               i % FM_USER_CMDS_PER_KIND + 1);
}

static char* user_command_read(GKeyFile* kf, const char* group, const char* key)
{
    char* value = g_key_file_get_string(kf, group, key, NULL);

    if (!value) /* edited by hand, with a backslash that is no key file escape: as written */
        value = g_key_file_get_value(kf, group, key, NULL);
    return value ? value : g_strdup("");
}

FmUserCommand* fm_user_commands_get(void)
{
    GKeyFile* kf;
    GError* err = NULL;
    char* file;
    char group[16];
    int i;

    if (user_cmds_save_id) /* what is in memory is newer than the file */
        return user_cmds;
    kf = g_key_file_new();
    file = user_commands_file(FALSE);
    if (!g_key_file_load_from_file(kf, file, G_KEY_FILE_NONE, &err))
    {
        if (!g_error_matches(err, G_FILE_ERROR, G_FILE_ERROR_NOENT))
            g_warning("%s: %s", file, err->message);
        g_clear_error(&err);
    }
    for (i = 0; i < FM_USER_CMDS; i++)
    {
        user_command_group(i, group, sizeof group);
        user_cmds[i].enabled = g_key_file_get_boolean(kf, group, "enabled", NULL);
        g_free(user_cmds[i].name);
        user_cmds[i].name = user_command_read(kf, group, "name");
        g_free(user_cmds[i].command);
        user_cmds[i].command = user_command_read(kf, group, "command");
    }
    g_key_file_free(kf);
    g_free(file);
    return user_cmds;
}

static void user_commands_save(void)
{
    GKeyFile* kf = g_key_file_new();
    GError* err = NULL;
    char* file = user_commands_file(TRUE);
    char* data;
    gsize len;
    char group[16];
    int i;

    for (i = 0; i < FM_USER_CMDS; i++)
    {
        user_command_group(i, group, sizeof group);
        g_key_file_set_boolean(kf, group, "enabled", user_cmds[i].enabled);
        g_key_file_set_string(kf, group, "name", user_cmds[i].name ? user_cmds[i].name : "");
        g_key_file_set_string(kf, group, "command",
                              user_cmds[i].command ? user_cmds[i].command : "");
    }
    data = g_key_file_to_data(kf, &len, NULL);
    if (!g_file_set_contents(file, data, len, &err))
    {
        g_warning("%s: %s", file, err->message);
        g_clear_error(&err);
    }
    g_free(data);
    g_free(file);
    g_key_file_free(kf);
}

static gboolean user_commands_save_cb(gpointer unused)
{
    user_cmds_save_id = 0;
    user_commands_save();
    return FALSE;
}

void fm_user_commands_changed(void)
{
    if (!user_cmds_save_id) /* not on every key typed */
        user_cmds_save_id = g_timeout_add(500, user_commands_save_cb, NULL);
}

void fm_user_commands_flush(void)
{
    if (user_cmds_save_id)
    {
        g_source_remove(user_cmds_save_id);
        user_commands_save_cb(NULL);
    }
}

gboolean fm_user_command_is_active(const FmUserCommand* cmd)
{
    const char* p = cmd->command;

    while (p && g_ascii_isspace(*p))
        p++;
    return cmd->enabled && p && *p;
}

/* the length of the placeholder at @p (after the '%'), 0 if there is none */
static gsize user_command_token(const char* p, gboolean* is_folder)
{
    static const char* const tokens[] = { "folder", "files", "file", "f" };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(tokens); i++)
    {
        gsize len = strlen(tokens[i]);

        if (strncmp(p, tokens[i], len) == 0 && !g_ascii_isalnum(p[len]) && p[len] != '_')
        {
            *is_folder = (i == 0);
            return len;
        }
    }
    return 0;
}

/* The shell script of @command. A placeholder becomes a shell parameter, "$@" for the files
 * and FM_FOLDER for the folder, so a file name is never part of the script and cannot be run
 * by it whatever characters it has. Quotes just around a placeholder are taken as meant;
 * inside longer double quotes it expands like a variable does, inside single quotes it stays
 * as typed, as a variable would. "%%f" gives a literal "%f". */
static char* user_command_script(const char* command, gboolean* uses_folder)
{
    GString* out = g_string_new(NULL);
    const char* p = command;
    char quote = 0;
    gboolean folder;
    gsize len;

    *uses_folder = FALSE;
    while (*p)
    {
        if (*p == '\\' && quote != '\'' && p[1])
        {
            g_string_append_len(out, p, 2);
            p += 2;
            continue;
        }
        if (!quote && (*p == '"' || *p == '\'') && p[1] == '%'
            && (len = user_command_token(p + 2, &folder)) && p[2 + len] == *p)
        {
            g_string_append(out, folder ? "\"${FM_FOLDER}\"" : "\"$@\"");
            *uses_folder |= folder;
            p += len + 3;
            continue;
        }
        if (*p == '%' && p[1] == '%' && user_command_token(p + 2, &folder))
        {
            g_string_append_c(out, '%');
            p += 2;
            len = user_command_token(p, &folder);
            g_string_append_len(out, p, len);
            p += len;
            continue;
        }
        if (*p == '%' && quote != '\'' && (len = user_command_token(p + 1, &folder)))
        {
            if (folder)
                g_string_append(out, quote ? "${FM_FOLDER}" : "\"${FM_FOLDER}\"");
            else
                g_string_append(out, quote ? "$@" : "\"$@\"");
            *uses_folder |= folder;
            p += len + 1;
            continue;
        }
        if (*p == quote)
            quote = 0;
        else if (!quote && (*p == '"' || *p == '\''))
            quote = *p;
        g_string_append_c(out, *p++);
    }
    return g_string_free(out, FALSE);
}

gboolean fm_user_command_uses_folder(const FmUserCommand* cmd)
{
    gboolean uses;

    g_free(user_command_script(cmd->command, &uses));
    return uses;
}

gboolean fm_user_command_run(const FmUserCommand* cmd, char** files,
                             const char* folder, GError** error)
{
    gboolean uses_folder, ok;
    char* script = user_command_script(cmd->command, &uses_folder);
    GPtrArray* argv = g_ptr_array_new();
    char** envp = g_get_environ();
    char* cwd;
    int i;

    g_ptr_array_add(argv, "/bin/sh");
    g_ptr_array_add(argv, "-c");
    g_ptr_array_add(argv, script);
    g_ptr_array_add(argv, "sh"); /* $0 */
    for (i = 0; files && files[i]; i++)
        g_ptr_array_add(argv, files[i]);
    g_ptr_array_add(argv, NULL);

    envp = g_environ_setenv(envp, "FM_FOLDER", folder ? folder : "", TRUE);
    if (folder)
        cwd = g_strdup(folder);
    else if (files && files[0]) /* search results: next to the first file */
        cwd = g_path_get_dirname(files[0]);
    else
        cwd = g_strdup(g_get_home_dir());
    envp = g_environ_setenv(envp, "PWD", cwd, TRUE);

    ok = g_spawn_async(cwd, (char**)argv->pdata, envp, G_SPAWN_DEFAULT,
                       NULL, NULL, NULL, error);
    g_free(cwd);
    g_strfreev(envp);
    g_ptr_array_free(argv, TRUE);
    g_free(script);
    return ok;
}
