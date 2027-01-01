/*
 *      main-win.c
 *
 *      Copyright 2009 - 2012 Hong Jen Yee (PCMan) <pcman.tw@gmail.com>
 *      Copyright 2012-2018 Andriy Grytsenko (LStranger) <andrej@rep.kiev.ua>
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

#include <glib/gi18n.h>
#include <gdk/gdkkeysyms.h>

#include <unistd.h> /* for get euid */
#include <sys/types.h>
#include <sys/stat.h>
#include <ctype.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <glib/gstdio.h>
#include <execinfo.h> /* backtrace(), for the find popup diagnostics */

#include <gtk/gtk.h>

#include "pcmanfm.h"

#include "app-config.h"
#include "main-win.h"
#include "pref.h"
#include "tab-page.h"
#include "undo.h"
#include "connect-server.h"
#include "folder-marks.h"

#include "gseal-gtk-compat.h"

/* app-config.c: icon sizes of the S / M / L / H buttons, status bar font
 * ("Family Style Size", NULL = system font at 9 pt) and height (0 = automatic) */
extern gint fm_zoom_sizes[4];
extern void fm_tab_page_veil_next(void); /* tab-page.c: veil the first tab of a new window */
extern void pcmanfm_timing(const char* stage); /* pcmanfm.c: PCMANFM_DEBUG_TIMING=1 */
extern void fm_tab_page_veil_view_change(FmTabPage* page, guint new_size); /* tab-page.c: hide + fade in the view while it is rebuilt */
extern char* fm_statusbar_font;
extern gint fm_statusbar_height;
extern char* fm_menubar_font;
extern char* fm_tabs_font;
extern gint fm_tab_height;
extern gint fm_tab_pad_left; /* app-config.c: Preferences > Display */
extern gint fm_tab_pad_right;
extern gint fm_tab_pad_top;
extern gint fm_tab_pad_bottom;
extern gint fm_tab_close_pad_left;
extern gint fm_menu_item_gap; /* app-config.c: Preferences > Display */
extern gint fm_menubar_pad_top, fm_menubar_pad_bottom; /* the same */
extern gint fm_menubar_pad_left, fm_menubar_pad_right;
extern gint fm_mark_strip_width; /* app-config.c: Preferences > Display */
extern char* fm_location_font;
extern gint fm_toolbar_icon_size;
extern gint fm_location_text_offset; /* app-config.c: Preferences > Display */
extern gint fm_zoom_text_offset; /* app-config.c: Preferences > Display */
extern gboolean fm_tab_page_drag_active(void); /* tab-page.c: is one of our drags open and not too old */
static void trash_button_dnd_init(FmMainWin* win, GtkUIManager* ui);

#if GTK_CHECK_VERSION(3, 0, 0)
static void fm_main_win_destroy(GtkWidget *object);
#else
static void fm_main_win_destroy(GtkObject *object);
#endif

static void fm_main_win_finalize(GObject *object);
G_DEFINE_TYPE(FmMainWin, fm_main_win, GTK_TYPE_WINDOW);

static void update_statusbar(FmMainWin* win);

static gboolean on_focus_in(GtkWidget* w, GdkEventFocus* evt);
static gboolean on_key_press_event(GtkWidget* w, GdkEventKey* evt);
static gboolean on_button_press_event(GtkWidget* w, GdkEventButton* evt);
static gboolean on_scroll_event(GtkWidget* w, GdkEventScroll* evt);

static void bounce_action(GtkAction* act, FmMainWin* win);

static void on_new_win(GtkAction* act, FmMainWin* win);
static void on_new_tab(GtkAction* act, FmMainWin* win);
static void on_close_tab(GtkAction* act, FmMainWin* win);
static void on_close_win(GtkAction* act, FmMainWin* win);
static void on_open(GtkAction* act, FmMainWin* win);
static void on_paste_auto_rename(GtkAction* act, FmMainWin* win);

static void on_link(GtkAction* act, FmMainWin* win);
static void on_copy_to(GtkAction* act, FmMainWin* win);
static void on_move_to(GtkAction* act, FmMainWin* win);
static void on_rename(GtkAction* act, FmMainWin* win);
static void on_undo(GtkAction* act, FmMainWin* win);
static void on_trash(GtkAction* act, FmMainWin* win);
static void on_del(GtkAction* act, FmMainWin* win);
static void on_copy_path(GtkAction* act, FmMainWin* win);
static void on_preference(GtkAction* act, FmMainWin* win);

static void on_add_bookmark(GtkAction* act, FmMainWin* win);

static void on_go(GtkAction* act, FmMainWin* win);
static void on_go_back(GtkAction* act, FmMainWin* win);
static void on_go_forward(GtkAction* act, FmMainWin* win);
static void on_go_up(GtkAction* act, FmMainWin* win);
static void on_go_home(GtkAction* act, FmMainWin* win);
static void on_go_desktop(GtkAction* act, FmMainWin* win);
static void on_go_trash(GtkAction* act, FmMainWin* win);
static void on_go_computer(GtkAction* act, FmMainWin* win);
static void on_go_network(GtkAction* act, FmMainWin* win);
static void on_go_apps(GtkAction* act, FmMainWin* win);
static void on_go_connect(GtkAction* act, FmMainWin* win);
static void on_reload(GtkAction* act, FmMainWin* win);
#if FM_CHECK_VERSION(1, 0, 2)
static void on_filter(GtkAction* act, FmMainWin* win);
#endif
static void on_show_hidden(GtkToggleAction* act, FmMainWin* win);
#if FM_CHECK_VERSION(1, 2, 0)
static void on_mingle_dirs(GtkToggleAction* act, FmMainWin* win);
#endif
#if FM_CHECK_VERSION(1, 0, 2)
static void on_sort_ignore_case(GtkToggleAction* act, FmMainWin* win);
#endif
static void on_save_per_folder(GtkToggleAction* act, FmMainWin* win);
static void on_folder_mark_set(GtkMenuItem* item, FmMainWin* win);
static void on_folder_mark_clear(GtkAction* act, FmMainWin* win);
static void on_show_marks_file(GtkMenuItem* item, FmMainWin* win);
static void on_scrub_marks_file(GtkMenuItem* item, FmMainWin* win);
static void on_show_side_pane(GtkToggleAction* act, FmMainWin* win);
static void on_dual_pane(GtkToggleAction* act, FmMainWin* win);
static void on_show_toolbar(GtkToggleAction *action, FmMainWin *win);
static void on_toolbar_new_win(GtkToggleAction *act, FmMainWin *win);
static void on_toolbar_new_tab(GtkToggleAction *act, FmMainWin *win);
static void on_toolbar_nav(GtkToggleAction *act, FmMainWin *win);
static void on_toolbar_home(GtkToggleAction *act, FmMainWin *win);
static void on_show_status(GtkToggleAction *action, FmMainWin *win);
static void on_change_mode(GtkRadioAction* act, GtkRadioAction *cur, FmMainWin* win);
static void on_sort_by(GtkRadioAction* act, GtkRadioAction *cur, FmMainWin* win);
static void on_sort_type(GtkRadioAction* act, GtkRadioAction *cur, FmMainWin* win);
static void on_side_pane_mode(GtkRadioAction* act, GtkRadioAction *cur, FmMainWin* win);
static void on_show_places(GtkToggleAction* act, FmMainWin* win);
static void update_show_places(FmMainWin* win, int mode);
static void on_about(GtkAction* act, FmMainWin* win);
static void on_key_nav_list(GtkAction* act, FmMainWin* win);
static void on_open_in_terminal(GtkAction* act, FmMainWin* win);
/*static void on_open_as_root(GtkAction* act, FmMainWin* win);*/
static void on_catfish_search(GtkAction* act, FmMainWin* win);
void fm_main_win_apply_search_keys(void);
static void on_extract_to_subfolder(GtkAction* act, FmMainWin* win);
static void on_copy_file_name(GtkAction* act, FmMainWin* win);
static void on_empty_trash(GtkAction* act, FmMainWin* win);
static gboolean on_trash_button_press(GtkWidget* w, GdkEventButton* evt, FmMainWin* win);
static gboolean on_trash_popup_menu(GtkWidget* w, FmMainWin* win);
static void on_ctx_properties(GtkAction* act, FmMainWin* win);
static void on_extract_here(GtkAction* act, FmMainWin* win);
static void on_compress(GtkAction* act, FmMainWin* win);
static void on_open_containing_folder(GtkAction* act, FmMainWin* win);
static void on_show_file(GtkAction* act, FmMainWin* win);
#if FM_CHECK_VERSION(1, 0, 2)
static void on_search(GtkAction* act, FmMainWin* win);
#endif
#if FM_CHECK_VERSION(1, 2, 0)
static void on_launch(GtkAction* act, FmMainWin* win);
#endif
static void on_fullscreen(GtkToggleAction* act, FmMainWin* win);

static void on_location(GtkAction* act, FmMainWin* win);

static void on_size_increment(GtkAction *act, FmMainWin *win);
static void on_size_decrement(GtkAction *act, FmMainWin *win);
static void on_size_default(GtkAction *act, FmMainWin *win);
static void update_zoom_buttons(FmMainWin* win);
static void on_zoom_button_clicked(GtkToolButton* btn, FmMainWin* win);

static void pending_first_tab_flush(FmMainWin* win); /* build the deferred first tab now */
static gboolean pending_first_tab_cancel(FmMainWin* win); /* drop it; TRUE if there was one */
static void on_notebook_switch_page(GtkNotebook* nb, gpointer* page, guint num, FmMainWin* win);
static void on_notebook_page_added(GtkNotebook* nb, GtkWidget* page, guint num, FmMainWin* win);
static void on_notebook_page_removed(GtkNotebook* nb, GtkWidget* page, guint num, FmMainWin* win);

#include "main-win-ui.c" /* ui xml definitions and actions */

static GSList* all_wins = NULL;
static GtkAboutDialog* about_dlg = NULL;
static GtkWidget* key_nav_list_dlg = NULL;

static GQuark main_win_qdata;

extern gboolean fm_fixed_new_tab; /* app-config.c: Preferences > General */
extern char* fm_new_tab_location;

/* A search tab remembers the folder the search was started in: Backspace
 * and Go to parent folder show that folder in the same tab instead of
 * going up from search://. The folder is kept on the page, so it
 * survives navigating away to a result and back to the results. */
#define SEARCH_ORIGIN_KEY "fm-search-origin"

static FmPath* search_origin(FmTabPage* page)
{
    FmPath* cwd = page ? fm_tab_page_get_cwd(page) : NULL;
    char* disp = cwd ? fm_path_display_name(cwd, TRUE) : NULL;
    gboolean search = disp && g_str_has_prefix(disp, "search:");

    g_free(disp);
    return search ? g_object_get_data(G_OBJECT(page), SEARCH_ORIGIN_KEY) : NULL;
}

static gboolean go_search_origin(FmMainWin* win)
{
    FmPath* origin = search_origin(win->current_page);

    if (!origin)
        return FALSE;
    fm_main_win_chdir(win, origin); /* history keeps the results one Back away */
    return TRUE;
}

static void fm_main_win_class_init(FmMainWinClass *klass)
{
    GObjectClass *g_object_class = G_OBJECT_CLASS(klass);
    GtkWidgetClass* widget_class = GTK_WIDGET_CLASS(klass);
#if GTK_CHECK_VERSION(3, 0, 0)
    widget_class->destroy = fm_main_win_destroy;
#else
    GtkObjectClass* gtk_object_class = GTK_OBJECT_CLASS(klass);
    gtk_object_class->destroy = fm_main_win_destroy;
#endif
    g_object_class = G_OBJECT_CLASS(klass);
    g_object_class->finalize = fm_main_win_finalize;

    widget_class = (GtkWidgetClass*)klass;
    widget_class->focus_in_event = on_focus_in;
    widget_class->key_press_event = on_key_press_event;
    widget_class->button_press_event = on_button_press_event;
    widget_class->scroll_event = on_scroll_event;

    fm_main_win_parent_class = (GtkWindowClass*)g_type_class_peek(GTK_TYPE_WINDOW);

    main_win_qdata = g_quark_from_static_string("FmMainWin::data");
}

static gboolean idle_focus_view(gpointer user_data)
{
    FmMainWin* win = (FmMainWin*)user_data;
    /* window might be destroyed already */
    if(g_source_is_destroyed(g_main_current_source()))
        return FALSE;
    if(win->folder_view)
        gtk_widget_grab_focus(GTK_WIDGET(win->folder_view));
    win->idle_handler = 0;
    return FALSE;
}

static void on_location_activate(GtkEntry* entry, FmMainWin* win)
{
    FmPath* path = fm_path_entry_get_path(FM_PATH_ENTRY(entry));

    /* bug #3615243 seems to be thread-related issue, let ref the path now */
    fm_path_ref(path);
    fm_main_win_chdir(win, path);
    fm_path_unref(path);
    if (app_config->pathbar_mode_buttons)
    {
        /* recover from Ctrl+L mode change */
        gtk_widget_hide(GTK_WIDGET(win->location));
        gtk_widget_hide(gtk_ui_manager_get_widget(win->ui, "/toolbar/Go"));
        gtk_widget_show(GTK_WIDGET(win->path_bar));
    }

    /* FIXME: due to bug #650114 in GTK+, GtkEntry still call a
     * idle function for GtkEntryCompletion even if the completion
     * is set to NULL. This causes crash in pcmanfm since libfm
     * set GtkCompletition to NULL when FmPathEntry loses its
     * focus. Hence the bug is triggered when we set focus to
     * the folder view, which in turns causes FmPathEntry to lose focus.
     *
     * See related bug reports for more info:
     * https://bugzilla.gnome.org/show_bug.cgi?id=650114
     * https://sourceforge.net/tracker/?func=detail&aid=3308324&group_id=156956&atid=801864
     *
     * So here is a quick fix:
     * Set the focus to folder view in our own idle handler with lower
     * priority than GtkEntry's idle function (They use G_PRIORITY_HIGH).
     */
    if(win->idle_handler == 0)
        win->idle_handler = gdk_threads_add_idle_full(G_PRIORITY_LOW, idle_focus_view, win, NULL);
}

static void on_path_bar_chdir(FmPathBar *bar, FmPath *path, FmMainWin *win)
{
    fm_main_win_chdir(win, path);
}

static void on_path_bar_mode(GtkRadioAction *act, GtkRadioAction *cur, FmMainWin *win)
{
    int mode = gtk_radio_action_get_current_value(cur);

    if (app_config->pathbar_mode_buttons != mode)
    {
        app_config->pathbar_mode_buttons = mode;
        pcmanfm_save_config(FALSE);
    }
    gtk_widget_set_visible(GTK_WIDGET(win->location), mode == 0);
    gtk_widget_set_visible(gtk_ui_manager_get_widget(win->ui, "/toolbar/Go"), mode == 0);
    gtk_widget_set_visible(GTK_WIDGET(win->path_bar), mode);
}

static void update_sort_menu(FmMainWin* win)
{
    GtkAction* act;
    FmFolderView* fv = win->folder_view;
    GtkSortType type;
#if FM_CHECK_VERSION(1, 0, 2)
    FmFolderModelCol by;
    FmSortMode mode;

    if (win->in_update)
        return;
    win->in_update = TRUE;
    /* we have to update this any time */
    act = gtk_ui_manager_get_action(win->ui, "/menubar/ViewMenu/SavePerFolder");
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act), win->current_page->own_config);
    win->in_update = FALSE;
    if(fv == NULL || fm_folder_view_get_model(fv) == NULL)
        /* since 1.0.2 libfm have sorting only in FmFolderModel therefore
           if there is no model then we cannot get last sorting from it */
        return;
    if(!fm_folder_model_get_sort(fm_folder_view_get_model(fv), &by, &mode))
        return;
    type = FM_SORT_IS_ASCENDING(mode) ? GTK_SORT_ASCENDING : GTK_SORT_DESCENDING;
    /* we don't handle extended modes in radio actions so do that here */
    if(mode != win->current_page->sort_type)
    {
        win->current_page->sort_type = mode;
        if (win->current_page->own_config)
        {
            fm_app_config_save_config_for_path(fm_folder_view_get_cwd(fv),
                                               mode, by, -1,
                                               win->current_page->show_hidden,
                                               NULL);
        }
        else
        {
            app_config->sort_type = mode;
            pcmanfm_save_config(FALSE);
        }
    }
#else
    FmFolderModelViewCol by = fm_folder_view_get_sort_by(fv);

    type = fm_folder_view_get_sort_type(fv);
#endif
    win->in_update = TRUE;
    act = gtk_ui_manager_get_action(win->ui, "/menubar/ViewMenu/Sort/Asc");
    gtk_radio_action_set_current_value(GTK_RADIO_ACTION(act), type);
    act = gtk_ui_manager_get_action(win->ui, "/menubar/ViewMenu/Sort/ByName");
#if FM_CHECK_VERSION(1, 0, 2)
    if(by == FM_FOLDER_MODEL_COL_DEFAULT)
        by = FM_FOLDER_MODEL_COL_NAME;
#endif
    gtk_radio_action_set_current_value(GTK_RADIO_ACTION(act), by);
#if FM_CHECK_VERSION(1, 0, 2)
    act = gtk_ui_manager_get_action(win->ui, "/menubar/ViewMenu/Sort/SortIgnoreCase");
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act),
                                 (mode & FM_SORT_CASE_SENSITIVE) == 0);
#endif
#if FM_CHECK_VERSION(1, 2, 0)
    act = gtk_ui_manager_get_action(win->ui, "/menubar/ViewMenu/Sort/MingleDirs");
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act),
                                 (mode & FM_SORT_NO_FOLDER_FIRST) != 0);
#endif
    win->in_update = FALSE;
}

static void update_view_menu(FmMainWin* win)
{
    GtkAction* act;
    FmFolderView* fv = win->folder_view;

    act = gtk_ui_manager_get_action(win->ui, "/menubar/ViewMenu/ShowHidden");
    if (win->in_update)
        return;
    win->in_update = TRUE;
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act), fm_folder_view_get_show_hidden(fv));
    gtk_radio_action_set_current_value(win->first_view_mode,
                                       fm_standard_view_get_mode(FM_STANDARD_VIEW(fv)));
    win->in_update = FALSE;
}

/* View > Marking of the selected file: each color is a wide strip, applied to
 * the selected files and folders. The strip of the color the selected items
 * have shows a check mark if they all share one, the strips need at least one
 * selected item and "Clear" a marked one. The
 * state is read each time the View menu is opened, so it is right for every
 * window and tab without any bookkeeping. */
#if GTK_CHECK_VERSION(3, 0, 0)
static gboolean on_mark_strip_draw(GtkWidget* strip, cairo_t* cr, gpointer user_data)
{
    guint rgb = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(strip), "fm-mark-color"));
    double w = gtk_widget_get_allocated_width(strip), h = gtk_widget_get_allocated_height(strip);
    double r = ((rgb >> 16) & 0xff) / 255.0, g = ((rgb >> 8) & 0xff) / 255.0, b = (rgb & 0xff) / 255.0;
    double rad = 3.0;

    /* rounded rectangle */
    cairo_new_sub_path(cr);
    cairo_arc(cr, w - 0.5 - rad, 0.5 + rad,     rad, -G_PI / 2, 0);
    cairo_arc(cr, w - 0.5 - rad, h - 0.5 - rad, rad, 0,          G_PI / 2);
    cairo_arc(cr, 0.5 + rad,     h - 0.5 - rad, rad, G_PI / 2,   G_PI);
    cairo_arc(cr, 0.5 + rad,     0.5 + rad,     rad, G_PI,       3 * G_PI / 2);
    cairo_close_path(cr);
    cairo_set_source_rgb(cr, r, g, b);
    cairo_fill_preserve(cr);
    cairo_set_source_rgba(cr, 0, 0, 0, 0.3); /* thin outline: light colors stay visible on a light menu */
    cairo_set_line_width(cr, 1.0);
    cairo_stroke(cr);
    if (g_object_get_data(G_OBJECT(strip), "fm-mark-checked"))
    {
        double c = (0.2126 * r + 0.7152 * g + 0.0722 * b) > 0.55 ? 0.0 : 1.0; /* black or white tick */
        double cx = w / 2, cy = h / 2;

        cairo_set_source_rgb(cr, c, c, c);
        cairo_set_line_width(cr, 2.0);
        cairo_move_to(cr, cx - 5, cy);
        cairo_line_to(cr, cx - 2, cy + 3);
        cairo_line_to(cr, cx + 4, cy - 3);
        cairo_stroke(cr);
    }
    return TRUE;
}
#endif

static void update_folder_marks_menu(FmMainWin* win)
{
    /* what the selection looks like: how many items, are any marked, and if
       they all have the same mark which one (that strip gets the check mark) */
    FmFileInfoList* files = win->folder_view ? fm_folder_view_dup_selected_files(win->folder_view) : NULL;
    gboolean any_marked = FALSE, mixed = FALSE;
    guint common = 0;
    int n_sel = 0;
    GtkAction* act;
    GtkWidget* item;
    int pi;

    if (files)
    {
        GList* l;

        for (l = fm_file_info_list_peek_head_link(files); l; l = l->next)
        {
            FmFileInfo* fi = FM_FILE_INFO(l->data);
            guint color;

            color = fm_folder_marks_get(fm_file_info_get_path(fi));
            if (n_sel++ == 0)
                common = color;
            else if (color != common)
                mixed = TRUE;
            if (color)
                any_marked = TRUE;
        }
        fm_file_info_list_unref(files);
    }
    if (mixed)
        common = 0;

    act = gtk_ui_manager_get_action(win->ui, "/menubar/ViewMenu/FolderMarks/MarkClear");
    if (act)
        gtk_action_set_sensitive(act, any_marked);
    for (pi = 0; pi < 2; pi++) /* the View menu and the menu of the file view */
    {
    item = gtk_ui_manager_get_widget(win->ui, pi ? "/FileViewPopup/FolderMarks" : "/menubar/ViewMenu/FolderMarks");
    item = item ? gtk_menu_item_get_submenu(GTK_MENU_ITEM(item)) : NULL;
    if (item)
    {
        GList* kids = gtk_container_get_children(GTK_CONTAINER(item)), *l;

        for (l = kids; l; l = l->next)
        {
            GtkWidget* kid = l->data;
            guint color = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(kid), "fm-mark-color"));
            GtkWidget* strip;

            if (!color) /* "Clear" and the separator */
                continue;
            gtk_widget_set_sensitive(kid, n_sel > 0);
            strip = gtk_bin_get_child(GTK_BIN(kid));
            gtk_widget_set_size_request(strip, fm_mark_strip_width, 14);
            g_object_set_data(G_OBJECT(strip), "fm-mark-checked", (common && color == common) ? GINT_TO_POINTER(1) : NULL);
            gtk_widget_queue_draw(strip);
        }
        g_list_free(kids);
    }
    }
}

static void ctx_menu_ensure(FmMainWin* win); /* below: build it if it is not built yet */

static void on_view_menu_show(GtkWidget* menu, FmMainWin* win)
{
    ctx_menu_ensure(win); /* the marks strips, if the idle has not built them */
    update_folder_marks_menu(win);
}

/* A .desktop launcher or link on a local disk. libfm leaves "Rename" off for them (the name shown is
 * the Name= of the entry, which GIO cannot change), but the file name can be renamed like any other. */
static gboolean is_local_desktop_entry(FmFileInfo* fi)
{
    return fi && fm_path_is_native(fm_file_info_get_path(fi))
           && (fm_file_info_is_desktop_entry(fi) || fm_file_info_is_shortcut(fi));
}

/* "Move to Trash" is "Restore to Trash" while the trash can itself is shown. Both the Edit menu
 * and the right-click menu use the one action "ToTrash", so setting it here changes both. */
static gboolean win_shows_trash(FmMainWin* win)
{
    FmPath* cwd = win->folder_view ? fm_folder_view_get_cwd(win->folder_view) : NULL;

    return cwd && fm_path_is_trash(cwd);
}

static void update_trash_action(FmMainWin* win, gboolean in_trash)
{
    GtkAction* act = gtk_ui_manager_get_action(win->ui, "/menubar/EditMenu/ToTrash");

    if (!act)
        return;
    gtk_action_set_label(act, in_trash ? _("_Restore from Trash") : _("Move to _Trash"));
    gtk_action_set_stock_id(act, in_trash ? GTK_STOCK_UNDELETE : GTK_STOCK_DELETE);
}

static void update_file_menu(FmMainWin* win, FmPath *path)
{
    GtkAction *act;

    update_trash_action(win, path && fm_path_is_trash(path));
    /* FmFolderView *fv = win->folder_view; */
    gboolean can_term = pcmanfm_can_open_path_in_terminal(path);

    act = gtk_ui_manager_get_action(win->ui, "/menubar/ToolMenu/Term");
    gtk_action_set_sensitive(act, path && can_term);
#if FM_CHECK_VERSION(1, 2, 0)
    act = gtk_ui_manager_get_action(win->ui, "/menubar/ToolMenu/Launch");
    gtk_action_set_sensitive(act, path && can_term);
#endif
    act = gtk_ui_manager_get_action(win->ui, "/menubar/GoMenu/Up");
    /* in search results the parent folder is the folder searched,
     * even when the search path itself has no parent */
    gtk_action_set_sensitive(act, path && (fm_path_get_parent(path)
                                           || search_origin(win->current_page)));
}

static void on_folder_view_sort_changed(FmFolderView* fv, FmMainWin* win)
{
    if(fv != win->folder_view)
        return;
    update_sort_menu(win);
}

/* ---- Tools: extract one archive into a new subfolder named after the archive ---- */

static gboolean is_extractable_archive(FmArchiver *archiver, FmFileInfo *fi)
{
    FmMimeType *mime;

    if (fm_file_info_is_dir(fi))
        return FALSE;
    mime = fm_file_info_get_mime_type(fi);
    return mime && fm_archiver_is_mime_type_supported(archiver,
                                                      fm_mime_type_get_type(mime));
}

/* "catdog.zip" -> "catdog", "catdog.tar.gz" -> "catdog", "catdog" -> "catdog" */
static char *archive_base_name(const char *name)
{
    char *base = g_strdup(name);
    char *dot = strstr(base, ".tar");

    if (dot && dot != base && (dot[4] == '\0' || dot[4] == '.'))
        *dot = '\0';
    else if ((dot = strrchr(base, '.')) && dot != base)
        *dot = '\0';
    return base;
}

static void on_folder_view_sel_changed(FmFolderView* fv, gint n_sel, FmMainWin* win)
{
    GtkAction* act;
    gboolean has_selected = n_sel > 0;
    gboolean can_extract;
    static int prof = -1; /* PCMANFM_SEL_PROFILE=1: time this handler, see tab-page.c */
    gint64 t_enter = 0;

    if (prof < 0)
    {
        const char* e = g_getenv("PCMANFM_SEL_PROFILE");

        prof = (e && *e && strcmp(e, "0") != 0);
    }
    if (prof)
        t_enter = g_get_monotonic_time();
    if(fv != win->folder_view)
        return;
    act = gtk_ui_manager_get_action(win->ui, "/menubar/EditMenu/Cut");
    gtk_action_set_sensitive(act, has_selected);
    act = gtk_ui_manager_get_action(win->ui, "/menubar/EditMenu/Copy");
    gtk_action_set_sensitive(act, has_selected);
    update_trash_action(win, win_shows_trash(win));
    act = gtk_ui_manager_get_action(win->ui, "/menubar/EditMenu/ToTrash");
    gtk_action_set_sensitive(act, has_selected);
    act = gtk_ui_manager_get_action(win->ui, "/menubar/EditMenu/Del");
    gtk_action_set_sensitive(act, has_selected);
    act = gtk_ui_manager_get_action(win->ui, "/menubar/EditMenu/CopyPath");
    gtk_action_set_sensitive(act, has_selected);
    act = gtk_ui_manager_get_action(win->ui, "/menubar/EditMenu/Link");
    gtk_action_set_sensitive(act, has_selected);
    act = gtk_ui_manager_get_action(win->ui, "/menubar/EditMenu/CopyTo");
    gtk_action_set_sensitive(act, has_selected);
    act = gtk_ui_manager_get_action(win->ui, "/menubar/EditMenu/MoveTo");
    gtk_action_set_sensitive(act, has_selected);
    act = gtk_ui_manager_get_action(win->ui, "/menubar/EditMenu/FileProp");
    gtk_action_set_sensitive(act, has_selected);
    /* special handling for 'Rename' option: we can rename only single file,
       and also because GIO doesn't support changing the .desktop files
       display names, therefore we have to disable it in some cases */
    has_selected = FALSE;
    can_extract = FALSE;
    if (n_sel == 1)
    {
        FmFileInfoList *files = fm_folder_view_dup_selected_files(fv);
        FmFileInfo *fi = fm_file_info_list_peek_head(files);
        FmArchiver *archiver = fm_archiver_get_default();
        if (is_local_desktop_entry(fi))
            has_selected = TRUE; /* the file name is renamed, not the Name= */
        else
#if FM_CHECK_VERSION(1, 2, 0)
        if (fm_file_info_can_set_name(fi))
#endif
          if (!fm_file_info_is_shortcut(fi) && !fm_file_info_is_desktop_entry(fi))
            has_selected = TRUE;
        /* Extract to New Subfolder: one archive only */
        can_extract = archiver && is_extractable_archive(archiver, fi)
                      && fm_path_is_native(fm_file_info_get_path(fi));
        fm_file_info_list_unref(files);
    }
    else if (n_sel > 1 && n_sel <= 200) /* same limit as the right-click archive scan */
    {
        /* Extract Here: every selected item is a local archive */
        FmArchiver *archiver = fm_archiver_get_default();
        FmFileInfoList *files = archiver ? fm_folder_view_dup_selected_files(fv) : NULL;
        gboolean all = (files != NULL);
        GList *l;

        for (l = files ? fm_file_info_list_peek_head_link(files) : NULL; l; l = l->next)
        {
            FmFileInfo *fi = FM_FILE_INFO(l->data);

            if (!fm_path_is_native(fm_file_info_get_path(fi))
                || !is_extractable_archive(archiver, fi))
            {
                all = FALSE;
                break;
            }
        }
        if (files)
            fm_file_info_list_unref(files);
        can_extract = all; /* parent Extract menu; subfolder entry stays off when n_sel != 1 */
    }
    act = gtk_ui_manager_get_action(win->ui, "/menubar/EditMenu/Rename");
    gtk_action_set_sensitive(act, has_selected);
    /* Tools > Extract submenu: grey out when not useful (do not hide) */
    act = gtk_ui_manager_get_action(win->ui, "/menubar/ToolMenu/ExtractMenu");
    if (act)
        gtk_action_set_sensitive(act, can_extract);
    act = gtk_ui_manager_get_action(win->ui, "/menubar/ToolMenu/ExtractMenu/ExtractToSubfolder");
    if (!act)
        act = gtk_ui_manager_get_action(win->ui, "/menubar/ToolMenu/ExtractToSubfolder");
    if (act)
        gtk_action_set_sensitive(act, can_extract && n_sel == 1);
    act = gtk_ui_manager_get_action(win->ui, "/menubar/ToolMenu/ExtractMenu/ExtractHere");
    if (!act)
        act = gtk_ui_manager_get_action(win->ui, "/menubar/ToolMenu/ExtractHere");
    if (act)
        gtk_action_set_sensitive(act, can_extract);
    if (prof && n_sel >= 2)
        g_debug("selprof win: n=%d | menu actions and the rest of the window's handler %.2f ms",
                n_sel, (g_get_monotonic_time() - t_enter) / 1000.0);
}

static gboolean on_view_key_press_event(FmFolderView* fv, GdkEventKey* evt, FmMainWin* win)
{
    switch(evt->keyval)
    {
    case GDK_KEY_BackSpace:
        on_go_up(NULL, win);
        break;
    }
    return FALSE;
}

static void on_bookmark(GtkMenuItem* mi, FmMainWin* win)
{
    FmPath* path = (FmPath*)g_object_get_qdata(G_OBJECT(mi), main_win_qdata);
    switch(app_config->bm_open_method)
    {
    case FM_OPEN_IN_CURRENT_TAB: /* current tab */
        fm_main_win_chdir(win, path);
        break;
    case FM_OPEN_IN_NEW_TAB: /* new tab */
        fm_main_win_add_tab(win, path);
        break;
    case FM_OPEN_IN_NEW_WINDOW: /* new window */
        fm_main_win_add_win(win, path);
        break;
    }
}

static void create_bookmarks_menu(FmMainWin* win)
{
    const GList *list, *l;
    GtkWidget* mi;
    int i = 0;

#if FM_CHECK_VERSION(1, 0, 2)
    list = fm_bookmarks_get_all(win->bookmarks);
#else
    list = fm_bookmarks_list_all(win->bookmarks);
#endif
    for(l=list;l;l=l->next)
    {
        FmBookmarkItem* item = (FmBookmarkItem*)l->data;
        mi = gtk_image_menu_item_new_with_label(item->name);
        gtk_widget_show(mi);
        g_object_set_qdata_full(G_OBJECT(mi), main_win_qdata,
                                fm_path_ref(item->path), (GDestroyNotify)fm_path_unref);
        g_signal_connect(mi, "activate", G_CALLBACK(on_bookmark), win);
        gtk_menu_shell_insert(win->bookmarks_menu, mi, i);
        ++i;
    }
#if FM_CHECK_VERSION(1, 0, 2)
    g_list_free_full((GList*)list, (GDestroyNotify)fm_bookmark_item_unref);
#endif
    if(i > 0)
    {
        mi = gtk_separator_menu_item_new();
        gtk_widget_show(mi);
        gtk_menu_shell_insert(win->bookmarks_menu, mi, i);
    }
}

static void on_bookmarks_changed(FmBookmarks* bm, FmMainWin* win)
{
    /* delete old items first. */
    GList* mis = gtk_container_get_children(GTK_CONTAINER(win->bookmarks_menu));
    GList* l;
    for(l = mis;l;l=l->next)
    {
        GtkWidget* item = (GtkWidget*)l->data;
        if( g_object_get_qdata(G_OBJECT(item), main_win_qdata) )
        {
            g_signal_handlers_disconnect_by_func(item, on_bookmark, win);
            gtk_widget_destroy(item);
        }
        else
        {
            if(GTK_IS_SEPARATOR_MENU_ITEM(item))
                gtk_widget_destroy(item);
            break;
        }
    }
    g_list_free(mis);

    create_bookmarks_menu(win);
}

static void load_bookmarks(FmMainWin* win, GtkUIManager* ui)
{
    GtkWidget* mi = gtk_ui_manager_get_widget(ui, "/menubar/BookmarksMenu");
    win->bookmarks_menu = GTK_MENU_SHELL(gtk_menu_item_get_submenu(GTK_MENU_ITEM(mi)));
    win->bookmarks = fm_bookmarks_dup();
    g_signal_connect(win->bookmarks, "changed", G_CALLBACK(on_bookmarks_changed), win);

    create_bookmarks_menu(win);
}

static void _update_hist_buttons(FmMainWin* win);

static void on_history_item(GtkMenuItem* mi, FmMainWin* win)
{
    FmTabPage* page = win->current_page;
#if FM_CHECK_VERSION(1, 0, 2)
    guint l = GPOINTER_TO_UINT(g_object_get_qdata(G_OBJECT(mi), main_win_qdata));
#else
    GList* l = g_object_get_qdata(G_OBJECT(mi), main_win_qdata);
#endif
    fm_tab_page_history(page, l);
    _update_hist_buttons(win);
}

static void disconnect_history_item(GtkWidget* mi, gpointer win)
{
    g_signal_handlers_disconnect_by_func(mi, on_history_item, win);
    gtk_widget_destroy(mi);
}

static void on_history_selection_done(GtkMenuShell* menu, gpointer win)
{
    g_debug("history selection done");
    g_signal_handlers_disconnect_by_func(menu, on_history_selection_done, NULL);
    /* cleanup: disconnect and delete all items */
    gtk_container_foreach(GTK_CONTAINER(menu), disconnect_history_item, win);
}

#if FM_CHECK_VERSION(1, 2, 0)
static void on_show_history_menu(FmMenuToolItem* btn, FmMainWin* win)
#else
static void on_show_history_menu(GtkMenuToolButton* btn, FmMainWin* win)
#endif
{
#if FM_CHECK_VERSION(1, 2, 0)
    GtkMenuShell* menu = (GtkMenuShell*)fm_menu_tool_item_get_menu(btn);
#else
    GtkMenuShell* menu = (GtkMenuShell*)gtk_menu_tool_button_get_menu(btn);
#endif
#if FM_CHECK_VERSION(1, 0, 2)
    guint i, cur = fm_nav_history_get_cur_index(win->nav_history);
    FmPath* path;
#else
    const GList* l;
    const GList* cur = fm_nav_history_get_cur_link(win->nav_history);
#endif

    /* delete old items */
    gtk_container_foreach(GTK_CONTAINER(menu), (GtkCallback)gtk_widget_destroy, NULL);

#if FM_CHECK_VERSION(1, 0, 2)
    for (i = 0; (path = fm_nav_history_get_nth_path(win->nav_history, i)); i++)
    {
#else
    for(l = fm_nav_history_list(win->nav_history); l; l=l->next)
    {
        const FmNavHistoryItem* item = (FmNavHistoryItem*)l->data;
        FmPath* path = item->path;
#endif
        char* str = fm_path_display_name(path, TRUE);
        GtkWidget* mi;
#if FM_CHECK_VERSION(1, 0, 2)
        if (i == cur)
#else
        if( l == cur )
#endif
        {
            mi = gtk_check_menu_item_new_with_label(str);
            gtk_check_menu_item_set_draw_as_radio(GTK_CHECK_MENU_ITEM(mi), TRUE);
            gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(mi), TRUE);
        }
        else
            mi = gtk_menu_item_new_with_label(str);
        g_free(str);

#if FM_CHECK_VERSION(1, 0, 2)
        g_object_set_qdata(G_OBJECT(mi), main_win_qdata, GUINT_TO_POINTER(i));
#else
        g_object_set_qdata_full(G_OBJECT(mi), main_win_qdata, (gpointer)l, NULL);
#endif
        g_signal_connect(mi, "activate", G_CALLBACK(on_history_item), win);
        gtk_menu_shell_append(menu, mi);
    }
    g_signal_connect(menu, "selection-done", G_CALLBACK(on_history_selection_done), NULL);
    gtk_widget_show_all( GTK_WIDGET(menu) );
}

/* Side pane width is kept per window (stored +1 so that 0 means "not set"):
 * every new window starts with the default width, and a width chosen in one
 * window is neither saved nor applied to other windows. */
#define SPLITTER_POS_DEFAULT 150
#define SPLITTER_POS_KEY "fm-win-splitter-pos"

static gint win_get_splitter_pos(FmMainWin* win)
{
    gint v = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(win), SPLITTER_POS_KEY));

    if (v > 0)
        return v - 1;
    return app_config->splitter_pos > 0 ? app_config->splitter_pos : SPLITTER_POS_DEFAULT;
}

/* ---- keeping the side pane width through retiling ----
 *
 * When the window gets narrower than the side pane, GtkPaned pushes the divider
 * in and leaves it there when the window grows again. So such a forced position
 * is not remembered, and the wanted one is put back once there is room. */
#define SPLITTER_FIX_KEY "fm-splitter-fix-pending"

static gboolean splitter_fix_idle(gpointer data)
{
    GtkWidget* page = data;
    GtkWidget* top = gtk_widget_get_toplevel(page);
    GdkWindow* handle;
    int max = 0, want;

    g_object_set_data(G_OBJECT(page), SPLITTER_FIX_KEY, NULL);
    if (!IS_FM_MAIN_WIN(top) || !gtk_widget_get_mapped(page))
        return G_SOURCE_REMOVE;
    g_object_get(page, "max-position", &max, NULL);
    want = MIN(win_get_splitter_pos((FmMainWin*)top), max);
    if (gtk_paned_get_position(GTK_PANED(page)) < want)
        gtk_paned_set_position(GTK_PANED(page), want);
    /* keep the resize handle above whatever was laid out next to it */
    handle = gtk_paned_get_handle_window(GTK_PANED(page));
    if (handle && gdk_window_is_visible(handle))
        gdk_window_raise(handle);
    return G_SOURCE_REMOVE;
}

/* not from inside size-allocate: the position can't be changed there */
static void on_tab_page_size_allocate(GtkWidget* page, GdkRectangle* alloc, gpointer data)
{
    if (g_object_get_data(G_OBJECT(page), SPLITTER_FIX_KEY))
        return;
    g_object_set_data(G_OBJECT(page), SPLITTER_FIX_KEY, GINT_TO_POINTER(1));
    gdk_threads_add_idle_full(G_PRIORITY_DEFAULT_IDLE, splitter_fix_idle,
                              g_object_ref(page), g_object_unref);
}

static void on_tab_page_splitter_pos_changed(GtkPaned* paned, GParamSpec* ps, FmMainWin* win)
{
    GList *children, *child;
    gint pos;

    if(paned != (GtkPaned*)win->current_page)
        return;

    pos = gtk_paned_get_position(paned);
    {
        int max = 0;

        g_object_get(paned, "max-position", &max, NULL);
        if (pos >= max && pos < win_get_splitter_pos(win))
            return; /* only pushed in by a narrow window */
    }
    g_object_set_data(G_OBJECT(win), SPLITTER_POS_KEY, GINT_TO_POINTER(pos + 1));

    /* apply the pos to all other pages as well */
    /* TODO: maybe we should allow different splitter pos for different pages later? */
    children = gtk_container_get_children(GTK_CONTAINER(win->notebook));
    for(child = children; child; child = child->next)
    {
        FmTabPage* page = FM_TAB_PAGE(child->data);
        if((GtkPaned*)page != paned)
            gtk_paned_set_position(GTK_PANED(page), pos);
    }
    g_list_free(children);
}

/* This callback is only connected to side pane of current active tab page. */
static void on_side_pane_chdir(FmSidePane* sp, guint button, FmPath* path, FmMainWin* win)
{
    if(sp != win->side_pane)
        return;

    if(button == 2) /* middle click */
    {
        FmPath *prev_path = NULL;

        if (win->folder_view)
            prev_path = fm_folder_view_get_cwd(win->folder_view);
        fm_main_win_add_tab(win, path);
        /* the side pane activates row itself so let reset it back */
        if (prev_path)
            fm_side_pane_chdir(sp, prev_path);
    }
    else
        fm_main_win_chdir(win, path);

    /* bug #3531696: search is done on side pane instead of folder view */
    if(win->folder_view)
        gtk_widget_grab_focus(GTK_WIDGET(win->folder_view));
}

/* This callback is only connected to side pane of current active tab page. */
static void on_side_pane_mode_changed(FmSidePane* sp, FmMainWin* win)
{
    FmSidePaneMode mode;

    if(sp != win->side_pane)
        return;

    mode = fm_side_pane_get_mode(sp);

    /* update menu */
    gtk_radio_action_set_current_value(win->first_side_pane_mode, mode);

    if(mode != (app_config->side_pane_mode & FM_SP_MODE_MASK))
    {
        app_config->side_pane_mode = mode | (app_config->side_pane_mode & ~FM_SP_MODE_MASK);
        fm_config_emit_changed(FM_CONFIG(app_config), "side_pane_mode");
        pcmanfm_save_config(FALSE);
    }
}

static void on_always_show_tabs_changed(FmAppConfig *cfg, FmMainWin *win)
{
    /* it will affect only the case when window has exactly 1 tab,
       all other cases will be handled when tab is added or removed */
    if (gtk_notebook_get_n_pages(win->notebook) == 1)
        gtk_notebook_set_show_tabs(win->notebook, app_config->always_show_tabs);
}

static void on_toolsbar_changed(FmAppConfig *cfg, FmMainWin *win)
{
    GtkAction* act;
    GtkWidget *toolitem;
    int n;
    gboolean active;

    if (win->in_update)
        return;
    win->in_update = TRUE; /* avoid recursion */
    active = cfg->tb.visible;
    gtk_widget_set_visible(GTK_WIDGET(win->toolbar), active);
    act = gtk_ui_manager_get_action(win->ui, "/menubar/ViewMenu/Toolbar/ToolbarNewWin");
    gtk_action_set_sensitive(act, active);
    if (gtk_toggle_action_get_active(GTK_TOGGLE_ACTION(act)) != app_config->tb.new_win)
        gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act), app_config->tb.new_win);
    act = gtk_ui_manager_get_action(win->ui, "/menubar/ViewMenu/Toolbar/ToolbarNewTab");
    gtk_action_set_sensitive(act, active);
    if (gtk_toggle_action_get_active(GTK_TOGGLE_ACTION(act)) != app_config->tb.new_tab)
        gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act), app_config->tb.new_tab);
    act = gtk_ui_manager_get_action(win->ui, "/menubar/ViewMenu/Toolbar/ToolbarNav");
    gtk_action_set_sensitive(act, active);
    if (gtk_toggle_action_get_active(GTK_TOGGLE_ACTION(act)) != app_config->tb.nav)
        gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act), app_config->tb.nav);
    act = gtk_ui_manager_get_action(win->ui, "/menubar/ViewMenu/Toolbar/ToolbarHome");
    gtk_action_set_sensitive(act, active);
    if (gtk_toggle_action_get_active(GTK_TOGGLE_ACTION(act)) != app_config->tb.home)
        gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act), app_config->tb.home);
    if (active) /* it it's hidden no reason to update its children */
    {
        toolitem = gtk_ui_manager_get_widget(win->ui, "/toolbar/New");
        gtk_widget_set_visible(toolitem, cfg->tb.new_win);
        toolitem = gtk_ui_manager_get_widget(win->ui, "/toolbar/NewTab");
        gtk_widget_set_visible(toolitem, cfg->tb.new_tab);
        active = cfg->tb.nav;
        toolitem = gtk_ui_manager_get_widget(win->ui, "/toolbar/Next");
        gtk_widget_set_visible(toolitem, active);
        n = gtk_toolbar_get_item_index(win->toolbar, GTK_TOOL_ITEM(toolitem));
        toolitem = GTK_WIDGET(gtk_toolbar_get_nth_item(win->toolbar, n-1));
        gtk_widget_set_visible(toolitem, active); /* Hist */
#if FM_CHECK_VERSION(1, 2, 0)
        toolitem = GTK_WIDGET(gtk_toolbar_get_nth_item(win->toolbar, n-2));
        gtk_widget_set_visible(toolitem, active); /* Prev */
#endif
        toolitem = GTK_WIDGET(gtk_toolbar_get_nth_item(win->toolbar, n+1));
        gtk_widget_set_visible(toolitem, active); /* Up */
        toolitem = gtk_ui_manager_get_widget(win->ui, "/toolbar/Home");
        gtk_widget_set_visible(toolitem, cfg->tb.home);
    }
    win->in_update = FALSE;
}

static void on_statusbar_changed(FmAppConfig *cfg, FmMainWin *win)
{
    gtk_widget_set_visible(GTK_WIDGET(win->statusbar), cfg->show_statusbar);
    update_statusbar(win);
}

static gboolean settings_hack_done = FALSE;
static gint old_gtk_timeout_expand = 0;

static void on_change_tab_on_drop_changed(FmAppConfig *cfg, gpointer _unused)
{
    if (app_config->change_tab_on_drop)
        g_object_set(gtk_settings_get_default(), "gtk-timeout-expand",
                     old_gtk_timeout_expand, NULL);
    else
        g_object_set(gtk_settings_get_default(), "gtk-timeout-expand", 600000, NULL);
}

static void _do_settings_hack(void)
{
    GtkSettings *settings;

    if (settings_hack_done)
        return;
    settings_hack_done = TRUE;
    settings = gtk_settings_get_default();
    g_object_get(settings, "gtk-timeout-expand", &old_gtk_timeout_expand, NULL);
    if (!app_config->change_tab_on_drop)
        /* dirty hack to override crazy GtkNotebook which unfolds tab
           each time it sees some drag comes to the tab label */
        g_object_set(settings, "gtk-timeout-expand", 600000, NULL);
    g_signal_connect(app_config, "changed::change_tab_on_drop",
                     G_CALLBACK(on_change_tab_on_drop_changed), NULL);
}

/* ---- minimum window width ----
 *
 * The menu bar, the toolbar and the status bar each ask for a minimum width of
 * their own (the menu bar alone about 350px), and the window cannot be made
 * narrower than the widest of them. In a narrower tile (tiling compositors)
 * the window is then simply wider than what is shown and its right edge,
 * with the scrollbar of the file view, is cut off. So these bars are wrapped
 * in a clip that asks for no width: when it is too narrow, the bar is cut off
 * at its right end and nothing else is affected. */
static void on_clip_hadj_changed(GtkAdjustment *adj, gpointer user_data)
{
    if (gtk_adjustment_get_value(adj) != 0.0) /* never scroll the bar away */
        gtk_adjustment_set_value(adj, 0.0);
}

static GtkWidget *clip_wrap(GtkWidget *w)
{
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);

    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw),
                                   GTK_POLICY_EXTERNAL, GTK_POLICY_NEVER);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_NONE);
    gtk_container_add(GTK_CONTAINER(sw), w);
    g_signal_connect(gtk_scrolled_window_get_hadjustment(GTK_SCROLLED_WINDOW(sw)),
                     "value-changed", G_CALLBACK(on_clip_hadj_changed), NULL);
    /* the bar can be hidden by settings, then the clip must go, too */
    g_object_bind_property(w, "visible", sw, "visible", G_BINDING_SYNC_CREATE);
    gtk_widget_show(sw);
    return sw;
}

#if GTK_CHECK_VERSION(3, 0, 0)
static void apply_compact_statusbar_recursive(GtkWidget *widget, gpointer data)
{
    GtkCssProvider *provider = GTK_CSS_PROVIDER(data);

    gtk_widget_set_vexpand(widget, FALSE);
    gtk_widget_set_valign(widget, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_top(widget, 0);
    gtk_widget_set_margin_bottom(widget, 0);
    gtk_widget_set_size_request(widget, -1, 1);

    gtk_style_context_add_provider(
        gtk_widget_get_style_context(widget),
        GTK_STYLE_PROVIDER(provider),
        FM_CSS_PRIORITY_APP);

    if (GTK_IS_CONTAINER(widget))
    {
        gtk_container_foreach(GTK_CONTAINER(widget),
                              apply_compact_statusbar_recursive,
                              provider);
    }
}

/* One provider for all windows; it carries the status bar font, so that a
 * change in Preferences can be applied live by loading it again. */
static GtkCssProvider *statusbar_screen_provider = NULL;

/* font-family / -size / -weight / -style from fm_statusbar_font; the size is 9pt
 * as long as no font is set */
char *font_to_css(const char *font, double size, gboolean keep_size)
{
    PangoFontDescription *desc = (font && font[0])
                                 ? pango_font_description_from_string(font) : NULL;
    GString *css = g_string_new(NULL);
    char num[G_ASCII_DTOSTR_BUF_SIZE];
    gboolean absolute = FALSE; /* size: the size to use if the font has none; 0 = leave it alone */

    if (desc)
    {
        PangoFontMask set = pango_font_description_get_set_fields(desc);

        if ((set & PANGO_FONT_MASK_FAMILY) && pango_font_description_get_family(desc))
        {
            char *fam = g_strdup(pango_font_description_get_family(desc));

            g_strdelimit(fam, "\"\\;{}", ' '); /* nothing that could end the CSS value */
            g_string_append_printf(css, "  font-family: \"%s\";", fam);
            g_free(fam);
        }
        if (keep_size && (set & PANGO_FONT_MASK_SIZE) && pango_font_description_get_size(desc) > 0)
        {
            size = pango_font_description_get_size(desc) / (double)PANGO_SCALE;
            absolute = pango_font_description_get_size_is_absolute(desc);
        }
        if (set & PANGO_FONT_MASK_WEIGHT)
            g_string_append_printf(css, "  font-weight: %d;", (int)pango_font_description_get_weight(desc));
        if (set & PANGO_FONT_MASK_STYLE)
        {
            PangoStyle st = pango_font_description_get_style(desc);

            if (st == PANGO_STYLE_ITALIC)
                g_string_append(css, "  font-style: italic;");
            else if (st == PANGO_STYLE_OBLIQUE)
                g_string_append(css, "  font-style: oblique;");
        }
        pango_font_description_free(desc);
    }
    if (size > 0)
    {
        g_ascii_dtostr(num, sizeof(num), size);
        g_string_append_printf(css, "  font-size: %s%s;", num, absolute ? "px" : "pt");
    }
    return g_string_free(css, FALSE);
}

/* Load @css into @provider unless it already carries exactly that: loading
 * parses the CSS and invalidates the style of the whole screen, and the
 * reloads below run for every new window (and once per open window on a
 * Preferences change), almost always with the CSS that is already loaded.
 * @loaded is the caller's copy of what the provider carries. */
static void css_provider_load_cached(GtkCssProvider *provider, char **loaded,
                                     const char *css)
{
    if (*loaded && strcmp(*loaded, css) == 0)
        return;
    gtk_css_provider_load_from_data(provider, css, -1, NULL);
    g_free(*loaded);
    *loaded = g_strdup(css);
}

static void statusbar_style_reload(void)
{
    static char *loaded = NULL; /* the CSS the provider already carries */
    char *font, *find_font, *css;

    if (!statusbar_screen_provider)
        return;
    font = font_to_css(fm_statusbar_font, 9.0, TRUE);
    find_font = font_to_css(fm_statusbar_font, 0, FALSE); /* the find box keeps its usual size */
    css = g_strdup_printf(".compact-statusbar,"
                          ".compact-statusbar *,"
                          "statusbar,"
                          "statusbar * {"
                          "  padding: 0px;"
                          "  margin: 0px;"
                          "  border-width: 0px;"
                          "  min-height: 0px;"
                          "  min-width: 0px;"
                          "%s"
                          "}"
                          /* the find box of the file view (see find_popup_map_hook()) */
                          ".fm-find-popup, .fm-find-popup * {"
                          "%s"
                          "}", font, find_font);
    css_provider_load_cached(statusbar_screen_provider, &loaded, css);
    g_free(css);
    g_free(font);
    g_free(find_font);
}

/* height of the bar: 1 asks for no more than the font needs */
static void statusbar_apply_height(FmMainWin *win)
{
    if (win && win->statusbar)
        gtk_widget_set_size_request(GTK_WIDGET(win->statusbar), -1,
                                    fm_statusbar_height > 0 ? fm_statusbar_height : 1);
}

/* ---- menu bar: font of the titles, as little space around them as
 * possible, and the background of the tool bar below it ----
 *
 * Only the titles of the bar are matched by the font and padding
 * rules; the popup menus are windows of their own and are not
 * touched. The room around each title is set in Preferences >
 * Display. The background rule is separate, below: it matches the
 * bar itself and nothing in it. */
static GtkCssProvider *menubar_provider = NULL;
static GtkCssProvider *menubar_bg_provider = NULL;

/* defined with the tabs below: renders a style context's background
 * and reads the color back */
static char *tabs_rendered_bg(GtkStyleContext *ctx, GtkStateFlags state);

/* ---- compact menus: the menus of the menu bar and the right click menu of the file view ----
 * How compact they are, whatever the theme asks for, in pixels: the space above and below the
 * text of an entry, and at its sides, and the gap in front of an accelerator ("Ctrl+N"). The arrow
 * that GTK draws for a submenu is hidden (themes make it big, and it takes its own room); a ">"
 * after the text of the entry takes its place, see menu_mark_submenu_label(). */
#define MENU_PAD_SIDE    4 /* the room above and below is the setting fm_menu_item_gap, half each */

/* the CSS for the menus (and submenus) that carry the class @cls: min sizes 0 and no fixed sizes,
 * so that the entries follow the size of the font, up and down. The label of an entry is an
 * "accellabel" node, which "label" does not match. The check marks and radio buttons are as big as
 * the text (themes give them a size of their own, which makes the rows of such entries taller).
 * The separators are not drawn, they are hidden by the code (menu_hide_separators()).
 * Without the font: see the callers. */
#define MENU_FIT_MAX 64 /* the widest column of check marks (menu_fit_toggle_column()) that is dealt with */

static char *compact_menu_css(const char *cls)
{
    int top = fm_menu_item_gap / 2, bottom = fm_menu_item_gap - top, n;
    GString *fit = g_string_new(NULL);
    char *css;

    /* ".<cls>.fm-fit-N menuitem": the entries of a menu whose column of check marks is N pixels wide */
    for (n = 1; n <= MENU_FIT_MAX; n++)
    {
        g_string_append_printf(fit,
            ".%s.fm-fit-%d menuitem {margin-right: -%dpx;}",
            cls, n, n);

        g_string_append_printf(fit,
            ".%s.fm-fit-%d menuitem.fm-mark-strip-item {margin-right: 0;}",
            cls, n);
    }
    css = g_strdup_printf(
        ".%s {padding: 2px 0; margin: 0;}"
        ".%s menuitem {min-height: 0; min-width: 0; margin: 0; padding: %dpx %dpx %dpx %dpx;}"
        ".%s menuitem label, .%s menuitem accellabel {min-height: 0; min-width: 0; margin: 0; padding: 0;}"
        ".%s menuitem check, .%s menuitem radio {min-height: 0.9em; min-width: 0.9em; margin: 0 4px 0 0; padding: 0;}"
        ".%s menuitem arrow {min-height: 0; min-width: 0; margin: 0; padding: 0; opacity: 0;}"
        ".%s separator {margin: 0; min-height: 0; border-width: 0;}",
        cls,
        cls, top, MENU_PAD_SIDE, bottom, MENU_PAD_SIDE,
        cls, cls,
        cls, cls,
        cls,
        cls);
    {
        char *all = g_strconcat(css, fit->str, NULL);

        g_free(css);
        g_string_free(fit, TRUE);
        return all;
    }
}

/* The lines between groups of entries are not wanted. The ui manager shows its separators again
 * whenever it updates a menu, so a separator hides itself each time it is shown. */
static void menu_kill_separator(GtkWidget *sep)
{
    if (!g_object_get_data(G_OBJECT(sep), "fm-sep-killed"))
    {
        g_object_set_data(G_OBJECT(sep), "fm-sep-killed", GINT_TO_POINTER(1));
        g_signal_connect(sep, "show", G_CALLBACK(gtk_widget_hide), NULL);
    }
    gtk_widget_set_no_show_all(sep, TRUE);
    gtk_widget_hide(sep);
}

static void menu_hide_separators(GtkWidget *menu)
{
    GList *children = gtk_container_get_children(GTK_CONTAINER(menu)), *l;

    for (l = children; l; l = l->next)
        if (GTK_IS_SEPARATOR_MENU_ITEM(l->data))
            menu_kill_separator(GTK_WIDGET(l->data));
    g_list_free(children);
}

/* The keys of an entry go right after its text in gray ("Undo  Ctrl+Z"), instead of in a column
 * of their own at the right of the menu, which makes the menu as wide as the longest text plus
 * the widest keys. The text comes from the action (it may have changed, like the one of Undo).
 * The label stops showing the keys by itself. Harmless for an entry that has no keys. */
static void menu_inline_accel(GtkWidget *item)
{
    GtkWidget *label = gtk_bin_get_child(GTK_BIN(item));
    GtkAction *act;
    guint key = 0;
    GdkModifierType mods = 0;
    char *accel, *plain, *text, *p;
    const char *base, *q;
    PangoAttrList *attrs;
    PangoAttribute *gray;

    if (!GTK_IS_ACCEL_LABEL(label))
        return;
    /* the keys of an entry are the ones of its accelerator path in the accelerator map; the label only
     * tells about a key that was set on it by hand */
    {
        const char *path = gtk_menu_item_get_accel_path(GTK_MENU_ITEM(item));
        GtkAccelKey ak;

        if (path && gtk_accel_map_lookup_entry(path, &ak) && ak.accel_key)
        {
            key = ak.accel_key;
            mods = ak.accel_mods;
        }
        else
            gtk_accel_label_get_accel(GTK_ACCEL_LABEL(label), &key, &mods);
    }
    if (key)
    {
        accel = gtk_accelerator_get_label(key, mods);
        g_object_set_data_full(G_OBJECT(label), "fm-accel-text", g_strdup(accel), g_free);
        gtk_accel_label_set_accel_closure(GTK_ACCEL_LABEL(label), NULL); /* the label stops showing it ... */
        gtk_accel_label_set_accel(GTK_ACCEL_LABEL(label), 0, 0);          /* ... the key itself still works */
    }
    else
        accel = g_strdup(g_object_get_data(G_OBJECT(label), "fm-accel-text")); /* done before */
    if (!accel || !*accel)
    {
        g_free(accel);
        return;
    }
    act = GTK_IS_ACTIVATABLE(item) ? gtk_activatable_get_related_action(GTK_ACTIVATABLE(item)) : NULL;
    base = act ? gtk_action_get_label(act) : NULL;
    if (!base) /* no action: the text as it was when we first saw it */
    {
        if (!g_object_get_data(G_OBJECT(label), "fm-accel-base"))
            g_object_set_data_full(G_OBJECT(label), "fm-accel-base",
                                   g_strdup(gtk_label_get_label(GTK_LABEL(label))), g_free);
        base = g_object_get_data(G_OBJECT(label), "fm-accel-base");
    }
    /* the text as it is shown, to know where the keys start: "_" marks a mnemonic, "__" is a "_" */
    plain = g_malloc(strlen(base) + 1);
    for (p = plain, q = base; *q; q++)
    {
        if (*q == '_')
        {
            if (q[1] == '_')
                *p++ = *q++;
            continue;
        }
        *p++ = *q;
    }
    *p = '\0';
    text = g_strdup_printf("%s  %s", base, accel);
    gtk_label_set_text_with_mnemonic(GTK_LABEL(label), text);
    attrs = pango_attr_list_new();
    gray = pango_attr_foreground_alpha_new(0x8000); /* half of the color of the text */
    gray->start_index = strlen(plain) + 2;
    gray->end_index = PANGO_ATTR_INDEX_TO_TEXT_END;
    pango_attr_list_insert(attrs, gray);
    gtk_label_set_attributes(GTK_LABEL(label), attrs);
    pango_attr_list_unref(attrs);
    g_free(text);
    g_free(plain);
    g_free(accel);
}

/* GTK sizes a menu as "the widest entry + 2 x the width of the column of the check marks and
 * icons + the keys", the column being there for the left side and once more, empty, for the right
 * side (gtk_menu_get_preferred_width()): a menu with check marks is wider than its text by that
 * width, as empty room at its right end. The entries are given a negative margin at their right
 * of exactly that width, so that they ask for that much less. The width is worked out from the
 * size that the menu asks for, each time it is shown, as it depends on the font and the theme.
 * Menus without such a column are left as they are. */
static void menu_queue_resize_recursive(GtkWidget *w, gpointer unused)
{
    (void)unused;
    gtk_widget_queue_resize(w);
    if (GTK_IS_CONTAINER(w))
        gtk_container_foreach(GTK_CONTAINER(w),
                              menu_queue_resize_recursive, NULL);
}

static void menu_fit_toggle_column(GtkWidget *menu)
{
    GtkStyleContext *sc = gtk_widget_get_style_context(menu);
    GtkBorder pad;
    GList *kids, *l;
    int menu_min, menu_nat, widest = 0, keys = 0, toggle, old;
    gboolean was_visible = gtk_widget_get_visible(menu);
    gboolean fresh = !gtk_widget_get_mapped(menu); /* not on screen: about to open */
    char name[24];

    if (g_object_get_data(G_OBJECT(menu), "fm-fit-busy")) /* our own show below */
        return;
    /* a menu that is not shown asks for no size at all: show it (it is in a window that is not) */
    if (!was_visible)
    {
        g_object_set_data(G_OBJECT(menu), "fm-fit-busy", GINT_TO_POINTER(1));
        gtk_widget_show(menu);
    }
    if (fresh)
    {
        /* A menu that is not on screen keeps the sizes it last asked
         * for, its entries and their labels too, while the style under
         * them changes: the compact class on a first opening, later the
         * space between entries, a font or the theme. Its window would
         * be sized from that old cache, leaving empty room at the end,
         * or scroll arrows, until the next opening. So throw the cached
         * sizes away each time it is about to open: what is measured
         * below, and the height after it, is then the current size.
         * Realize it first: measured unrealized, the entries still ask
         * for the theme's size, reset_style and queue_resize
         * notwithstanding, and GTK only realizes the menu inside the
         * popup, after this measurement has filled the cache that the
         * window is then sized from. Realizing is what the popup does
         * anyway, just earlier, in the same event; the window of the
         * menu is not shown by it. */
        gtk_widget_realize(menu);
        gtk_widget_reset_style(menu);
        menu_queue_resize_recursive(menu, NULL);
    }
    kids = gtk_container_get_children(GTK_CONTAINER(menu));
    for (l = kids; l; l = l->next)
    {
        GtkWidget *item = GTK_WIDGET(l->data), *label;
        int cmin, cnat;

        if (!gtk_widget_get_visible(item))
            continue;
        gtk_widget_get_preferred_width(item, &cmin, &cnat);
        widest = MAX(widest, cnat);
        label = GTK_IS_BIN(item) ? gtk_bin_get_child(GTK_BIN(item)) : NULL;
        if (GTK_IS_ACCEL_LABEL(label))
            keys = MAX(keys, (int)gtk_accel_label_get_accel_width(GTK_ACCEL_LABEL(label)));
    }
    g_list_free(kids);
    gtk_widget_get_preferred_width(menu, &menu_min, &menu_nat);
    gtk_style_context_get_padding(sc, gtk_style_context_get_state(sc), &pad);
    toggle = (menu_nat - pad.left - pad.right - widest - keys) / 2;
    if (toggle < 0 || toggle > MENU_FIT_MAX || widest == 0)
        toggle = 0;
    old = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(menu), "fm-fit-class"));
    if (old != toggle)
    {
        if (old)
        {
            g_snprintf(name, sizeof(name), "fm-fit-%d", old);
            gtk_style_context_remove_class(sc, name);
        }
        if (toggle)
        {
            g_snprintf(name, sizeof(name), "fm-fit-%d", toggle);
            gtk_style_context_add_class(sc, name);
        }
        g_object_set_data(G_OBJECT(menu), "fm-fit-class", GINT_TO_POINTER(toggle));
        /* the entries take on the new style (and so the width that they ask for) only when they are asked
           for their size again: the window of the menu is sized from that, once, as it opens */
        kids = gtk_container_get_children(GTK_CONTAINER(menu));
        for (l = kids; l; l = l->next)
        {
            int cmin, cnat;

            gtk_widget_queue_resize(GTK_WIDGET(l->data));
            gtk_widget_get_preferred_width(GTK_WIDGET(l->data), &cmin, &cnat);
        }
        g_list_free(kids);
    }
    if (fresh)
    {
        /* and the height, which nothing above asks for: the window is
         * sized from it as the menu opens, from the cache if there is
         * one, so let the cache be the compact height */
        int h_min, h_nat;

        gtk_widget_get_preferred_height(menu, &h_min, &h_nat);
    }
    if (!was_visible)
    {
        gtk_widget_hide(menu);
        g_object_set_data(G_OBJECT(menu), "fm-fit-busy", NULL);
    }
}

/* "Create New..." -> "Create New >": a ">" after the text of an entry that opens a submenu */
static void menu_mark_submenu_label(GtkWidget *item)
{
    GtkWidget *label = gtk_bin_get_child(GTK_BIN(item));
    const char *text;
    char *marked;

    if (!GTK_IS_LABEL(label))
        return;
    text = gtk_label_get_label(GTK_LABEL(label));
    if (!text || g_str_has_suffix(text, " >"))
        return;
    marked = g_strdup(text);
    if (g_str_has_suffix(marked, "...")) /* it only meant "more", the arrow does that now */
        marked[strlen(marked) - 3] = '\0';
    else if (g_str_has_suffix(marked, "\xe2\x80\xa6")) /* the one character version */
        marked[strlen(marked) - 3] = '\0';
    g_strchomp(marked);
    {
        char *with_mark = g_strconcat(marked, " >", NULL);

        gtk_label_set_label(GTK_LABEL(label), with_mark);
        g_free(with_mark);
    }
    g_free(marked);
}

/* The background the tool bar is actually painted in, as a CSS
 * color.
 *
 * Nothing in this program colors the tool bar: its background is
 * whatever the theme in use gives the "toolbar" node. Under a
 * bundled theme that is theme_base_css in pcmanfm.c
 * (@theme_bg_color) unless the bundled stylesheet paints the tool
 * bar itself; under a system or "gtk:<name>" theme it is that
 * theme's toolbar rule, and the user's ~/.config/gtk-3.0/gtk.css
 * sits above such a theme, so it can repaint the tool bar and it
 * can redefine the named colors (KDE writes such a file, with a
 * colors.css of @define-color lines). So no named color is copied
 * by name here: @theme_bg_color can resolve to a value the tool
 * bar is not painted in. The painted color is read from the tool
 * bar widget instead, as tabs_menu_colors() reads the menu
 * highlight, and menubar_style_reload() runs again whenever the
 * tool bar's style changes, so a theme change re-reads it. A tool
 * bar that paints nothing of its own shows the window behind it,
 * so that is read next; the named color is only the last resort,
 * when neither paints anything. No color is chosen here. */
static char *menubar_toolbar_background(FmMainWin *win)
{
    char *bg = NULL;

    if (win && win->toolbar)
        bg = tabs_rendered_bg(
            gtk_widget_get_style_context(GTK_WIDGET(win->toolbar)),
            GTK_STATE_FLAG_NORMAL);
    if (!bg && win)
        bg = tabs_rendered_bg(
            gtk_widget_get_style_context(GTK_WIDGET(win)),
            GTK_STATE_FLAG_NORMAL);
    return bg ? bg : g_strdup("@theme_bg_color");
}

static void menubar_style_reload(FmMainWin *win)
{
    static char *loaded = NULL; /* the CSS the provider already carries */
    static char *bg_loaded = NULL; /* the same, for the background */
    char *font, *css, *compact;

    if (!menubar_provider)
        return;
    /* The background of the bar itself, and nothing else in it: the
     * tool bar's background, read above. The provider carrying it
     * is attached to the menu bar widget itself
     * (menubar_style_init()) at a priority above the user's
     * gtk.css, the bundled stylesheet and any system theme, so a
     * menubar rule in ~/.config/gtk-3.0/gtk.css does not win.
     *
     * The same color is also the border color on both sides of the
     * seam between the two bars, with no shadow on the menu bar:
     * some themes paint a divider line there (the bundled Nordic
     * does, the bundled Breeze does not), as the menu bar's bottom
     * border, the tool bar's top border or a menu bar shadow, and
     * whichever it is it now takes the color both bars already
     * have there. The border width is left alone, so nothing
     * moves, and no other edge of either bar is matched. */
    if (menubar_bg_provider)
    {
        char *bg = menubar_toolbar_background(win);
        char *bg_css = g_strdup_printf("menubar {"
                                       "  background-color: %s;"
                                       "  background-image: none;"
                                       "  border-bottom-color: %s;"
                                       "  box-shadow: none;"
                                       "}"
                                       "toolbar {"
                                       "  border-top-color: %s;"
                                       "}", bg, bg, bg);

        css_provider_load_cached(menubar_bg_provider, &bg_loaded, bg_css);
        g_free(bg_css);
        g_free(bg);
    }
    font = font_to_css(fm_menubar_font, 0, TRUE); /* no font set: the theme's */
    compact = compact_menu_css("fm-menubar-menu");
    /* No window dragging from the bar itself: themes set
     * -GtkWidget-window-dragging on menubars and toolbars, and
     * GtkWindow then treats a double click on the exposed parts
     * of the bar (the empty area right of the titles, the border)
     * as a titlebar double click, maximizing the window. The
     * same line is in toolbar_style_reload(), for its padding
     * and the gaps between its items. */
    /* CSS padding cannot be negative, so a negative top or
     * bottom setting is written as a negative margin on the
     * label instead, pulling that edge in past where 0 stops,
     * as the tab padding does. On the label, not the item:
     * the item keeps the height of the bar, so the highlight
     * and the drop-down stay flush with it, and only the room
     * the font asks for is eaten. */
    css = g_strdup_printf("menubar {"
                          "  -GtkWidget-window-dragging: false;"
                          "  padding-top: 0px;"
                          "  padding-bottom: 0px;"
                          "  min-height: 0px;"
                          "}"
                          "menubar > menuitem {"
                          "  padding: %dpx %dpx %dpx %dpx;"
                          "  margin-left: 0px;"
                          "  margin-right: 0px;"
                          "  min-width: 0px;"
                          "  margin-top: 0px;"
                          "  margin-bottom: 0px;"
                          "  border-top-width: 0px;"
                          "  border-bottom-width: 0px;"
                          "  min-height: 0px;"
                          "%s"
                          "}"
                          "menubar > menuitem > label {"
                          "  padding-top: 0px;"
                          "  padding-bottom: 0px;"
                          "  margin-top: %dpx;"
                          "  margin-bottom: %dpx;"
                          "  min-height: 0px;"
                          "%s"
                          "}"
                          /* the drop-down menus of the titles (tagged by menubar_tag_menu()) */
                          ".fm-menubar-menu,"
                          ".fm-menubar-menu menuitem,"
                          ".fm-menubar-menu menuitem label {"
                          "%s"
                          "}"
                          "%s",
                          MAX(0, fm_menubar_pad_top), fm_menubar_pad_right,
                          MAX(0, fm_menubar_pad_bottom), fm_menubar_pad_left,
                          font, MIN(0, fm_menubar_pad_top),
                          MIN(0, fm_menubar_pad_bottom), font, font, compact);
    css_provider_load_cached(menubar_provider, &loaded, css);
    g_free(css);
    g_free(compact);
    g_free(font);
}

/* GTK drives menu selection from enter/leave crossing events only; its
 * motion handler fakes an enter only while ignore_enter is set. An enter
 * lost to the grab crossing when the menu maps under the pointer (the
 * compact padding and the clamping in the position functions make that
 * common) is therefore never recovered: the item under the pointer does
 * not highlight until the pointer leaves it and comes back, though
 * clicking it works. So check on motion: a selectable item under the
 * pointer that is not prelit gets selected here. */
static gboolean menu_hover_motion(GtkWidget *menu, GdkEventMotion *ev,
                                  gpointer unused)
{
    GtkWidget *item = gtk_get_event_widget((GdkEvent *)ev);
    GList *kids, *l;

    (void)unused;
    while (item && !GTK_IS_MENU_ITEM(item))
        item = gtk_widget_get_parent(item);
    if (!item || gtk_widget_get_parent(item) != menu
        || GTK_IS_SEPARATOR_MENU_ITEM(item)
        || !gtk_widget_get_visible(item)
        || !gtk_widget_get_sensitive(item))
        return FALSE;
    if (gtk_widget_get_state_flags(item) & GTK_STATE_FLAG_PRELIGHT)
        return FALSE; /* highlighted already: the normal case */
    /* diagonal travel towards an open submenu: GTK's navigation triangle
     * is keeping the parent item selected on purpose, do not fight it */
    kids = gtk_container_get_children(GTK_CONTAINER(menu));
    for (l = kids; l; l = l->next)
    {
        GtkWidget *sub = GTK_IS_MENU_ITEM(l->data)
            ? gtk_menu_item_get_submenu(GTK_MENU_ITEM(l->data)) : NULL;

        if (sub && l->data != item && gtk_widget_get_visible(sub))
        {
            g_list_free(kids);
            return FALSE;
        }
    }
    g_list_free(kids);
    /* deselect first: select_item() alone early-outs when the item is
     * already the active one but has lost its prelight flag */
    gtk_menu_shell_deselect(GTK_MENU_SHELL(menu));
    gtk_menu_shell_select_item(GTK_MENU_SHELL(menu), item);
    return FALSE;
}

static void menu_hover_watch(GtkWidget *menu)
{
    if (!g_object_get_data(G_OBJECT(menu), "fm-hover-watch"))
    {
        g_object_set_data(G_OBJECT(menu), "fm-hover-watch",
                          GINT_TO_POINTER(1));
        g_signal_connect(menu, "motion-notify-event",
                         G_CALLBACK(menu_hover_motion), NULL);
    }
}

/* The drop-down menus are windows of their own and so not below the bar for
 * CSS: give the menus of the titles (and their submenus) a class instead, so
 * that the font reaches them but not the context menus. */
static void on_menubar_submenu_select(GtkMenuItem *item, gpointer data);

static void menubar_tag_menu(GtkWidget *menu)
{
    GList *children, *l;

    if (!GTK_IS_MENU_SHELL(menu))
        return;
    if (GTK_IS_MENU(menu))
    {
        gtk_style_context_add_class(gtk_widget_get_style_context(menu), "fm-menubar-menu");
        gtk_menu_set_reserve_toggle_size(GTK_MENU(menu), FALSE); /* no room for check marks that are not there */
        menu_hover_watch(menu);
        if (!g_object_get_data(G_OBJECT(menu), "fm-fit-wired"))
        {
            g_object_set_data(G_OBJECT(menu), "fm-fit-wired", GINT_TO_POINTER(1));
            g_signal_connect(menu, "show", G_CALLBACK(menu_fit_toggle_column), NULL);
        }
        /* not measured here: that shows, hides and measures every menu of
         * the bar for every window, opened or not. The "select" of the title
         * / of the entry that opens this menu measures it instead, still
         * before its window is sized (on_menubar_title_select() and
         * on_menubar_submenu_select() below), and the "show" handler above
         * stays as a net for a menu reached some other way. */
    }
    if (GTK_IS_MENU(menu))
        menu_hide_separators(menu);
    children = gtk_container_get_children(GTK_CONTAINER(menu));
    for (l = children; l; l = l->next)
        if (GTK_IS_MENU_ITEM(l->data))
        {
            GtkWidget *sub = gtk_menu_item_get_submenu(GTK_MENU_ITEM(l->data));

            if (sub)
            {
                if (GTK_IS_MENU(menu)) /* the titles of the menu bar itself keep their text */
                    menu_mark_submenu_label(GTK_WIDGET(l->data));
                if (!g_object_get_data(G_OBJECT(l->data), "fm-fit-select-wired"))
                {
                    g_object_set_data(G_OBJECT(l->data), "fm-fit-select-wired",
                                      GINT_TO_POINTER(1));
                    g_signal_connect(l->data, "select",
                                     G_CALLBACK(on_menubar_submenu_select), NULL);
                }
                menubar_tag_menu(sub);
            }
            else if (GTK_IS_MENU(menu))
                menu_inline_accel(GTK_WIDGET(l->data));
        }
    g_list_free(children);
}

/* a title is about to open its menu: tag what was added since (bookmarks)
 * and measure it now, before its window is sized */
static void on_menubar_title_select(GtkMenuItem *item, gpointer data)
{
    GtkWidget *sub = gtk_menu_item_get_submenu(item);

    if (sub)
    {
        menubar_tag_menu(sub);
        menu_fit_toggle_column(sub);
    }
}

/* the same for an entry that opens a submenu: "select" runs on hover / on
 * the arrow keys, before the submenu is shown */
static void on_menubar_submenu_select(GtkMenuItem *item, gpointer data)
{
    GtkWidget *sub = gtk_menu_item_get_submenu(item);

    if (sub)
    {
        menubar_tag_menu(sub);
        menu_fit_toggle_column(sub);
    }
}

/* The class alone, and early. A menu measured in the same event as it
 * is tagged still asks for the theme's size, 25px a row here against
 * 18 compact, gtk_widget_reset_style(), queue_resize and realizing it
 * notwithstanding: the style lands on a later frame. That is every
 * top level menu on its first opening, tagged and measured back to
 * back in on_menubar_title_select(), so its window is sized for the
 * tall rows and the compact entries sit at the top of it. A submenu,
 * tagged when its parent title was selected and measured on hover,
 * measured compact. So the class goes on every menu of the bar when
 * the window is made, long before the first click; the rest of the
 * tagging (keys inlined, separators hidden, the measuring) stays
 * lazy, on select. Nothing is measured and no label is touched here. */
static void menubar_class_menu(GtkWidget *menu)
{
    GList *children, *l;

    if (!GTK_IS_MENU_SHELL(menu))
        return;
    if (GTK_IS_MENU(menu))
    {
        gtk_style_context_add_class(gtk_widget_get_style_context(menu),
                                    "fm-menubar-menu");
        menu_hover_watch(menu);
    }
    children = gtk_container_get_children(GTK_CONTAINER(menu));
    for (l = children; l; l = l->next)
        if (GTK_IS_MENU_ITEM(l->data))
        {
            GtkWidget *sub = gtk_menu_item_get_submenu(GTK_MENU_ITEM(l->data));

            if (sub)
                menubar_class_menu(sub);
        }
    g_list_free(children);
}

static void menubar_tag_init(GtkWidget *menubar)
{
    GList *children, *l;

    /* the submenus are tagged when their title is selected
     * (on_menubar_title_select), not all of them here: most windows
     * never open most menus. Their class is the exception, above. */
    children = gtk_container_get_children(GTK_CONTAINER(menubar));
    for (l = children; l; l = l->next)
        if (GTK_IS_MENU_ITEM(l->data))
        {
            GtkWidget *sub = gtk_menu_item_get_submenu(GTK_MENU_ITEM(l->data));

            g_signal_connect(l->data, "select", G_CALLBACK(on_menubar_title_select), NULL);
            if (sub)
                menubar_class_menu(sub);
        }
    g_list_free(children);
}

/* the tool bar was repainted (a theme change, the user's gtk.css
 * reloaded): read its background again for the menu bar. Loading
 * the same CSS again is a no-op (css_provider_load_cached()), so
 * the style invalidation a reload causes does not loop. */
static void on_toolbar_style_updated(GtkWidget *toolbar, gpointer data)
{
    (void)toolbar;
    menubar_style_reload(FM_MAIN_WIN(data));
}

static void menubar_style_init(FmMainWin *win, GtkWidget *menubar)
{
    GdkScreen *screen = gtk_widget_get_screen(GTK_WIDGET(win));

    if (!menubar_provider && screen)
    {
        menubar_provider = gtk_css_provider_new();
        gtk_style_context_add_provider_for_screen(
            screen,
            GTK_STYLE_PROVIDER(menubar_provider),
            FM_CSS_PRIORITY_APP + 1);
    }
    if (!menubar_bg_provider)
        menubar_bg_provider = gtk_css_provider_new();
    /* On the bars themselves, not for the screen, and above every
     * other provider in the program: only the menu bar's
     * background and the border color on the seam between the bars
     * are overridden, and neither a menubar rule in the user's
     * ~/.config/gtk-3.0/gtk.css nor the bundled stylesheet nor a
     * system theme repaints them. Each rule in the provider only
     * matches its own bar. */
    gtk_style_context_add_provider(
        gtk_widget_get_style_context(menubar),
        GTK_STYLE_PROVIDER(menubar_bg_provider),
        FM_CSS_PRIORITY_APP + 10);
    if (win->toolbar)
    {
        gtk_style_context_add_provider(
            gtk_widget_get_style_context(GTK_WIDGET(win->toolbar)),
            GTK_STYLE_PROVIDER(menubar_bg_provider),
            FM_CSS_PRIORITY_APP + 10);
        g_signal_connect(win->toolbar, "style-updated",
                         G_CALLBACK(on_toolbar_style_updated), win);
    }
    menubar_style_reload(win);
}

/* ---- tool bar: location bar font and padding, size of the icons ----
 *
 * The location entry and the path bar carry the class "fm-location", the four
 * size buttons (S, M, XL, XXL) the class "fm-zoom-label". The icons of the
 * tool buttons are GtkImages whose pixel size is set; 0 leaves them to the
 * theme. The text of the size buttons follows with 60% of the icon size plus 3px. */
static GtkCssProvider *toolbar_provider = NULL;

static void toolbar_style_reload(void)
{
    static char *loaded = NULL; /* the CSS the provider already carries */
    char *font, *css, *zoom = NULL;
    int loc = fm_location_text_offset; /* pixels the location text is pushed down */
    int pad_top, pad_bottom, margin_top, margin_bottom;

    if (!toolbar_provider)
        return;
    font = font_to_css(fm_location_font, 0, TRUE); /* no font set: the theme's */
    /* the size buttons (S, M, XL, XXL) take the font of the location bar; their
     * size follows the icon size, and their buttons shrink with it. Their text
     * is pushed down by fm_zoom_text_offset (negative: up) with margins of
     * opposite signs, which shift the label without changing the height it
     * asks for. */
    if (fm_toolbar_icon_size > 0)
        zoom = g_strdup_printf(".fm-zoom-label {%s font-size: %dpx;"
                               "  margin-top: %dpx;"
                               "  margin-bottom: %dpx; }"
                               "toolbar button {"
                               "  padding: 1px 3px;"
                               "  margin: 0px;"
                               "  min-width: 0px;"
                               "  min-height: 0px;"
                               "}",
                               font, MAX(7, fm_toolbar_icon_size * 6 / 10 + 3), /* 60% of the icon size, plus 3px */
                               fm_zoom_text_offset, -fm_zoom_text_offset);
    else
        zoom = g_strdup_printf(".fm-zoom-label {%s"
                               "  margin-top: %dpx;"
                               "  margin-bottom: %dpx; }",
                               font, fm_zoom_text_offset, -fm_zoom_text_offset);
    /* The entry text is centered in the area inside its padding, so top and
     * bottom padding differing by twice loc move it by loc. Padding cannot
     * be negative: past 1px the total padding grows, and a negative margin
     * on the far side keeps the tool bar from growing with it (the entry
     * box then sticks out by that much on that side instead). The path bar
     * button labels are shifted with margins, like the size buttons. */
    pad_top = MAX(0, 1 + loc);
    pad_bottom = MAX(0, 1 - loc);
    margin_top = loc < -1 ? loc + 1 : 0;
    margin_bottom = loc > 1 ? 1 - loc : 0;
    /* no window dragging from the bar itself: see
     * menubar_style_reload() */
    css = g_strdup_printf("toolbar {"
                          "  -GtkWidget-window-dragging: false;"
                          "}"
                          ".fm-location {%s}"
                          "entry.fm-location {"
                          "  padding-top: %dpx;"
                          "  padding-bottom: %dpx;"
                          "  padding-left: 4px;" /* half the theme's 8px */
                          "  padding-right: 4px;"
                          "  margin-top: %dpx;"
                          "  margin-bottom: %dpx;"
                          "  min-height: 0px;"
                          "}"
                          ".fm-location button {"
                          "  padding-top: 0px;"
                          "  padding-bottom: 0px;"
                          "  min-height: 0px;"
                          "}"
                          ".fm-location button label {"
                          "  margin-top: %dpx;"
                          "  margin-bottom: %dpx;"
                          "}"
                          "%s", font, pad_top, pad_bottom, margin_top, margin_bottom,
                          loc, -loc, zoom ? zoom : "");
    css_provider_load_cached(toolbar_provider, &loaded, css);
    g_free(css);
    g_free(font);
    g_free(zoom);
}

/* an icon size of N x N pixels (registered once per N) */
static GtkIconSize toolbar_icon_size_enum(int px)
{
    char name[32];
    GtkIconSize s;

    g_snprintf(name, sizeof(name), "fm-toolbar-%d", px);
    s = gtk_icon_size_from_name(name);
    return s != GTK_ICON_SIZE_INVALID ? s : gtk_icon_size_register(name, px, px);
}

/* Stock images take the nearest icon of the theme without scaling it, so a
 * stock icon is swapped for its themed (symbolic) name, which obeys the pixel
 * size and, being symbolic, the foreground color; the stock id is kept. */
#define TOOLBAR_ORIG_STOCK "fm-toolbar-orig-stock"
#define TOOLBAR_ORIG_SIZE  "fm-toolbar-orig-size" /* GtkIconSize + 1 */

static const char *toolbar_stock_icon(const char *stock, GtkWidget *w)
{
    gboolean rtl = gtk_widget_get_direction(w) == GTK_TEXT_DIR_RTL;

    if (g_strcmp0(stock, GTK_STOCK_GO_BACK) == 0)
        return rtl ? "go-next" : "go-previous";
    if (g_strcmp0(stock, GTK_STOCK_GO_FORWARD) == 0)
        return rtl ? "go-previous" : "go-next";
    if (g_strcmp0(stock, GTK_STOCK_GO_UP) == 0)
        return "go-up";
    if (g_strcmp0(stock, GTK_STOCK_GO_DOWN) == 0)
        return "go-down";
    if (g_strcmp0(stock, GTK_STOCK_JUMP_TO) == 0)
        return "go-jump";
    return NULL;
}

static void toolbar_set_image_size(GtkWidget *w, gpointer data)
{
    int px = GPOINTER_TO_INT(data); /* -1: back to the theme's size */

    if (GTK_IS_ARROW(w)) /* an arrow draws itself at the size it is given */
    {
        gtk_widget_set_size_request(w, px > 0 ? px : -1, px > 0 ? px : -1);
        return;
    }
    if (GTK_IS_IMAGE(w))
    {
        GtkImage *img = GTK_IMAGE(w);
        gchar *stock = NULL;
        GtkIconSize cur;
        const char *orig;

        if (gtk_image_get_storage_type(img) == GTK_IMAGE_STOCK)
        {
            gtk_image_get_stock(img, &stock, &cur);
            if (stock && !g_object_get_data(G_OBJECT(img), TOOLBAR_ORIG_STOCK))
            {
                g_object_set_data_full(G_OBJECT(img), TOOLBAR_ORIG_STOCK, g_strdup(stock), g_free);
                g_object_set_data(G_OBJECT(img), TOOLBAR_ORIG_SIZE, GINT_TO_POINTER((int)cur + 1));
            }
        }
        orig = g_object_get_data(G_OBJECT(img), TOOLBAR_ORIG_STOCK);
        if (orig)
        {
            const char *name = toolbar_stock_icon(orig, w);

            /* the arrows are symbolic at every size: only those take the
             * foreground color (Preferences > Themes) */
            if (name)
            {
                GtkIconTheme *theme = gtk_icon_theme_get_default();
                char *sym = g_strconcat(name, "-symbolic", NULL);

                gtk_image_set_from_icon_name(img, gtk_icon_theme_has_icon(theme, sym) ? sym : name,
                                             GTK_ICON_SIZE_SMALL_TOOLBAR);
                g_free(sym);
            }
            else if (px > 0) /* no themed name known: at least ask for the size */
                gtk_image_set_from_stock(img, orig, toolbar_icon_size_enum(px));
            else
                gtk_image_set_from_stock(img, orig,
                                         (GtkIconSize)(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(img), TOOLBAR_ORIG_SIZE)) - 1));
        }
        gtk_image_set_pixel_size(img, px > 0 ? px : -1);
    }
    else if (GTK_IS_CONTAINER(w))
        gtk_container_forall(GTK_CONTAINER(w), toolbar_set_image_size, data);
}

static void toolbar_apply_icon_size(FmMainWin *win)
{
    int i, n;

    if (!win->toolbar)
        return;
    /* The toolbar's own icon size is what the buttons use whenever they build
     * their images again, so set it, too (this is what main-win.c sets to
     * SMALL_TOOLBAR at start). */
    gtk_toolbar_set_icon_size(win->toolbar,
                              fm_toolbar_icon_size > 0 ? toolbar_icon_size_enum(fm_toolbar_icon_size)
                                                       : GTK_ICON_SIZE_SMALL_TOOLBAR);
    n = gtk_toolbar_get_n_items(win->toolbar);
    for (i = 0; i < n; i++)
    {
        GtkToolItem *item = gtk_toolbar_get_nth_item(win->toolbar, i);

        /* every item but the one with the location bar (the history button is
         * not a GtkToolButton) */
        if (!win->location || !gtk_widget_is_ancestor(GTK_WIDGET(win->location), GTK_WIDGET(item)))
        {
            toolbar_set_image_size(GTK_WIDGET(item), GINT_TO_POINTER(fm_toolbar_icon_size > 0 ? fm_toolbar_icon_size : -1));
            /* A toolbar makes all "homogeneous" items as wide as the widest one (that is
             * why S was as wide as XXL): with a custom size every button gets the width
             * of its own content. */
            if (fm_toolbar_icon_size > 0)
                gtk_tool_item_set_homogeneous(item, FALSE);
            else if (GTK_IS_TOOL_BUTTON(item))
                gtk_tool_item_set_homogeneous(item, TRUE); /* the default of tool buttons */
        }
    }
}

static gboolean toolbar_apply_icon_size_idle(gpointer data)
{
    FmMainWin *win = FM_MAIN_WIN(data);

    pcmanfm_timing("toolbar icon size idle begins");
    toolbar_apply_icon_size(win);
    pcmanfm_timing("toolbar icon size idle done");
    g_object_unref(win);
    return FALSE;
}

static void toolbar_style_init(FmMainWin *win)
{
    GdkScreen *screen = gtk_widget_get_screen(GTK_WIDGET(win));

    if (!toolbar_provider && screen)
    {
        toolbar_provider = gtk_css_provider_new();
        gtk_style_context_add_provider_for_screen(
            screen,
            GTK_STYLE_PROVIDER(toolbar_provider),
            FM_CSS_PRIORITY_APP);

        /* the selected icon size (S M L H) gets the background of the file view:
         * the theme's own color for it can be hard to see. Hover is the theme's. */
        {
            GtkCssProvider *zoom = gtk_css_provider_new();

            gtk_css_provider_load_from_data(zoom,
                ".fm-zoom-button button:checked:not(:hover) {"
                " background-color: @theme_base_color; background-image: none; }", -1, NULL);
            /* above the user's gtk.css, too */
            gtk_style_context_add_provider_for_screen(screen, GTK_STYLE_PROVIDER(zoom),
                                                      FM_CSS_PRIORITY_APP + 1);
            g_object_unref(zoom);
        }
    }
    gtk_style_context_add_class(gtk_widget_get_style_context(GTK_WIDGET(win->location)), "fm-location");
    gtk_style_context_add_class(gtk_widget_get_style_context(GTK_WIDGET(win->path_bar)), "fm-location");
    toolbar_style_reload();
}

/* "changed::toolbar_style" (Preferences > Display) */
static void on_toolbar_style_changed(FmAppConfig *cfg, FmMainWin *win)
{
    toolbar_style_reload();
    toolbar_apply_icon_size(win);
}

/* ---- the find box of the file view ----
 *
 * The box that opens when typing in the file view is a popup window with an
 * entry in it. GTK puts it below the bottom edge of the view, where the status
 * bar used to be, so with a small status bar it sticks out of the window.
 * Whatever view code opens it, it is caught here when it is about to be shown:
 * it gets the class "fm-find-popup" (the font family of the status bar, see
 * statusbar_style_reload()) and is moved into the bottom right corner of the
 * file view. */
#define FM_IS_MAIN_WIN_(obj) G_TYPE_CHECK_INSTANCE_TYPE((obj), FM_MAIN_WIN_TYPE)

static GtkWidget *find_entry_in(GtkWidget *w)
{
    GtkWidget *found = NULL;

    if (GTK_IS_ENTRY(w))
        return w;
    if (GTK_IS_CONTAINER(w))
    {
        GList *children = gtk_container_get_children(GTK_CONTAINER(w)), *l;

        for (l = children; l && !found; l = l->next)
            found = find_entry_in(GTK_WIDGET(l->data));
        g_list_free(children);
    }
    return found;
}

static GtkWindow *find_popup_main_win(GtkWindow *popup)
{
    GtkWindow *parent = gtk_window_get_transient_for(popup);
    GList *tops, *l;

    if (parent && FM_IS_MAIN_WIN_(parent))
        return parent;
    tops = gtk_window_list_toplevels();
    parent = NULL;
    for (l = tops; l; l = l->next)
        if (FM_IS_MAIN_WIN_(l->data) && gtk_window_is_active(GTK_WINDOW(l->data)))
            parent = GTK_WINDOW(l->data);
    g_list_free(tops);
    return parent;
}

/* ---- temporary diagnostics: PCMANFM_DEBUG_FIND=1 pcmanfm ----
 * Prints a backtrace to stderr whenever a find popup gets mapped, and how long
 * it stays mapped, to find out who maps it unexpectedly at startup. */
static void find_popup_debug_hidden(GtkWidget *w, gpointer data)
{
    gint64 t = GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(w), "fm-find-map-time"));

    g_printerr("find popup %p: hidden again after %.1f ms\n", (void*)w,
               (g_get_monotonic_time() - t) / 1000.0);
}

static void find_popup_debug_mapped(GtkWidget *w)
{
    void *frames[40];
    int n;

    if (!g_getenv("PCMANFM_DEBUG_FIND"))
        return;
    g_printerr("find popup %p: mapped, %d x %d, at %.0f ms of uptime\n", (void*)w,
               gtk_widget_get_allocated_width(w), gtk_widget_get_allocated_height(w),
               g_get_monotonic_time() / 1000.0);
    g_object_set_data(G_OBJECT(w), "fm-find-map-time", GSIZE_TO_POINTER(g_get_monotonic_time()));
    if (!g_object_get_data(G_OBJECT(w), "fm-find-debug"))
    {
        g_object_set_data(G_OBJECT(w), "fm-find-debug", GINT_TO_POINTER(1));
        g_signal_connect(w, "hide", G_CALLBACK(find_popup_debug_hidden), NULL);
    }
    {
        GdkEvent *ev = gtk_get_current_event();

        if (ev && (ev->type == GDK_KEY_PRESS || ev->type == GDK_KEY_RELEASE))
            g_printerr("find popup %p: caused by key %s, keyval 0x%x (%s), state 0x%x\n", (void*)w,
                       ev->type == GDK_KEY_PRESS ? "press" : "release", ev->key.keyval,
                       gdk_keyval_name(ev->key.keyval) ? gdk_keyval_name(ev->key.keyval) : "?",
                       ev->key.state);
        else
            g_printerr("find popup %p: not caused by a key event\n", (void*)w);
        if (ev)
            gdk_event_free(ev);
    }
    n = backtrace(frames, G_N_ELEMENTS(frames));
    backtrace_symbols_fd(frames, n, 2);
}

/* ---- no black flash of the find popup under an X11 compositor ----
 *
 * libfm shows the find popup for every key event that reaches the file view,
 * hands the key to the entry and hides the popup again if the entry does not
 * accept it (a modifier, a key release, the key that launched the program, ...).
 * All that happens within a few milliseconds, but a compositor draws a window
 * that was mapped and not painted yet as a black box. So the popup is kept fully
 * transparent for its first moments after it is mapped (the opacity is set
 * before the window is shown); only a popup that stays is revealed. */
#define FIND_POPUP_REVEAL_MS 30

static gboolean find_popup_reveal_cb(gpointer data)
{
    GtkWidget *w = GTK_WIDGET(data);

    gtk_widget_set_opacity(w, 1.0); /* also if it is hidden meanwhile: the next map starts transparent again */
    g_object_unref(w);
    return FALSE;
}

static void find_popup_hide_until_stable(GtkWidget *w)
{
    gtk_widget_set_opacity(w, 0.0);
    g_timeout_add(FIND_POPUP_REVEAL_MS, find_popup_reveal_cb, g_object_ref(w));
}

static gboolean find_popup_map_hook(GSignalInvocationHint *hint, guint n_values,
                                    const GValue *values, gpointer data)
{
    GtkWidget *w = g_value_get_object(&values[0]);
    GtkWindow *main_win;
    GtkWidget *view;
    GdkWindow *vw;
    GtkRequisition req;
    int vx, vy, x, y;

    GtkWidget *entry;

    if (!GTK_IS_WINDOW(w))
        return TRUE;
    entry = find_entry_in(w);
    if (gtk_window_get_window_type(GTK_WINDOW(w)) != GTK_WINDOW_POPUP
        || !entry) /* not a popup with an entry: a tooltip, a completion list, ... */
        return TRUE;
    find_popup_hide_until_stable(w);
    find_popup_debug_mapped(w);
    gtk_style_context_add_class(gtk_widget_get_style_context(w), "fm-find-popup");
    main_win = find_popup_main_win(GTK_WINDOW(w));
    if (!main_win || !FM_MAIN_WIN(main_win)->folder_view)
        return TRUE;
    view = gtk_bin_get_child(GTK_BIN(FM_MAIN_WIN(main_win)->folder_view));
    vw = view ? gtk_widget_get_window(view) : NULL;
    if (!vw)
        return TRUE;
    gdk_window_get_origin(vw, &vx, &vy);
    gtk_widget_get_preferred_size(w, &req, NULL);
    x = vx + gdk_window_get_width(vw) - req.width;
    y = vy + gdk_window_get_height(vw) - req.height;
    gtk_window_move(GTK_WINDOW(w), MAX(x, vx), MAX(y, vy));
    return TRUE; /* stay installed */
}

static void find_popup_hook_install(void)
{
    static gboolean done = FALSE;

    if (done)
        return;
    done = TRUE;
    g_signal_add_emission_hook(g_signal_lookup("map", GTK_TYPE_WIDGET), 0,
                               find_popup_map_hook, NULL, NULL);
}

/* ---- tabs: font of the labels, height and colors of the tabs ----
 *
 * The notebook of the window carries the class "fm-main-tabs". A height above
 * 0 takes the vertical padding of the tabs and of their close buttons away
 * and sets the height of the tab instead; the font can make it taller still.
 * The colors are here too: with nothing coloring the tabs, the line under
 * the active one and the line under a hovered one came from whatever sat
 * underneath the chosen theme, the same blue and black in both Breeze and
 * both Nordic themes. The active tab now takes the highlight
 * background and foreground of an entry of the right-click menu, the
 * hovered row, read from the menu widget by tabs_menu_colors() below:
 * that highlight is no named color in these themes, so it cannot be
 * copied by name. No line under the active tab, and a hovered inactive
 * tab keeps its line in the theme's selection color muted toward the
 * background. The notebook's style-updated signal reloads this, so a
 * theme change re-copies the highlight colors. The side padding of
 * the handles is the two settings in Preferences > Display, the
 * themes giving far more of it than is wanted. The close button of
 * a tab is a plain X in the tab label font (tab_close_x_setup()),
 * with the menu's normal background behind it while it is hovered,
 * a small rectangle only. */
static GtkCssProvider *tabs_provider = NULL;

/* The background of @ctx painted as the theme would, color or image,
 * read back from a scratch surface (as icon_theme_bg() in tab-page.c
 * does for the file view), or NULL when nothing opaque is painted. */
static char *tabs_rendered_bg(GtkStyleContext *ctx, GtkStateFlags state)
{
    cairo_surface_t *surface;
    cairo_t *cr;
    const unsigned char *row;
    guint32 pixel;
    GdkRGBA color;

    surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 32, 32);
    cr = cairo_create(surface);
    gtk_style_context_save(ctx);
    gtk_style_context_set_state(ctx, state);
    gtk_render_background(ctx, cr, 0, 0, 32, 32);
    gtk_style_context_restore(ctx);
    cairo_destroy(cr);
    cairo_surface_flush(surface);
    row = cairo_image_surface_get_data(surface)
        + 16 * cairo_image_surface_get_stride(surface);
    pixel = ((const guint32 *)row)[16];
    cairo_surface_destroy(surface);
    color.alpha = ((pixel >> 24) & 0xff) / 255.0;
    if (color.alpha <= 0.0)
        return NULL;
    /* the surface holds premultiplied colors */
    color.red = ((pixel >> 16) & 0xff) / 255.0 / color.alpha;
    color.green = ((pixel >> 8) & 0xff) / 255.0 / color.alpha;
    color.blue = (pixel & 0xff) / 255.0 / color.alpha;
    return gdk_rgba_to_string(&color);
}

/* The highlight background and foreground of an entry of the right
 * click menu, for the active tab to take: the hovered row, not the
 * menu surface behind the entries. Nothing in this program colors
 * that highlight: ctxmenu_style_reload() below gives the menu font
 * and padding only, and the foreground provider in pcmanfm.c leaves
 * hovered entries out on purpose (menu menuitem:not(:hover)), so
 * the theme alone gives the highlighted entry its colors. They are
 * read from a real entry of the menu widget stored on the window by
 * ctx_menu_init() (CTX_MENU_KEY, defined below, is the same string
 * as the class), in the prelight state, or the selected state for
 * themes that style the highlight that way. Before that deferred
 * menu is built, a menu entry node is made by hand instead, without
 * the background class on the menu: themes style .background with
 * @theme_bg_color and a class outranks their menu rule. Both
 * strings are freed by the caller. */
static void tabs_menu_colors(FmMainWin *win, char **bg, char **fg,
                             char **surface)
{
    GtkWidget *menu = win ? g_object_get_data(G_OBJECT(win), "fm-ctx-menu")
                          : NULL;
    static const GtkStateFlags states[] = { GTK_STATE_FLAG_PRELIGHT,
                                            GTK_STATE_FLAG_SELECTED };
    GdkRGBA color;
    guint i;

    *bg = NULL;
    *fg = NULL;
    *surface = NULL;
    if (menu && GTK_IS_MENU(menu))
    {
        GList *children, *l;
        GtkStyleContext *menu_ctx = gtk_widget_get_style_context(menu);

        /* the class ctx_tag_menu() puts on it when it is shown */
        gtk_style_context_add_class(menu_ctx, "fm-ctx-menu");
        /* the menu's normal background, behind its entries: the
         * hover rectangle of the close X of a tab */
        gtk_style_context_get_background_color(menu_ctx,
                                               GTK_STATE_FLAG_NORMAL,
                                               &color);
        if (color.alpha > 0.0)
            *surface = gdk_rgba_to_string(&color);
        else
            *surface = tabs_rendered_bg(menu_ctx, GTK_STATE_FLAG_NORMAL);
        children = gtk_container_get_children(GTK_CONTAINER(menu));
        for (l = children; l && !*bg; l = l->next)
            if (GTK_IS_MENU_ITEM(l->data))
            {
                GtkStyleContext *ctx =
                    gtk_widget_get_style_context(GTK_WIDGET(l->data));

                for (i = 0; i < G_N_ELEMENTS(states) && !*bg; i++)
                {
                    gtk_style_context_get_background_color(ctx, states[i],
                                                           &color);
                    if (color.alpha > 0.0)
                        *bg = gdk_rgba_to_string(&color);
                    else
                        *bg = tabs_rendered_bg(ctx, states[i]);
                }
                if (!*fg)
                {
                    gtk_style_context_get_color(ctx, GTK_STATE_FLAG_PRELIGHT,
                                                &color);
                    if (color.alpha > 0.0)
                        *fg = gdk_rgba_to_string(&color);
                }
            }
        g_list_free(children);
    }
    if (!*bg || !*fg || !*surface)
    {
        GtkWidgetPath *path = gtk_widget_path_new();
        GtkStyleContext *ctx = gtk_style_context_new();

        gtk_widget_path_append_type(path, GTK_TYPE_WINDOW);
        gtk_widget_path_iter_set_object_name(path, -1, "window");
        gtk_widget_path_iter_add_class(path, -1, "background");
        gtk_widget_path_iter_add_class(path, -1, "csd");
        gtk_widget_path_append_type(path, GTK_TYPE_MENU);
        gtk_widget_path_iter_set_object_name(path, -1, "menu");
        gtk_widget_path_iter_add_class(path, -1, "menu");
        gtk_widget_path_iter_add_class(path, -1, "context-menu");
        gtk_widget_path_iter_add_class(path, -1, "fm-ctx-menu");
        gtk_style_context_set_screen(ctx, gdk_screen_get_default());
        gtk_style_context_set_path(ctx, path);
        if (!*surface)
        {
            gtk_style_context_get_background_color(ctx,
                                                   GTK_STATE_FLAG_NORMAL,
                                                   &color);
            if (color.alpha > 0.0)
                *surface = gdk_rgba_to_string(&color);
            else
                *surface = tabs_rendered_bg(ctx, GTK_STATE_FLAG_NORMAL);
        }
        gtk_widget_path_append_type(path, GTK_TYPE_MENU_ITEM);
        gtk_widget_path_iter_set_object_name(path, -1, "menuitem");
        gtk_style_context_set_path(ctx, path);
        for (i = 0; i < G_N_ELEMENTS(states) && !*bg; i++)
        {
            gtk_style_context_get_background_color(ctx, states[i], &color);
            if (color.alpha > 0.0)
                *bg = gdk_rgba_to_string(&color);
            else
                *bg = tabs_rendered_bg(ctx, states[i]);
        }
        if (!*fg)
        {
            gtk_style_context_get_color(ctx, GTK_STATE_FLAG_PRELIGHT,
                                        &color);
            if (color.alpha > 0.0)
                *fg = gdk_rgba_to_string(&color);
        }
        g_object_unref(ctx);
        gtk_widget_path_unref(path);
    }
    if (!*bg)
        *bg = g_strdup("@theme_selected_bg_color");
    if (!*fg)
        *fg = g_strdup("@theme_selected_fg_color");
    if (!*surface)
        *surface = g_strdup("@theme_bg_color");
}

/* The theme's own red, for the close X while it is hovered: the
 * error color the theme defines, or its destructive color, looked
 * up by name. A theme with neither gives "inherit", the X keeps
 * its normal color rather than one chosen here. Freed by the
 * caller. */
static char *tabs_error_color(FmMainWin *win)
{
    static const char *names[] = { "error_color", "destructive_color" };
    GtkStyleContext *ctx = win && win->notebook
        ? gtk_widget_get_style_context(GTK_WIDGET(win->notebook)) : NULL;
    GdkRGBA color;
    guint i;

    if (ctx)
        for (i = 0; i < G_N_ELEMENTS(names); i++)
            if (gtk_style_context_lookup_color(ctx, names[i], &color)
                && color.alpha > 0.0)
                return gdk_rgba_to_string(&color);
    return g_strdup("inherit");
}

/* The padding of the tab handles, from Preferences > Display, as a
 * rule for every tab. CSS padding cannot be negative, so a
 * negative setting is written as a negative margin, pulling that
 * edge in past where 0 stops. The margins and padding the theme
 * puts on the box and the labels inside the tab are taken away
 * with it, so the four settings are the whole room around the
 * label and the X. Freed by the caller. */
static char *tabs_side_spacing(int shrink)
{
    return g_strdup_printf(".fm-main-tabs tab {"
                           "  padding-left: %dpx;"
                           "  padding-right: %dpx;"
                           "  padding-top: %dpx;"
                           "  padding-bottom: %dpx;"
                           "  margin-left: %dpx;"
                           "  margin-right: %dpx;"
                           "  margin-top: %dpx;"
                           "  margin-bottom: %dpx;"
                           "}"
                           ".fm-main-tabs tab box {"
                           "  margin: 0px;"
                           "  padding: 0px;"
                           "  min-width: 0px;"
                           "}"
                           ".fm-main-tabs tab label {"
                           "  margin: %dpx 0px %dpx 0px;"
                           "  padding: 0px;"
                           "  min-width: 0px;"
                           "}",
                           MAX(0, fm_tab_pad_left),
                           MAX(0, fm_tab_pad_right),
                           MAX(0, fm_tab_pad_top),
                           MAX(0, fm_tab_pad_bottom),
                           MIN(0, fm_tab_pad_left),
                           MIN(0, fm_tab_pad_right),
                           MIN(0, fm_tab_pad_top),
                           MIN(0, fm_tab_pad_bottom),
                           -(shrink / 2), -(shrink - shrink / 2));
}

static void tabs_style_reload(FmMainWin *win)
{
    static char *loaded = NULL; /* the CSS the provider already carries */
    char *font, *height = NULL, *css, *menu_bg, *menu_fg, *menu_surface,
         *error_color, *spacing;
    int tab_overlap = 2; /* how far the checked tab extends past the rest */
    int shrink = 0; /* set height under the label's natural height */

    if (!tabs_provider)
        return;
    font = font_to_css(fm_tabs_font, 0, TRUE); /* no font set: the theme's */
    if (fm_tab_height > 0)
        height = g_strdup_printf(".fm-main-tabs tab {"
                                 "  min-height: %dpx;"
                                 "}"
                                 ".fm-main-tabs tab button {"
                                 "  padding: 0px;"
                                 "  margin: 0px;"
                                 "  min-width: 0px;"
                                 "  min-height: 0px;"
                                 "}"
                                 ".fm-main-tabs {"
                                 "  padding-top: 0px;"
                                 "  padding-bottom: 0px;"
                                 "  border-top-width: 0px;"
                                 "  border-bottom-width: 0px;"
                                 "  min-height: 0px;"
                                 "}"
                                 ".fm-main-tabs header,"
                                 ".fm-main-tabs header tabs {"
                                 "  min-height: 0px;"
                                 "  padding-top: 0px;"
                                 "  padding-bottom: 0px;"
                                 "  margin-top: 0px;"
                                 "  margin-bottom: 0px;"
                                 "}"
                                 ".fm-main-tabs header tabs arrow {"
                                 "  min-height: 0px;"
                                 "  min-width: 0px;"
                                 "  padding: 0px;"
                                 "  border-width: 0px;"
                                 "  margin-top: -16px;"
                                 "  margin-bottom: -16px;"
                                 "}"
                                 ".fm-main-tabs tab box,"
                                 ".fm-main-tabs tab label,"
                                 ".fm-main-tabs tab eventbox {"
                                 "  min-height: 0px;"
                                 "}"
                                 ".fm-main-tabs tab eventbox {"
                                 "  padding-top: 0px;"
                                 "  padding-bottom: 0px;"
                                 "  margin-top: 0px;"
                                 "  margin-bottom: 0px;"
                                 "}",
                                 MAX(0, fm_tab_height
                                        - MAX(0, fm_tab_pad_top)
                                        - MAX(0, fm_tab_pad_bottom)));
    tabs_menu_colors(win, &menu_bg, &menu_fg, &menu_surface);
    error_color = tabs_error_color(win);
    if (win && win->notebook)
        gtk_widget_style_get(GTK_WIDGET(win->notebook),
                             "tab-overlap", &tab_overlap, NULL);
    tab_overlap = CLAMP(tab_overlap, 0, 10);
    if (fm_tab_height > 0 && win && win->notebook)
    {
        int i, natural = 0;

        for (i = 0; i < gtk_notebook_get_n_pages(win->notebook); i++)
        {
            GtkWidget *page = gtk_notebook_get_nth_page(win->notebook, i);
            GtkWidget *tab_label = page
                ? gtk_notebook_get_tab_label(win->notebook, page) : NULL;
            int min_h, nat_h;

            if (tab_label && FM_IS_TAB_LABEL(tab_label))
            {
                gtk_widget_get_preferred_height(
                    GTK_WIDGET(FM_TAB_LABEL(tab_label)->label),
                    &min_h, &nat_h);
                natural = MAX(natural, nat_h);
            }
        }
        if (natural > 0)
            shrink = MAX(0, natural + fm_tab_pad_top
                            + fm_tab_pad_bottom - fm_tab_height);
    }
    spacing = tabs_side_spacing(shrink);
    css = g_strdup_printf(".fm-main-tabs tab, .fm-main-tabs tab label {%s}%s%s"
                          ".fm-main-tabs header,"
                          ".fm-main-tabs header tabs {"
                          "  background-color: @theme_bg_color;"
                          "  background-image: none;"
                          "  border-width: 0px;"
                          "  border-image: none;"
                          "  box-shadow: none;"
                          "}"
                          ".fm-main-tabs tab {"
                          "  background-color: transparent;"
                          "  background-image: none;"
                          "  box-shadow: none;"
                          "  border-width: 0px;"
                          "  border-image: none;"
                          "  outline: none;"
                          "  min-width: 0px;"
                          "}"
                          ".fm-main-tabs tab box,"
                          ".fm-main-tabs tab label {"
                          "  background-color: transparent;"
                          "  background-image: none;"
                          "  box-shadow: none;"
                          "}"
                          ".fm-main-tabs tab:hover:not(:checked) {"
                          "  background-color: transparent;"
                          "  background-image: none;"
                          "  border-image: none;"
                          "  box-shadow: inset 0 -3px mix(@theme_selected_bg_color, @theme_bg_color, 0.4);"
                          "}"
                          ".fm-main-tabs tab:checked {"
                          "  background-color: transparent;"
                          "  background-image: linear-gradient(to bottom, %s, %s);"
                          "  background-size: 100%% calc(100%% - %dpx);"
                          "  background-repeat: no-repeat;"
                          "  background-position: top left;"
                          "  background-origin: border-box;"
                          "  background-clip: border-box;"
                          "  color: %s;"
                          "  border-image: none;"
                          "  outline: none;"
                          "  box-shadow: inset 0 1px alpha(@theme_fg_color, 0.2);"
                          "}"
                          ".fm-main-tabs tab:checked label,"
                          ".fm-main-tabs tab:checked box {"
                          "  color: inherit;"
                          "  background-color: transparent;"
                          "  background-image: none;"
                          "  box-shadow: none;"
                          "}"
                          ".fm-main-tabs tab:checked button:not(:hover) {"
                          "  color: inherit;"
                          "  background-color: transparent;"
                          "  background-image: none;"
                          "  box-shadow: none;"
                          "  border-color: transparent;"
                          "}"
                          ".fm-main-tabs tab button.fm-tab-close {"
                          "  color: inherit;"
                          "  background-color: transparent;"
                          "  background-image: none;"
                          "  box-shadow: none;"
                          "  border-width: 0px;"
                          "  border-radius: 0px;"
                          "  padding: 0px;"
                          "  padding-left: %dpx;"
                          "  margin: 0px;"
                          "  margin-left: %dpx;"
                          "  min-width: 0px;"
                          "  min-height: 0px;"
                          "}"
                          ".fm-main-tabs tab button.fm-tab-close label {"
                          "  font-size: calc(1em - 2px);"
                          "  color: inherit;"
                          "  background-color: transparent;"
                          "  padding: 0px;"
                          "  margin: 0px;"
                          "  min-width: 0px;"
                          "  min-height: 0px;"
                          "}"
                          ".fm-main-tabs tab button.fm-tab-close:hover {"
                          "  color: %s;"
                          "  background-color: transparent;"
                          "  background-image: none;"
                          "  box-shadow: none;"
                          "}",
                          font, height ? height : "", spacing,
                          menu_bg, menu_bg, tab_overlap,
                          menu_fg, MAX(0, fm_tab_close_pad_left),
                          MIN(0, fm_tab_close_pad_left), error_color);
    css_provider_load_cached(tabs_provider, &loaded, css);
    g_free(css);
    g_free(font);
    g_free(height);
    g_free(spacing);
    g_free(menu_bg);
    g_free(menu_fg);
    g_free(menu_surface);
    g_free(error_color);
}

static void on_tabs_notebook_style_updated(GtkWidget *notebook,
                                           gpointer data)
{
    (void)notebook;
    tabs_style_reload(FM_MAIN_WIN(data));
}

static void tabs_style_init(FmMainWin *win)
{
    GdkScreen *screen = gtk_widget_get_screen(GTK_WIDGET(win));

    if (!tabs_provider && screen)
    {
        tabs_provider = gtk_css_provider_new();
        gtk_style_context_add_provider_for_screen(
            screen,
            GTK_STYLE_PROVIDER(tabs_provider),
            FM_CSS_PRIORITY_APP);
    }
    gtk_style_context_add_class(gtk_widget_get_style_context(GTK_WIDGET(win->notebook)), "fm-main-tabs");
    g_signal_connect(win->notebook, "style-updated",
                     G_CALLBACK(on_tabs_notebook_style_updated), win);
    tabs_style_reload(win);
}

/* "changed::tabs_style" (Preferences > Display) */
static void on_tabs_style_changed(FmAppConfig *cfg, FmMainWin *win)
{
    tabs_style_reload(win);
}

/* "changed::menubar_style" (Preferences > Display) */
static void on_menubar_style_changed(FmAppConfig *cfg, FmMainWin *win)
{
    menubar_style_reload(win);
}

/* "changed::statusbar_style" (Preferences > Display) */
static void on_statusbar_style_changed(FmAppConfig *cfg, FmMainWin *win)
{
    statusbar_style_reload();
    statusbar_apply_height(win);
}

static void shrink_statusbar_now(FmMainWin *win)
{
    static GtkCssProvider *provider = NULL; /* constant CSS: made once, kept */
    GdkScreen *screen;
    const char *css =
        "* {"
        "  padding-top: 0px;"
        "  padding-bottom: 0px;"
        "  margin-top: 0px;"
        "  margin-bottom: 0px;"
        "  border-top-width: 0px;"
        "  border-bottom-width: 0px;"
        "  min-height: 1px;"
        "}";
    GtkWidget *parent;

    if (!win || !win->statusbar)
        return;

    screen = gtk_widget_get_screen(GTK_WIDGET(win));
    gtk_style_context_add_class(gtk_widget_get_style_context(GTK_WIDGET(win->statusbar)),
                                "compact-statusbar");
    if (win->vol_status)
        gtk_style_context_add_class(gtk_widget_get_style_context(GTK_WIDGET(win->vol_status)),
                                    "compact-statusbar");
    if (screen && !statusbar_screen_provider)
    {
        statusbar_screen_provider = gtk_css_provider_new();
        gtk_style_context_add_provider_for_screen(
            screen,
            GTK_STYLE_PROVIDER(statusbar_screen_provider),
            FM_CSS_PRIORITY_APP);
    }
    statusbar_style_reload();

    if (!provider)
    {
        provider = gtk_css_provider_new();
        gtk_css_provider_load_from_data(provider, css, -1, NULL);
    }
    apply_compact_statusbar_recursive(GTK_WIDGET(win->statusbar), provider);

    parent = gtk_widget_get_parent(GTK_WIDGET(win->statusbar));
    if (parent)
    {
        gtk_widget_set_vexpand(parent, FALSE);
        gtk_widget_set_valign(parent, GTK_ALIGN_CENTER);
        gtk_widget_set_margin_top(parent, 0);
        gtk_widget_set_margin_bottom(parent, 0);
        gtk_widget_set_size_request(parent, -1, 1);
        gtk_style_context_add_provider(
            gtk_widget_get_style_context(parent),
            GTK_STYLE_PROVIDER(provider),
            FM_CSS_PRIORITY_APP);
    }
    statusbar_apply_height(win);
}
#endif

#if GTK_CHECK_VERSION(3, 0, 0)
/* ---- no change of colors when the window loses the focus ----
 *
 * GTK3 puts an unfocused window (and everything in it) into the "backdrop"
 * state, and themes dim the colors of labels, icons, headers, ... in that state.
 * Two measures keep the normal look:
 *  - the flag is taken away again whenever GTK has set it on a file manager
 *    window (works with any theme), and
 *  - the theme's named "unfocused" colors (Adwaita and the themes derived from
 *    it) are redefined as the normal ones. */
static void keep_active_look(GtkWidget *w)
{
    if (gtk_widget_get_state_flags(w) & GTK_STATE_FLAG_BACKDROP)
        gtk_widget_unset_state_flags(w, GTK_STATE_FLAG_BACKDROP);
}

static gboolean on_win_state_keep_look(GtkWidget *w, GdkEventWindowState *evt, gpointer data)
{
    keep_active_look(w); /* connected after the class handler, which sets the flag */
    return FALSE;
}

static void on_win_active_keep_look(GObject *obj, GParamSpec *pspec, gpointer data)
{
    keep_active_look(GTK_WIDGET(obj));
}

static void keep_active_look_setup(FmMainWin *win)
{
    static gboolean css_done = FALSE;

    if (!css_done)
    {
        GtkCssProvider *provider = gtk_css_provider_new();
        GdkScreen *screen = gdk_screen_get_default();
        const char *css =
            "@define-color theme_unfocused_fg_color @theme_fg_color;"
            "@define-color theme_unfocused_text_color @theme_text_color;"
            "@define-color theme_unfocused_bg_color @theme_bg_color;"
            "@define-color theme_unfocused_base_color @theme_base_color;"
            "@define-color theme_unfocused_selected_bg_color @theme_selected_bg_color;"
            "@define-color theme_unfocused_selected_fg_color @theme_selected_fg_color;"
            "@define-color unfocused_borders @borders;"
            "@define-color unfocused_insensitive_color @insensitive_color;";

        css_done = TRUE;
        if (screen && gtk_css_provider_load_from_data(provider, css, -1, NULL))
            gtk_style_context_add_provider_for_screen(screen, GTK_STYLE_PROVIDER(provider),
                                                      FM_CSS_PRIORITY_APP);
        g_object_unref(provider);
    }
    g_signal_connect_after(win, "window-state-event", G_CALLBACK(on_win_state_keep_look), NULL);
    g_signal_connect_after(win, "notify::is-active", G_CALLBACK(on_win_active_keep_look), NULL);
}

/* No edge-hit glow in scrolled windows. When a view is scrolled against its top, bottom or
 * side, GTK fades in a dark line with a light gradient at that edge ("overshoot"). In a
 * folder with too few files to scroll, that animation could stay stuck on the screen. The
 * theme draws it on the overshoot nodes of the scrolled window, so they are made empty
 * here, for the whole program. The "undershoot" (a hint that there is more to scroll to)
 * is not touched. */
static void no_scroll_overshoot_setup(void)
{
    static gboolean done = FALSE;

    if (!done)
    {
        GtkCssProvider *provider = gtk_css_provider_new();
        GdkScreen *screen = gdk_screen_get_default();
        const char *css =
            "scrolledwindow overshoot.top, scrolledwindow overshoot.bottom,"
            "scrolledwindow overshoot.left, scrolledwindow overshoot.right"
            "{ background-image: none; background-color: transparent;"
            "  border-color: transparent; box-shadow: none; }";

        done = TRUE;
        if (screen && gtk_css_provider_load_from_data(provider, css, -1, NULL))
            gtk_style_context_add_provider_for_screen(screen, GTK_STYLE_PROVIDER(provider),
                                                      FM_CSS_PRIORITY_APP);
        g_object_unref(provider);
    }
}
#endif

/* ---- the menu of the file view (right click) ----
 *
 * libfm builds and shows its own file / folder menu from inside its button handler of the
 * view, when the folder view has a "popup" (fm_folder_view_add_popup(), which we need for
 * opening files too). Without a popup it only emits "clicked" with FM_FV_CONTEXT_MENU, and
 * that is what we want: it has done the selecting of the item under the pointer by then.
 * So, for the right button press on the inner view of a file view only, the popup is taken
 * away by an emission hook, which runs before any handler of the view, and put back again
 * when libfm is done: in on_folder_view_clicked(), and in an idle as the safety net (when
 * libfm returns early, nothing is emitted).
 * The menu itself is "/FileViewPopup" (see ctx_menu_xml in main-win-ui.c). It is shown with its top left
 * corner at the pointer, but never outside of the visible part of the file view - the same
 * area that the rubber band is kept in. A menu that is wider or taller than that starts at
 * the left or the top edge of the area instead.
 * fm_classic_context_menu (Preferences > Advanced) leaves it all to libfm. */
extern gboolean fm_classic_context_menu; /* app-config.c */

#define CTX_MENU_KEY  "fm-ctx-menu"       /* on the main window: the menu */
#define CTX_POS_KEY   "fm-ctx-menu-pos"   /* on the menu: where to put it */
#define CTX_STASH_KEY "fm-ctx-popup-stash" /* on the folder view: libfm's popup, taken away */

typedef struct
{
    GdkRectangle area;     /* where the menu and its submenus are kept inside, in
                            * screen coordinates: the visible part of the file
                            * view, or the area fm_main_win_ctx_menu_tag() was
                            * given for the side pane menu */
    gboolean have_area;
    int x, y;              /* where the pointer was */
} CtxPos;

#if GTK_CHECK_VERSION(3, 0, 0)
/* a menu entry that is a strip of @color; the caller connects "activate" */
static GtkWidget* mark_strip_item_new(guint mark_color)
{
    GtkWidget* item = gtk_menu_item_new();
    GtkWidget* strip = gtk_drawing_area_new();
    gpointer color = GUINT_TO_POINTER(mark_color);

    gtk_style_context_add_class(gtk_widget_get_style_context(item),
                        "fm-mark-strip-item");
    gtk_widget_set_size_request(strip, fm_mark_strip_width, 14);
    gtk_widget_set_halign(strip, GTK_ALIGN_START);
    gtk_widget_set_hexpand(strip, FALSE);
    gtk_widget_set_margin_top(strip, 2);
    gtk_widget_set_margin_bottom(strip, 2);
    gtk_widget_set_margin_start(strip, 3);
    gtk_widget_set_margin_end(strip, 3);
    g_object_set_data(G_OBJECT(strip), "fm-mark-color", color);
    g_object_set_data(G_OBJECT(item), "fm-mark-color", color);
    g_signal_connect(strip, "draw", G_CALLBACK(on_mark_strip_draw), NULL);
    gtk_container_add(GTK_CONTAINER(item), strip);
    return item;
}

/* "Show marks.conf" and "Scrub marks.conf", at the end of @menu */
static void append_marks_file_items(GtkWidget* menu, FmMainWin* win)
{
    GtkWidget* item;

    item = gtk_menu_item_new_with_label(_("Show marks.conf"));
    g_signal_connect_object(item, "activate", G_CALLBACK(on_show_marks_file), win, 0);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
    gtk_widget_show(item);
    item = gtk_menu_item_new_with_label(_("Scrub marks.conf"));
    g_signal_connect_object(item, "activate", G_CALLBACK(on_scrub_marks_file), win, 0);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
    gtk_widget_show(item);
}
#endif

/* the color strips and the two entries below them, in the "FolderMarks" submenu at @path */
static void fill_marks_menu(GtkUIManager* ui, const char* path, FmMainWin* win)
{
#if GTK_CHECK_VERSION(3, 0, 0)
    GtkWidget* marks_item = gtk_ui_manager_get_widget(ui, path);
    GtkWidget* marks_menu = marks_item ? gtk_menu_item_get_submenu(GTK_MENU_ITEM(marks_item)) : NULL;
    GtkWidget* item;
    int mi;

    if (!marks_menu)
        return;
    for (mi = 0; mi < fm_folder_marks_n_colors(); mi++)
    {
        item = mark_strip_item_new(fm_folder_marks_color(mi));
        g_signal_connect(item, "activate", G_CALLBACK(on_folder_mark_set), win);
        gtk_menu_shell_append(GTK_MENU_SHELL(marks_menu), item);
        gtk_widget_show_all(item);
    }
    item = gtk_separator_menu_item_new();
    gtk_menu_shell_append(GTK_MENU_SHELL(marks_menu), item);
    gtk_widget_show(item);
    append_marks_file_items(marks_menu, win);
#endif
}

#if GTK_CHECK_VERSION(3, 0, 0)
/* a strip or "Clear" of the menu of fm_main_win_marks_item_new() */
static void on_path_mark_activate(GtkMenuItem* item, FmPath* path)
{
    fm_folder_marks_set(path, GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(item), "fm-mark-color")));
}

static void connect_path_mark(GtkWidget* item, FmPath* path)
{
    g_signal_connect_data(item, "activate", G_CALLBACK(on_path_mark_activate),
                          fm_path_ref(path), (GClosureNotify)fm_path_unref, 0);
}
#endif

GtkWidget* fm_main_win_marks_item_new(FmMainWin* win, FmPath* path)
{
#if GTK_CHECK_VERSION(3, 0, 0)
    GtkWidget* marks = gtk_menu_item_new_with_label(_("Marks"));
    GtkWidget* menu = gtk_menu_new();
    guint current = fm_folder_marks_get(path);
    GtkWidget* item;
    int mi;

    /* the same entries as the file view menu shows: "Clear" only when
     * there is a mark to clear, and no separators */
    if (current)
    {
        item = gtk_menu_item_new_with_mnemonic(_("_Clear Marks of Selected"));
        connect_path_mark(item, path); /* no "fm-mark-color": color 0 */
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
    }
    for (mi = 0; mi < fm_folder_marks_n_colors(); mi++)
    {
        guint color = fm_folder_marks_color(mi);

        item = mark_strip_item_new(color);
        if (color == current)
            g_object_set_data(G_OBJECT(gtk_bin_get_child(GTK_BIN(item))),
                              "fm-mark-checked", GINT_TO_POINTER(1));
        connect_path_mark(item, path);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
    }
    append_marks_file_items(menu, win);
    gtk_widget_show_all(menu);
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(marks), menu);
    return marks;
#else
    return NULL;
#endif
}

/* ---- the font of the menu (Preferences > Display) ----
 * Every menu of ours (and the submenus, which are windows of their own) carries the class
 * "fm-ctx-menu", which a screen wide provider gives the font; see menubar_tag_menu(). */
extern char* fm_ctxmenu_font; /* app-config.c */
extern const int fm_ctxmenu_default_pt;
static GtkCssProvider* ctxmenu_provider = NULL;

static void ctxmenu_style_reload(void)
{
    static char *loaded = NULL; /* the CSS the provider already carries */
    char *font, *css, *compact;

    if (!ctxmenu_provider)
        return;
    font = font_to_css(fm_ctxmenu_font, fm_ctxmenu_default_pt, TRUE); /* no font set: the theme's, at the default size */
    compact = compact_menu_css("fm-ctx-menu");
    css = g_strdup_printf(".fm-ctx-menu, .fm-ctx-menu menuitem, .fm-ctx-menu menuitem label {%s}%s",
                          font, compact);
    css_provider_load_cached(ctxmenu_provider, &loaded, css);
    g_free(css);
    g_free(compact);
    g_free(font);
}

#define CTX_ROOT_KEY  "fm-ctx-root"   /* on a submenu: the menu of the file view it belongs to */
#define CTX_WIRED_KEY "fm-ctx-wired"  /* on a submenu: its placement is in our hands */
#define CTX_BUSY_KEY  "fm-ctx-busy"
/* "rect-anchor-dx" only tells that it was set when its value is a different one, so it is kept at
 * a value that GTK never sets while a submenu is not shown: then each popup is announced. */
#define CTX_DX_PARKED 30000

static void ctx_submenu_park(GtkWidget* sub)
{
    g_object_set_data(G_OBJECT(sub), CTX_BUSY_KEY, GINT_TO_POINTER(1));
    g_object_set(sub, "rect-anchor-dx", CTX_DX_PARKED, NULL);
    g_object_set_data(G_OBJECT(sub), CTX_BUSY_KEY, NULL);
}

/* the top left corner of @w on the screen, and its size */
static gboolean ctx_widget_rect(GtkWidget* w, GdkRectangle* r);

/* The size a menu will have, from its entries: gtk_widget_get_preferred_size() has nothing to tell
 * about a submenu that has not been shown yet. */
static void ctx_menu_size(GtkWidget* menu, int* w, int* h)
{
    GtkStyleContext* sc = gtk_widget_get_style_context(menu);
    GtkBorder pad;
    GList *kids = gtk_container_get_children(GTK_CONTAINER(menu)), *l;
    int mw = 0, sh = 0;

    gtk_style_context_get_padding(sc, gtk_style_context_get_state(sc), &pad);
    for (l = kids; l; l = l->next)
    {
        int cmin, cnat, hmin, hnat;

        if (!gtk_widget_get_visible(GTK_WIDGET(l->data)))
            continue;
        gtk_widget_get_preferred_width(GTK_WIDGET(l->data), &cmin, &cnat);
        gtk_widget_get_preferred_height_for_width(GTK_WIDGET(l->data), cnat, &hmin, &hnat);
        mw = MAX(mw, cnat);
        sh += hnat;
    }
    g_list_free(kids);
    *w = mw + pad.left + pad.right;
    *h = sh + pad.top + pad.bottom;
}

/* Where a submenu goes. GTK sets "anchor-hints" and the offsets of a submenu right before it
 * shows it, and lets the display flip it to whatever fits the monitor. The area that counts here
 * is the root menu's area instead (the visible part of the file view, or what the side pane
 * menu handed over): to the right of the item that it belongs to if it fits in there, else to
 * the left of it, and in any case moved until it is inside, and inside the monitor work area,
 * which wins when the submenu is taller or wider than that area. So that is set again here, as
 * soon as GTK has set the horizontal offset (the last of the three). */
static void ctx_submenu_placed(GObject* obj, GParamSpec* pspec, gpointer data)
{
    GtkWidget* sub = GTK_WIDGET(obj);
    GtkWidget* item = gtk_menu_get_attach_widget(GTK_MENU(sub));
    GtkWidget* root = g_object_get_data(obj, CTX_ROOT_KEY);
    CtxPos* p = root ? g_object_get_data(G_OBJECT(root), CTX_POS_KEY) : NULL;
    GtkStyleContext* sc;
    GtkBorder pad;
    GdkRectangle ir, work;
    GdkScreen* screen;
    int x, y, right, bottom, sw, sh, n;

    if (g_object_get_data(obj, CTX_BUSY_KEY) || !item || !p || !p->have_area)
        return;
    if (gtk_widget_get_direction(item) != GTK_TEXT_DIR_LTR || !ctx_widget_rect(item, &ir))
        return;
    ctx_menu_size(sub, &sw, &sh);
    sc = gtk_widget_get_style_context(sub);
    gtk_style_context_get_padding(sc, gtk_style_context_get_state(sc), &pad);
    right = p->area.x + p->area.width;
    bottom = p->area.y + p->area.height;
    x = ir.x + ir.width;                /* to the right of the item ... */
    if (x + sw > right)
        x = ir.x - sw;           /* ... or if that does not fit, to the left of it */
    if (x + sw > right)
        x = right - sw;
    if (x < p->area.x)
        x = p->area.x;
    y = ir.y - pad.top;                 /* the first entry level with the item */
    if (y + sh > bottom)
        y = bottom - sh;
    if (y < p->area.y)
        y = p->area.y;
    /* and in any case inside the work area, which wins when the submenu
     * is taller or wider than the area, as in side_menu_position() in
     * tab-page.c: a panel at the bottom is not room for menu entries */
    screen = gtk_widget_get_screen(sub);
    n = gdk_screen_get_monitor_at_point(screen, ir.x, ir.y);
    gdk_screen_get_monitor_workarea(screen, n, &work);
    if (x + sw > work.x + work.width)
        x = work.x + work.width - sw;
    if (x < work.x)
        x = work.x;
    if (y + sh > work.y + work.height)
        y = work.y + work.height - sh;
    if (y < work.y)
        y = work.y;
    g_object_set_data(obj, CTX_BUSY_KEY, GINT_TO_POINTER(1));
    /* the anchor of the right-hand placement GTK asks for is the top right corner of the item */
    g_object_set(obj, "anchor-hints", GDK_ANCHOR_RESIZE,
                 "rect-anchor-dx", x - (ir.x + ir.width),
                 "rect-anchor-dy", y - ir.y, NULL);
    g_object_set_data(obj, CTX_BUSY_KEY, NULL);
}

/* This menu has no hotkeys: the "_" of the labels (the underlined letter, and the key that goes
 * with it, "S" for "Propertie_s") is taken out, and with it the mnemonic. The label then shows its
 * text as it is. The other menus have them and are not touched, they have their own labels. */
static void ctx_strip_mnemonic(GtkWidget* item)
{
    GtkWidget* label = gtk_bin_get_child(GTK_BIN(item));
    const char* text;
    char *plain, *p;
    const char* q;

    if (!GTK_IS_LABEL(label) || !gtk_label_get_use_underline(GTK_LABEL(label)))
        return;
    text = gtk_label_get_label(GTK_LABEL(label));
    plain = g_malloc(strlen(text) + 1);
    for (p = plain, q = text; *q; q++)
    {
        if (*q == '_')
        {
            if (q[1] == '_') /* "__" is a "_" */
                *p++ = *q++;
            continue;
        }
        *p++ = *q;
    }
    *p = '\0';
    gtk_label_set_use_underline(GTK_LABEL(label), FALSE);
    gtk_label_set_label(GTK_LABEL(label), plain);
    g_free(plain);
}

/* Every menu and submenu: the class for the font and the sizes; no room reserved for check
 * marks and icons that are not there; ">" after the text of an entry that has a submenu;
 * and the placement of the submenus. @root: the menu of the file view. Done each time the
 * menu is shown, it is cheap, and the entries may have been renewed. */
static void ctx_tag_menu(GtkWidget* menu, GtkWidget* root)
{
    GList *children, *l;

    if (!GTK_IS_MENU_SHELL(menu))
        return;
    if (GTK_IS_MENU(menu))
    {
        gtk_style_context_add_class(gtk_widget_get_style_context(menu), "fm-ctx-menu");
        gtk_menu_set_reserve_toggle_size(GTK_MENU(menu), FALSE);
        menu_hover_watch(menu);
        if (menu != root && !g_object_get_data(G_OBJECT(menu), CTX_WIRED_KEY))
        {
            g_object_set_data(G_OBJECT(menu), CTX_WIRED_KEY, GINT_TO_POINTER(1));
            g_signal_connect(menu, "notify::rect-anchor-dx", G_CALLBACK(ctx_submenu_placed), NULL);
            g_signal_connect_swapped(menu, "hide", G_CALLBACK(ctx_submenu_park), menu);
            ctx_submenu_park(menu);
        }
        if (menu != root)
            g_object_set_data(G_OBJECT(menu), CTX_ROOT_KEY, root);
    }
    children = gtk_container_get_children(GTK_CONTAINER(menu));
    for (l = children; l; l = l->next)
        if (GTK_IS_MENU_ITEM(l->data))
        {
            GtkWidget* sub = gtk_menu_item_get_submenu(GTK_MENU_ITEM(l->data));

            ctx_strip_mnemonic(GTK_WIDGET(l->data));
            if (sub)
            {
                menu_mark_submenu_label(GTK_WIDGET(l->data));
                ctx_tag_menu(sub, root);
            }
        }
    g_list_free(children);
}

/* the same tagging for a menu of our own made elsewhere (the side pane
 * right click menu in tab-page.c): the fm-ctx-menu class, no mnemonics,
 * and the placement of its submenus, which ctx_submenu_placed() keeps
 * inside @area. Without an area that placement is left to GTK, which is
 * how the Marks submenu of the side pane menu ran off the bottom of the
 * screen: the wiring was there, but the root menu had no area to clamp
 * to, unlike the file view menu. */
void fm_main_win_ctx_menu_tag(GtkWidget* menu, const GdkRectangle* area)
{
    CtxPos* pos = g_object_get_data(G_OBJECT(menu), CTX_POS_KEY);

    if (area && !pos)
    {
        pos = g_new0(CtxPos, 1);
        g_object_set_data_full(G_OBJECT(menu), CTX_POS_KEY, pos, g_free);
    }
    if (pos)
    {
        pos->have_area = area != NULL;
        if (area)
            pos->area = *area;
    }
    ctx_tag_menu(menu, menu);
}

/* "changed::ctxmenu_style" (Preferences > Display) */
static void on_ctxmenu_style_changed(FmAppConfig* cfg, FmMainWin* win)
{
    ctxmenu_style_reload();
}

/* ---- "Open" and "Open With" of libfm's file menu ----
 * Each time the menu is shown for files, libfm's own menu is made for them (FmFileMenu, the
 * very thing it shows on a right click) and its entries between "Open" and "Add to Bookmarks"
 * are moved to the top of ours: "Open", the applications that can open all the selected files
 * (in a submenu if there are many) and "Open With...". They work as they do there, as they
 * are libfm's. Their owner, the FmFileMenu, has to stay until the item is activated, which
 * is after the menu has gone, so it is kept until the next time the menu is shown. */
#define CTX_GRAFT_KEY "fm-ctx-graft"

typedef struct
{
    FmFileMenu* fmenu;
    GList* items; /* the widgets that are in our menu now (not owned) */
} CtxGraft;

static gboolean ctx_open_folders(GAppLaunchContext* ctx, GList* folder_infos, gpointer user_data, GError** err)
{
    FmMainWin* win = FM_MAIN_WIN(user_data);
    GList* l = folder_infos;

    if (!l)
        return TRUE;
    fm_main_win_chdir(win, fm_file_info_get_path(FM_FILE_INFO(l->data)));
    for (l = l->next; l; l = l->next)
        fm_main_win_add_tab(win, fm_file_info_get_path(FM_FILE_INFO(l->data)));
    return TRUE;
}

static void ctx_graft_clear(GtkWidget* menu)
{
    CtxGraft* g = g_object_get_data(G_OBJECT(menu), CTX_GRAFT_KEY);
    GList* l;

    if (!g)
        return;
    for (l = g->items; l; l = l->next)
        gtk_container_remove(GTK_CONTAINER(menu), GTK_WIDGET(l->data)); /* destroys it */
    g_list_free(g->items);
    g->items = NULL;
    if (g->fmenu)
    {
        fm_file_menu_destroy(g->fmenu);
        g->fmenu = NULL;
    }
}

/* put @w (it may belong to another container, or to none) into @shell at @pos, -1 = at the end */
static void ctx_move_item(GtkWidget* w, GtkWidget* shell, int pos)
{
    GtkWidget* parent = gtk_widget_get_parent(w);

    g_object_ref_sink(w);
    if (parent)
        gtk_container_remove(GTK_CONTAINER(parent), w);
    gtk_menu_shell_insert(GTK_MENU_SHELL(shell), w, pos);
    g_object_unref(w);
}

static void ctx_graft_build(FmMainWin* win, GtkWidget* menu, FmFolderView* fv)
{
    CtxGraft* g = g_object_get_data(G_OBJECT(menu), CTX_GRAFT_KEY);
    FmFileInfoList* files;
    GtkWidget *open_w, *end_w, *sep;
    GList *kids, *l, *pick = NULL;
    gboolean inside = FALSE;
    int pos = 0;

    if (!g)
    {
        g = g_new0(CtxGraft, 1);
        g_object_set_data_full(G_OBJECT(menu), CTX_GRAFT_KEY, g, g_free);
    }
    ctx_graft_clear(menu);
    files = fm_folder_view_dup_selected_files(fv);
    if (!files)
        return; /* the empty space of the folder: nothing to open */
    g->fmenu = fm_file_menu_new_for_files(GTK_WINDOW(win), files, fm_folder_view_get_cwd(fv), FALSE);
    fm_file_info_list_unref(files);
    if (!g->fmenu)
        return;
    fm_file_menu_set_folder_func(g->fmenu, ctx_open_folders, win);
    open_w = gtk_ui_manager_get_widget(fm_file_menu_get_ui(g->fmenu), "/popup/Open");
    end_w = gtk_ui_manager_get_widget(fm_file_menu_get_ui(g->fmenu), "/popup/AddBookmark");
    if (!open_w || !end_w)
        return;
    kids = gtk_container_get_children(GTK_CONTAINER(fm_file_menu_get_menu(g->fmenu)));
    for (l = kids; l; l = l->next)
    {
        GtkWidget* w = l->data;

        if (w == end_w)
            break;
        if (w == open_w)
            inside = TRUE;
        if (inside && !GTK_IS_SEPARATOR_MENU_ITEM(w) && gtk_widget_get_visible(w))
            pick = g_list_prepend(pick, w);
    }
    g_list_free(kids);
    pick = g_list_reverse(pick);
    /* Only "Open" and "Open With" are shown. The applications and "Open With Other Application..."
       go into the submenu of the latter. With many applications libfm has made that submenu
       already ("OpenWithMenu"), with few it lists them next to "Open": then we make it. */
    {
        GtkWidget *w_open = NULL, *w_menu = NULL, *w_other = NULL, *sub_item = NULL;
        GList* apps = NULL;
        GtkAction* oa = gtk_action_group_get_action(fm_file_menu_get_action_group(g->fmenu), "OpenWith");

        for (l = pick; l; l = l->next)
        {
            GtkAction* a = GTK_IS_ACTIVATABLE(l->data)
                           ? gtk_activatable_get_related_action(GTK_ACTIVATABLE(l->data)) : NULL;
            const char* nm = a ? gtk_action_get_name(a) : NULL;

            if (!g_strcmp0(nm, "Open"))
                w_open = l->data;
            else if (!g_strcmp0(nm, "OpenWithMenu"))
                w_menu = l->data;
            else if (!g_strcmp0(nm, "OpenWith"))
                w_other = l->data;
            else
                apps = g_list_append(apps, l->data);
        }
        if (oa)
            gtk_action_set_label(oa, _("Open With Other _Application..."));
        if (w_menu)
        {
            GtkAction* ma = gtk_activatable_get_related_action(GTK_ACTIVATABLE(w_menu));

            if (ma)
                gtk_action_set_label(ma, _("Open _With"));
            sub_item = w_menu;
        }
        else if (apps || w_other)
        {
            GtkWidget* sub = gtk_menu_new();
            GList* al;

            sub_item = gtk_menu_item_new_with_mnemonic(_("Open _With"));
            for (al = apps; al; al = al->next)
                ctx_move_item(GTK_WIDGET(al->data), sub, -1);
            if (apps && w_other)
            {
                GtkWidget* sp = gtk_separator_menu_item_new();

                gtk_widget_show(sp);
                gtk_menu_shell_append(GTK_MENU_SHELL(sub), sp);
            }
            if (w_other)
                ctx_move_item(w_other, sub, -1);
            gtk_menu_item_set_submenu(GTK_MENU_ITEM(sub_item), sub);
            gtk_widget_show_all(sub_item);
        }
        g_list_free(apps);
        if (w_open)
        {
            ctx_move_item(w_open, menu, pos++);
            g->items = g_list_append(g->items, w_open);
        }
        if (sub_item)
        {
            ctx_move_item(sub_item, menu, pos++);
            g->items = g_list_append(g->items, sub_item);
        }
    }
    if (g->items)
    {
        sep = gtk_separator_menu_item_new();
        gtk_widget_show(sep);
        gtk_menu_shell_insert(GTK_MENU_SHELL(menu), sep, pos);
        g->items = g_list_append(g->items, sep);
    }
    g_list_free(pick);
}

/* ---- Copy File Name, Open Containing Folder, Show File ----
 * The last two are for the files of a search, or any other list whose files are not in the
 * folder that is shown: they are for one file, and only usable when the folder of that file
 * is another one than the folder of this tab. */

/* the one selected file of @fv, a new reference; NULL when it is not exactly one file */
static FmFileInfo* ctx_single_selected(FmFolderView* fv)
{
    FmFileInfoList* files;
    FmFileInfo* fi = NULL;

    if (!fv || fm_folder_view_get_n_selected_files(fv) != 1)
        return NULL;
    files = fm_folder_view_dup_selected_files(fv);
    if (files)
    {
        fi = fm_file_info_list_peek_head(files);
        if (fi)
            fm_file_info_ref(fi);
        fm_file_info_list_unref(files);
    }
    return fi;
}

/* the folder of the one selected file when it is not the folder that @fv shows: a new
 * reference, NULL if there is no such folder */
static FmPath* ctx_other_folder_of_selected(FmFolderView* fv, FmPath** file)
{
    FmFileInfo* fi = ctx_single_selected(fv);
    FmPath *parent = NULL, *cwd = fv ? fm_folder_view_get_cwd(fv) : NULL;

    if (fi)
    {
        FmPath* path = fm_file_info_get_path(fi);
        FmPath* up = path ? fm_path_get_parent(path) : NULL;

        if (up && cwd && !fm_path_equal(up, cwd))
        {
            parent = fm_path_ref(up);
            if (file)
                *file = fm_path_ref(path);
        }
        fm_file_info_unref(fi);
    }
    return parent;
}

/* what can be done with the selection that is there now, before the menu is shown */
static void ctx_update_location_actions(FmMainWin* win, FmFolderView* fv)
{
    FmPath* parent = ctx_other_folder_of_selected(fv, NULL);
    GtkAction* act;

    act = gtk_ui_manager_get_action(win->ui, "/FileViewPopup/OpenContaining");
    if (act)
        gtk_action_set_sensitive(act, parent != NULL);
    act = gtk_ui_manager_get_action(win->ui, "/FileViewPopup/ShowFile");
    if (act)
        gtk_action_set_sensitive(act, parent != NULL);
    act = gtk_ui_manager_get_action(win->ui, "/FileViewPopup/CopyFileName");
    if (act)
        gtk_action_set_sensitive(act, fv && fm_folder_view_get_n_selected_files(fv) > 0);
    if (parent)
        fm_path_unref(parent);
}

/* Go menu: refresh Open Containing Folder / Show File when the Go menu
 * is about to be shown. ctx_update_location_actions() sets sensitivity
 * on the shared GtkAction, so this updates both the right-click popup
 * and the Go menu. In the Go menu the items stay visible and are just
 * greyed out (the popup hides unusable items via ctx_hide_unusable(),
 * which never runs on the menubar). */
static void on_go_menu_show(GtkWidget* menu, FmMainWin* win)
{
    if (win->folder_view)
        ctx_update_location_actions(win, win->folder_view);
}

/* right-click menu on empty space in the trash can, and on the trash can in
 * the toolbar below; libfm asks for the confirmation itself */
static void on_empty_trash(GtkAction* act, FmMainWin* win)
{
    fm_empty_trash(GTK_WINDOW(win));
}

/* ---- right click on the trash can in the toolbar ----
 * One entry, "Empty Trash Can", made fresh for every popup and tagged
 * like the other right click menus (ctx_tag_menu()), so the context menu
 * style covers it. It is always usable, shown folder or not: the button
 * is the trash can. Destroyed from an idle, as the side pane menu is:
 * selection-done comes before the entry is activated. */
static gboolean trash_menu_destroy_idle(gpointer menu)
{
    gtk_widget_destroy(GTK_WIDGET(menu));
    return G_SOURCE_REMOVE;
}

static void on_trash_menu_selection_done(GtkMenu* menu, gpointer unused)
{
    GtkWidget* widget = gtk_menu_get_attach_widget(menu);

    if (widget) /* it may be gone already, and detached with it */
        g_object_weak_unref(G_OBJECT(widget), (GWeakNotify)gtk_menu_detach, menu);
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, trash_menu_destroy_idle,
                    g_object_ref(menu), (GDestroyNotify)g_object_unref);
}

static void on_trash_menu_empty(GtkMenuItem* item, FmMainWin* win)
{
    on_empty_trash(NULL, win);
}

static void trash_menu_show(GtkWidget* w, FmMainWin* win, GdkEvent* ev)
{
    GtkWidget* menu = gtk_menu_new();
    GtkWidget* item = gtk_menu_item_new_with_mnemonic(
                          g_dgettext("libfm", "_Empty Trash Can"));

    g_signal_connect(item, "activate", G_CALLBACK(on_trash_menu_empty), win);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
    gtk_widget_show_all(menu);
    ctx_tag_menu(menu, menu);
    gtk_menu_attach_to_widget(GTK_MENU(menu), w, NULL);
    /* the button may be destroyed while the menu is up, detach then */
    g_object_weak_ref(G_OBJECT(w), (GWeakNotify)gtk_menu_detach, menu);
    g_signal_connect(menu, "selection-done",
                     G_CALLBACK(on_trash_menu_selection_done), NULL);
#if GTK_CHECK_VERSION(3, 22, 0)
    gtk_menu_popup_at_widget(GTK_MENU(menu), w, GDK_GRAVITY_SOUTH_WEST,
                             GDK_GRAVITY_NORTH_WEST, ev);
#else
    gtk_menu_popup(GTK_MENU(menu), NULL, NULL, NULL, NULL,
                   ev ? ev->button.button : 0,
                   ev ? ev->button.time : GDK_CURRENT_TIME);
#endif
}

static gboolean on_trash_button_press(GtkWidget* w, GdkEventButton* evt, FmMainWin* win)
{
    if (evt->type != GDK_BUTTON_PRESS || evt->button != 3)
        return FALSE; /* left click still opens the trash can */
    trash_menu_show(w, win, (GdkEvent*)evt);
    return TRUE;
}

/* the menu key and Shift+F10, with the button focused */
static gboolean on_trash_popup_menu(GtkWidget* w, FmMainWin* win)
{
    trash_menu_show(w, win, NULL);
    return TRUE;
}

/* the names of the selected files, one per line */
static void on_copy_file_name(GtkAction* act, FmMainWin* win)
{
    FmFileInfoList* files = win->folder_view ? fm_folder_view_dup_selected_files(win->folder_view) : NULL;
    GString* text;
    GList* l;

    if (!files)
        return;
    text = g_string_new(NULL);
    for (l = fm_file_info_list_peek_head_link(files); l; l = l->next)
    {
        FmPath* path = fm_file_info_get_path(FM_FILE_INFO(l->data));
        const char* base = path ? fm_path_get_basename(path) : NULL;

        if (!base)
            continue;
        if (text->len)
            g_string_append_c(text, '\n');
        if (g_utf8_validate(base, -1, NULL))
            g_string_append(text, base);
        else
        {
            char* disp = g_filename_display_name(base);

            g_string_append(text, disp);
            g_free(disp);
        }
    }
    if (text->len)
        gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), text->str, text->len);
    g_string_free(text, TRUE);
    fm_file_info_list_unref(files);
}

static void on_open_containing_folder(GtkAction* act, FmMainWin* win)
{
    FmPath* parent = ctx_other_folder_of_selected(win->folder_view, NULL);

    if (!parent)
        return;
    fm_main_win_add_tab(win, parent); /* the new tab is shown */
    fm_path_unref(parent);
}

/* the same, and the file is selected and scrolled to once the folder is shown: the page
 * does that by itself when it is loaded, see "fm-select-after-load" in update_scroll() */
static void on_show_file(GtkAction* act, FmMainWin* win)
{
    FmPath* file = NULL;
    FmPath* parent = ctx_other_folder_of_selected(win->folder_view, &file);
    gint idx;

    if (!parent)
        return;
    idx = fm_main_win_add_tab(win, parent);
    if (idx >= 0 && file)
    {
        GtkWidget* page = gtk_notebook_get_nth_page(win->notebook, idx);

        g_object_set_data_full(G_OBJECT(page), "fm-select-after-load", fm_path_ref(file),
                               (GDestroyNotify)fm_path_unref);
    }
    if (file)
        fm_path_unref(file);
    fm_path_unref(parent);
}

/* ---- Extract Here, Compress ----
 * What libfm's own menu does for these (see on_extract_here() and on_compress() in its
 * fm-file-menu.c). "Extract Here" puts an archive into the folder that it is in, which is
 * the folder of the tab, except in the results of a search. Archives of several folders are
 * done one folder at a time. No new folder is made, that is "Extract to New Subfolder". */

static void on_extract_here(GtkAction* act, FmMainWin* win)
{
    FmArchiver* archiver = fm_archiver_get_default();
    FmFileInfoList* files;
    GAppLaunchContext* ctx;
    GList *l, *todo = NULL;

    if (!archiver || !archiver->extract_to_cmd || !win->folder_view)
        return;
    files = fm_folder_view_dup_selected_files(win->folder_view);
    if (!files)
        return;
    for (l = fm_file_info_list_peek_head_link(files); l; l = l->next)
        if (fm_path_is_native(fm_file_info_get_path(FM_FILE_INFO(l->data)))
            && is_extractable_archive(archiver, FM_FILE_INFO(l->data)))
            todo = g_list_append(todo, l->data);
    ctx = G_APP_LAUNCH_CONTEXT(gdk_display_get_app_launch_context(gtk_widget_get_display(GTK_WIDGET(win))));
    while (todo)
    {
        FmPath* dest = fm_path_get_parent(fm_file_info_get_path(FM_FILE_INFO(todo->data)));
        FmPathList* list = fm_path_list_new();
        GList *rest = NULL;

        for (l = todo; l; l = l->next) /* all that are in the same folder go in one go */
        {
            FmPath* path = fm_file_info_get_path(FM_FILE_INFO(l->data));

            if (dest && fm_path_equal(fm_path_get_parent(path), dest))
                fm_path_list_push_tail(list, path);
            else
                rest = g_list_append(rest, l->data);
        }
        if (dest && fm_path_list_get_length(list) > 0)
            fm_archiver_extract_archives_to(archiver, ctx, list, dest); /* the result is not reliable, see above */
        else if (!dest)
            rest = g_list_remove(rest, todo->data); /* nowhere to go: skip it, do not loop */
        fm_path_list_unref(list);
        g_list_free(todo);
        todo = rest;
    }
    g_object_unref(ctx);
    fm_file_info_list_unref(files);
}

static void on_compress(GtkAction* act, FmMainWin* win)
{
    FmArchiver* archiver = fm_archiver_get_default();
    FmFileInfoList* files;
    FmPathList* list;
    GAppLaunchContext* ctx;

    if (!archiver || !archiver->create_cmd || !win->folder_view)
        return;
    files = fm_folder_view_dup_selected_files(win->folder_view);
    if (!files)
        return;
    ctx = G_APP_LAUNCH_CONTEXT(gdk_display_get_app_launch_context(gtk_widget_get_display(GTK_WIDGET(win))));
    list = fm_path_list_new_from_file_info_list(files);
    fm_archiver_create_archive(archiver, ctx, list);
    fm_path_list_unref(list);
    g_object_unref(ctx);
    fm_file_info_list_unref(files);
}

/* More files than this are not looked at (one by one) for the menu, as the status of a big
 * selection is costly to list: no Extract and no Compress then. */
#define CTX_ARCHIVE_SCAN_MAX 200

/* "Extract >" for archives, "Compress..." for the rest, as libfm's menu does: only for local
 * files, and only if the archiver program can do it */
static void ctx_update_archive_items(FmMainWin* win, FmFolderView* fv)
{
    FmArchiver* archiver = fm_archiver_get_default();
    gint n = fm_folder_view_get_n_selected_files(fv);
    gboolean extract = FALSE, compress = FALSE;
    GtkWidget* w;

    if (archiver && n > 0 && n <= CTX_ARCHIVE_SCAN_MAX)
    {
        FmFileInfoList* files = fm_folder_view_dup_selected_files(fv);
        gboolean all_native = TRUE, all_archives = TRUE;
        GList* l;

        for (l = files ? fm_file_info_list_peek_head_link(files) : NULL; l; l = l->next)
        {
            if (!fm_path_is_native(fm_file_info_get_path(FM_FILE_INFO(l->data))))
            {
                all_native = FALSE;
                break;
            }
            if (!is_extractable_archive(archiver, FM_FILE_INFO(l->data)))
                all_archives = FALSE;
        }
        if (files)
            fm_file_info_list_unref(files);
        extract = all_native && all_archives && archiver->extract_to_cmd;
        compress = all_native && !all_archives && archiver->create_cmd;
    }
    if ((w = gtk_ui_manager_get_widget(win->ui, "/FileViewPopup/ExtractMenu")))
        gtk_widget_set_visible(w, extract);
    if ((w = gtk_ui_manager_get_widget(win->ui, "/FileViewPopup/Compress")))
        gtk_widget_set_visible(w, compress);
}

/* a text of the right click menu that is not that of the action, which the other menus show too */
static void ctx_set_label(GtkUIManager* ui, const char* path, const char* text)
{
    GtkWidget* item = gtk_ui_manager_get_widget(ui, path);
    GtkWidget* label = item ? gtk_bin_get_child(GTK_BIN(item)) : NULL;

    if (GTK_IS_LABEL(label))
        gtk_label_set_label(GTK_LABEL(label), text);
}

/* ---- what the menu shows ----
 * Every entry is shown and the ones that cannot be used now (greyed out in the other menus) are
 * taken out, then the submenus that have nothing left. The separators are never shown. */
static void ctx_show_all_items(GtkWidget* menu)
{
    GList *kids = gtk_container_get_children(GTK_CONTAINER(menu)), *l;

    for (l = kids; l; l = l->next)
    {
        GtkWidget *w = l->data, *submenu;

        if (GTK_IS_SEPARATOR_MENU_ITEM(w))
        {
            menu_kill_separator(w);
            continue;
        }
        gtk_widget_show(w);
        submenu = GTK_IS_MENU_ITEM(w) ? gtk_menu_item_get_submenu(GTK_MENU_ITEM(w)) : NULL;
        if (submenu)
            ctx_show_all_items(submenu);
    }
    g_list_free(kids);
}

/* returns whether anything is left in @menu */
static gboolean ctx_hide_unusable(GtkWidget* menu)
{
    GList *kids = gtk_container_get_children(GTK_CONTAINER(menu)), *l;
    gboolean any = FALSE;

    for (l = kids; l; l = l->next)
    {
        GtkWidget *w = l->data, *submenu;

        if (GTK_IS_SEPARATOR_MENU_ITEM(w) || !gtk_widget_get_visible(w)) /* left out on purpose */
            continue;
        submenu = GTK_IS_MENU_ITEM(w) ? gtk_menu_item_get_submenu(GTK_MENU_ITEM(w)) : NULL;
        if (!gtk_widget_get_sensitive(w) || (submenu && !ctx_hide_unusable(submenu)))
            gtk_widget_hide(w);
        else
            any = TRUE;
    }
    g_list_free(kids);
    return any;
}

/* "Properties": of the selected files, or of the folder if there are none selected */
static void on_ctx_properties(GtkAction* act, FmMainWin* win)
{
    gboolean files = win->folder_view && fm_folder_view_get_n_selected_files(win->folder_view) > 0;
    GtkAction* target = gtk_ui_manager_get_action(win->ui, files ? "/menubar/EditMenu/FileProp"
                                                                  : "/menubar/FileMenu/Prop");

    if (target)
        gtk_action_activate(target);
}

static void ctx_menu_init(FmMainWin* win, GtkUIManager* ui)
{
    GError* err = NULL;
    GtkWidget* menu;
    GdkScreen* screen = gtk_widget_get_screen(GTK_WIDGET(win));

    if (!gtk_ui_manager_add_ui_from_string(ui, ctx_menu_xml, -1, &err))
    {
        g_warning("context menu: %s", err ? err->message : "the menu could not be made");
        g_clear_error(&err);
    }
    menu = gtk_ui_manager_get_widget(ui, "/FileViewPopup");
    if (!menu || !GTK_IS_MENU(menu))
        return;
    gtk_menu_attach_to_widget(GTK_MENU(menu), GTK_WIDGET(win), NULL);
    g_signal_connect(menu, "show", G_CALLBACK(on_view_menu_show), win); /* the marks strips */
    g_object_set_data(G_OBJECT(win), CTX_MENU_KEY, menu);
    if (!ctxmenu_provider && screen)
    {
        ctxmenu_provider = gtk_css_provider_new();
        gtk_style_context_add_provider_for_screen(screen, GTK_STYLE_PROVIDER(ctxmenu_provider),
                                                  FM_CSS_PRIORITY_APP + 1);
    }
    ctxmenu_style_reload();
    tabs_style_reload(win); /* the menu exists now: its colors for the tab */
    g_signal_connect(app_config, "changed::ctxmenu_style", G_CALLBACK(on_ctxmenu_style_changed), win);
}

/* The context menu and the marks strips, built after the first frame
 * (ctx_menu_defer) or on first use, whichever comes first. */
static void ctx_menu_ensure(FmMainWin* win)
{
    if (g_object_get_data(G_OBJECT(win), CTX_MENU_KEY))
        return;
    ctx_menu_init(win, win->ui);
    fill_marks_menu(win->ui, "/menubar/ViewMenu/FolderMarks", win);
    fill_marks_menu(win->ui, "/FileViewPopup/FolderMarks", win);
    pcmanfm_timing("context menu built (deferred)");
}

static gboolean ctx_menu_idle(gpointer data)
{
    FmMainWin* win = FM_MAIN_WIN(data);

    pcmanfm_timing("context menu idle begins");
    if (!gtk_widget_in_destruction(GTK_WIDGET(win)))
        ctx_menu_ensure(win);
    g_object_unref(win);
    return FALSE;
}

static void ctx_menu_defer(FmMainWin* win)
{
    /* low priority: after the shell has painted and the first tab is in */
    g_idle_add_full(G_PRIORITY_LOW, ctx_menu_idle, g_object_ref(win), NULL);
}

/* take libfm's popup away from the folder view (@fv) for the moment */
static void ctx_popup_stash(GObject* fv)
{
    GQuark q = g_quark_try_string("popup-menu");
    gpointer popup = q ? g_object_steal_qdata(fv, q) : NULL;

    if (popup)
        g_object_set_data(fv, CTX_STASH_KEY, popup);
}

/* ... and give it back. Harmless when it is not stashed. */
static void ctx_popup_restore(GObject* fv)
{
    gpointer popup = g_object_steal_data(fv, CTX_STASH_KEY);

    if (popup)
        g_object_set_qdata(fv, g_quark_from_static_string("popup-menu"), popup);
}

static gboolean ctx_restore_idle(gpointer fv)
{
    ctx_popup_restore(G_OBJECT(fv));
    return G_SOURCE_REMOVE;
}

/* before every handler of "button-press-event" of every widget: right button on the inner
 * view of a file view of a window that has our menu */
static gboolean ctx_press_hook(GSignalInvocationHint* ihint, guint n, const GValue* pv, gpointer data)
{
    GtkWidget *w, *par;
    GdkEvent* ev;

    if (fm_classic_context_menu || n < 2)
        return TRUE;
    ev = g_value_get_boxed(&pv[1]);
    if (!ev || ev->type != GDK_BUTTON_PRESS || ev->button.button != 3)
        return TRUE;
    w = g_value_get_object(&pv[0]);
    par = w ? gtk_widget_get_parent(w) : NULL;
    if (!par || !G_TYPE_CHECK_INSTANCE_TYPE(par, fm_folder_view_get_type())
        || !GTK_IS_BIN(par) || gtk_bin_get_child(GTK_BIN(par)) != w)
        return TRUE; /* not the view itself: a column header, a scroll bar, ... */
    {
        GtkWidget* top = gtk_widget_get_toplevel(par);

        if (!top || !IS_FM_MAIN_WIN(top))
            return TRUE;
        ctx_menu_ensure(FM_MAIN_WIN(top)); /* first right click builds it */
        if (!g_object_get_data(G_OBJECT(top), CTX_MENU_KEY))
            return TRUE; /* it could not be built: libfm's stays */
    }
    ctx_popup_stash(G_OBJECT(par));
    g_idle_add_full(G_PRIORITY_HIGH, ctx_restore_idle, g_object_ref(par), g_object_unref);
    return TRUE;
}

static void ctx_hook_install(void)
{
    static gboolean done = FALSE;

    if (done)
        return;
    done = TRUE;
    g_signal_add_emission_hook(g_signal_lookup("button-press-event", GTK_TYPE_WIDGET), 0,
                               ctx_press_hook, NULL, NULL);
}

/* the menu key, Shift+F10 and Ctrl+Menu in the file view, from the key handler of the view in
 * tab-page.c: the same menu, at the pointer */
void fm_main_win_ctx_menu_key(FmMainWin* win, FmFolderView* fv);
static void ctx_menu_show(FmMainWin* win, FmFolderView* fv, FmFileInfo* fi);

/* the top left corner of @w on the screen, and its size */
static gboolean ctx_widget_rect(GtkWidget* w, GdkRectangle* r)
{
    GdkWindow* gw = gtk_widget_get_window(w);
    GtkAllocation a;
    int ox, oy;

    if (!gw)
        return FALSE;
    gtk_widget_get_allocation(w, &a);
    gdk_window_get_origin(gw, &ox, &oy);
    if (!gtk_widget_get_has_window(w)) /* it shares the window of its parent */
    {
        ox += a.x;
        oy += a.y;
    }
    r->x = ox;
    r->y = oy;
    r->width = a.width;
    r->height = a.height;
    return TRUE;
}

static void ctx_menu_position(GtkMenu* menu, gint* x, gint* y, gboolean* push_in, gpointer data)
{
    CtxPos* p = data;
    GtkRequisition min, nat;
    int w, h;

    gtk_widget_get_preferred_size(GTK_WIDGET(menu), &min, &nat);
    w = nat.width;
    h = nat.height;
    *x = p->x;
    *y = p->y;
    if (p->have_area)
    {
        /* first the far edge, then the near one: what does not fit starts at the near one */
        if (*x + w > p->area.x + p->area.width)
            *x = p->area.x + p->area.width - w;
        if (*x < p->area.x)
            *x = p->area.x;
        if (*y + h > p->area.y + p->area.height)
            *y = p->area.y + p->area.height - h;
        if (*y < p->area.y)
            *y = p->area.y;
    }
    *push_in = FALSE;
}

void fm_main_win_ctx_menu_key(FmMainWin* win, FmFolderView* fv)
{
    ctx_menu_show(win, fv, NULL);
}

/* ---- User Commands (Preferences > Advanced) in the right click menu and the Tools menu ---- */

#define USER_CMD_ITEM_KEY "fm-user-command" /* marks our entries; the index + 1 */

static char* user_command_local_path(FmPath* path)
{
    GFile* gf = path ? fm_path_to_gfile(path) : NULL;
    char* local = gf ? g_file_get_path(gf) : NULL;

    if (gf)
        g_object_unref(gf);
    return local;
}

static void on_user_command(GtkMenuItem* item, FmMainWin* win)
{
    int i = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(item), USER_CMD_ITEM_KEY)) - 1;
    FmUserCommand* cmd = &fm_user_commands_get()[i];
    FmFolderView* fv = win->folder_view;
    GPtrArray* paths = g_ptr_array_new_with_free_func(g_free);
    GError* err = NULL;
    char* folder;

    if (!fv || !fm_user_command_is_active(cmd))
    {
        g_ptr_array_free(paths, TRUE);
        return;
    }
    folder = user_command_local_path(fm_folder_view_get_cwd(fv));
    if (fm_folder_view_get_n_selected_files(fv) > 0)
    {
        FmFileInfoList* files = fm_folder_view_dup_selected_files(fv);
        GList* l;

        for (l = files ? fm_file_info_list_peek_head_link(files) : NULL; l; l = l->next)
        {
            char* local = user_command_local_path(fm_file_info_get_path(FM_FILE_INFO(l->data)));

            if (!local) /* never run on a part of the selection only */
            {
                fm_show_error(GTK_WINDOW(win), _("Cannot run the command"),
                              _("A selected item has no local path."));
                if (files)
                    fm_file_info_list_unref(files);
                goto out;
            }
            g_ptr_array_add(paths, local);
        }
        if (files)
            fm_file_info_list_unref(files);
    }
    g_ptr_array_add(paths, NULL);
    if (!fm_user_command_run(cmd, (char**)paths->pdata, folder, &err))
    {
        fm_show_error(GTK_WINDOW(win), _("Cannot run the command"), err->message);
        g_error_free(err);
    }
out:
    g_ptr_array_free(paths, TRUE);
    g_free(folder);
}

static void user_command_items_remove(GtkWidget* menu)
{
    GList *kids = gtk_container_get_children(GTK_CONTAINER(menu)), *l;

    for (l = kids; l; l = l->next)
        if (g_object_get_data(G_OBJECT(l->data), USER_CMD_ITEM_KEY))
            gtk_widget_destroy(GTK_WIDGET(l->data));
    g_list_free(kids);
}

static const char* user_command_label(const FmUserCommand* cmd)
{
    return cmd->name[0] ? cmd->name : cmd->command;
}

/* whether command @i can be used on the view @fv now; @folder: the local path of its folder */
static gboolean user_command_usable(int i, FmFolderView* fv, const char* folder)
{
    if (!fv)
        return FALSE;
    if (i >= FM_USER_CMDS_PER_KIND)
        return folder != NULL;
    return fm_folder_view_get_n_selected_files(fv) > 0
           && (folder || !fm_user_command_uses_folder(&fm_user_commands_get()[i]));
}

/* Appends the active commands to @menu: those for the selection (@for_files) and/or those for
 * the folder (@for_folder). The ones that cannot be used now are greyed out. */
static void user_command_items_add(FmMainWin* win, FmFolderView* fv, GtkWidget* menu,
                                   gboolean for_files, gboolean for_folder)
{
    FmUserCommand* cmds = fm_user_commands_get();
    char* folder = fv ? user_command_local_path(fm_folder_view_get_cwd(fv)) : NULL;
    int i;

    for (i = 0; i < FM_USER_CMDS; i++)
    {
        GtkWidget* item;

        if (!(i < FM_USER_CMDS_PER_KIND ? for_files : for_folder)
            || !fm_user_command_is_active(&cmds[i]))
            continue;
        /* not with a mnemonic: a "_" in a name is just a "_" */
        item = gtk_menu_item_new_with_label(user_command_label(&cmds[i]));
        g_object_set_data(G_OBJECT(item), USER_CMD_ITEM_KEY, GINT_TO_POINTER(i + 1));
        gtk_widget_set_sensitive(item, user_command_usable(i, fv, folder));
        g_signal_connect(item, "activate", G_CALLBACK(on_user_command), win);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
        gtk_widget_show(item);
    }
    g_free(folder);
}

/* The Tools menu has its entries before it is opened: an entry added while it opens is not
 * counted in the size of its window. They are only made anew when the commands differ. */
static void user_command_tool_menu_update(FmMainWin* win)
{
    GtkWidget* title = gtk_ui_manager_get_widget(win->ui, "/menubar/ToolMenu");
    GtkWidget* menu = title ? gtk_menu_item_get_submenu(GTK_MENU_ITEM(title)) : NULL;
    FmUserCommand* cmds;
    FmFolderView* fv = win->folder_view;
    char* folder;
    GList *kids, *l;
    gboolean same = TRUE;
    int i = 0;

    if (!menu)
        return;
    cmds = fm_user_commands_get();
    folder = fv ? user_command_local_path(fm_folder_view_get_cwd(fv)) : NULL;
    kids = gtk_container_get_children(GTK_CONTAINER(menu));
    for (l = kids; l && same; l = l->next)
    {
        int n = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(l->data), USER_CMD_ITEM_KEY));

        if (!n)
            continue;
        while (i < FM_USER_CMDS && !fm_user_command_is_active(&cmds[i]))
            i++;
        if (i != n - 1
            || g_strcmp0(gtk_menu_item_get_label(GTK_MENU_ITEM(l->data)),
                         user_command_label(&cmds[i])) != 0)
            same = FALSE;
        else
        {
            gtk_widget_set_sensitive(GTK_WIDGET(l->data), user_command_usable(i, fv, folder));
            i++;
        }
    }
    g_list_free(kids);
    while (i < FM_USER_CMDS && !fm_user_command_is_active(&cmds[i]))
        i++;
    g_free(folder);
    if (same && i == FM_USER_CMDS)
        return;
    user_command_items_remove(menu);
    user_command_items_add(win, fv, menu, TRUE, TRUE);
    menubar_class_menu(menu);
}

static void on_tool_menu_select(GtkMenuItem* title, FmMainWin* win)
{
    user_command_tool_menu_update(win);
}

void fm_main_win_user_commands_changed(void)
{
    GSList* l;

    for (l = all_wins; l; l = l->next)
        user_command_tool_menu_update(FM_MAIN_WIN(l->data));
}

/* @fi: the item that was clicked, NULL for the empty space (or the keyboard). The menu is the same for both
 * except "Sort", which is only shown when nothing is selected; the selection is already what it should be. */
static void ctx_menu_show(FmMainWin* win, FmFolderView* fv, FmFileInfo* fi)
{
    GtkWidget* menu;

    ctx_menu_ensure(win);
    menu = g_object_get_data(G_OBJECT(win), CTX_MENU_KEY);
    GtkWidget* inner = GTK_IS_BIN(fv) ? gtk_bin_get_child(GTK_BIN(fv)) : NULL;
    GdkEvent* ev = gtk_get_current_event();
    CtxPos* pos;
    guint button = 0;
    guint32 time = gtk_get_current_event_time();

    if (!menu)
        return;
    pos = g_object_get_data(G_OBJECT(menu), CTX_POS_KEY);
    if (!pos)
    {
        pos = g_new0(CtxPos, 1);
        g_object_set_data_full(G_OBJECT(menu), CTX_POS_KEY, pos, g_free);
    }
    pos->have_area = inner && ctx_widget_rect(inner, &pos->area);
    if (ev && (ev->type == GDK_BUTTON_PRESS || ev->type == GDK_BUTTON_RELEASE))
    {
        pos->x = (int)ev->button.x_root;
        pos->y = (int)ev->button.y_root;
        button = ev->button.button;
    }
    else if (pos->have_area) /* not from a click (the keyboard): where the pointer is, like libfm does */
    {
        GdkSeat* seat = gdk_display_get_default_seat(gtk_widget_get_display(GTK_WIDGET(win)));
        int px = 0, py = 0;

        gdk_device_get_position(gdk_seat_get_pointer(seat), NULL, &px, &py);
        if (px >= pos->area.x && px < pos->area.x + pos->area.width
            && py >= pos->area.y && py < pos->area.y + pos->area.height)
        {
            pos->x = px;
            pos->y = py;
        }
        else /* the pointer is somewhere else: the middle of the view */
        {
            pos->x = pos->area.x + pos->area.width / 2;
            pos->y = pos->area.y + pos->area.height / 2;
        }
    }
    else
        pos->x = pos->y = 0;
    if (ev)
        gdk_event_free(ev);
    ctx_graft_build(win, menu, fv);
    user_command_items_remove(menu);
    ctx_show_all_items(menu);
    {   /* User Commands: those for the selection, or on no selection those for the folder */
        gboolean selected = fm_folder_view_get_n_selected_files(fv) > 0;

        user_command_items_add(win, fv, menu, selected, !selected);
    }
    /* the state of the actions is that of the selection as it is now */
    on_folder_view_sel_changed(fv, fm_folder_view_get_n_selected_files(fv), win);
    {   /* The action has just set its label again, "_" included, on an item whose "_" was taken
         * out when the menu was last shown (use_underline is off then): turn it on, so that
         * ctx_tag_menu() below strips it again. */
        GtkWidget* ti = gtk_ui_manager_get_widget(win->ui, "/FileViewPopup/ToTrash");
        GtkWidget* tl = ti ? gtk_bin_get_child(GTK_BIN(ti)) : NULL;

        if (GTK_IS_LABEL(tl))
            gtk_label_set_use_underline(GTK_LABEL(tl), TRUE);
    }
    {   /* "Empty Trash Can": only while the trash can is shown, and only on empty space */
        GtkAction* et = gtk_ui_manager_get_action(win->ui, "/FileViewPopup/EmptyTrash");

        if (et)
            gtk_action_set_sensitive(et, win_shows_trash(win) && fm_folder_view_get_n_selected_files(fv) == 0);
    }
    ctx_update_location_actions(win, fv);
    ctx_update_archive_items(win, fv);
    ctx_set_label(win->ui, "/FileViewPopup/FolderMarks", _("Marks")); /* ">" is added below */
    if (fm_folder_view_get_n_selected_files(fv) > 0) /* Sort is for the folder, only on empty space */
    {
        GtkWidget* sort = gtk_ui_manager_get_widget(win->ui, "/FileViewPopup/Sort");

        if (sort)
            gtk_widget_hide(sort);
    }
    if (fm_folder_view_get_n_selected_files(fv) == 0) /* marks are for the selected files and folders */
    {
        GtkWidget* marks = gtk_ui_manager_get_widget(win->ui, "/FileViewPopup/FolderMarks");

        if (marks)
            gtk_widget_hide(marks);
    }
    update_folder_marks_menu(win); /* the strips are enabled by the selection, and "show" is too late: */
    ctx_hide_unusable(menu);      /* what is not enabled here is left out */
    ctx_tag_menu(menu, menu);
    gtk_menu_popup(GTK_MENU(menu), NULL, NULL, ctx_menu_position, pos, button, time); /* "show" updates the marks */
}

static void fm_main_win_init(FmMainWin *win)
{
    GtkBox *vbox;
    GtkWidget *menubar;
    GtkBox *pathbox;
    GtkToolItem *toolitem;
    GtkUIManager* ui;
    GtkActionGroup* act_grp;
    GtkAction* act;
    GtkAccelGroup* accel_grp;
    AtkObject *atk_obj, *atk_view;
    AtkRelation *relation;
#if FM_CHECK_VERSION(1, 2, 0)
    GtkRadioAction *mode_action;
    GSList *radio_group;
    GString *str, *xml;
    static char accel_str[] = "<Ctrl>1";
    int i;
    gboolean is_first;
#endif
    GtkShadowType shadow_type;

    pcmanfm_timing("main window init begins");
    pcmanfm_ref();
    all_wins = g_slist_prepend(all_wins, win);
#if GTK_CHECK_VERSION(3, 0, 0)
    keep_active_look_setup(win);
    no_scroll_overshoot_setup();
#endif

    /* every window should have its own window group.
     * So model dialogs opened for the window does not lockup
     * other windows.
     * This is related to bug #3439056 - Pcman is frozen renaming files. */
    win->win_group = gtk_window_group_new();
    gtk_window_group_add_window(win->win_group, GTK_WINDOW(win));

    /* no window icon name at all: loading it was an icon-theme
     * load in the window show, deferring it made it pop in late,
     * and the folder icon is not worth either */

    vbox = (GtkBox*)gtk_vbox_new(FALSE, 0);

    /* create menu bar and toolbar */
    ui = gtk_ui_manager_new();
    win->ui = ui; /* handlers already run during init and read it */
    act_grp = gtk_action_group_new("Main");
    gtk_action_group_set_translation_domain(act_grp, NULL);
    gtk_action_group_add_actions(act_grp, main_win_actions, G_N_ELEMENTS(main_win_actions), win);
    fm_main_win_apply_search_keys(); /* Ctrl+F and Ctrl+J as set in Preferences */
    gtk_action_group_add_toggle_actions(act_grp, main_win_toggle_actions,
                                        G_N_ELEMENTS(main_win_toggle_actions), win);
#if FM_CHECK_VERSION(1, 2, 0)
    /* view-mode radio actions still exist for internal state / Ctrl+1..4, but are
       no longer listed under View > Folder View Mode (removed from the menu) */
    radio_group = NULL;
    is_first = TRUE;
    str = g_string_new("ViewMode:");
    xml = g_string_new("<ui>");
    accel_str[6] = '1';
    for(i = 0; i < fm_standard_view_get_n_modes(); i++)
    {
        if(fm_standard_view_get_mode_label(i))
        {
            g_string_append(str, fm_standard_view_mode_to_str(i));
            mode_action = gtk_radio_action_new(str->str,
                                               fm_standard_view_get_mode_label(i),
                                               fm_standard_view_get_mode_tooltip(i),
                                               fm_standard_view_get_mode_icon(i),
                                               i);
            gtk_radio_action_set_group(mode_action, radio_group);
            radio_group = gtk_radio_action_get_group(mode_action);
            gtk_action_group_add_action_with_accel(act_grp,
                                                   GTK_ACTION(mode_action),
                                                   accel_str);
            if (is_first) /* work on first one only */
            {
                win->first_view_mode = mode_action;
                g_signal_connect(mode_action, "changed", G_CALLBACK(on_change_mode), win);
            }
            is_first = FALSE;
            g_object_unref(mode_action);
            /* no <menuitem> — Folder View Mode submenu was removed */
            accel_str[6]++; /* <Ctrl>2 and so on */
            g_string_truncate(str, 9); /* reset it to just "ViewMode:" */
        }
    }
#else
    gtk_action_group_add_radio_actions(act_grp, main_win_mode_actions,
                                       G_N_ELEMENTS(main_win_mode_actions),
                                       app_config->view_mode,
                                       G_CALLBACK(on_change_mode), win);
#endif
    gtk_action_group_add_radio_actions(act_grp, main_win_sort_type_actions,
                                       G_N_ELEMENTS(main_win_sort_type_actions),
#if FM_CHECK_VERSION(1, 0, 2)
                                       FM_SORT_IS_ASCENDING(app_config->sort_type) ? GTK_SORT_ASCENDING : GTK_SORT_DESCENDING,
#else
                                       app_config->sort_type,
#endif
                                       G_CALLBACK(on_sort_type), win);
    gtk_action_group_add_radio_actions(act_grp, main_win_sort_by_actions,
                                       G_N_ELEMENTS(main_win_sort_by_actions),
                                       app_config->sort_by,
                                       G_CALLBACK(on_sort_by), win);
#if FM_CHECK_VERSION(1, 2, 0)
    /* generate list of modes dynamically from FmSidePane widget data */
    radio_group = NULL;
    is_first = TRUE;
    g_string_assign(str, "SidePaneMode:");
    accel_str[6] = '6';
    for(i = 1; i <= fm_side_pane_get_n_modes(); i++)
    {
        if(fm_side_pane_get_mode_label(i))
        {
            g_string_append(str, fm_side_pane_get_mode_name(i));
            mode_action = gtk_radio_action_new(str->str,
                                               fm_side_pane_get_mode_label(i),
                                               fm_side_pane_get_mode_tooltip(i),
                                               NULL,
                                               i);
            gtk_radio_action_set_group(mode_action, radio_group);
            radio_group = gtk_radio_action_get_group(mode_action);
            gtk_action_group_add_action_with_accel(act_grp,
                                                   GTK_ACTION(mode_action),
                                                   accel_str);
            if (is_first) /* work on first one only */
            {
                win->first_side_pane_mode = mode_action;
                g_signal_connect(mode_action, "changed", G_CALLBACK(on_side_pane_mode), win);
            }
            is_first = FALSE;
            g_object_unref(mode_action);
            /* no menu item (View > Show Places... is the switch), this
             * only keeps <Ctrl>6 / <Ctrl>7 working */
            g_string_append_printf(xml, "<accelerator action='%s'/>", str->str);
            accel_str[6]++; /* <Ctrl>7 and so on */
            g_string_truncate(str, 13); /* reset it to just "SidePaneMode:" */
        }
    }
    gtk_radio_action_set_current_value(win->first_side_pane_mode,
                                       (app_config->side_pane_mode & FM_SP_MODE_MASK));
    g_string_append(xml, "</ui>");
    g_string_free(str, TRUE);
#else
    gtk_action_group_add_radio_actions(act_grp, main_win_side_bar_mode_actions,
                                       G_N_ELEMENTS(main_win_side_bar_mode_actions),
                                       (app_config->side_pane_mode & FM_SP_MODE_MASK),
                                       G_CALLBACK(on_side_pane_mode), win);
#endif
    gtk_action_group_add_radio_actions(act_grp, main_win_path_bar_mode_actions,
                                       G_N_ELEMENTS(main_win_path_bar_mode_actions),
                                       0, G_CALLBACK(on_path_bar_mode), win);

    pcmanfm_timing("actions created");
    accel_grp = gtk_ui_manager_get_accel_group(ui);
    gtk_window_add_accel_group(GTK_WINDOW(win), accel_grp);

    gtk_ui_manager_insert_action_group(ui, act_grp, 0);
    gtk_ui_manager_add_ui_from_string(ui, main_menu_xml, -1, NULL);
#if FM_CHECK_VERSION(1, 2, 0)
    /* add ui generated above */
    gtk_ui_manager_add_ui_from_string(ui, xml->str, xml->len, NULL);
    g_string_free(xml, TRUE);
#else
    act = gtk_ui_manager_get_action(ui, "/menubar/ViewMenu/FolderView/IconView");
    win->first_view_mode = GTK_RADIO_ACTION(act);
    gtk_ui_manager_add_ui_from_string(ui, "<ui><accelerator action='Places'/>"
                                      "<accelerator action='DirTree'/></ui>", -1, NULL);
    act = gtk_action_group_get_action(act_grp, "Places");
    win->first_side_pane_mode = GTK_RADIO_ACTION(act);
#endif
#if !FM_CHECK_VERSION(1, 0, 2)
    act = gtk_ui_manager_get_action(ui, "/menubar/ViewMenu/ShowHidden");
    /* we cannot keep it in sync without callback from folder view which
       is available only in 1.0.2 so just hide it */
    gtk_action_set_visible(act, FALSE);
#endif
    {
        GtkWidget* view_item = gtk_ui_manager_get_widget(ui, "/menubar/ViewMenu");
        GtkWidget* view_menu = view_item ? gtk_menu_item_get_submenu(GTK_MENU_ITEM(view_item)) : NULL;

        if (view_menu)
            g_signal_connect(view_menu, "show", G_CALLBACK(on_view_menu_show), win);
    }
    {
        GtkWidget* go_item = gtk_ui_manager_get_widget(ui, "/menubar/GoMenu");
        GtkWidget* go_menu = go_item ? gtk_menu_item_get_submenu(GTK_MENU_ITEM(go_item)) : NULL;

        if (go_menu)
            g_signal_connect(go_menu, "show", G_CALLBACK(on_go_menu_show), win);
    }
    {
        GtkWidget* tool_item = gtk_ui_manager_get_widget(ui, "/menubar/ToolMenu");

        if (tool_item) /* User Commands */
        {
            g_signal_connect(tool_item, "select", G_CALLBACK(on_tool_menu_select), win);
            user_command_tool_menu_update(win);
        }
    }
    /* the context menu and the color strips are built after the first
     * frame, or on first use: see ctx_menu_ensure() */
    ctx_menu_defer(win);
    ctx_hook_install();
    pcmanfm_timing("menus built (ui xml; context menu deferred)");
    act = gtk_ui_manager_get_action(ui, "/menubar/ViewMenu/SidePane/ShowSidePane");
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act),
                                 (app_config->side_pane_mode & FM_SP_HIDE) == 0);
    update_show_places(win, app_config->side_pane_mode & FM_SP_MODE_MASK);

#if FM_CHECK_VERSION(1, 2, 0)
    /* disable "Find Files" button if module isn't available */
    if (!fm_module_is_in_use("vfs", "search"))
    {
        act = gtk_ui_manager_get_action(ui, "/menubar/ToolMenu/Search");
        gtk_action_set_sensitive(act, FALSE);
    }
    /* disable "Applications" button if module isn't available */
    if (!fm_module_is_in_use("vfs", "menu"))
    {
        act = gtk_ui_manager_get_action(ui, "/menubar/GoMenu/Apps");
        gtk_action_set_sensitive(act, FALSE);
    }
#endif

    menubar = gtk_ui_manager_get_widget(ui, "/menubar");
    win->toolbar = GTK_TOOLBAR(gtk_ui_manager_get_widget(ui, "/toolbar"));
    trash_button_dnd_init(win, ui); /* dropping files on the Trash Can button trashes them */
    /* FIXME: should make these optional */
    gtk_toolbar_set_icon_size(win->toolbar, GTK_ICON_SIZE_SMALL_TOOLBAR);
    gtk_toolbar_set_style(win->toolbar, GTK_TOOLBAR_ICONS);
    {   /* right click on the trash can: "Empty Trash Can". The press
         * lands on the button inside the tool item, so hook that. */
        GtkWidget* trash_item = gtk_ui_manager_get_widget(ui, "/toolbar/Trash");
        GtkWidget* trash_btn = trash_item && GTK_IS_BIN(trash_item)
            ? gtk_bin_get_child(GTK_BIN(trash_item)) : NULL;

        if (trash_btn)
        {
            g_signal_connect(trash_btn, "button-press-event",
                             G_CALLBACK(on_trash_button_press), win);
            g_signal_connect(trash_btn, "popup-menu",
                             G_CALLBACK(on_trash_popup_menu), win);
        }
    }

#if FM_CHECK_VERSION(1, 2, 0)
    /* create history button after 'Prev' and add a popup menu to it */
    toolitem = fm_menu_tool_item_new();
    gtk_toolbar_insert(win->toolbar, toolitem, 3);
#else
    /* create 'Prev' button manually and add a popup menu to it */
    toolitem = (GtkToolItem*)g_object_new(GTK_TYPE_MENU_TOOL_BUTTON, NULL);
    gtk_toolbar_insert(win->toolbar, toolitem, 1);
    act = gtk_ui_manager_get_action(ui, "/menubar/GoMenu/Prev");
    gtk_activatable_set_related_action(GTK_ACTIVATABLE(toolitem), act);
#endif

    /* set up history menu */
    win->history_menu = gtk_menu_new();
#if FM_CHECK_VERSION(1, 2, 0)
    fm_menu_tool_item_set_menu(FM_MENU_TOOL_ITEM(toolitem), win->history_menu);
    gtk_tool_item_set_tooltip_text(toolitem, _("Show history of visited folders"));
#else
    gtk_menu_tool_button_set_menu(GTK_MENU_TOOL_BUTTON(toolitem), win->history_menu);
    gtk_menu_tool_button_set_arrow_tooltip_text(GTK_MENU_TOOL_BUTTON(toolitem),
                                                _("Show history of visited folders"));
#endif
    g_signal_connect(toolitem, "show-menu", G_CALLBACK(on_show_history_menu), win);
    atk_obj = gtk_widget_get_accessible(GTK_WIDGET(toolitem));
    if (atk_obj)
        atk_object_set_name(atk_obj, _("History"));

    gtk_box_pack_start( vbox, clip_wrap(menubar), FALSE, TRUE, 0 );
#if GTK_CHECK_VERSION(3, 0, 0)
    menubar_style_init(win, menubar);
    menubar_tag_init(menubar);
    pcmanfm_timing("menu bar tagged");
    find_popup_hook_install();
    g_signal_connect(app_config, "changed::menubar_style", G_CALLBACK(on_menubar_style_changed), win);
#endif
    gtk_box_pack_start( vbox, clip_wrap(GTK_WIDGET(win->toolbar)), FALSE, TRUE, 0 );

    /* load bookmarks menu */
    load_bookmarks(win, ui);
    pcmanfm_timing("bookmarks loaded");

    /* the location bar */
    win->location = fm_path_entry_new();
    g_signal_connect(win->location, "activate", G_CALLBACK(on_location_activate), win);
    if(geteuid() == 0) /* if we're using root, Give the user some warnings */
    {
        GtkWidget* warning = gtk_image_new_from_stock(GTK_STOCK_DIALOG_WARNING, GTK_ICON_SIZE_SMALL_TOOLBAR);
        gtk_widget_set_tooltip_markup(warning, _("You are in super user mode"));

        toolitem = gtk_tool_item_new();
        gtk_container_add( GTK_CONTAINER(toolitem), warning );
        gtk_toolbar_insert(win->toolbar, gtk_separator_tool_item_new(), 0);

        gtk_toolbar_insert(win->toolbar, toolitem, 0);
    }

    win->path_bar = fm_path_bar_new();
    g_signal_connect(win->path_bar, "chdir", G_CALLBACK(on_path_bar_chdir), win);
    pathbox = (GtkBox*)gtk_hbox_new(FALSE, 0);
    gtk_box_pack_start(pathbox, GTK_WIDGET(win->location), TRUE, TRUE, 0);
    gtk_box_pack_start(pathbox, GTK_WIDGET(win->path_bar), TRUE, TRUE, 0);

#if GTK_CHECK_VERSION(3, 0, 0)
    toolbar_style_init(win);
#endif
    toolitem = (GtkToolItem*)gtk_tool_item_new();
    gtk_container_add(GTK_CONTAINER(toolitem), GTK_WIDGET(pathbox));
    gtk_tool_item_set_expand(toolitem, TRUE);
    gtk_toolbar_insert(win->toolbar, toolitem, gtk_toolbar_get_n_items(win->toolbar) - 1);

    /* icon size buttons S / M / L / H between the location bar and the Go button */
    {
        static const char* const labels[] = { "S", "M", "L", "H" };
        GtkToolItem** buttons = g_new0(GtkToolItem*, 4);
        GSList* group = NULL;
        guint i;

        for (i = 0; i < 4; i++)
        {
            GtkToolItem* btn = gtk_radio_tool_button_new(group);

            group = gtk_radio_tool_button_get_group(GTK_RADIO_TOOL_BUTTON(btn));
            
            gtk_tool_button_set_label(GTK_TOOL_BUTTON(btn), labels[i]);
            
            {
                GtkWidget* zl = gtk_label_new(labels[i]);

                gtk_style_context_add_class(gtk_widget_get_style_context(zl), "fm-zoom-label");
                gtk_tool_button_set_icon_widget(GTK_TOOL_BUTTON(btn), zl);
            }
            gtk_style_context_add_class(gtk_widget_get_style_context(GTK_WIDGET(btn)),
                                        "fm-zoom-button");
            gtk_tool_item_set_tooltip_text(btn, i == 0 ? _("Small icons") :
                                                i == 1 ? _("Medium icons") :
                                                i == 2 ? _("Large icons") :
                                                         _("Huge icons"));
            g_object_set_data(G_OBJECT(btn), "fm-zoom-level", GUINT_TO_POINTER(i));
            g_signal_connect(btn, "clicked", G_CALLBACK(on_zoom_button_clicked), win);
            gtk_toolbar_insert(win->toolbar, btn, -1);
            gtk_widget_show_all(GTK_WIDGET(btn));
            buttons[i] = btn;
        }
        g_object_set_data_full(G_OBJECT(win), "fm-zoom-buttons", buttons, g_free);
    }
#if GTK_CHECK_VERSION(3, 0, 0)
    toolbar_apply_icon_size(win);
    g_idle_add(toolbar_apply_icon_size_idle, g_object_ref(win)); /* again once everything is shown */
    g_signal_connect(app_config, "changed::toolbar_style", G_CALLBACK(on_toolbar_style_changed), win);
#endif
    g_signal_connect(app_config, "changed::toolsbar",
                     G_CALLBACK(on_toolsbar_changed), win);

    pcmanfm_timing("toolbar and location bar built");
    /* notebook - it contains both side pane and folder view(s) */
    win->notebook = (GtkNotebook*)gtk_notebook_new();
    gtk_notebook_set_scrollable(win->notebook, TRUE);
    gtk_container_set_border_width(GTK_CONTAINER(win->notebook), 0);
    gtk_notebook_set_show_border(win->notebook, FALSE);
#if GTK_CHECK_VERSION(3, 0, 0)
    tabs_style_init(win);
    g_signal_connect(app_config, "changed::tabs_style", G_CALLBACK(on_tabs_style_changed), win);
#endif
    _do_settings_hack(); /* do it after GtkNotebook initialized */

    /* We need to use connect_after here.
     * GtkNotebook handles the real page switching stuff in default
     * handler of 'switch-page' signal. The current page is changed to the new one
     * after the signal is emitted. So before the default handler is finished,
     * current page is still the old one. */
    g_signal_connect_after(win->notebook, "switch-page", G_CALLBACK(on_notebook_switch_page), win);
    g_signal_connect(win->notebook, "page-added", G_CALLBACK(on_notebook_page_added), win);
    g_signal_connect(win->notebook, "page-removed", G_CALLBACK(on_notebook_page_removed), win);

    gtk_box_pack_start(vbox, GTK_WIDGET(win->notebook), TRUE, TRUE, 0);
    g_signal_connect(app_config, "changed::always_show_tabs",
                     G_CALLBACK(on_always_show_tabs_changed), win);

    /* status bar */
    win->statusbar = (GtkStatusbar*)gtk_statusbar_new();
    
    #if GTK_CHECK_VERSION(3, 0, 0)
        shrink_statusbar_now(win);
    #endif
  
    /* status bar column showing volume free space */
    gtk_widget_style_get(GTK_WIDGET(win->statusbar), "shadow-type", &shadow_type, NULL);
    win->vol_status = (GtkFrame*)gtk_frame_new(NULL);
    gtk_frame_set_shadow_type(win->vol_status, shadow_type);
    gtk_box_pack_start(GTK_BOX(win->statusbar), GTK_WIDGET(win->vol_status), FALSE, TRUE, 0);
    gtk_container_add(GTK_CONTAINER(win->vol_status), gtk_label_new(NULL));

    gtk_box_pack_start( vbox, clip_wrap(GTK_WIDGET(win->statusbar)), FALSE, TRUE, 0 );
    win->statusbar_ctx = gtk_statusbar_get_context_id(win->statusbar, "status");
    win->statusbar_ctx2 = gtk_statusbar_get_context_id(win->statusbar, "status2");
    g_signal_connect(app_config, "changed::statusbar",
                     G_CALLBACK(on_statusbar_changed), win);
#if GTK_CHECK_VERSION(3, 0, 0)
    g_signal_connect(app_config, "changed::statusbar_style",
                     G_CALLBACK(on_statusbar_style_changed), win);
#endif

    g_object_unref(act_grp);
    win->ui = ui;

    /* accessibility: setup relation for Go button and location entry */
    atk_obj = gtk_widget_get_accessible(GTK_WIDGET(win->location));
    relation = atk_relation_new(&atk_obj, 1, ATK_RELATION_LABEL_FOR);
    /* use atk_view for button temporarily */
    atk_view = gtk_widget_get_accessible(gtk_ui_manager_get_widget(ui, "/toolbar/Go"));
    atk_relation_set_add(atk_object_ref_relation_set(atk_view), relation);
    g_object_unref(relation);
    /* setup relations with view */
    atk_view = gtk_widget_get_accessible(GTK_WIDGET(win->notebook));
    relation = atk_relation_new(&atk_obj, 1, ATK_RELATION_CONTROLLED_BY);
    atk_relation_set_add(atk_object_ref_relation_set(atk_view), relation);
    g_object_unref(relation);
    atk_obj = gtk_widget_get_accessible(GTK_WIDGET(win->statusbar));
    relation = atk_relation_new(&atk_obj, 1, ATK_RELATION_DESCRIBED_BY);
    atk_relation_set_add(atk_object_ref_relation_set(atk_view), relation);
    g_object_unref(relation);

    gtk_container_add(GTK_CONTAINER(win), GTK_WIDGET(vbox));
    pcmanfm_timing("main window init done");
}


FmMainWin* fm_main_win_new(void)
{
    FmMainWin* win = (FmMainWin*)g_object_new(FM_MAIN_WIN_TYPE, NULL);
    return win;
}

#if GTK_CHECK_VERSION(3, 0, 0)
static void fm_main_win_destroy(GtkWidget *object)
#else
static void fm_main_win_destroy(GtkObject *object)
#endif
{
    FmMainWin *win;

    g_return_if_fail(object != NULL);
    g_return_if_fail(IS_FM_MAIN_WIN(object));
    win = (FmMainWin*)object;

    /* Gtk+ runs destroy method twice */
    if(win->win_group)
    {
        g_signal_handlers_disconnect_by_func(win->location, on_location_activate, win);
        g_signal_handlers_disconnect_by_func(win->notebook, on_notebook_switch_page, win);
        g_signal_handlers_disconnect_by_func(win->notebook, on_notebook_page_added, win);
        g_signal_handlers_disconnect_by_func(win->notebook, on_notebook_page_removed, win);
        g_signal_handlers_disconnect_by_func(app_config, on_toolsbar_changed, win);
        g_signal_handlers_disconnect_by_func(app_config, on_statusbar_changed, win);
#if GTK_CHECK_VERSION(3, 0, 0)
        g_signal_handlers_disconnect_by_func(app_config, on_statusbar_style_changed, win);
        g_signal_handlers_disconnect_by_func(app_config, on_menubar_style_changed, win);
        g_signal_handlers_disconnect_by_func(app_config, on_toolbar_style_changed, win);
        g_signal_handlers_disconnect_by_func(app_config, on_tabs_style_changed, win);
#endif
        g_signal_handlers_disconnect_by_func(app_config, on_ctxmenu_style_changed, win);
        g_signal_handlers_disconnect_by_func(app_config, on_always_show_tabs_changed, win);

        gtk_window_group_remove_window(win->win_group, GTK_WINDOW(win));
        g_object_unref(win->win_group);
        win->win_group = NULL;
        g_object_unref(win->ui);
        win->ui = NULL;
        if(win->bookmarks)
        {
            g_signal_handlers_disconnect_by_func(win->bookmarks, on_bookmarks_changed, win);
            g_object_unref(win->bookmarks);
            win->bookmarks = NULL;
        }
        /* This is for removing idle_focus_view() */
        if(win->idle_handler)
        {
            g_source_remove(win->idle_handler);
            win->idle_handler = 0;
        }

        all_wins = g_slist_remove(all_wins, win);

        while(gtk_notebook_get_n_pages(win->notebook) > 0)
            gtk_notebook_remove_page(win->notebook, 0);
    }

#if GTK_CHECK_VERSION(3, 0, 0)
    (*GTK_WIDGET_CLASS(fm_main_win_parent_class)->destroy)(object);
#else
    (*GTK_OBJECT_CLASS(fm_main_win_parent_class)->destroy)(object);
#endif
}

static void fm_main_win_finalize(GObject *object)
{
    g_return_if_fail(object != NULL);
    g_return_if_fail(IS_FM_MAIN_WIN(object));

    if (G_OBJECT_CLASS(fm_main_win_parent_class)->finalize)
        (* G_OBJECT_CLASS(fm_main_win_parent_class)->finalize)(object);

    pcmanfm_unref();
}

static void on_about_response(GtkDialog* dlg, gint response, GtkAboutDialog **dlgptr)
{
    g_signal_handlers_disconnect_by_func(dlg, on_about_response, dlgptr);
    *dlgptr = NULL;
    pcmanfm_unref();
    gtk_widget_destroy(GTK_WIDGET(dlg));
}

static void on_about(GtkAction* act, FmMainWin* win)
{
    if(!about_dlg)
    {
        GString *comments = g_string_new(_("Lightweight file manager\n"));
#if GTK_CHECK_VERSION(3, 10, 0)
        GtkBuilder* builder = gtk_builder_new_from_file(PACKAGE_UI_DIR "/about.ui");
#else
        GtkBuilder* builder = gtk_builder_new();

        gtk_builder_add_from_file(builder, PACKAGE_UI_DIR "/about.ui", NULL);
#endif
        about_dlg = GTK_ABOUT_DIALOG(gtk_builder_get_object(builder, "dlg"));
#if FM_CHECK_VERSION(1, 2, 0)
        g_string_append_printf(comments, _("using LibFM ver. %s\n"), fm_version());
#endif
        g_string_append(comments, _("\nDeveloped by Hon Jen Yee (PCMan)"));
        g_string_append(comments, _("\nAdditionally slopcoded by Sina in 2026"));        
        gtk_about_dialog_set_comments(about_dlg, comments->str);
        g_string_free(comments, TRUE);
        g_object_unref(builder);
        g_signal_connect(about_dlg, "response", G_CALLBACK(on_about_response), (gpointer)&about_dlg);
        pcmanfm_ref();
    }
    gtk_window_present(GTK_WINDOW(about_dlg));
}

static void on_key_nav_list_response(GtkDialog* dlg, gint response, GtkDialog **dlgptr)
{
    g_signal_handlers_disconnect_by_func(dlg, on_key_nav_list_response, dlgptr);
    *dlgptr = NULL;
    gtk_widget_destroy(GTK_WIDGET(dlg));
}

static void on_key_nav_list(GtkAction* act, FmMainWin* win)
{
    if(!key_nav_list_dlg)
    {
        g_debug("creating key_nav_list_dlg");
        key_nav_list_dlg = gtk_message_dialog_new(NULL, 0,
                                                  GTK_MESSAGE_INFO,
                                                  GTK_BUTTONS_OK,
                                                  _("Keyboard Navigation"));
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(key_nav_list_dlg),
                         _("Tab: cycle focus Folder View -> Side Pane -> Tools Bar\n"
                           "Shift+Tab: cycle focus Tools Bar -> Side Pane -> Folder View\n"
                           "F6: change focus Side pane <-> Folder view\n"
                           "F8: focus divider between Side pane and Folder view\n"
                           "F10: activate main menu\n"
                           "Ctrl+L or Alt+D: jump focus to Path Bar"));
        gtk_window_set_title(GTK_WINDOW(key_nav_list_dlg), _("Keyboard Navigation"));
        g_signal_connect(key_nav_list_dlg, "response", G_CALLBACK(on_key_nav_list_response), (gpointer)&key_nav_list_dlg);
    }
    gtk_window_present(GTK_WINDOW(key_nav_list_dlg));
}

static void on_open_in_terminal(GtkAction* act, FmMainWin* win)
{
    FmPath *path;
#if FM_CHECK_VERSION(1, 0, 2)
    path = fm_nav_history_get_nth_path(win->nav_history,
                                fm_nav_history_get_cur_index(win->nav_history));
    if (path)
#else
    const FmNavHistoryItem* item = fm_nav_history_get_cur(win->nav_history);
    if(item && (path = item->path))
#endif
        pcmanfm_open_folder_in_terminal(GTK_WINDOW(win), path);
}

/* Ctrl+F and Ctrl+J: Find Files (the built-in search) is on Ctrl+F and Catfish on Ctrl+J,
 * unless "Ctrl+F opens Catfish" is set in Preferences > Advanced, which swaps them.
 * The accelerators of both actions are changed in the accelerator map (the path is
 * <Actions>/<name of the action group>/<action>), so every open window and its menus
 * follow at once, also when the option is changed while the windows are open. */
extern gboolean fm_catfish_on_ctrl_f; /* app-config.c */

void fm_main_win_apply_search_keys(void)
{
#if FM_CHECK_VERSION(1, 0, 2)
    /* the first call takes the key from the action that has it, the second one gives that
       action the key that has become free */
    gtk_accel_map_change_entry("<Actions>/Main/Search", fm_catfish_on_ctrl_f ? GDK_KEY_j : GDK_KEY_f,
                               GDK_CONTROL_MASK, TRUE);
    gtk_accel_map_change_entry("<Actions>/Main/Catfish", fm_catfish_on_ctrl_f ? GDK_KEY_f : GDK_KEY_j,
                               GDK_CONTROL_MASK, TRUE);
#else
    /* no Find Files action: Catfish keeps Ctrl+F */
    gtk_accel_map_change_entry("<Actions>/Main/Catfish", GDK_KEY_f, GDK_CONTROL_MASK, TRUE);
#endif
}

/* hand the current folder over to Catfish */
static void on_catfish_search(GtkAction* act, FmMainWin* win)
{
    FmPath* cwd = fm_tab_page_get_cwd(win->current_page);
    char* argv[] = { "catfish", NULL, NULL };
    char* dir = NULL;
    char* path_arg = NULL;
    GError* err = NULL;

    /* Catfish can only search local folders; otherwise let it use its default */
    if (cwd && fm_path_is_native(cwd))
    {
        dir = fm_path_to_str(cwd);
        path_arg = g_strdup_printf("--path=%s", dir);
        argv[1] = path_arg;
    }

    if (!g_spawn_async(dir, argv, NULL, G_SPAWN_SEARCH_PATH,
                       NULL, NULL, NULL, &err))
    {
        fm_show_error(GTK_WINDOW(win), _("Cannot start Catfish"), err->message);
        g_error_free(err);
    }
    g_free(path_arg);
    g_free(dir);
}

static void on_extract_to_subfolder(GtkAction* act, FmMainWin* win)
{
    FmArchiver *archiver = fm_archiver_get_default();
    FmFileInfoList *files;
    GList *l;
    GAppLaunchContext *ctx;
    char *first_error = NULL;
    gboolean any = FALSE;

    if (!archiver || !win->folder_view
        || fm_folder_view_get_n_selected_files(win->folder_view) != 1) /* one archive only */
        return;
    files = fm_folder_view_dup_selected_files(win->folder_view);
    if (!files)
        return;
    ctx = G_APP_LAUNCH_CONTEXT(gdk_display_get_app_launch_context(
                gtk_widget_get_display(GTK_WIDGET(win))));

    for (l = fm_file_info_list_peek_head_link(files); l; l = l->next)
    {
        FmFileInfo *fi = FM_FILE_INFO(l->data);
        FmPath *path = fm_file_info_get_path(fi);
        FmPath *parent = fm_path_get_parent(path);
        char *parent_str, *name, *base, *dest_str = NULL;
        FmPathList *list;
        FmPath *dest;
        int n;

        if (!parent || !fm_path_is_native(path) || !is_extractable_archive(archiver, fi))
            continue;

        /* find a destination folder name that doesn't exist yet:
           catdog, catdog (2), catdog (3), ... */
        parent_str = fm_path_to_str(parent);
        name = fm_path_display_basename(path);
        base = archive_base_name(name);
        if (!base[0]) /* name was something like ".zip" */
        {
            g_free(base);
            base = g_strdup(name);
        }
        for (n = 1; ; n++)
        {
            g_free(dest_str);
            if (n == 1)
                dest_str = g_build_filename(parent_str, base, NULL);
            else
            {
                char *numbered = g_strdup_printf("%s (%d)", base, n);
                dest_str = g_build_filename(parent_str, numbered, NULL);
                g_free(numbered);
            }
            if (!g_file_test(dest_str, G_FILE_TEST_EXISTS))
                break;
        }

        if (g_mkdir_with_parents(dest_str, 0755) != 0)
        {
            if (!first_error)
                first_error = g_strdup_printf(_("Cannot create folder '%s': %s"),
                                              dest_str, g_strerror(errno));
        }
        else
        {
            dest = fm_path_new_for_str(dest_str);
            list = fm_path_list_new();
            fm_path_list_push_tail(list, path);
            /* the return value is not reliable (extraction can succeed
               while FALSE is returned), so it is deliberately ignored */
            fm_archiver_extract_archives_to(archiver, ctx, list, dest);
            any = TRUE;
            fm_path_list_unref(list);
            fm_path_unref(dest);
        }
        g_free(dest_str);
        g_free(base);
        g_free(name);
        g_free(parent_str);
    }
    fm_file_info_list_unref(files);
    g_object_unref(ctx);

    if (first_error)
    {
        fm_show_error(GTK_WINDOW(win), NULL, first_error);
        g_free(first_error);
    }
    else if (!any)
        fm_show_error(GTK_WINDOW(win), NULL, _("No supported archive is selected."));
}

/* ---- Trash: go through GIO (same as `gio trash`) instead of libfm's job ---- */

static void pcmanfm_trash_files(GtkWindow* parent, FmPathList* files)
{
    FmPathList* unsupported;
    GList *l, *done = NULL; /* done: what was trashed, for undo */
    char* first_error = NULL;

    if (fm_path_list_is_empty(files))
        return;

#if FM_CHECK_VERSION(1, 2, 0)
    if (fm_config->confirm_trash &&
        !fm_yes_no(parent, NULL,
                   _("Do you want to move the selected files to trash can?"), TRUE))
        return;
#endif

    unsupported = fm_path_list_new();
    for (l = fm_path_list_peek_head_link(files); l; l = l->next)
    {
        FmPath* path = FM_PATH(l->data);
        GFile* gf = fm_path_to_gfile(path);
        GError* err = NULL;

        if (!g_file_trash(gf, NULL, &err))
        {
            if (g_error_matches(err, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED))
                fm_path_list_push_tail(unsupported, path);
            else if (first_error == NULL)
            {
                char* name = fm_path_display_basename(path);
                first_error = g_strdup_printf("%s: %s", name, err->message);
                g_free(name);
            }
            g_error_free(err);
        }
        else
            done = g_list_prepend(done, g_object_ref(gf));
        g_object_unref(gf);
    }
    if (done)
    {
        done = g_list_reverse(done);
        fm_main_win_search_results_deleted(done, TRUE);
        fm_undo_record_trash(done);
        g_list_free_full(done, g_object_unref);
    }

    if (first_error)
    {
        fm_show_error(parent, _("Cannot move to trash can"), first_error);
        g_free(first_error);
    }
    if (!fm_path_list_is_empty(unsupported) &&
        fm_yes_no(parent, _("Cannot move to trash can"),
                  _("Some files cannot be moved to the trash can.\n"
                    "Do you want to delete them permanently instead?"), FALSE))
        fm_delete_files(parent, unsupported);
    fm_path_list_unref(unsupported);
}

/* ---- dropping files on the toolbar Trash Can button ----
 * The button is a drop target for the trash can itself, the way the Trash
 * entry in the side pane is. libfm (FmDndDest) does the target and action
 * negotiation, as for a tab label; the drop itself is intercepted so that
 * pcmanfm_trash_files() above does the work (GIO, undo, search results)
 * instead of libfm's trash job, which with no_usb_trash set would erase
 * files dropped from removable media. While a drag that would be accepted
 * is over the button, the button shows its hover effect. */

/* the FmFileInfo of trash:/// that FmDndDest needs as its destination;
   queried once, on the first drag over the button */
static FmFileInfo* trash_root_info(void)
{
    static FmFileInfo* fi = NULL;

    if (!fi)
    {
        GFile* gf = g_file_new_for_uri("trash:///");
        GFileInfo* inf = g_file_query_info(gf, "*", G_FILE_QUERY_INFO_NONE,
                                           NULL, NULL);
        if (inf)
        {
            fi = fm_file_info_new_from_g_file_data(gf, inf, fm_path_get_trash());
            g_object_unref(inf);
        }
        g_object_unref(gf);
    }
    return fi;
}

/* the GtkButton inside the tool item is what shows the hover effect */
static void trash_button_highlight(GtkWidget* item, gboolean on)
{
    GtkWidget* button = GTK_IS_BIN(item) ? gtk_bin_get_child(GTK_BIN(item)) : NULL;

    if (!button)
        button = item;
    if (on)
        gtk_widget_set_state_flags(button, GTK_STATE_FLAG_PRELIGHT, FALSE);
    else
        gtk_widget_unset_state_flags(button, GTK_STATE_FLAG_PRELIGHT);
}

static gboolean on_trash_drag_motion(GtkWidget* item, GdkDragContext* drag_context,
                                     gint x, gint y, guint time, FmMainWin* win)
{
    FmDndDest* dd = g_object_get_data(G_OBJECT(win), "fm-trash-dd");
    FmFileInfo* fi = trash_root_info();
    GdkAtom target;
    GdkDragAction action = 0;

    if (!dd || !fi)
    {
        trash_button_highlight(item, FALSE);
        return FALSE;
    }
    fm_dnd_dest_set_dest_file(dd, fi);
    target = fm_dnd_dest_find_target(dd, drag_context);
    if (target != GDK_NONE && fm_dnd_dest_is_target_supported(dd, target))
        action = fm_dnd_dest_get_default_action(dd, drag_context, target);
    /* only a move to the trash can is a drop here: with Ctrl (copy) or
       Alt (ask) held there is no highlight and no drop */
    if (action != GDK_ACTION_MOVE)
    {
        trash_button_highlight(item, FALSE);
        return FALSE;
    }
    gdk_drag_status(drag_context, action, time);
    trash_button_highlight(item, TRUE);
    return TRUE;
}

static void on_trash_drag_leave(GtkWidget* item, GdkDragContext* drag_context,
                                guint time, gpointer data)
{
    trash_button_highlight(item, FALSE);
}

static gboolean on_trash_files_dropped(FmDndDest* dd, gint x, gint y,
                                       GdkDragAction action, guint type,
                                       FmPathList* files, FmMainWin* win)
{
    GtkWidget* item = g_object_get_data(G_OBJECT(win), "fm-trash-item");
    FmPathList* list;
    GList* l;

    if (item)
        trash_button_highlight(item, FALSE);
    if (action != GDK_ACTION_MOVE)
        return TRUE; /* not a move: nothing happens, and libfm must not copy/link into the trash */
    /* a drop of our own files while none of our drags is open (or the drag
       is too old) is a stale drag & drop state: refuse it, as undo.c does
       for moves. No trash job is prepared here, so that veto would not
       see this drop. */
    if (type == FM_DND_DEST_TARGET_FM_LIST && !fm_tab_page_drag_active())
        return TRUE;
    list = fm_path_list_new();
    for (l = fm_path_list_peek_head_link(files); l; l = l->next)
    {
        FmPath* path = FM_PATH(l->data);

        /* items already in the trash can (and the trash can itself) stay */
        if (!fm_path_equal(path, fm_path_get_trash()) &&
            !fm_path_has_prefix(path, fm_path_get_trash()))
            fm_path_list_push_tail(list, path);
    }
    pcmanfm_trash_files(GTK_WINDOW(win), list);
    fm_path_list_unref(list);
    return TRUE; /* handled: libfm's own trash job must not run */
}

static void trash_button_dnd_init(FmMainWin* win, GtkUIManager* ui)
{
    GtkWidget* item = gtk_ui_manager_get_widget(ui, "/toolbar/Trash");
    FmDndDest* dd;

    if (!item)
        return;
    dd = fm_dnd_dest_new_with_handlers(item);
    g_object_set_data_full(G_OBJECT(win), "fm-trash-dd", dd, g_object_unref);
    g_object_set_data(G_OBJECT(win), "fm-trash-item", item); /* owned by the toolbar */
    g_signal_connect(item, "drag-motion", G_CALLBACK(on_trash_drag_motion), win);
    g_signal_connect(item, "drag-leave", G_CALLBACK(on_trash_drag_leave), NULL);
    g_signal_connect(dd, "files-dropped", G_CALLBACK(on_trash_files_dropped), win);
}

/* Put the given items of the trash can back where they were deleted from (the same as
 * `gio trash --restore`): trash::orig-path is read from each item and the item is moved there.
 * Missing parent folders are made again; an item is never overwritten. */
static void pcmanfm_restore_files(GtkWindow* parent, FmPathList* files)
{
    GList *l, *restored = NULL; /* restored: what came back, for search results */
    char* first_error = NULL;
    int n_failed = 0;

    for (l = fm_path_list_peek_head_link(files); l; l = l->next)
    {
        FmPath* path = FM_PATH(l->data);
        GFile* gf = fm_path_to_gfile(path);
        GFileInfo* info = g_file_query_info(gf, G_FILE_ATTRIBUTE_TRASH_ORIG_PATH,
                                            G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
        const char* orig = info ? g_file_info_get_attribute_byte_string(info, G_FILE_ATTRIBUTE_TRASH_ORIG_PATH) : NULL;
        char* msg = NULL;

        if (!orig)
            msg = g_strdup(_("the original location is not known (only items directly in the trash can can be restored)"));
        else
        {
            GFile* dest = g_file_new_for_path(orig);
            GFile* dir = g_file_get_parent(dest);
            GError* err = NULL;

            if (g_file_query_exists(dest, NULL) ||
                g_file_query_file_type(dest, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL) != G_FILE_TYPE_UNKNOWN)
                msg = g_strdup(_("a file with that name already exists at the original location"));
            else if (dir && !g_file_query_exists(dir, NULL) &&
                     !g_file_make_directory_with_parents(dir, NULL, &err))
            {
                msg = g_strdup(err->message);
                g_error_free(err);
            }
            else if (!g_file_move(gf, dest, G_FILE_COPY_NOFOLLOW_SYMLINKS, NULL, NULL, NULL, &err))
            {
                msg = g_strdup(err->message);
                g_error_free(err);
            }
            else
                restored = g_list_prepend(restored, g_object_ref(dest));
            if (dir)
                g_object_unref(dir);
            g_object_unref(dest);
        }
        if (msg)
        {
            n_failed++;
            if (!first_error)
            {
                char* name = fm_path_display_basename(path);

                first_error = g_strdup_printf("%s: %s", name, msg);
                g_free(name);
            }
            g_free(msg);
        }
        if (info)
            g_object_unref(info);
        g_object_unref(gf);
    }
    fm_main_win_search_results_restored(restored);
    g_list_free_full(restored, g_object_unref);
    if (first_error)
    {
        char* text = n_failed > 1
            ? g_strdup_printf(_("%s\n(%d items could not be restored)"), first_error, n_failed)
            : g_strdup(first_error);

        fm_show_error(parent, _("Cannot restore from trash can"), text);
        g_free(text);
        g_free(first_error);
    }
}

#if FM_CHECK_VERSION(1, 0, 2)
/* ---- Find Files (Ctrl+F, or Ctrl+J when swapped with Catfish) ----
 *
 * Builds a native libfm search:// path, so the results open in an ordinary
 * folder view (selection, copy/cut/paste, thumbnails, trash, ... all work).
 *
 * A name matches when it contains ALL whitespace-separated words, in any
 * order, ignoring case. "cat dog" becomes the regular expression
 *     (?i)^(?=.*cat)(?=.*dog)
 * where every (?=...) lookahead is checked independently from the start of
 * the name, so "hamsterthisdogthatcat.txt" matches "cat dog hamster".
 *
 * URI layout (as used by libfm's own search dialog):
 *     search://<dir>/?recursive=0|1&show_hidden=1&name_regex=<regex>
 * "name_regex" carries the regular expression itself, not a 0/1 flag.
 */
/* Makes @word match literally in a regex without using backslashes where
 * possible: every ASCII punctuation character becomes a one-character class,
 * so "***" -> "[*][*][*]". Letters, digits and non-ASCII text stay as they are. */
static char* regex_literal(const char* word)
{
    GString* out = g_string_new(NULL);
    const char* p;

    for (p = word; *p; p = g_utf8_next_char(p))
    {
        gunichar c = g_utf8_get_char(p);

        if (c >= 128 || g_ascii_isalnum((gchar)c))
            g_string_append_unichar(out, c);
        else if (c == '^' || c == '\\')
            g_string_append_printf(out, "[\\%c]", (char)c);
        else
            g_string_append_printf(out, "[%c]", (char)c);
    }
    return g_string_free(out, FALSE);
}

/* "cat dog" -> (?i)^(?=.*cat)(?=.*dog) ; NULL if the query holds no word */
static char* build_search_regex(const char* query)
{
    GString* regex = g_string_new("(?i)^");
    char** words = g_strsplit_set(query, " \t\r\n", -1);
    int i, n_words = 0;

    for (i = 0; words[i]; i++)
    {
        char* esc;

        if (words[i][0] == '\0') /* consecutive separators */
            continue;
        esc = regex_literal(words[i]);
        g_string_append_printf(regex, "(?=.*%s)", esc);
        g_free(esc);
        n_words++;
    }
    g_strfreev(words);
    return g_string_free(regex, n_words == 0);
}

/* @extra_dirs (may be NULL): native paths of more folders to search in, see
 * collect_matching_dirs() */
static FmPath* build_search_path(FmPath* dir, const char* query, gboolean recursive,
                                 gboolean exclude_folders, GPtrArray* extra_dirs)
{
    char* regex = build_search_regex(query);
    char *dir_str, *esc_regex, *uri;
    GString* dirs;
    FmPath* result = NULL;
    guint i;

    if (regex)
    {
        dir_str = fm_path_to_str(dir);
        dirs = g_string_new(NULL);
        for (i = 0; i <= (extra_dirs ? extra_dirs->len : 0); i++)
        {
            /* ',' separates several paths in search:// so it must be escaped */
            char* esc = g_uri_escape_string(i == 0 ? dir_str : g_ptr_array_index(extra_dirs, i - 1),
                                            "/", FALSE);

            if (i > 0)
                g_string_append_c(dirs, ',');
            g_string_append(dirs, esc);
            g_free(esc);
        }
        esc_regex = g_uri_escape_string(regex, NULL, FALSE);
        /* hidden files and folders are always searched too */
        /* libfm's search never lets a folder match once a size limit is set,
           yet it still descends into it. A max_size no file can exceed
           therefore excludes folders from the results only (and, unlike
           min_size=1, keeps empty files). It also avoids libfm not searching
           inside a folder whose own name matched. */
        uri = g_strdup_printf("search://%s%s?recursive=%d&show_hidden=1%s&name_regex=%s",
                              dirs->str,
                              g_str_has_suffix(dirs->str, "/") ? "" : "/",
                              recursive ? 1 : 0,
                              exclude_folders ? "&max_size=9223372036854775807" : "",
                              esc_regex);
        g_debug("search URI: %s", uri);
        result = fm_path_new_for_uri(uri);
        g_free(uri);
        g_free(esc_regex);
        g_string_free(dirs, TRUE);
        g_free(dir_str);
        g_free(regex);
    }
    return result;
}

/* ---- folders whose own name matches ----
 *
 * When folders are part of the results, libfm does not look inside a folder
 * whose name matches: /foobug/foocat/foomouse/foo.txt searched for "foo" would
 * give only foobug. We cannot change that, so we work around it: before the
 * search tab is opened, a background thread walks the tree and collects every
 * folder whose name matches (same regular expression, same case rules).
 * Each of them is then added to the search:// URI as one more folder to search
 * in. libfm searches every root on its own and still stops at matching
 * folders, but a stop is now only the border between two roots: every
 * folder's content is covered by exactly one root (the nearest matching
 * folder above it, or the folder the search was started in), so nothing is
 * missing and nothing is listed twice. Symlinks are not followed. */
#define SEARCH_MAX_EXTRA_DIRS 20000

typedef struct
{
    FmMainWin* win; /* weak pointer: NULL once the window is gone */
    FmPath* cwd;
    char* query;
    char* title;
    char* root;
    char* regex;
    GPtrArray* found;
} SearchPrep;

static void search_prep_free(SearchPrep* sp)
{
    if (sp->win)
        g_object_remove_weak_pointer(G_OBJECT(sp->win), (gpointer*)&sp->win);
    fm_path_unref(sp->cwd);
    g_free(sp->query);
    g_free(sp->title);
    g_free(sp->root);
    g_free(sp->regex);
    g_ptr_array_free(sp->found, TRUE);
    g_free(sp);
}

static void collect_matching_dirs(const char* root, GRegex* re, GPtrArray* out)
{
    GQueue todo = G_QUEUE_INIT;

    g_queue_push_tail(&todo, g_strdup(root));
    while (!g_queue_is_empty(&todo))
    {
        char* dir = g_queue_pop_head(&todo);
        GDir* d = g_dir_open(dir, 0, NULL); /* unreadable folders are skipped */
        const char* name;

        if (d)
        {
            while ((name = g_dir_read_name(d)) != NULL)
            {
                char* full = g_build_filename(dir, name, NULL);
                GStatBuf st;

                if (g_lstat(full, &st) == 0 && S_ISDIR(st.st_mode))
                {
                    char* disp = g_filename_display_name(name);

                    if (out->len < SEARCH_MAX_EXTRA_DIRS && g_regex_match(re, disp, 0, NULL))
                        g_ptr_array_add(out, g_strdup(full));
                    g_free(disp);
                    g_queue_push_tail(&todo, full);
                }
                else
                    g_free(full);
            }
            g_dir_close(d);
        }
        g_free(dir);
    }
}

static void search_prep_thread(GTask* task, gpointer source, gpointer task_data,
                               GCancellable* cancellable)
{
    SearchPrep* sp = task_data;
    GRegex* re = g_regex_new(sp->regex, 0, 0, NULL);

    if (re)
    {
        collect_matching_dirs(sp->root, re, sp->found);
        g_regex_unref(re);
    }
    g_task_return_boolean(task, TRUE);
}

/* "cat  dog" -> "S: cat, dog" */
static char* format_search_tab_title(const char* query)
{
    char** words = g_strsplit_set(query, " \t\r\n", -1);
    GString* title = g_string_new("S: ");
    gboolean first = TRUE;
    int i;

    for (i = 0; words[i]; i++)
    {
        if (words[i][0] == '\0')
            continue;
        if (!first)
            g_string_append(title, ", ");
        g_string_append(title, words[i]);
        first = FALSE;
    }
    g_strfreev(words);
    return g_string_free(title, FALSE);
}

/* returns FALSE if cancelled or nothing was entered */
static gboolean ask_search_options(FmMainWin* win, char** query, gboolean* recursive,
                                   gboolean* exclude_folders)
{
    GtkWidget *dialog, *vbox, *label, *entry, *sub_check, *excl_check;
    gboolean ok = FALSE;

    dialog = gtk_dialog_new_with_buttons(_("Find Files"), GTK_WINDOW(win),
                                         GTK_DIALOG_DESTROY_WITH_PARENT,
                                         GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                         GTK_STOCK_OK, GTK_RESPONSE_OK, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_OK);

#if GTK_CHECK_VERSION(3, 0, 0)
    vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
#else
    vbox = gtk_vbox_new(FALSE, 6);
#endif
    gtk_container_set_border_width(GTK_CONTAINER(vbox), 10);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(dialog))),
                       vbox, TRUE, TRUE, 0);

    label = gtk_label_new(_("Words to look for in file names (all must match, any order):"));
#if GTK_CHECK_VERSION(3, 0, 0)
    gtk_widget_set_halign(label, GTK_ALIGN_START);
#else
    gtk_misc_set_alignment(GTK_MISC(label), 0.0, 0.5);
#endif
    gtk_box_pack_start(GTK_BOX(vbox), label, FALSE, FALSE, 0);

    entry = gtk_entry_new();
    gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
    gtk_box_pack_start(GTK_BOX(vbox), entry, FALSE, FALSE, 0);

    sub_check = gtk_check_button_new_with_label(_("Search in subfolders"));
    gtk_box_pack_start(GTK_BOX(vbox), sub_check, FALSE, FALSE, 0);

    excl_check = gtk_check_button_new_with_label(_("Exclude folders from results"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(excl_check), TRUE);
    gtk_box_pack_start(GTK_BOX(vbox), excl_check, FALSE, FALSE, 0);

    gtk_widget_show_all(dialog);
    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_OK)
    {
        const char* text = gtk_entry_get_text(GTK_ENTRY(entry));
        char* stripped = g_strstrip(g_strdup(text));

        if (stripped[0])
        {
            *query = stripped;
            *recursive = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(sub_check));
            *exclude_folders = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(excl_check));
            ok = TRUE;
        }
        else
            g_free(stripped);
    }
    gtk_widget_destroy(dialog);
    return ok;
}

/* ---- splicing search results ----
 *
 * A search tab is a libfm search:// folder: nothing watches the real
 * folders the results came from, so a renamed item keeps its old name
 * in the list and a deleted or trashed one stays as a ghost. Rather
 * than re-running the search, the list itself is spliced, in every
 * search tab of every window. The hooks are where completion is
 * known: pcmanfm_trash_files() above, the finished trash/delete jobs
 * and the rename dialog in undo.c. */

typedef struct
{
    FmFileInfo* fi;
    char* path; /* where the row points now */
    char* new_path; /* rename only; NULL: the row goes */
} SearchHit;

typedef struct
{
    GList* deleted; /* char*: paths that are gone */
    gboolean restorable; /* trashed, not deleted: stash the rows */
    const char* from; /* rename: old path */
    const char* to; /* rename: new path */
} SearchSplice;

/* Rows a search tab lost to the trash can, newest first, so that
 * restoring puts back exactly what each tab had. The view and model
 * are held weakly: a closed tab takes its stash entries with it in
 * effect, they are dropped when a restore finds them gone. */
typedef struct
{
    FmFolderView* view;
    FmFolderModel* model;
    FmFileInfo* fi;
    char* path;
} SearchStash;

static GList* search_stash = NULL;
#define SEARCH_STASH_MAX 500

static void search_stash_entry_free(SearchStash* st)
{
    if (st->view)
        g_object_remove_weak_pointer(G_OBJECT(st->view), (gpointer*)&st->view);
    if (st->model)
        g_object_remove_weak_pointer(G_OBJECT(st->model), (gpointer*)&st->model);
    fm_file_info_unref(st->fi);
    g_free(st->path);
    g_free(st);
}

static void search_stash_add(FmFolderView* view, FmFolderModel* model,
                             FmFileInfo* fi, const char* path)
{
    SearchStash* st = g_new(SearchStash, 1);

    st->view = view;
    if (view)
        g_object_add_weak_pointer(G_OBJECT(view), (gpointer*)&st->view);
    st->model = model;
    g_object_add_weak_pointer(G_OBJECT(model), (gpointer*)&st->model);
    st->fi = fm_file_info_ref(fi);
    st->path = g_strdup(path);
    search_stash = g_list_prepend(search_stash, st);
    while (g_list_length(search_stash) > SEARCH_STASH_MAX)
    {
        GList* tail = g_list_last(search_stash);

        search_stash_entry_free(tail->data);
        search_stash = g_list_delete_link(search_stash, tail);
    }
}

static gboolean search_path_is_or_under(const char* path, const char* base)
{
    gsize len = strlen(base);

    return path && base
        && (strcmp(path, base) == 0
            || (strncmp(path, base, len) == 0 && path[len] == '/'));
}

static void search_hit_free(gpointer data)
{
    SearchHit* hit = data;

    fm_file_info_unref(hit->fi);
    g_free(hit->path);
    g_free(hit->new_path);
    g_free(hit);
}

static void search_model_splice(FmTabPage* page, SearchSplice* sp)
{
    FmFolderModel* model = page->folder_view
        ? fm_folder_view_get_model(page->folder_view) : NULL;
    GtkTreeIter it;
    GList *hits = NULL, *l;

    if (!model || !gtk_tree_model_get_iter_first(GTK_TREE_MODEL(model), &it))
        return;
    do
    {
        FmFileInfo* fi = NULL;

        gtk_tree_model_get(GTK_TREE_MODEL(model), &it,
                           FM_FOLDER_MODEL_COL_INFO, &fi, -1);
        if (fi)
        {
            char* path = fm_path_to_str(fm_file_info_get_path(fi));
            char* new_path = NULL;
            gboolean hit = FALSE;

            if (sp->from)
            {
                if (search_path_is_or_under(path, sp->from))
                {
                    hit = TRUE;
                    new_path = g_strconcat(sp->to, path + strlen(sp->from), NULL);
                }
            }
            else
            {
                for (l = sp->deleted; l && !hit; l = l->next)
                    hit = search_path_is_or_under(path, l->data);
            }
            if (hit)
            {
                SearchHit* h = g_new(SearchHit, 1);

                h->fi = fm_file_info_ref(fi);
                h->path = g_strdup(path);
                h->new_path = new_path;
                hits = g_list_prepend(hits, h);
            }
            else
                g_free(new_path);
            g_free(path);
        }
    }
    while (gtk_tree_model_iter_next(GTK_TREE_MODEL(model), &it));
    hits = g_list_reverse(hits);
    if (!hits)
        return;

    if (!sp->from)
    {
        /* out of the folder's own file list too, or the status text
         * counts the removed rows as hidden */
        FmFolder* folder = fm_folder_view_get_folder(page->folder_view);
        FmFileInfoList* files = folder ? fm_folder_get_files(folder) : NULL;

        if (files)
        {
            GHashTable* gone = g_hash_table_new(g_direct_hash, g_direct_equal);

            for (l = hits; l; l = l->next)
                g_hash_table_add(gone, ((SearchHit*)l->data)->fi);
            l = fm_file_info_list_peek_head_link(files);
            while (l)
            {
                GList* next = l->next;

                if (g_hash_table_contains(gone, l->data))
                    fm_file_info_list_delete_link(files, l);
                l = next;
            }
            g_hash_table_unref(gone);
        }
    }
    for (l = hits; l; l = l->next)
    {
        SearchHit* hit = l->data;

        if (hit->new_path)
        {
            FmPath* new_path = fm_path_new_for_str(hit->new_path);
            char* disp = fm_path_display_basename(new_path);

            fm_file_info_set_path(hit->fi, new_path);
            fm_file_info_set_disp_name(hit->fi, disp);
            g_free(disp);
            fm_path_unref(new_path);
            fm_folder_model_file_changed(model, hit->fi);
        }
        else
        {
            if (sp->restorable)
                search_stash_add(page->folder_view, model, hit->fi, hit->path);
            fm_folder_model_file_deleted(model, hit->fi);
        }
    }
    g_list_free_full(hits, search_hit_free);
}

static void search_results_splice(SearchSplice* sp)
{
    GSList* w;

    for (w = all_wins; w; w = w->next)
    {
        FmMainWin* win = w->data;
        gint i, n = win->notebook ? gtk_notebook_get_n_pages(win->notebook) : 0;

        for (i = 0; i < n; i++)
        {
            FmTabPage* page = FM_TAB_PAGE(gtk_notebook_get_nth_page(win->notebook, i));
            FmPath* cwd = page ? fm_tab_page_get_cwd(page) : NULL;
            char* disp = cwd ? fm_path_display_name(cwd, TRUE) : NULL;

            if (disp && g_str_has_prefix(disp, "search:"))
                search_model_splice(page, sp);
            g_free(disp);
        }
    }
}

/* @gfiles: GFile* items that have just been deleted or trashed;
 * @restorable: trashed (the rows are stashed for a restore), not
 * deleted for good */
void fm_main_win_search_results_deleted(GList* gfiles, gboolean restorable)
{
    SearchSplice sp = { NULL, restorable, NULL, NULL };
    GList* l;

    for (l = gfiles; l; l = l->next)
    {
        char* path = g_file_get_path(G_FILE(l->data));

        if (path)
            sp.deleted = g_list_prepend(sp.deleted, path);
    }
    sp.deleted = g_list_reverse(sp.deleted);
    if (sp.deleted)
        search_results_splice(&sp);
    g_list_free_full(sp.deleted, g_free);
}

void fm_main_win_search_results_renamed(GFile* from_file, GFile* to_file)
{
    char* from = g_file_get_path(from_file);
    char* to = g_file_get_path(to_file);

    if (from && to && strcmp(from, to) != 0)
    {
        SearchSplice sp = { NULL, FALSE, from, to };

        search_results_splice(&sp);
    }
    g_free(from);
    g_free(to);
}

static gboolean search_model_is_search(FmFolderModel* model)
{
    FmPath* path = fm_folder_model_get_folder_path(model);
    char* disp = path ? fm_path_display_name(path, TRUE) : NULL;
    gboolean ok = disp && g_str_has_prefix(disp, "search:");

    g_free(disp);
    return ok;
}

static gboolean search_model_has_path(FmFolderModel* model, const char* path)
{
    GtkTreeIter it;
    gboolean found = FALSE;

    if (!gtk_tree_model_get_iter_first(GTK_TREE_MODEL(model), &it))
        return FALSE;
    do
    {
        FmFileInfo* fi = NULL;

        gtk_tree_model_get(GTK_TREE_MODEL(model), &it,
                           FM_FOLDER_MODEL_COL_INFO, &fi, -1);
        if (fi)
        {
            char* row = fm_path_to_str(fm_file_info_get_path(fi));

            found = row && strcmp(row, path) == 0;
            g_free(row);
        }
    }
    while (!found && gtk_tree_model_iter_next(GTK_TREE_MODEL(model), &it));
    return found;
}

/* Scrolling a restored row into view. Not through
 * fm_folder_view_scroll_to_path(): libfm looks the row up by basename
 * alone, which in search results can find a different row or none.
 * The exact row is found in the model again and the inner tree view
 * is scrolled to it, minimally, so a row already in view does not
 * move. Done at once and again after 50 ms, like update_scroll() in
 * tab-page.c: the view anchors on the rows already shown while it
 * allocates the inserted ones, and an idle can run before that
 * allocation, so both earlier scrolls were undone. */
typedef struct
{
    FmFolderView* view;
    FmFolderModel* model;
    char* path;
} SearchScroll;

static void search_scroll_now(SearchScroll* sc)
{
    GtkTreeIter it;

    if (!sc->view || !sc->model
        || fm_folder_view_get_model(sc->view) != sc->model
        || !gtk_tree_model_get_iter_first(GTK_TREE_MODEL(sc->model), &it))
        return;
    do
    {
        FmFileInfo* fi = NULL;

        gtk_tree_model_get(GTK_TREE_MODEL(sc->model), &it,
                           FM_FOLDER_MODEL_COL_INFO, &fi, -1);
        if (fi)
        {
            char* row = fm_path_to_str(fm_file_info_get_path(fi));
            gboolean hit = row && strcmp(row, sc->path) == 0;

            g_free(row);
            if (hit)
            {
                GtkTreePath* tp = gtk_tree_model_get_path(GTK_TREE_MODEL(sc->model), &it);
                GtkWidget* inner = GTK_IS_BIN(sc->view)
                    ? gtk_bin_get_child(GTK_BIN(sc->view)) : NULL;

                if (inner && GTK_IS_VIEWPORT(inner))
                    inner = gtk_bin_get_child(GTK_BIN(inner));
                if (inner && GTK_IS_TREE_VIEW(inner))
                    gtk_tree_view_scroll_to_cell(GTK_TREE_VIEW(inner), tp,
                                                 NULL, FALSE, 0.0, 0.0);
                else
                {
                    /* icon views: no exact-row call within reach */
                    FmPath* path = fm_path_new_for_str(sc->path);

                    fm_folder_view_scroll_to_path(sc->view, path, FALSE);
                    fm_path_unref(path);
                }
                gtk_tree_path_free(tp);
                return;
            }
        }
    }
    while (gtk_tree_model_iter_next(GTK_TREE_MODEL(sc->model), &it));
}

static gboolean search_scroll_timeout(gpointer data)
{
    SearchScroll* sc = data;

    search_scroll_now(sc);
    if (sc->view)
        g_object_remove_weak_pointer(G_OBJECT(sc->view), (gpointer*)&sc->view);
    if (sc->model)
        g_object_remove_weak_pointer(G_OBJECT(sc->model), (gpointer*)&sc->model);
    g_free(sc->path);
    g_free(sc);
    return FALSE;
}

static void search_scroll_to(FmFolderView* view, FmFolderModel* model,
                             const char* path_str)
{
    SearchScroll* sc = g_new(SearchScroll, 1);

    sc->view = view;
    g_object_add_weak_pointer(G_OBJECT(view), (gpointer*)&sc->view);
    sc->model = model;
    g_object_add_weak_pointer(G_OBJECT(model), (gpointer*)&sc->model);
    sc->path = g_strdup(path_str);
    search_scroll_now(sc);
    g_timeout_add(50, search_scroll_timeout, sc);
}

/* @shown: SearchStash entries that were just put back. In each tab,
 * scroll the topmost of them, in the model's current order, into
 * view. */
static void search_scroll_topmost(GList* shown)
{
    GList *models = NULL, *l, *m;

    for (l = shown; l; l = l->next)
    {
        SearchStash* st = l->data;

        if (!g_list_find(models, st->model))
            models = g_list_prepend(models, st->model);
    }
    for (m = models; m; m = m->next)
    {
        FmFolderModel* model = m->data;
        FmFolderView* view = NULL;
        GHashTable* want = g_hash_table_new(g_str_hash, g_str_equal);
        GtkTreeIter it;

        for (l = shown; l; l = l->next)
        {
            SearchStash* st = l->data;

            if (st->model != model)
                continue;
            g_hash_table_add(want, st->path);
            if (!view && st->view
                && fm_folder_view_get_model(st->view) == model)
                view = st->view;
        }
        if (view && gtk_tree_model_get_iter_first(GTK_TREE_MODEL(model), &it))
        {
            do
            {
                FmFileInfo* fi = NULL;

                gtk_tree_model_get(GTK_TREE_MODEL(model), &it,
                                   FM_FOLDER_MODEL_COL_INFO, &fi, -1);
                if (fi)
                {
                    char* row = fm_path_to_str(fm_file_info_get_path(fi));
                    gboolean hit = row && g_hash_table_contains(want, row);

                    if (hit)
                        search_scroll_to(view, model, row);
                    g_free(row);
                    if (hit)
                        break;
                }
            }
            while (gtk_tree_model_iter_next(GTK_TREE_MODEL(model), &it));
        }
        g_hash_table_unref(want);
    }
    g_list_free(models);
}

/* @gfiles: GFile* items that have just come back from the trash can.
 * The stashed rows at or under them go back into the tabs that lost
 * them, unless the tab is gone, no longer shows search results, or
 * has the row again already. */
void fm_main_win_search_results_restored(GList* gfiles)
{
    GList *paths = NULL, *back = NULL, *shown = NULL, *l;

    for (l = gfiles; l; l = l->next)
    {
        char* path = g_file_get_path(G_FILE(l->data));

        if (path)
            paths = g_list_prepend(paths, path);
    }
    if (!paths)
        return;
    l = search_stash;
    while (l)
    {
        GList* next = l->next;
        SearchStash* st = l->data;
        GList* p;
        gboolean match = FALSE;

        for (p = paths; p && !match; p = p->next)
            match = search_path_is_or_under(st->path, p->data);
        if (match)
        {
            search_stash = g_list_delete_link(search_stash, l);
            back = g_list_prepend(back, st); /* back to the order they were in */
        }
        l = next;
    }
    for (l = back; l; l = l->next)
    {
        SearchStash* st = l->data;

        if (st->model && search_model_is_search(st->model)
            && !search_model_has_path(st->model, st->path))
        {
            FmFolder* folder = fm_folder_model_get_folder(st->model);
            FmFileInfoList* files = folder ? fm_folder_get_files(folder) : NULL;

            if (files)
                fm_file_info_list_push_tail(files, st->fi);
            fm_folder_model_file_created(st->model, st->fi);
            shown = g_list_prepend(shown, st);
        }
        else
            search_stash_entry_free(st);
    }
    shown = g_list_reverse(shown);
    search_scroll_topmost(shown);
    g_list_free_full(shown, (GDestroyNotify)search_stash_entry_free);
    g_list_free(back);
    g_list_free_full(paths, g_free);
}

#if FM_CHECK_VERSION(1, 2, 0)
/* width of the Name column in search results, in percent of the view width */
#define SEARCH_NAME_WIDTH_PERCENT 40

/* Once all results are in, widen the path ("dirname") column so that even the
 * longest path is shown in full. A fixed-width column would just cut long
 * paths off; with the wider column the view scrolls sideways instead. */
static void on_search_page_loaded(FmTabPage* page, gpointer user_data)
{
    FmFolderView* fv = page->folder_view;
    GtkTreeModel* model = GTK_TREE_MODEL(fm_folder_view_get_model(fv));
    FmFolderModelCol dir_col = fm_folder_model_get_col_by_name("dirname");
    FmFolderModelCol name_col = fm_folder_model_get_col_by_name("name");
    GtkTreeIter it;
    PangoLayout* layout;
    GSList *cols, *l, *new_list = NULL;
    FmFolderViewColumnInfo* infos;
    GtkAllocation alloc;
    GtkWidget* child;
    int max_w = 0, name_w, name_idx = -1;
    guint n, i;

    /* only once per search */
    g_signal_handlers_disconnect_by_func(page, on_search_page_loaded, user_data);

    if (!model || !gtk_tree_model_get_iter_first(model, &it))
        return;

    layout = gtk_widget_create_pango_layout(GTK_WIDGET(fv), NULL);
    do
    {
        FmFileInfo* fi = NULL;
        FmPath* parent;

        gtk_tree_model_get(model, &it, FM_FOLDER_MODEL_COL_INFO, &fi, -1);
        parent = fi ? fm_path_get_parent(fm_file_info_get_path(fi)) : NULL;
        if (parent)
        {
            char* dir = fm_path_display_name(parent, TRUE);
            int w = 0;

            if (!g_str_has_prefix(dir, "search:"))
            {
                pango_layout_set_text(layout, dir, -1);
                pango_layout_get_pixel_size(layout, &w, NULL);
                if (w > max_w)
                    max_w = w;
            }
            g_free(dir);
        }
    }
    while (gtk_tree_model_iter_next(model, &it));
    g_object_unref(layout);

    if (max_w > 0)
    {
        max_w += 40; /* cell padding, column spacing, sort arrow */
        if (max_w < 150)
            max_w = 150;
        if (max_w > 4000)
            max_w = 4000;
    }

    /* Name column: a fixed share of the current view width */
    gtk_widget_get_allocation(GTK_WIDGET(fv), &alloc);
    name_w = (alloc.width > 1 ? alloc.width : 1100) * SEARCH_NAME_WIDTH_PERCENT / 100;
    if (name_w < 150)
        name_w = 150;

    cols = fm_folder_view_get_columns(fv);
    n = g_slist_length(cols);
    infos = g_new(FmFolderViewColumnInfo, n);
    for (i = 0, l = cols; l; i++, l = l->next)
    {
        infos[i] = *(FmFolderViewColumnInfo*)l->data;
        if (infos[i].col_id == dir_col && max_w > 0)
            infos[i].width = max_w;
        else if (infos[i].col_id == name_col)
        {
            infos[i].width = name_w;
            name_idx = i;
        }
        new_list = g_slist_append(new_list, &infos[i]);
    }
    fm_folder_view_set_columns(fv, new_list);
    g_slist_free(new_list);
    g_slist_free(cols);
    g_free(infos);

    /* make sure the list view really uses it (columns are in the same order) */
    child = GTK_IS_BIN(fv) ? gtk_bin_get_child(GTK_BIN(fv)) : NULL;
    if (name_idx >= 0 && child && GTK_IS_TREE_VIEW(child))
    {
        GtkTreeViewColumn* col = gtk_tree_view_get_column(GTK_TREE_VIEW(child), name_idx);

        if (col)
            gtk_tree_view_column_set_fixed_width(col, name_w);
    }
}
#endif

static void open_search_tab(FmMainWin* win, FmPath* cwd, const char* query, const char* title,
                            gboolean recursive, gboolean exclude_folders, GPtrArray* extra_dirs)
{
    FmPath* search = build_search_path(cwd, query, recursive, exclude_folders, extra_dirs);
    gint idx;

    if (!search)
        return;
    idx = fm_main_win_add_tab(win, search);
    if (idx >= 0)
    {
        FmTabPage* page = FM_TAB_PAGE(gtk_notebook_get_nth_page(win->notebook, idx));
        g_object_set_data_full(G_OBJECT(page), SEARCH_ORIGIN_KEY,
                               fm_path_ref(cwd), (GDestroyNotify)fm_path_unref);
        fm_tab_label_set_text(page->tab_label, title);
#if FM_CHECK_VERSION(1, 2, 0)
        g_signal_connect(page, "loaded", G_CALLBACK(on_search_page_loaded), NULL);
#endif
        /* wide columns (path) should scroll sideways, not get squeezed */
        if (GTK_IS_SCROLLED_WINDOW(page->folder_view))
            gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(page->folder_view),
                                           GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
        gtk_notebook_set_current_page(win->notebook, idx);
        update_file_menu(win, search); /* Go to parent folder sensitivity */
    }
    fm_path_unref(search);
}

static void on_search_prep_done(GObject* source, GAsyncResult* res, gpointer user_data)
{
    SearchPrep* sp = user_data;

    if (sp->win)
    {
        GdkWindow* gw = gtk_widget_get_window(GTK_WIDGET(sp->win));

        if (gw)
            gdk_window_set_cursor(gw, NULL);
        open_search_tab(sp->win, sp->cwd, sp->query, sp->title, TRUE, FALSE, sp->found);
    }
    search_prep_free(sp);
}

static void on_search(GtkAction* act, FmMainWin* win)
{
    FmPath* cwd;
    char* query = NULL;
    char* title;
    gboolean recursive, exclude_folders;

    if (!win->current_page)
        return;
    cwd = fm_tab_page_get_cwd(win->current_page);
    if (!cwd || !fm_path_is_native(cwd))
    {
        fm_show_error(GTK_WINDOW(win), _("Cannot search here"),
                      _("Searching is only possible in local folders."));
        return;
    }
    if (!ask_search_options(win, &query, &recursive, &exclude_folders))
        return;

    title = format_search_tab_title(query);
    if (recursive && !exclude_folders)
    {
        /* folders are in the results: find the matching ones first, see
         * "folders whose own name matches" above */
        SearchPrep* sp = g_new0(SearchPrep, 1);
        GdkWindow* gw = gtk_widget_get_window(GTK_WIDGET(win));
        GTask* task;

        sp->win = win;
        g_object_add_weak_pointer(G_OBJECT(win), (gpointer*)&sp->win);
        sp->cwd = fm_path_ref(cwd);
        sp->query = query;
        sp->title = title;
        sp->root = fm_path_to_str(cwd);
        sp->regex = build_search_regex(query);
        sp->found = g_ptr_array_new_with_free_func(g_free);
        if (gw)
        {
            GdkCursor* cur = gdk_cursor_new_for_display(gtk_widget_get_display(GTK_WIDGET(win)),
                                                        GDK_WATCH);
            gdk_window_set_cursor(gw, cur);
#if GTK_CHECK_VERSION(3, 0, 0)
            g_object_unref(cur);
#else
            gdk_cursor_unref(cur);
#endif
        }
        task = g_task_new(NULL, NULL, on_search_prep_done, sp);
        g_task_set_task_data(task, sp, NULL); /* freed in the callback */
        g_task_run_in_thread(task, search_prep_thread);
        g_object_unref(task);
        return;
    }
    open_search_tab(win, cwd, query, title, recursive, exclude_folders, NULL);
    g_free(query);
    g_free(title);
}
#endif

#if FM_CHECK_VERSION(1, 2, 0)
static void on_launch(GtkAction* act, FmMainWin* win)
{
    char *cmd, *cwd, *def;

    cmd = fm_get_user_input(GTK_WINDOW(win), _("Run a command"),
                            _("Enter a command to run:"), NULL);
    if (cmd == NULL || cmd[0] == '\0') /* cancelled or empty */
        return;
    cwd = fm_path_to_str(fm_tab_page_get_cwd(win->current_page));
    def = g_get_current_dir();
    if (chdir(cwd) != 0) /* error */
    {
        fm_show_error(GTK_WINDOW(win), _("Current folder is inaccessible"), NULL);
    }
    else /* run and return back */
    {
        fm_launch_command_simple(GTK_WINDOW(win), NULL, 0, cmd, NULL);
        /* return back */
        if(chdir(def) != 0)
            g_warning("on_launch(): chdir() failed");
    }
    g_free(cmd);
    g_free(cwd);
    g_free(def);
}
#endif

static void on_show_hidden(GtkToggleAction* act, FmMainWin* win)
{
    FmTabPage* page = win->current_page;
    gboolean active;

    if(!page)
        return; /* it's fresh created window, do nothing */

    active = gtk_toggle_action_get_active(act);
    fm_tab_page_set_show_hidden(page, active);
}

static void on_fullscreen(GtkToggleAction* act, FmMainWin* win)
{
    gboolean active = gtk_toggle_action_get_active(act);

    if(win->fullscreen == active)
        return;
    win->fullscreen = active;
    if(win->fullscreen)
        gtk_window_fullscreen(GTK_WINDOW(win));
    else
        gtk_window_unfullscreen(GTK_WINDOW(win));
}

static void on_change_mode(GtkRadioAction* act, GtkRadioAction *cur, FmMainWin* win)
{
    int mode = gtk_radio_action_get_current_value(cur);
    if (win->in_update)
        return;
    fm_standard_view_set_mode(FM_STANDARD_VIEW(win->folder_view), mode);
    fm_tab_page_zoom_refresh(win->current_page);
    update_zoom_buttons(win);
    if (win->current_page->own_config)
        fm_app_config_save_config_for_path(fm_folder_view_get_cwd(win->folder_view),
                                           win->current_page->sort_type,
                                           win->current_page->sort_by, mode,
                                           win->current_page->show_hidden, NULL);
    else
        win->current_page->view_mode = mode;
}

static void on_sort_by(GtkRadioAction* act, GtkRadioAction *cur, FmMainWin* win)
{
    int val = gtk_radio_action_get_current_value(cur);
    FmFolderView *fv = win->folder_view;
#if FM_CHECK_VERSION(1, 0, 2)
    FmFolderModel *model = fm_folder_view_get_model(fv);

    if (model)
        fm_folder_model_set_sort(model, val, FM_SORT_DEFAULT);
#else
    fm_folder_view_sort(fv, -1, val);
#endif
    if(val != (int)win->current_page->sort_by)
    {
        win->current_page->sort_by = val;
        if (win->current_page->own_config)
        {
            fm_app_config_save_config_for_path(fm_folder_view_get_cwd(fv),
                                               win->current_page->sort_type,
                                               val, -1,
                                               win->current_page->show_hidden,
                                               NULL);
        }
        else
        {
            app_config->sort_by = val;
            pcmanfm_save_config(FALSE);
        }
    }
}

#if FM_CHECK_VERSION(1, 0, 2)
static inline void update_sort_type_for_page(FmTabPage *page, FmFolderView *fv, FmSortMode mode)
#else
static inline void update_sort_type_for_page(FmTabPage *page, FmFolderView *fv, guint mode)
#endif
{
    if(mode != page->sort_type)
    {
        page->sort_type = mode;
        if (page->own_config)
        {
            fm_app_config_save_config_for_path(fm_folder_view_get_cwd(fv), mode,
                                               page->sort_by, -1,
                                               page->show_hidden, NULL);
        }
        else
        {
            app_config->sort_type = mode;
            pcmanfm_save_config(FALSE);
        }
    }
}

static void on_sort_type(GtkRadioAction* act, GtkRadioAction *cur, FmMainWin* win)
{
    guint val = gtk_radio_action_get_current_value(cur);
    FmFolderView *fv = win->folder_view;
#if FM_CHECK_VERSION(1, 0, 2)
    FmFolderModel *model = fm_folder_view_get_model(fv);
    FmSortMode mode;

    if (model)
    {
        fm_folder_model_get_sort(model, NULL, &mode);
        mode &= ~FM_SORT_ORDER_MASK;
        mode |= (val == GTK_SORT_ASCENDING) ? FM_SORT_ASCENDING : FM_SORT_DESCENDING;
        fm_folder_model_set_sort(model, -1, mode);
        update_sort_type_for_page(win->current_page, fv, mode);
    }
#else
    fm_folder_view_sort(win->folder_view, val, -1);
    update_sort_type_for_page(win->current_page, fv, val);
#endif
}

#if FM_CHECK_VERSION(1, 2, 0)
static void on_mingle_dirs(GtkToggleAction* act, FmMainWin* win)
{
    FmFolderView *fv = win->folder_view;
    FmFolderModel *model = fm_folder_view_get_model(fv);
    FmSortMode mode;
    gboolean active;

    if (model)
    {
        fm_folder_model_get_sort(model, NULL, &mode);
        active = gtk_toggle_action_get_active(act);
        mode &= ~FM_SORT_NO_FOLDER_FIRST;
        if (active)
            mode |= FM_SORT_NO_FOLDER_FIRST;
        fm_folder_model_set_sort(model, -1, mode);
        update_sort_type_for_page(win->current_page, fv, mode);
    }
}
#endif

#if FM_CHECK_VERSION(1, 0, 2)
static void on_sort_ignore_case(GtkToggleAction* act, FmMainWin* win)
{
    FmFolderView *fv = win->folder_view;
    FmFolderModel *model = fm_folder_view_get_model(fv);
    FmSortMode mode;
    gboolean active;

    if (model)
    {
        fm_folder_model_get_sort(model, NULL, &mode);
        active = gtk_toggle_action_get_active(act);
        mode &= ~FM_SORT_CASE_SENSITIVE;
        if (!active)
            mode |= FM_SORT_CASE_SENSITIVE;
        fm_folder_model_set_sort(model, -1, mode);
        update_sort_type_for_page(win->current_page, fv, mode);
    }
}
#endif

/* View > Marking of the selected file > <strip> / Clear: the selected items */
static void mark_selected_items(FmMainWin* win, guint color)
{
    FmFileInfoList* files = win->folder_view ? fm_folder_view_dup_selected_files(win->folder_view) : NULL;

    if (files)
    {
        fm_folder_marks_set_files(files, color);
        fm_file_info_list_unref(files);
    }
}

static void on_folder_mark_set(GtkMenuItem* item, FmMainWin* win)
{
    mark_selected_items(win, GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(item), "fm-mark-color")));
}

static void on_folder_mark_clear(GtkAction* act, FmMainWin* win)
{
    mark_selected_items(win, 0);
}

/* View > Marking of the selected file > Scrub marks.conf: drop the marks of
 * files that are gone, then say what was done */
static void on_scrub_marks_file(GtkMenuItem* item, FmMainWin* win)
{
    int checked = 0;
    int removed = fm_folder_marks_scrub(&checked);
    char* msg = g_strdup_printf(ngettext("Checked %d mark, removed %d that no longer exists.",
                                         "Checked %d marks, removed %d that no longer exist.", checked),
                                checked, removed);
    GtkWidget* dlg = gtk_message_dialog_new(GTK_WINDOW(win), GTK_DIALOG_DESTROY_WITH_PARENT,
                                            GTK_MESSAGE_INFO, GTK_BUTTONS_OK, "%s", msg);

    gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
    g_free(msg);
}

/* View > Marking of the selected file > Show marks.conf: show the folder of
 * the file in the current tab, with marks.conf selected once it is loaded */
static void on_show_marks_file(GtkMenuItem* item, FmMainWin* win)
{
    FmPath* file = fm_folder_marks_get_file_path();
    FmPath* dir = fm_path_get_parent(file);

    if (win->current_page && dir)
    {
        g_object_set_data_full(G_OBJECT(win->current_page), "fm-select-after-load",
                               fm_path_ref(file), (GDestroyNotify)fm_path_unref);
        fm_main_win_chdir(win, dir);
    }
    fm_path_unref(file);
}

static void on_save_per_folder(GtkToggleAction* act, FmMainWin* win)
{
    gboolean active = gtk_toggle_action_get_active(act);
    FmTabPage *page = win->current_page;
    FmFolderView *fv = win->folder_view;

    if (active)
    {
        if (page->own_config) /* not changed */
            return;
        page->own_config = TRUE;
#if FM_CHECK_VERSION(1, 0, 2)
        page->columns = g_strdupv(app_config->columns);
#endif
        fm_app_config_save_config_for_path(fm_folder_view_get_cwd(fv),
                                           page->sort_type, page->sort_by,
                                           fm_standard_view_get_mode(FM_STANDARD_VIEW(fv)),
#if FM_CHECK_VERSION(1, 0, 2)
                                           page->show_hidden, page->columns);
#else
                                           page->show_hidden, NULL);
#endif
        fm_tab_page_preserve_zoom(page);
    }
    else if (page->own_config) /* attribute removed */
    {
        page->own_config = FALSE;
#if FM_CHECK_VERSION(1, 0, 2)
        g_strfreev(page->columns);
        page->columns = NULL;
#endif
        fm_app_config_clear_config_for_path(fm_folder_view_get_cwd(fv));
        fm_tab_page_zoom_refresh(page); /* back to the general icon size */
        update_zoom_buttons(win);
    }
}

/* check mark of View > Show Places Instead of Directory Tree */
static void update_show_places(FmMainWin* win, int mode)
{
    GtkAction* act = gtk_ui_manager_get_action(win->ui, "/menubar/ViewMenu/ShowPlaces");

    if (act)
        gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act), mode == FM_SP_PLACES);
}

/* View > Show Places Instead of Directory Tree. The mode radio actions stay
 * the state behind it: setting them switches the pane and saves the choice. */
static void on_show_places(GtkToggleAction* act, FmMainWin* win)
{
    gtk_radio_action_set_current_value(win->first_side_pane_mode,
                                       gtk_toggle_action_get_active(act)
                                       ? FM_SP_PLACES : FM_SP_DIR_TREE);
}

static void on_side_pane_mode(GtkRadioAction* act, GtkRadioAction *cur, FmMainWin* win)
{
    FmTabPage* cur_page = win->current_page;
    FmSidePane* sp;
    int val = gtk_radio_action_get_current_value(cur);

    update_show_places(win, val);
    if (cur_page == NULL) /* it can be NULL if we are in FmMainWin setup */
        return;
    sp = fm_tab_page_ensure_side_pane(cur_page);
    if (sp)
        fm_side_pane_set_mode(sp, val);
}

static gboolean on_focus_in(GtkWidget* w, GdkEventFocus* evt)
{
    if(all_wins->data != w)
    {
        all_wins = g_slist_remove(all_wins, w);
        all_wins = g_slist_prepend(all_wins, w);
    }
    return GTK_WIDGET_CLASS(fm_main_win_parent_class)->focus_in_event(w, evt);
}

static void on_new_win(GtkAction* act, FmMainWin* win)
{
    FmPath* path;

    pending_first_tab_flush(win);
    path = fm_tab_page_get_cwd(win->current_page);
    fm_main_win_add_win(win, path);
}

static void on_new_tab(GtkAction* act, FmMainWin* win)
{
    FmPath* path;
    FmPath* fixed = NULL;

    pending_first_tab_flush(win);
    path = fm_tab_page_get_cwd(win->current_page);

    if (fm_fixed_new_tab)
    {
        const char* loc = fm_new_tab_location;

        if (loc && loc[0] && strcmp(loc, "~") != 0)
        {
            char* expanded = g_str_has_prefix(loc, "~/")
                ? g_build_filename(fm_get_home_dir(), loc + 2, NULL)
                : g_strdup(loc);

            /* a fixed folder that is gone falls back to home, not an
             * error tab; URIs (trash:/// and the like) are taken as
             * they are */
            if (expanded[0] != '/' || g_file_test(expanded, G_FILE_TEST_IS_DIR))
                fixed = fm_path_new_for_str(expanded);
            g_free(expanded);
        }
        path = fixed ? fixed : fm_path_get_home();
    }
    fm_main_win_add_tab(win, path);
    if (fixed)
        fm_path_unref(fixed);
    /* FR #1967725: focus location bar for newly created tab */
    gtk_window_set_focus(GTK_WINDOW(win), GTK_WIDGET(win->location));
    /* focusing an entry selects all its text; a new tab is not a
     * request to retype the path, so leave the cursor at the end */
    gtk_editable_select_region(GTK_EDITABLE(win->location), -1, -1);
    if (win->idle_handler)
    {
        /* it will steal focus so cancel it */
        g_source_remove(win->idle_handler);
        win->idle_handler = 0;
    }
}

static void on_close_win(GtkAction* act, FmMainWin* win)
{
    gtk_widget_destroy(GTK_WIDGET(win));
}

static void on_close_tab(GtkAction* act, FmMainWin* win)
{
    GtkNotebook* nb = win->notebook;

    if (pending_first_tab_cancel(win))
    {
        gtk_widget_destroy(GTK_WIDGET(win)); /* it was the only tab */
        return;
    }
    /* remove current page */
    gtk_notebook_remove_page(nb, gtk_notebook_get_current_page(nb));
}


static void on_go(GtkAction* act, FmMainWin* win)
{
    /* fm_main_win_chdir_by_name(win, gtk_entry_get_text(GTK_ENTRY(win->location))); */
    g_signal_emit_by_name(win->location, "activate");
}

static void _update_hist_buttons(FmMainWin* win)
{
    GtkAction* act;
    FmNavHistory *nh = fm_tab_page_get_history(win->current_page);

    act = gtk_ui_manager_get_action(win->ui, "/menubar/GoMenu/Next");
#if FM_CHECK_VERSION(1, 0, 2)
    gtk_action_set_sensitive(act, fm_nav_history_get_cur_index(nh) > 0);
#else
    gtk_action_set_sensitive(act, fm_nav_history_can_forward(nh));
#endif
    act = gtk_ui_manager_get_action(win->ui, "/menubar/GoMenu/Prev");
    gtk_action_set_sensitive(act, fm_nav_history_can_back(nh));
    update_file_menu(win, fm_tab_page_get_cwd(win->current_page));
}

static void on_go_back(GtkAction* act, FmMainWin* win)
{
    pending_first_tab_flush(win);
    fm_tab_page_back(win->current_page);
    _update_hist_buttons(win);
}

static void on_go_forward(GtkAction* act, FmMainWin* win)
{
    pending_first_tab_flush(win);
    fm_tab_page_forward(win->current_page);
    _update_hist_buttons(win);
}

static void on_go_up(GtkAction* act, FmMainWin* win)
{
    FmPath* parent;

    pending_first_tab_flush(win);
    if (go_search_origin(win)) /* in search results, the parent folder
                                * is the folder searched */
        return;
    parent = fm_path_get_parent(fm_tab_page_get_cwd(win->current_page));
    if(parent)
        fm_main_win_chdir( win, parent);
}

static void on_go_home(GtkAction* act, FmMainWin* win)
{
#if FM_CHECK_VERSION(1, 2, 0)
    if (app_config->home_path && app_config->home_path[0])
        fm_main_win_chdir_by_name(win, app_config->home_path);
    else
#endif
        fm_main_win_chdir( win, fm_path_get_home());
}

static void on_go_desktop(GtkAction* act, FmMainWin* win)
{
    fm_main_win_chdir(win, fm_path_get_desktop());
}

static void on_go_trash(GtkAction* act, FmMainWin* win)
{
    fm_main_win_chdir(win, fm_path_get_trash());
}

static void on_go_computer(GtkAction* act, FmMainWin* win)
{
    fm_main_win_chdir_by_name( win, "computer:///");
}

static void on_go_network(GtkAction* act, FmMainWin* win)
{
    fm_main_win_chdir_by_name( win, "network:///");
}

static void on_go_apps(GtkAction* act, FmMainWin* win)
{
    fm_main_win_chdir(win, fm_path_get_apps_menu());
}

static void on_go_connect(GtkAction* act, FmMainWin* win)
{
    open_connect_dialog(GTK_WINDOW(win));
}

void fm_main_win_chdir_by_name(FmMainWin* win, const char* path_str)
{
    FmPath* path = fm_path_new_for_str(path_str);
    fm_main_win_chdir(win, path);
    fm_path_unref(path);
}

void fm_main_win_chdir(FmMainWin* win, FmPath* path)
{
    GtkWidget *current_focus;

    pending_first_tab_flush(win);
    if (!win->current_page)
        return; /* no tab yet and none pending: nothing to navigate */

    /* NOTE: fm_tab_page_chdir() calls fm_side_pane_chdir(), which can
     * trigger on_side_pane_chdir() callback. So we need to block it here. */
    if (win->side_pane)
        g_signal_handlers_block_by_func(win->side_pane, on_side_pane_chdir, win);
    fm_tab_page_chdir(win->current_page, path);
    if (win->side_pane)
        g_signal_handlers_unblock_by_func(win->side_pane, on_side_pane_chdir, win);
    _update_hist_buttons(win);
    update_view_menu(win);
    update_file_menu(win, path);
    /* bug SF#842: if location is focused then set cursor at end of field */
    current_focus = gtk_window_get_focus(GTK_WINDOW(win));
    if (current_focus == (GtkWidget*)win->location)
        gtk_editable_set_position(GTK_EDITABLE(win->location), -1);
}

#if 0
static void close_btn_style_set(GtkWidget *btn, GtkRcStyle *prev, gpointer data)
{
    gint w, h;
    gtk_icon_size_lookup_for_settings(gtk_widget_get_settings(btn), GTK_ICON_SIZE_MENU, &w, &h);
    gtk_widget_set_size_request(btn, w + 2, h + 2);
}
#endif

/* The notebook finds the hovered tab from pointer events on a window of its
 * own. A tab label and its close button lay input windows over that one, so
 * over the label the notebook heard nothing: the hover came late, or stayed
 * after the pointer had gone. Motion reaches the notebook by itself once those
 * widgets ask for it (see tab_label_report_pointer()); entering and leaving are not
 * propagated to parents, so hand those on. */
static gboolean on_tab_label_crossing(GtkWidget* widget, GdkEventCrossing* evt,
                                      gpointer unused)
{
    GtkWidget* notebook = gtk_widget_get_ancestor(widget, GTK_TYPE_NOTEBOOK);

    if (notebook)
        gtk_widget_event(notebook, (GdkEvent*)evt);
    return FALSE;
}

static void tab_label_report_pointer(GtkWidget* w)
{
    gtk_widget_add_events(w, GDK_POINTER_MOTION_MASK
                          | GDK_ENTER_NOTIFY_MASK | GDK_LEAVE_NOTIFY_MASK);
    g_signal_connect(w, "enter-notify-event", G_CALLBACK(on_tab_label_crossing), NULL);
    g_signal_connect(w, "leave-notify-event", G_CALLBACK(on_tab_label_crossing), NULL);
}

/* No location string popup on a tab handle. Libfm sets that
 * tooltip on the label inside the handle and sets it again when
 * the folder changes, and setting a tooltip text turns
 * has-tooltip back on, so turn it back off whenever that
 * happens. */
static void on_tab_tooltip_has_notify(GObject* obj, GParamSpec* pspec,
                                      gpointer data)
{
    (void)pspec;
    (void)data;
    if (gtk_widget_get_has_tooltip(GTK_WIDGET(obj)))
        gtk_widget_set_has_tooltip(GTK_WIDGET(obj), FALSE);
}

static void tab_label_no_tooltip(FmTabLabel* label)
{
    GtkWidget* widgets[] = { GTK_WIDGET(label->label),
                             GTK_WIDGET(label) };
    guint i;

    /* libfm's own query-tooltip handler on the label */
    g_signal_handlers_disconnect_matched(
        label->label, G_SIGNAL_MATCH_ID,
        g_signal_lookup("query-tooltip", GTK_TYPE_WIDGET),
        0, NULL, NULL, NULL);
    for (i = 0; i < G_N_ELEMENTS(widgets); i++)
    {
        g_signal_connect(widgets[i], "notify::has-tooltip",
                         G_CALLBACK(on_tab_tooltip_has_notify), NULL);
        gtk_widget_set_tooltip_text(widgets[i], NULL);
        gtk_widget_set_has_tooltip(widgets[i], FALSE);
    }
}

/* The close button of a tab handle is libfm's, with a bitmap icon
 * from the host theme. Replace it with a plain X, centered in the
 * button: the tab CSS gives every label in a tab the tab label
 * font, this one included, and the fm-tab-close class gives it its
 * tight padding and its hover rectangle (tabs_style_reload()). */
static void tab_close_x_setup(GtkWidget* btn)
{
    GtkWidget* child = gtk_bin_get_child(GTK_BIN(btn));
    GtkWidget* x;

    gtk_style_context_add_class(gtk_widget_get_style_context(btn),
                                "fm-tab-close");
    gtk_widget_set_tooltip_text(btn, NULL); /* no text popup on the X */
    gtk_widget_set_has_tooltip(btn, FALSE);
    /* libfm's style-set handler sizes the button for an icon
     * again on every style change; without it the clear below
     * sticks and the button is as wide as the X */
    g_signal_handlers_disconnect_matched(
        btn, G_SIGNAL_MATCH_ID,
        g_signal_lookup("style-set", GTK_TYPE_WIDGET),
        0, NULL, NULL, NULL);
    gtk_widget_set_size_request(btn, -1, -1);
    gtk_widget_set_hexpand(btn, FALSE);
    /* libfm packs the label with 4px of padding on both sides:
     * none of it, for the label or the button, and no spacing */
    if (GTK_IS_BOX(gtk_widget_get_parent(btn)))
    {
        GtkBox* box = GTK_BOX(gtk_widget_get_parent(btn));
        GList* children = gtk_container_get_children(GTK_CONTAINER(box));
        GList* l;

        gtk_box_set_spacing(box, 0);
        for (l = children; l; l = l->next)
            gtk_box_set_child_packing(box, GTK_WIDGET(l->data),
                                      FALSE, FALSE, 0,
                                      l->data == btn ? GTK_PACK_END
                                                     : GTK_PACK_START);
        g_list_free(children);
    }
    if (child && GTK_IS_LABEL(child)
        && g_strcmp0(gtk_label_get_text(GTK_LABEL(child)), "X") == 0)
        return; /* already done */
    if (child)
        gtk_container_remove(GTK_CONTAINER(btn), child);
    x = gtk_label_new("X");
    gtk_label_set_xalign(GTK_LABEL(x), 0.5);
    gtk_label_set_yalign(GTK_LABEL(x), 0.5);
    gtk_widget_set_halign(x, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(x, GTK_ALIGN_CENTER);
    gtk_container_add(GTK_CONTAINER(btn), x);
    gtk_widget_show(x);
    gtk_button_set_relief(GTK_BUTTON(btn), GTK_RELIEF_NONE);
    gtk_widget_set_focus_on_click(btn, FALSE);
    gtk_widget_set_halign(btn, GTK_ALIGN_END);
    gtk_widget_set_valign(btn, GTK_ALIGN_CENTER);
    /* the box holding the label and this button, whatever it is:
     * no spacing of its own between the string and the X */
    if (GTK_IS_BOX(gtk_widget_get_parent(btn)))
        gtk_box_set_spacing(GTK_BOX(gtk_widget_get_parent(btn)), 0);
}

static gboolean on_tab_label_button_pressed(GtkWidget* tab_label, GdkEventButton* evt, FmTabPage* tab_page)
{
    if(evt->button == 2) /* middle click */
    {
        gtk_widget_destroy(GTK_WIDGET(tab_page));
        return TRUE;
    }
    return FALSE;
}


/* The right hand part of the status bar. Plain text, except for a text that starts with
 * FM_STATUS_MARKUP (the colored "Calculating Size"); nothing to show for NULL or "". */
static void vol_status_set(FmMainWin* win, const char* text)
{
    if (text && *text)
    {
        GtkLabel* label = GTK_LABEL(gtk_bin_get_child(GTK_BIN(win->vol_status)));

        if (g_str_has_prefix(text, FM_STATUS_MARKUP))
            gtk_label_set_markup(label, text);
        else
            gtk_label_set_text(label, text);
        gtk_widget_show(GTK_WIDGET(win->vol_status));
    }
    else
        gtk_widget_hide(GTK_WIDGET(win->vol_status));
}

static void update_statusbar(FmMainWin* win)
{
    FmTabPage* page = win->current_page;
    const char* text;
    if (!page || !app_config->show_statusbar)
        return; /* no tab yet, or don't waste time on it */
    gtk_statusbar_pop(win->statusbar, win->statusbar_ctx);
    text = fm_tab_page_get_status_text(page, FM_STATUS_TEXT_NORMAL);
    if(text)
        gtk_statusbar_push(win->statusbar, win->statusbar_ctx, text);

    gtk_statusbar_pop(win->statusbar, win->statusbar_ctx2);
    text = fm_tab_page_get_status_text(page, FM_STATUS_TEXT_SELECTED_FILES);
    if(text)
        gtk_statusbar_push(win->statusbar, win->statusbar_ctx2, text);

    text = fm_tab_page_get_status_text(page, FM_STATUS_TEXT_FS_INFO);
    vol_status_set(win, text);
}

gint fm_main_win_add_tab(FmMainWin* win, FmPath* path)
{
    FmTabPage* page;

    pending_first_tab_flush(win); /* the first tab stays the first */
    page = fm_tab_page_new(path);
    pcmanfm_timing("add tab: page new done");
    GtkWidget* gpage = GTK_WIDGET(page);
    FmTabLabel* label = page->tab_label;
    FmFolderView* folder_view = fm_tab_page_get_folder_view(page);
    gint ret;

    gtk_paned_set_position(GTK_PANED(page), win_get_splitter_pos(win));

    g_signal_connect(folder_view, "key-press-event", G_CALLBACK(on_view_key_press_event), win);

    tab_close_x_setup(GTK_WIDGET(label->close_btn));
    tab_label_no_tooltip(label); /* no location string popup */
    /* the text centered in the handle, the hover underline being
     * an overlay that reserves no room of its own */
    gtk_label_set_yalign(label->label, 0.5);
    gtk_widget_set_valign(GTK_WIDGET(label->label), GTK_ALIGN_CENTER);
    gtk_widget_set_hexpand(GTK_WIDGET(label->label), FALSE);
    g_signal_connect_swapped(label->close_btn, "clicked", G_CALLBACK(gtk_widget_destroy), page);
    g_signal_connect(label, "button-press-event", G_CALLBACK(on_tab_label_button_pressed), page);
    tab_label_report_pointer(GTK_WIDGET(label));
    tab_label_report_pointer(GTK_WIDGET(label->close_btn)); /* a window of its own, too */

    /* add the tab */
    ret = gtk_notebook_append_page(win->notebook, gpage, GTK_WIDGET(page->tab_label));
    pcmanfm_timing("add tab: appended");
    /* Construct the new page the way the first tab is constructed.
     * Appending to an empty notebook emits switch-page before the
     * page is shown, so on_notebook_switch_page() applies the side
     * pane mode and activates the view while the page is still
     * invisible; the set_current_page() after show_all() then
     * completes the switch. Later tabs never got that first pass:
     * they were shown while not current, and the notebook mapped
     * them before our switch handler ran, so the first paint used
     * a half-applied page until a switch away and back repaired it.
     * This first call only emits the signal: GtkNotebook refuses
     * to switch to an invisible child, so nothing is mapped yet. */
    gtk_widget_show_all(gpage);
    tabs_style_reload(win); /* measure this tab for the height setting */
    pcmanfm_timing("add tab: shown");
    gtk_notebook_set_tab_reorderable(win->notebook, gpage, TRUE);
    gtk_notebook_set_current_page(win->notebook, ret);
    pcmanfm_timing("add tab: current");

    return ret;
}

static gboolean on_window_state_event(GtkWidget *widget, GdkEventWindowState *evt, FmMainWin *win)
{
    if (evt->changed_mask & GDK_WINDOW_STATE_FULLSCREEN)
        win->fullscreen = ((evt->new_window_state & GDK_WINDOW_STATE_FULLSCREEN) != 0);
    return FALSE;
}

/* ---- the first tab, built after the window has been painted ----
 * The shell (menu bar, tool bar, location bar, status bar) is shown and
 * presented first; the tab, with the side pane and the file view, is
 * built from an idle, after the first frame. Anything that needs the
 * tab sooner calls pending_first_tab_flush() and gets it on the spot. */
#define PENDING_FIRST_TAB_KEY "fm-pending-first-tab"

typedef struct
{
    FmMainWin* win;
    FmPath* path;
    guint source; /* the idle, 0 while it is running */
} PendingFirstTab;

static void pending_first_tab_free(PendingFirstTab* pending)
{
    if (pending->source)
        g_source_remove(pending->source);
    fm_path_unref(pending->path);
    g_free(pending);
}

/* build it now; harmless when there is none. The data is stolen first,
 * so the fm_main_win_add_tab() below does not flush it again. */
static void pending_first_tab_flush(FmMainWin* win)
{
    PendingFirstTab* pending = g_object_steal_data(G_OBJECT(win),
                                                   PENDING_FIRST_TAB_KEY);

    if (!pending)
        return;
    if (pending->source)
        g_source_remove(pending->source);
    pending->source = 0;
    fm_tab_page_veil_next(); /* startup veil, if enabled: for every new window */
    fm_main_win_add_tab(win, pending->path);
    pcmanfm_timing("first tab built");
    pending_first_tab_free(pending);
}

static gboolean pending_first_tab_cancel(FmMainWin* win)
{
    PendingFirstTab* pending = g_object_steal_data(G_OBJECT(win),
                                                   PENDING_FIRST_TAB_KEY);

    if (!pending)
        return FALSE;
    if (pending->source)
        g_source_remove(pending->source);
    pending_first_tab_free(pending);
    return TRUE;
}

static gboolean pending_first_tab_idle(gpointer data)
{
    PendingFirstTab* pending = data;

    pending->source = 0; /* this source is running, do not remove it */
    pcmanfm_timing("first tab idle runs");
    if (gtk_widget_in_destruction(GTK_WIDGET(pending->win)))
        pending_first_tab_cancel(pending->win);
    else
        pending_first_tab_flush(pending->win);
    return FALSE;
}

static void on_pending_first_tab_destroy(GtkWidget* widget, FmMainWin* win)
{
    pending_first_tab_cancel(win);
}

static void pending_first_tab_schedule(FmMainWin* win, FmPath* path)
{
    PendingFirstTab* pending = g_new0(PendingFirstTab, 1);

    pending->win = win;
    pending->path = fm_path_ref(path);
    /* the destroy notify is the net for a window that goes away without
     * its "destroy" being seen here; flush/cancel steal the data, so it
     * is not freed twice */
    g_object_set_data_full(G_OBJECT(win), PENDING_FIRST_TAB_KEY, pending,
                           (GDestroyNotify)pending_first_tab_free);
    g_signal_connect(win, "destroy",
                     G_CALLBACK(on_pending_first_tab_destroy), win);
    /* a timeout, not an idle: give the toolbar a frame to paint
     * before the tab layout grabs the main loop */
    pending->source = g_timeout_add(40, pending_first_tab_idle, pending);
}

/* first-frame timing: where in the presented-to-tab-idle gap the
 * shell actually paints. Only the first window counts. */
static gboolean on_first_window_draw(GtkWidget* widget, cairo_t* cr, gpointer data)
{
    static gboolean done = FALSE;

    (void)widget; (void)cr; (void)data;
    if (!done)
    {
        done = TRUE;
        pcmanfm_timing("first window draw done");
    }
    return FALSE;
}

static gboolean on_first_window_draw_begins(GtkWidget* widget, cairo_t* cr, gpointer data)
{
    static gboolean done = FALSE;

    (void)widget; (void)cr; (void)data;
    if (!done)
    {
        done = TRUE;
        pcmanfm_timing("first window draw begins");
    }
    return FALSE;
}

static gboolean on_first_window_map(GtkWidget* widget, GdkEvent* event, gpointer data)
{
    static gboolean done = FALSE;

    (void)widget; (void)event; (void)data;
    if (!done)
    {
        done = TRUE;
        pcmanfm_timing("first window mapped");
    }
    return FALSE;
}

static gboolean on_shell_part_draw_begins(GtkWidget* widget, cairo_t* cr, gpointer data)
{
    (void)cr;
    pcmanfm_timing((const char*)data);
    g_signal_handlers_disconnect_by_func(widget,
        G_CALLBACK(on_shell_part_draw_begins), data);
    g_free(data);
    return FALSE;
}

static gboolean on_shell_part_draw_done(GtkWidget* widget, cairo_t* cr, gpointer data)
{
    (void)cr;
    pcmanfm_timing((const char*)data);
    g_signal_handlers_disconnect_by_func(widget,
        G_CALLBACK(on_shell_part_draw_done), data);
    g_free(data);
    return FALSE;
}

#define FIRST_FRAME_PHASE(name, label) \
    static void name(GdkFrameClock* clock, gpointer data) \
    { \
        static gboolean done = FALSE; \
        (void)clock; (void)data; \
        if (!done) \
        { \
            done = TRUE; \
            pcmanfm_timing(label); \
        } \
    }
FIRST_FRAME_PHASE(on_first_frame_before_paint, "first frame before-paint")
FIRST_FRAME_PHASE(on_first_frame_layout, "first frame layout")
FIRST_FRAME_PHASE(on_first_frame_paint, "first frame paint")
FIRST_FRAME_PHASE(on_first_frame_after_paint, "first frame after-paint")
#undef FIRST_FRAME_PHASE

/* gtk_widget_show_all() on the window, part by part, so the timing
 * says which part of the shell realizes slowly. Same end state. */
static void show_shell_timed(FmMainWin* win)
{
    GtkWidget* vbox = gtk_bin_get_child(GTK_BIN(win));
    GList* children = NULL;
    GList* l;
    int i = 0;

    gtk_widget_show(GTK_WIDGET(win));
    pcmanfm_timing("window shown empty");
    if (!vbox || !GTK_IS_CONTAINER(vbox))
    {
        gtk_widget_show_all(GTK_WIDGET(win));
        return;
    }
    gtk_widget_show(vbox);
    children = gtk_container_get_children(GTK_CONTAINER(vbox));
    for (l = children; l; l = l->next)
    {
        GtkWidget* child = GTK_WIDGET(l->data);
        char* stage = g_strdup_printf("shell part %d (%s) shown",
                                      i++, G_OBJECT_TYPE_NAME(child));

        gtk_widget_show_all(child);
        pcmanfm_timing(stage);
        g_free(stage);
    }
    g_list_free(children);
}

static void toolbar_show_now(FmMainWin* win)
{
    if (!gtk_widget_in_destruction(GTK_WIDGET(win)) && app_config->tb.visible)
    {
        GtkWidget* wrap = gtk_widget_get_ancestor(GTK_WIDGET(win->toolbar),
                                                  GTK_TYPE_SCROLLED_WINDOW);

        if (wrap)
            gtk_widget_set_size_request(wrap, -1, -1);
        gtk_widget_show(GTK_WIDGET(win->toolbar));
        pcmanfm_timing("toolbar shown (deferred)");
    }
}

#define TOOLBAR_TAB_FRAME_KEY "fm-toolbar-tab-frame-pending"

static void on_toolbar_after_tab_paint(GdkFrameClock* clock, gpointer data)
{
    FmMainWin* win = FM_MAIN_WIN(data);

    g_object_set_data(G_OBJECT(win), TOOLBAR_TAB_FRAME_KEY, NULL);
    toolbar_show_now(win);
    /* disconnect last: it drops the ref show_toolbar_idle()
     * transferred, via the closure destroy notify */
    g_signal_handlers_disconnect_by_func(clock,
        G_CALLBACK(on_toolbar_after_tab_paint), data);
}

static gboolean show_toolbar_idle(gpointer data)
{
    FmMainWin* win = FM_MAIN_WIN(data);
    GdkFrameClock* clock;

    /* the tab first, then the toolbar: under load the toolbar
     * paint frame (icon renders) held the main loop for hundreds
     * of ms and the first tab starved behind it. The shell has
     * painted by now, which is all the deferral was for. */
    if (!gtk_widget_in_destruction(GTK_WIDGET(win)))
    {
        pcmanfm_timing("toolbar show flushes first tab first");
        pending_first_tab_flush(win);
    }
    if (g_object_get_data(G_OBJECT(win), TOOLBAR_TAB_FRAME_KEY))
    {
        g_object_unref(win); /* the after-paint handler owns the show */
        return FALSE;
    }
    clock = gtk_widget_get_frame_clock(GTK_WIDGET(win));
    if (clock && !gtk_widget_in_destruction(GTK_WIDGET(win))
        && app_config->tb.visible
        && !gtk_widget_get_visible(GTK_WIDGET(win->toolbar)))
    {
        /* the tab paints in the next frame; showing the toolbar
         * now would put its icon renders in that same frame, and
         * the file view would only present after the last icon.
         * Hold the toolbar until the tab frame has painted. The
         * strip's height is reserved, so nothing shifts. */
        g_object_set_data(G_OBJECT(win), TOOLBAR_TAB_FRAME_KEY,
                          GINT_TO_POINTER(1));
        g_signal_connect_data(clock, "after-paint",
            G_CALLBACK(on_toolbar_after_tab_paint), win,
            (GClosureNotify)g_object_unref, 0);
        pcmanfm_timing("toolbar held until tab frame paints");
        return FALSE; /* the ref went to the handler */
    }
    toolbar_show_now(win);
    g_object_unref(win);
    return FALSE;
}

static void on_toolbar_defer_after_paint(GdkFrameClock* clock, gpointer data)
{
    FmMainWin* win = FM_MAIN_WIN(data);

    g_signal_handlers_disconnect_by_func(clock,
        G_CALLBACK(on_toolbar_defer_after_paint), data);
    /* show it now: the tab is built first, in show_toolbar_idle(),
     * paints in the next frame, and the toolbar follows it */
    show_toolbar_idle(g_object_ref(win));
}

/* main-loop heartbeat: log when the loop goes missing */
static gboolean main_loop_heartbeat(gpointer data)
{
    static gint64 last = 0;
    static int beats = 0;
    gint64 now = g_get_monotonic_time();

    (void)data;
    if (last && now - last > 150000)
    {
        char* stage = g_strdup_printf(
            "main loop heartbeat gap %lld ms",
            (long long)((now - last) / 1000));

        pcmanfm_timing(stage);
        g_free(stage);
    }
    last = now;
    return ++beats < 200;
}

FmMainWin* fm_main_win_add_win(FmMainWin* win, FmPath* path)
{
    GtkAction *act;

    win = fm_main_win_new();
    pcmanfm_timing("window created");
    /* default size from Preferences > Display > Miscellaneous
     * User Interface, for a floating window manager that does
     * not set one itself: window state is not remembered */
    gtk_window_set_default_size(GTK_WINDOW(win),
                                app_config->default_win_width,
                                app_config->default_win_height);
    /* the shell first, with the folder already in the title and the
     * location bar; the tab follows from an idle, after the first frame */
    {
        char* title = fm_path_display_basename(path);

        fm_path_entry_set_path(win->location, path);
        /* setting the path bar emits its "chdir", and there is no tab
         * to navigate yet: the pre-fill is display only */
        g_signal_handlers_block_by_func(win->path_bar, on_path_bar_chdir, win);
        fm_path_bar_set_path(win->path_bar, path);
        g_signal_handlers_unblock_by_func(win->path_bar, on_path_bar_chdir, win);
        if (title)
            gtk_window_set_title(GTK_WINDOW(win), title);
        g_free(title);
    }
    pcmanfm_timing("shell pre-filled");
    g_signal_connect(win, "draw",
                     G_CALLBACK(on_first_window_draw_begins), NULL);
    g_signal_connect_after(win, "draw",
                           G_CALLBACK(on_first_window_draw), NULL);
    g_signal_connect(win, "map-event",
                     G_CALLBACK(on_first_window_map), NULL);
    {
        GtkWidget* vbox = gtk_bin_get_child(GTK_BIN(win));
        GList* children = (vbox && GTK_IS_CONTAINER(vbox))
            ? gtk_container_get_children(GTK_CONTAINER(vbox)) : NULL;
        GList* l;
        int i = 0;

        for (l = children; l; l = l->next, i++)
        {
            GtkWidget* child = GTK_WIDGET(l->data);

            g_signal_connect(child, "draw",
                G_CALLBACK(on_shell_part_draw_begins),
                g_strdup_printf("shell part %d (%s) draw begins",
                                i, G_OBJECT_TYPE_NAME(child)));
            g_signal_connect_after(child, "draw",
                G_CALLBACK(on_shell_part_draw_done),
                g_strdup_printf("shell part %d (%s) draw done",
                                i, G_OBJECT_TYPE_NAME(child)));
        }
        g_list_free(children);
    }
    {
        GList* items = gtk_container_get_children(GTK_CONTAINER(win->toolbar));
        GList* l;
        int i = 0;

        for (l = items; l; l = l->next, i++)
        {
            GtkWidget* item = GTK_WIDGET(l->data);
            const char* name = GTK_IS_TOOL_BUTTON(item)
                ? gtk_tool_button_get_icon_name(GTK_TOOL_BUTTON(item)) : NULL;

            if (!name && GTK_IS_TOOL_BUTTON(item))
                name = gtk_tool_button_get_label(GTK_TOOL_BUTTON(item));
            g_signal_connect(item, "draw",
                G_CALLBACK(on_shell_part_draw_begins),
                g_strdup_printf("toolbar item %d (%s %s) draw begins",
                                i, G_OBJECT_TYPE_NAME(item),
                                name ? name : "-"));
            g_signal_connect_after(item, "draw",
                G_CALLBACK(on_shell_part_draw_done),
                g_strdup_printf("toolbar item %d (%s %s) draw done",
                                i, G_OBJECT_TYPE_NAME(item),
                                name ? name : "-"));
        }
        g_list_free(items);
    }
    show_shell_timed(win);
    {
        GdkFrameClock* clock = gtk_widget_get_frame_clock(GTK_WIDGET(win));

        if (clock)
        {
            g_signal_connect(clock, "before-paint",
                             G_CALLBACK(on_first_frame_before_paint), NULL);
            g_signal_connect(clock, "layout",
                             G_CALLBACK(on_first_frame_layout), NULL);
            g_signal_connect(clock, "paint",
                             G_CALLBACK(on_first_frame_paint), NULL);
            g_signal_connect(clock, "after-paint",
                             G_CALLBACK(on_first_frame_after_paint), NULL);
        }
    }
    pcmanfm_timing("window shown (still without a tab)");
    g_signal_connect(win, "window-state-event", G_CALLBACK(on_window_state_event), win);
    pending_first_tab_schedule(win, path);
    pcmanfm_timing("first tab deferred to an idle");
    gtk_window_present(GTK_WINDOW(win));
    pcmanfm_timing("window presented");
    g_timeout_add(50, main_loop_heartbeat, NULL);
    /* set toolbar visibility and menu toggleables from config */
    act = gtk_ui_manager_get_action(win->ui, "/menubar/ViewMenu/Toolbar/ShowToolbar");
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act), app_config->tb.visible);
    act = gtk_ui_manager_get_action(win->ui, "/menubar/ViewMenu/Toolbar/ToolbarNewWin");
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act), app_config->tb.new_win);
    act = gtk_ui_manager_get_action(win->ui, "/menubar/ViewMenu/Toolbar/ToolbarNewTab");
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act), app_config->tb.new_tab);
    act = gtk_ui_manager_get_action(win->ui, "/menubar/ViewMenu/Toolbar/ToolbarNav");
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act), app_config->tb.nav);
    act = gtk_ui_manager_get_action(win->ui, "/menubar/ViewMenu/Toolbar/ToolbarHome");
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act), app_config->tb.home);
    /* the same for statusbar */
    act = gtk_ui_manager_get_action(win->ui, "/menubar/ViewMenu/ShowStatus");
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act), app_config->show_statusbar);
    gtk_widget_set_visible(GTK_WIDGET(win->statusbar), app_config->show_statusbar);
    /* the same for path bar mode */
    gtk_widget_hide(GTK_WIDGET(win->path_bar));
    act = gtk_ui_manager_get_action(win->ui, "/menubar/ViewMenu/PathMode/PathEntry");
    gtk_radio_action_set_current_value(GTK_RADIO_ACTION(act), app_config->pathbar_mode_buttons);
    if (app_config->tb.visible)
    {
        /* the toolbar icons are the first frame's biggest cost:
         * Adwaita loading and SVG renders. Hide the toolbar now
         * that the config toggles above have had their say, keep
         * the strip's height, show it after the first frame. */
        GtkWidget* wrap = gtk_widget_get_ancestor(GTK_WIDGET(win->toolbar),
                                                  GTK_TYPE_SCROLLED_WINDOW);
        GtkWidget* loc_item = gtk_widget_get_ancestor(GTK_WIDGET(win->location),
                                                      GTK_TYPE_TOOL_ITEM);
        gint min_h = 0, nat_h = 0;
        gint reserve = (fm_toolbar_icon_size > 0 ? fm_toolbar_icon_size : 24) + 8;

        /* reserve height from the location item: measuring the
         * whole toolbar loads the first icon */
        if (loc_item)
        {
            gtk_widget_get_preferred_height(loc_item, &min_h, &nat_h);
            if (nat_h + 4 > reserve)
                reserve = nat_h + 4;
        }
        gtk_widget_hide(GTK_WIDGET(win->toolbar));
        if (wrap)
        {
            /* clip_wrap bound the wrapper's visibility to the
             * toolbar's; undo that half, reserve the height */
            gtk_widget_show(wrap);
            gtk_widget_set_size_request(wrap, -1, reserve);
        }
        {
            GdkFrameClock* clock = gtk_widget_get_frame_clock(GTK_WIDGET(win));

            if (clock)
                g_signal_connect(clock, "after-paint",
                                 G_CALLBACK(on_toolbar_defer_after_paint), win);
            else
                g_timeout_add(10, show_toolbar_idle, g_object_ref(win));
        }
        pcmanfm_timing("toolbar deferred past first frame");
    }
    return win;
}

static void on_open(GtkAction* act, FmMainWin* win)
{
    FmFileInfoList *files = fm_folder_view_dup_selected_files(win->folder_view);
    if(files)
    {
        GList* l = fm_file_info_list_peek_head_link(files);
        if (g_list_length(l) > 0)
            fm_launch_files_simple(GTK_WINDOW(win), NULL, l, pcmanfm_open_folder, NULL);
        fm_file_info_list_unref(files);
    }
}

static void on_link(GtkAction *act, FmMainWin *win)
{
    FmPathList *files = fm_folder_view_dup_selected_file_paths(win->folder_view);
    if (files)
    {
        FmPath *dest = fm_select_folder(GTK_WINDOW(win), NULL);
        if (dest)
        {
            fm_link_files(GTK_WINDOW(win), files, dest);
            fm_path_unref(dest);
        }
        fm_path_list_unref(files);
    }
}

static void on_copy_to(GtkAction* act, FmMainWin* win)
{
    FmPathList* files = fm_folder_view_dup_selected_file_paths(win->folder_view);
    if(files)
    {
        fm_copy_files_to(GTK_WINDOW(win), files);
        fm_path_list_unref(files);
    }
}

static void on_move_to(GtkAction* act, FmMainWin* win)
{
    FmPathList* files = fm_folder_view_dup_selected_file_paths(win->folder_view);
    if(files)
    {
        fm_move_files_to(GTK_WINDOW(win), files);
        fm_path_list_unref(files);
    }
}

static void on_rename(GtkAction* act, FmMainWin* win)
{
    FmPathList* files = fm_folder_view_dup_selected_file_paths(win->folder_view);
    if(files)
    {
        /* with remembering the rename for undo */
        fm_undo_rename(GTK_WINDOW(win), fm_path_list_peek_head(files));
        /* FIXME: is it ok to only rename the first selected file here? */
        fm_path_list_unref(files);
    }
}

static void on_undo(GtkAction* act, FmMainWin* win)
{
    GtkWidget* focus = gtk_window_get_focus(GTK_WINDOW(win));

    /* while a name or path is being typed Ctrl+Z is not meant for the files */
    if (focus && GTK_IS_EDITABLE(focus))
        return;
    fm_undo_last(GTK_WINDOW(win));
}

static void on_trash(GtkAction* act, FmMainWin* win)
{
    FmPathList* files = fm_folder_view_dup_selected_file_paths(win->folder_view);
    if(files)
    {
        if (win_shows_trash(win))
            pcmanfm_restore_files(GTK_WINDOW(win), files);
        else
            pcmanfm_trash_files(GTK_WINDOW(win), files);
        fm_path_list_unref(files);
    }
}

static void on_del(GtkAction* act, FmMainWin* win)
{
    FmPathList* files = fm_folder_view_dup_selected_file_paths(win->folder_view);
    if(files)
    {
        fm_delete_files(GTK_WINDOW(win), files);
        fm_path_list_unref(files);
    }
}

static void on_copy_path(GtkAction* action, FmMainWin* win)
{
    GdkDisplay *dpy = gtk_widget_get_display(GTK_WIDGET(win));
    GtkClipboard *clipboard = gtk_clipboard_get_for_display(dpy, GDK_SELECTION_CLIPBOARD);
    GString *str = g_string_sized_new(128);
    FmPathList *files = fm_folder_view_dup_selected_file_paths(win->folder_view);
    GList *fl;

    for (fl = fm_path_list_peek_head_link(files); fl; fl = fl->next)
    {
        char *path = fm_path_to_str(fl->data);
        if (str->len > 0)
            g_string_append_c(str, '\n');
        g_string_append(str, path);
        g_free(path);
    }
    gtk_clipboard_set_text(clipboard, str->str, str->len);
    g_string_free(str, TRUE);
}

static void on_preference(GtkAction* act, FmMainWin* win)
{
    fm_edit_preference(GTK_WINDOW(win), 0);
}

static void on_add_bookmark(GtkAction* act, FmMainWin* win)
{
    FmPath* cwd = fm_tab_page_get_cwd(win->current_page);
    char* disp_path = fm_path_display_name(cwd, TRUE);
    char* msg = g_strdup_printf(_("Add following folder to bookmarks:\n\'%s\'\nEnter a name for the new bookmark item:"), disp_path);
    char* disp_name = fm_path_display_basename(cwd);
    char* name;
    g_free(disp_path);
    name = fm_get_user_input(GTK_WINDOW(win), _("Add to Bookmarks"), msg, disp_name);
    g_free(disp_name);
    g_free(msg);
    if(name)
    {
        fm_bookmarks_append(win->bookmarks, cwd, name);
        g_free(name);
    }
}

static void on_show_toolbar(GtkToggleAction *action, FmMainWin *win)
{
    gboolean active = gtk_toggle_action_get_active(action);

    app_config->tb.visible = active;
    fm_config_emit_changed(fm_config, "toolsbar");
    pcmanfm_save_config(FALSE);
}

/* toolbar items: NewWin NewTab Prev (Hist) Next Up Home (Location) Go */
static void on_toolbar_new_win(GtkToggleAction *act, FmMainWin *win)
{
    gboolean active = gtk_toggle_action_get_active(act);

    app_config->tb.new_win = active;
    fm_config_emit_changed(fm_config, "toolsbar");
    pcmanfm_save_config(FALSE);
}

static void on_toolbar_new_tab(GtkToggleAction *act, FmMainWin *win)
{
    gboolean active = gtk_toggle_action_get_active(act);

    app_config->tb.new_tab = active;
    fm_config_emit_changed(fm_config, "toolsbar");
    pcmanfm_save_config(FALSE);
}

static void on_toolbar_nav(GtkToggleAction *act, FmMainWin *win)
{
    gboolean active = gtk_toggle_action_get_active(act);

    app_config->tb.nav = active;
    fm_config_emit_changed(fm_config, "toolsbar");
    pcmanfm_save_config(FALSE);
}

static void on_toolbar_home(GtkToggleAction *act, FmMainWin *win)
{
    gboolean active = gtk_toggle_action_get_active(act);

    app_config->tb.home = active;
    fm_config_emit_changed(fm_config, "toolsbar");
    pcmanfm_save_config(FALSE);
}

static void on_location(GtkAction* act, FmMainWin* win)
{
    gtk_widget_grab_focus(GTK_WIDGET(win->location));
    if (app_config->pathbar_mode_buttons)
    {
        gtk_widget_show(GTK_WIDGET(win->location));
        gtk_widget_show(gtk_ui_manager_get_widget(win->ui, "/toolbar/Go"));
        gtk_widget_hide(GTK_WIDGET(win->path_bar));
    }
}

/* Edit > Paste with Auto Rename: the usual paste, but a name that is already taken in the
 * folder is not asked about; the pasted file gets the next free name instead (1.mp3 becomes
 * 1(1).mp3, 1(11).mp3 becomes 1(12).mp3). The work is done in undo.c, which watches
 * libfm's file jobs: it is told that the next copy or move job is meant to rename. */
void fm_auto_rename_arm(void);    /* undo.c */
void fm_auto_rename_disarm(void); /* undo.c */

static void on_paste_auto_rename(GtkAction* act, FmMainWin* win)
{
    FmPath* cwd = win->current_page ? fm_tab_page_get_cwd(win->current_page) : NULL;

    if (!cwd)
        return;
    fm_auto_rename_arm();
    if (!fm_clipboard_paste_files(GTK_WIDGET(win), cwd))
        fm_auto_rename_disarm(); /* nothing was pasted, so no job is going to come */
}

static void bounce_action(GtkAction* act, FmMainWin* win)
{
    GtkWindow *window = GTK_WINDOW(win);
    GtkWidget *current_focus;

    g_debug("bouncing action %s to popup", gtk_action_get_name(act));
    /* save current focus */
    current_focus = gtk_window_get_focus(window);
    /* bug #3615003: if folder view does not have the focus, action will not work */
    gtk_window_set_focus(window, GTK_WIDGET(win->folder_view));
    fm_folder_view_bounce_action(act, win->folder_view);
    /* restore focus back */
    gtk_window_set_focus(window, current_focus);
}

/* Icon size: four levels only. Changing the size rebuilds the view, see
 * fm_tab_page_set_zoom_size(); with preserved folder settings it is stored for
 * the folder only. */
/* the sizes are set in Preferences > Display (fm_zoom_sizes) */

/* the level whose size is the closest one */
static guint zoom_level_for_size(guint size)
{
    guint i, best = 0, best_d = G_MAXUINT;

    for (i = 0; i < 4; i++)
    {
        guint s = (guint)fm_zoom_sizes[i];
        guint d = size > s ? size - s : s - size;

        if (d < best_d)
        {
            best_d = d;
            best = i;
        }
    }
    return best;
}

static void update_zoom_buttons(FmMainWin* win)
{
    GtkToolItem** buttons = g_object_get_data(G_OBJECT(win), "fm-zoom-buttons");
    guint size;

    if (!buttons || !win->current_page)
        return;
    size = fm_tab_page_get_zoom_size(win->current_page);
    if (size == 0)
        return;
    win->in_update = TRUE;
    gtk_toggle_tool_button_set_active(GTK_TOGGLE_TOOL_BUTTON(buttons[zoom_level_for_size(size)]), TRUE);
    win->in_update = FALSE;
}

static void set_zoom_level(FmMainWin* win, guint level)
{
    if (level > 3 || !win->current_page)
        return;
    fm_tab_page_set_zoom_size(win->current_page, (guint)fm_zoom_sizes[level]);
    update_zoom_buttons(win);
}

/* Preferences > Display changed the size of a level: set it, and bring every
 * view that currently shows that level (judged by the old sizes) to the new
 * size right away, so there is no need to click the size button again. */
void fm_main_win_set_zoom_level_size(int level, int new_size)
{
    GPtrArray* todo;
    GSList* l;
    guint i;

    if (level < 0 || level > 3 || fm_zoom_sizes[level] == new_size)
        return;
    todo = g_ptr_array_new();
    for (l = all_wins; l; l = l->next)
    {
        FmMainWin* win = (FmMainWin*)l->data;
        gint n = gtk_notebook_get_n_pages(win->notebook);

        while (n-- > 0)
        {
            FmTabPage* page = FM_TAB_PAGE(gtk_notebook_get_nth_page(win->notebook, n));
            guint size = fm_tab_page_get_zoom_size(page);

            if (size != 0 && zoom_level_for_size(size) == (guint)level)
                g_ptr_array_add(todo, g_object_ref(page));
        }
    }
    fm_zoom_sizes[level] = new_size;
    for (i = 0; i < todo->len; i++)
    {
        FmTabPage* page = g_ptr_array_index(todo, i);

        fm_tab_page_set_zoom_size(page, (guint)new_size);
        g_object_unref(page);
    }
    g_ptr_array_free(todo, TRUE);
    for (l = all_wins; l; l = l->next)
        update_zoom_buttons((FmMainWin*)l->data);
}

static void on_zoom_button_clicked(GtkToolButton* btn, FmMainWin* win)
{
    guint level;

    if (win->in_update)
        return;
    level = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(btn), "fm-zoom-level"));
    if (level <= 3 && win->current_page) /* hide the view while it is rebuilt, then fade it in */
        fm_tab_page_veil_view_change(win->current_page, (guint)fm_zoom_sizes[level]);
    set_zoom_level(win, level);
}

static void step_zoom(FmMainWin* win, int delta)
{
    guint level;

    if (!win->current_page || fm_tab_page_get_zoom_size(win->current_page) == 0)
        return;
    level = zoom_level_for_size(fm_tab_page_get_zoom_size(win->current_page));
    if (delta < 0 && level > 0)
        set_zoom_level(win, level - 1);
    else if (delta > 0 && level < 3)
        set_zoom_level(win, level + 1);
}

static void on_size_decrement(GtkAction *act, FmMainWin *win)
{
    step_zoom(win, -1);
}

static void on_size_increment(GtkAction *act, FmMainWin *win)
{
    step_zoom(win, 1);
}

static void on_size_default(GtkAction *act, FmMainWin *win)
{
    set_zoom_level(win, 1);
}

/* This callback is only connected to folder view of current active tab page. */
static void on_folder_view_clicked(FmFolderView* fv, FmFolderViewClickType type, FmFileInfo* fi, FmMainWin* win)
{
    if (type == FM_FV_CONTEXT_MENU)
    {
        ctx_popup_restore(G_OBJECT(fv)); /* libfm is done with it, see ctx_press_hook() */
        if (!fm_classic_context_menu && g_object_get_data(G_OBJECT(win), CTX_MENU_KEY))
            ctx_menu_show(win, fv, fi);
        return;
    }
    if(fv != win->folder_view)
        return;

    switch(type)
    {
    case FM_FV_ACTIVATED: /* file activated */
        break; /* handled by FmFolderView */
    case FM_FV_CONTEXT_MENU:
        break; /* handled by FmFolderView */
    case FM_FV_MIDDLE_CLICK:
        if(fi && fm_file_info_is_dir(fi))
            fm_main_win_add_tab(win, fm_file_info_get_path(fi));
        break;
    case FM_FV_CLICK_NONE: ;
    }
}

/* This callback is only connected to current active tab page. */
static void on_tab_page_status_text(FmTabPage* page, guint type, const char* status_text, FmMainWin* win)
{
    if(page != win->current_page)
        return;
    if (!app_config->show_statusbar)
        return;

    switch(type)
    {
    case FM_STATUS_TEXT_NORMAL:
        gtk_statusbar_pop(win->statusbar, win->statusbar_ctx);
        if(status_text)
            gtk_statusbar_push(win->statusbar, win->statusbar_ctx, status_text);
        else
            break; /* no updates are required */
        if (fm_folder_view_get_n_selected_files(win->folder_view) == 0)
            break;
        /* otherwise put selection info on statusbar, continue with update */
        status_text = fm_tab_page_get_status_text(page, FM_STATUS_TEXT_SELECTED_FILES);
    case FM_STATUS_TEXT_SELECTED_FILES:
        gtk_statusbar_pop(win->statusbar, win->statusbar_ctx2);
        if(status_text)
            gtk_statusbar_push(win->statusbar, win->statusbar_ctx2, status_text);
        break;
    case FM_STATUS_TEXT_FS_INFO:
        vol_status_set(win, status_text);
        break;
    }
}

static void on_tab_page_chdir(FmTabPage* page, FmPath* path, FmMainWin* win)
{
    if(page != win->current_page)
        return;

    fm_path_entry_set_path(win->location, path);
    fm_path_bar_set_path(win->path_bar, path);
    gtk_window_set_title(GTK_WINDOW(win), fm_tab_page_get_title(page));
    update_zoom_buttons(win);
}

static void on_tab_page_got_focus(FmTabPage* page, FmMainWin* win)
{
    int n = gtk_notebook_page_num(win->notebook, GTK_WIDGET(page));
    /* sometimes views receive focus while they are in rendering process
       therefore click on tab will not always work as expected because it
       is reset in this callback, the trick is if notebook is in update
       process then focus change is pending (see on_notebook_switch_page()
       for details) therefore we can check that and do nothing */
    if (n >= 0 && win->idle_handler == 0) /* don't change page if it is pending */
        gtk_notebook_set_current_page(win->notebook, n);
}

/* this callback may be called only after tab page is added */
static void on_tab_page_loaded(FmTabPage *page, FmMainWin *win)
{
    FmFolderView *folder_view = fm_tab_page_get_folder_view(page);

    /* update folder popup */
    fm_folder_view_set_active(folder_view, FALSE);
    fm_folder_view_add_popup(folder_view, GTK_WINDOW(win), NULL);
    fm_folder_view_set_active(folder_view, (page == win->current_page));
}

#if FM_CHECK_VERSION(1, 0, 2)
static void on_folder_view_filter_changed(FmFolderView* fv, FmMainWin* win)
{
    GtkAction* act;
    gboolean active;

    if (fv != win->folder_view)
        return;

    active = fm_folder_view_get_show_hidden(fv);

    act = gtk_ui_manager_get_action(win->ui, "/menubar/ViewMenu/ShowHidden");
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act), active);
    if(active != win->current_page->show_hidden)
    {
        win->current_page->show_hidden = active;
        if (win->current_page->own_config)
        {
            fm_app_config_save_config_for_path(fm_folder_view_get_cwd(fv),
                                               win->current_page->sort_type,
                                               win->current_page->sort_by, -1,
                                               active, NULL);
        }
        else
        {
            app_config->show_hidden = active;
            pcmanfm_save_config(FALSE);
        }
    }
}
#endif

static inline FmTabPage *_find_tab_page(FmMainWin *win, FmFolderView *fv)
{
    FmTabPage *page;
    gint n;

    for (n = gtk_notebook_get_n_pages(win->notebook); n > 0; )
    {
        page = FM_TAB_PAGE(gtk_notebook_get_nth_page(win->notebook, --n));
        if (fv == fm_tab_page_get_folder_view(page))
            return page;
    }
    return NULL;
}

static void on_notebook_switch_page(GtkNotebook* nb, gpointer* new_page, guint num, FmMainWin* win)
{
    GtkWidget* sw_page = gtk_notebook_get_nth_page(nb, num);
    FmTabPage* page;
    FmFolderView *old_view = NULL, *passive_view = NULL;

    g_return_if_fail(FM_IS_TAB_PAGE(sw_page));
    page = (FmTabPage*)sw_page;
    /* deactivate gestures from old view first */
    if(win->folder_view)
    {
        fm_folder_view_set_active(win->folder_view, FALSE);
        g_object_unref(win->folder_view);
    }

    /* remember old views for checks below */
    if (win->current_page)
    {
        passive_view = fm_tab_page_get_passive_view(win->current_page);
        old_view = fm_tab_page_get_folder_view(win->current_page);
    }

    /* connect to the new active page */
    win->current_page = page;
    win->folder_view = fm_tab_page_get_folder_view(page);
    if(win->folder_view)
        g_object_ref(win->folder_view);
    win->nav_history = fm_tab_page_get_history(page);
    win->side_pane = fm_tab_page_get_side_pane(page);

    /* set active and passive panes */
    if (win->enable_passive_view && passive_view)
    {
        FmTabPage *psv_page;

        if (win->folder_view == passive_view)
        {
            /* we moved to other pane so we have to set passive_view_on_right */
            win->passive_view_on_right = win->passive_view_on_right ? FALSE : TRUE;
            passive_view = old_view;
        }
        /* now set it */
        fm_tab_page_set_passive_view(page, passive_view, win->passive_view_on_right);
        /* FIXME: log errors */
        /* ok, passive view was just changed, we have to update the button */
        psv_page = _find_tab_page(win, passive_view);
        if (psv_page)
            gtk_widget_set_state(GTK_WIDGET(psv_page->tab_label), GTK_STATE_SELECTED);
    }
    else
    {
        /* FIXME: log errors */
        fm_tab_page_take_view_back(page);
    }

    /* reactivate gestures */
    fm_folder_view_set_active(win->folder_view, TRUE);
    g_debug("reactivated gestures to page %u", num);
    /* update Cut/Copy/Del status */
    on_folder_view_sel_changed(win->folder_view,
                               fm_folder_view_get_n_selected_files(win->folder_view),
                               win);
    _update_hist_buttons(win);
#if FM_CHECK_VERSION(1, 0, 2)
    on_folder_view_filter_changed(win->folder_view, win);
#endif

    /* update side pane state; it may not be built yet, then the
     * placeholder and side_pane_build() apply the same state */
    if (win->side_pane)
    {
        if(app_config->side_pane_mode & FM_SP_HIDE) /* hidden */
        {
            gtk_widget_hide(GTK_WIDGET(win->side_pane));
        }
        else
        {
            fm_side_pane_set_mode(win->side_pane,
                                  (app_config->side_pane_mode & FM_SP_MODE_MASK));
            gtk_widget_show_all(GTK_WIDGET(win->side_pane));
        }
    }
    update_show_places(win, app_config->side_pane_mode & FM_SP_MODE_MASK);

    fm_path_entry_set_path(win->location, fm_tab_page_get_cwd(page));
    fm_path_bar_set_path(win->path_bar, fm_tab_page_get_cwd(page));
    gtk_window_set_title((GtkWindow*)win, fm_tab_page_get_title(page));

    update_sort_menu(win);
    update_view_menu(win);
    update_zoom_buttons(win);
    update_file_menu(win, fm_tab_page_get_cwd(page));
    update_statusbar(win);

    if(win->idle_handler == 0)
        win->idle_handler = gdk_threads_add_idle_full(G_PRIORITY_LOW,
                                                      idle_focus_view, win, NULL);
}

/* the tab's side pane is built after its file view has painted;
 * connect to it when it arrives */
static void on_tab_page_side_pane_built(FmTabPage* tab_page, FmMainWin* win)
{
    if (!tab_page->side_pane)
        return;
    g_signal_connect(tab_page->side_pane, "draw",
        G_CALLBACK(on_shell_part_draw_begins),
        g_strdup("side pane draw begins"));
    g_signal_connect_after(tab_page->side_pane, "draw",
        G_CALLBACK(on_shell_part_draw_done),
        g_strdup("side pane draw done"));
    g_signal_connect(tab_page->side_pane, "mode-changed",
                     G_CALLBACK(on_side_pane_mode_changed), win);
    g_signal_connect(tab_page->side_pane, "chdir",
                     G_CALLBACK(on_side_pane_chdir), win);
    if (tab_page == win->current_page)
        win->side_pane = tab_page->side_pane;
}

static void on_notebook_page_added(GtkNotebook* nb, GtkWidget* page, guint num, FmMainWin* win)
{
    FmTabPage* tab_page = FM_TAB_PAGE(page);

    g_signal_connect(tab_page, "notify::position",
                     G_CALLBACK(on_tab_page_splitter_pos_changed), win);
    g_signal_connect_after(tab_page, "size-allocate",
                           G_CALLBACK(on_tab_page_size_allocate), NULL);
    g_signal_connect(tab_page, "chdir",
                     G_CALLBACK(on_tab_page_chdir), win);
    g_signal_connect(tab_page, "status",
                     G_CALLBACK(on_tab_page_status_text), win);
    g_signal_connect(tab_page, "got-focus",
                     G_CALLBACK(on_tab_page_got_focus), win);
    g_signal_connect(tab_page, "loaded",
                     G_CALLBACK(on_tab_page_loaded), win);
    /* FIXME: remove direct access */
    g_signal_connect(tab_page->folder_view, "sort-changed",
                     G_CALLBACK(on_folder_view_sort_changed), win);
    g_signal_connect(tab_page->folder_view, "sel-changed",
                     G_CALLBACK(on_folder_view_sel_changed), win);
#if FM_CHECK_VERSION(1, 0, 2)
    /* connect to "filter-changed" to get ShowHidden state */
    g_signal_connect(tab_page->folder_view, "filter-changed",
                     G_CALLBACK(on_folder_view_filter_changed), win);
#endif
    g_signal_connect(tab_page->folder_view, "clicked",
                     G_CALLBACK(on_folder_view_clicked), win);
    g_signal_connect(tab_page, "draw",
        G_CALLBACK(on_shell_part_draw_begins),
        g_strdup("tab page draw begins"));
    g_signal_connect_after(tab_page, "draw",
        G_CALLBACK(on_shell_part_draw_done),
        g_strdup("tab page draw done"));
    g_signal_connect(tab_page->folder_view, "draw",
        G_CALLBACK(on_shell_part_draw_begins),
        g_strdup("folder view draw begins"));
    g_signal_connect_after(tab_page->folder_view, "draw",
        G_CALLBACK(on_shell_part_draw_done),
        g_strdup("folder view draw done"));
    if (tab_page->side_pane)
    {
        g_signal_connect(tab_page->side_pane, "mode-changed",
                         G_CALLBACK(on_side_pane_mode_changed), win);
        g_signal_connect(tab_page->side_pane, "chdir",
                         G_CALLBACK(on_side_pane_chdir), win);
    }
    g_signal_connect(tab_page, "side-pane-built",
                     G_CALLBACK(on_tab_page_side_pane_built), win);

    /* create folder popup and apply shortcuts from it */
    fm_folder_view_add_popup(tab_page->folder_view, GTK_WINDOW(win), NULL);
    /* disable it yet - it will be enabled in on_notebook_switch_page() */
    fm_folder_view_set_active(tab_page->folder_view, FALSE);

    if(gtk_notebook_get_n_pages(nb) > 1
       || app_config->always_show_tabs)
        gtk_notebook_set_show_tabs(nb, TRUE);
    else
        gtk_notebook_set_show_tabs(nb, FALSE);
}


static void on_notebook_page_removed(GtkNotebook* nb, GtkWidget* page, guint num, FmMainWin* win)
{
    FmTabPage* tab_page = FM_TAB_PAGE(page);
    FmFolderView* folder_view = fm_tab_page_get_folder_view(tab_page);
    GtkAction* act;

    g_debug("FmMainWin[%p]: removed page %u[%p](view=%p); %u pages left", win,
            num, page, folder_view, gtk_notebook_get_n_pages(nb));
    /* disconnect from previous active page */
    g_signal_handlers_disconnect_by_func(tab_page,
                                         on_tab_page_splitter_pos_changed, win);
    g_signal_handlers_disconnect_by_func(tab_page,
                                         on_tab_page_size_allocate, NULL);
    g_signal_handlers_disconnect_by_func(tab_page,
                                         on_tab_page_chdir, win);
    g_signal_handlers_disconnect_by_func(tab_page,
                                         on_tab_page_status_text, win);
    g_signal_handlers_disconnect_by_func(tab_page,
                                         on_tab_page_got_focus, win);
    g_signal_handlers_disconnect_by_func(tab_page,
                                         on_tab_page_loaded, win);
    if(folder_view)
    {
        g_signal_handlers_disconnect_by_func(folder_view,
                                             on_view_key_press_event, win);
        g_signal_handlers_disconnect_by_func(folder_view,
                                             on_folder_view_sort_changed, win);
        g_signal_handlers_disconnect_by_func(folder_view,
                                             on_folder_view_sel_changed, win);
#if FM_CHECK_VERSION(1, 0, 2)
        g_signal_handlers_disconnect_by_func(folder_view,
                                             on_folder_view_filter_changed, win);
#endif
        g_signal_handlers_disconnect_by_func(folder_view,
                                             on_folder_view_clicked, win);
        /* update menu if passive pane was removed */
        if (win->current_page && win->enable_passive_view &&
            fm_tab_page_get_passive_view(win->current_page) == folder_view)
        {
            win->enable_passive_view = FALSE;
            act = gtk_ui_manager_get_action(win->ui, "/menubar/ViewMenu/DualPane");
            gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act), FALSE);
        }
    }
    g_signal_handlers_disconnect_by_func(tab_page,
                                         on_tab_page_side_pane_built, win);
    if (tab_page->side_pane)
    {
        g_signal_handlers_disconnect_by_func(tab_page->side_pane,
                                             on_side_pane_mode_changed, win);
        g_signal_handlers_disconnect_by_func(tab_page->side_pane,
                                             on_side_pane_chdir, win);
    }

    if(tab_page == win->current_page)
    {
        win->current_page = NULL;
        if (win->folder_view)
            g_object_unref(win->folder_view);
        win->folder_view = NULL;
        win->nav_history = NULL;
        win->side_pane = NULL;
    }

    if(gtk_notebook_get_n_pages(nb) > 1 || app_config->always_show_tabs)
        gtk_notebook_set_show_tabs(nb, TRUE);
    else
        gtk_notebook_set_show_tabs(nb, FALSE);

    /* all notebook pages are removed, let's destroy the main window */
    if(gtk_notebook_get_n_pages(nb) == 0)
        gtk_widget_destroy(GTK_WIDGET(win));
}

FmMainWin* fm_main_win_get_last_active(void)
{
    return all_wins ? (FmMainWin*)all_wins->data : NULL;
}

void fm_main_win_open_in_last_active(FmPath* path)
{
    FmMainWin* win = fm_main_win_get_last_active();
    if(!win)
        win = fm_main_win_add_win(NULL, path);
    else
        fm_main_win_add_tab(win, path);
    gtk_window_present(GTK_WINDOW(win));
}

static void switch_to_next_tab(FmMainWin* win)
{
    int n = gtk_notebook_get_current_page(win->notebook);
    if(n < gtk_notebook_get_n_pages(win->notebook) - 1)
        ++n;
    else
        n = 0;
    gtk_notebook_set_current_page(win->notebook, n);
}

static void switch_to_prev_tab(FmMainWin* win)
{
    int n = gtk_notebook_get_current_page(win->notebook);
    if(n > 0)
        --n;
    else
        n = gtk_notebook_get_n_pages(win->notebook) - 1;
    gtk_notebook_set_current_page(win->notebook, n);
}

static gboolean on_key_press_event(GtkWidget* w, GdkEventKey* evt)
{
    FmMainWin* win = FM_MAIN_WIN(w);
    int modifier = evt->state & gtk_accelerator_get_default_mod_mask();

    /* Delete = move to trash via GIO, Shift+Delete = delete permanently.
       Handled here (before the view sees the key) so libfm's own trash
       code is bypassed. Not when typing in an entry (location bar, rename). */
    if ((evt->keyval == GDK_KEY_Delete || evt->keyval == GDK_KEY_KP_Delete)
        && (modifier == 0 || modifier == GDK_SHIFT_MASK)
        && win->folder_view
        && fm_folder_view_get_n_selected_files(win->folder_view) > 0)
    {
        GtkWidget* focus = gtk_window_get_focus(GTK_WINDOW(w));

        if (focus && !GTK_IS_EDITABLE(focus)
            && gtk_widget_is_ancestor(focus, GTK_WIDGET(win->folder_view)))
        {
            if (modifier == GDK_SHIFT_MASK || win_shows_trash(win)) /* in the trash: delete for good */
                on_del(NULL, win);
            else
                on_trash(NULL, win);
            return TRUE;
        }
    }

    if(modifier == GDK_MOD1_MASK) /* Alt */
    {
        if(evt->keyval >= '0' && evt->keyval <= '9') /* Alt + 0 ~ 9, nth tab */
        {
            int n;
            if(evt->keyval == '0')
                n = 9;
            else
                n = evt->keyval - '1';
            gtk_notebook_set_current_page(win->notebook, n);
            return TRUE;
        }
    }
    else if(modifier == GDK_CONTROL_MASK) /* Ctrl */
    {
        if(evt->keyval == GDK_KEY_Tab
         || evt->keyval == GDK_KEY_ISO_Left_Tab
         || evt->keyval == GDK_KEY_Page_Down) /* Ctrl + Tab or PageDown, next tab */
        {
            switch_to_next_tab(win);
            return TRUE;
        }
        else if(evt->keyval == GDK_KEY_Page_Up)
        {
            switch_to_prev_tab(win);
            return TRUE;
        }
    }
    else if(modifier == (GDK_CONTROL_MASK|GDK_SHIFT_MASK)) /* Ctrl + Shift */
    {
        if(evt->keyval == GDK_KEY_Tab
         || evt->keyval == GDK_KEY_ISO_Left_Tab) /* Ctrl + Shift + Tab or PageUp, previous tab */
        {
            switch_to_prev_tab(win);
            return TRUE;
        }
    }
    else if(evt->keyval == '/' || evt->keyval == '~')
    {
        if (!gtk_widget_is_focus(GTK_WIDGET(win->location)))
        {
            gtk_widget_grab_focus(GTK_WIDGET(win->location));
            char path[] = {evt->keyval, 0};
            gtk_entry_set_text(GTK_ENTRY(win->location), path);
            gtk_editable_set_position(GTK_EDITABLE(win->location), -1);
            return TRUE;
        }
    }
    else if(evt->keyval == GDK_KEY_Escape)
    {
        if (gtk_widget_is_focus(GTK_WIDGET(win->location)))
        {
            gtk_widget_grab_focus(GTK_WIDGET(win->folder_view));
            fm_path_entry_set_path(win->location,
                                   fm_tab_page_get_cwd(win->current_page));
            fm_path_bar_set_path(win->path_bar,
                                 fm_tab_page_get_cwd(win->current_page));
            return TRUE;
        }
    }
    return GTK_WIDGET_CLASS(fm_main_win_parent_class)->key_press_event(w, evt);
}

static gboolean on_button_press_event(GtkWidget* w, GdkEventButton* evt)
{
    FmMainWin* win = FM_MAIN_WIN(w);
    GtkAction* act;

    if(evt->button == 8) /* back */
    {
        act = gtk_ui_manager_get_action(win->ui, "/Prev2");
        gtk_action_activate(act);
    }
    else if(evt->button == 9) /* forward */
    {
        act = gtk_ui_manager_get_action(win->ui, "/Next2");
        gtk_action_activate(act);
    }
    if(GTK_WIDGET_CLASS(fm_main_win_parent_class)->button_press_event)
        return GTK_WIDGET_CLASS(fm_main_win_parent_class)->button_press_event(w, evt);
    else
        return FALSE;
}

static gboolean on_scroll_event(GtkWidget* w, GdkEventScroll* evt)
{
    int modifier = evt->state & gtk_accelerator_get_default_mod_mask();

    /* Ctrl+wheel used to zoom; the icon size has its own buttons now, so
       the wheel with Ctrl held does nothing */
    if (modifier == GDK_CONTROL_MASK)
        return TRUE;
    if(GTK_WIDGET_CLASS(fm_main_win_parent_class)->scroll_event)
        return GTK_WIDGET_CLASS(fm_main_win_parent_class)->scroll_event(w, evt);
    else
        return FALSE;
}

static void on_reload(GtkAction* act, FmMainWin* win)
{
    FmTabPage* page;

    pending_first_tab_flush(win);
    page = win->current_page;
    fm_tab_page_reload(page);
}

#if FM_CHECK_VERSION(1, 0, 2)
static void on_filter(GtkAction* act, FmMainWin* win)
{
    FmTabPage *page;

    pending_first_tab_flush(win);
    page = win->current_page;
    const char *old_filter = page->filter_pattern ? page->filter_pattern : "*";
    char *new_filter;

    new_filter = fm_get_user_input(GTK_WINDOW(win), _("Select filter"),
                                   _("Choose a new shell pattern to show files:"),
                                   old_filter);
    if (!new_filter) /* cancelled */
        return;
    if (strcmp(new_filter, "*"))
        fm_tab_page_set_filter_pattern(page, new_filter);
    else
        fm_tab_page_set_filter_pattern(page, NULL);
    g_free(new_filter);
    gtk_window_set_title(GTK_WINDOW(win), fm_tab_page_get_title(page));
}
#endif

static void on_show_side_pane(GtkToggleAction* act, FmMainWin* win)
{
    gboolean active;

    active = gtk_toggle_action_get_active(act);
    if (win->current_page)
        win->side_pane = fm_tab_page_ensure_side_pane(win->current_page);
    if(active)
    {
        app_config->side_pane_mode &= ~FM_SP_HIDE;
        if (win->side_pane)
            gtk_widget_show_all(GTK_WIDGET(win->side_pane));
    }
    else
    {
        app_config->side_pane_mode |= FM_SP_HIDE;
        if (win->side_pane)
            gtk_widget_hide(GTK_WIDGET(win->side_pane));
    }
    /* FIXME: propagate the event to other windows? */
    pcmanfm_save_config(FALSE);
}

static void on_dual_pane(GtkToggleAction* act, FmMainWin* win)
{
    gboolean active;
    int num;
    FmFolderView *fv;
    GtkWidget *page;

    active = gtk_toggle_action_get_active(act);
    /* g_debug("on_dual_pane: %d", active); */
    if (active && !win->enable_passive_view)
    {
        num = gtk_notebook_get_n_pages(win->notebook);
        if (num < 2) /* single page yet */
        {
            win->passive_view_on_right = FALSE;
            num = fm_main_win_add_tab(win, fm_tab_page_get_cwd(win->current_page));
            g_debug("on_dual_pane: added duplicate of the single page");
            page = gtk_notebook_get_nth_page(win->notebook, 0);
        }
        else if (gtk_notebook_get_current_page(win->notebook) < num - 1)
        {
            /* there is a page on right */
            win->passive_view_on_right = TRUE;
            num = gtk_notebook_get_current_page(win->notebook) + 1;
            g_debug("on_dual_pane: adding passive page %d to right pane", num);
            page = gtk_notebook_get_nth_page(win->notebook, num);
        }
        else
        {
            /* it is the most right page */
            win->passive_view_on_right = FALSE;
            g_debug("on_dual_pane: adding passive page %d to left pane", num - 2);
            page = gtk_notebook_get_nth_page(win->notebook, num - 2);
        }
        fv = fm_tab_page_get_folder_view(FM_TAB_PAGE(page));
        fm_tab_page_set_passive_view(win->current_page, fv,
                                     win->passive_view_on_right);
        /* ok, passive view was just changed, we have to update the button */
        gtk_widget_set_state(GTK_WIDGET(FM_TAB_PAGE(page)->tab_label), GTK_STATE_SELECTED);
        win->enable_passive_view = TRUE;
    }
    else if (!active && win->enable_passive_view)
    {
        /* take passive pane back to the tab page */
        fv = fm_tab_page_get_passive_view(win->current_page);
        if (fv)
        {
            FmTabPage *tp = _find_tab_page(win, fv);
            if (tp)
            {
                fm_tab_page_take_view_back(tp);
                gtk_widget_set_state(GTK_WIDGET(FM_TAB_PAGE(tp)->tab_label), GTK_STATE_ACTIVE);
            }
        }
        win->enable_passive_view = FALSE;
    }
}

static void on_show_status(GtkToggleAction *action, FmMainWin *win)
{
    gboolean active;

    active = gtk_toggle_action_get_active(action);
    if (active != app_config->show_statusbar)
    {
        app_config->show_statusbar = active;
        fm_config_emit_changed(fm_config, "statusbar");
        pcmanfm_save_config(FALSE);
    }
}
