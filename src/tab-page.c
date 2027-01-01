//      fm-tab-page.c
//
//      Copyright 2011 Hong Jen Yee (PCMan) <pcman.tw@gmail.com>
//      Copyright 2012-2015 Andriy Grytsenko (LStranger) <andrej@rep.kiev.ua>
//      Copyright 2020,2024 Ingo Brückl
//
//      This program is free software; you can redistribute it and/or modify
//      it under the terms of the GNU General Public License as published by
//      the Free Software Foundation; either version 2 of the License, or
//      (at your option) any later version.
//
//      This program is distributed in the hope that it will be useful,
//      but WITHOUT ANY WARRANTY; without even the implied warranty of
//      MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
//      GNU General Public License for more details.
//
//      You should have received a copy of the GNU General Public License
//      along with this program; if not, write to the Free Software
//      Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston,
//      MA 02110-1301, USA.

#ifdef HAVE_CONFIG_H
# include <config.h>
#endif

#include <libfm/fm-gtk.h>
#include <glib/gi18n.h>

#include "pcmanfm.h"
#include "app-config.h"
#include "main-win.h"
#include "tab-page.h"
#include "undo.h"
#include "folder-marks.h"

#include "gseal-gtk-compat.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <fnmatch.h>
#include <dlfcn.h>
#include <errno.h>
#include <glib/gstdio.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef GDK_WINDOWING_X11
#include <gdk/gdkx.h>
#endif

#define SIDE_FONT_DEFAULT_SIZE 7 /* pt; used while no side pane font is set */

extern gint fm_zoom_sizes[4]; /* app-config.c: icon sizes of the S / M / XL / XXL buttons */
extern gint fm_side_pane_padding; /* app-config.c: extra row padding of the side pane, 0..50 */
extern void pcmanfm_timing(const char* stage); /* pcmanfm.c: PCMANFM_DEBUG_TIMING=1 */

/* Additional entries for FmFileMenu popup */
/* it is also used for FmSidePane context menu popup */
static const char folder_menu_xml[]=
"<popup>"
  "<placeholder name='ph1'>"
    "<menuitem action='NewTab'/>"
    "<menuitem action='NewWin'/>"
    "<menuitem action='Term'/>"
    /* "<menuitem action='Search'/>" */
  "</placeholder>"
"</popup>";

static void on_open_in_new_tab(GtkAction* act, FmMainWin* win);
static void on_open_in_new_win(GtkAction* act, FmMainWin* win);
static void on_open_folder_in_terminal(GtkAction* act, FmMainWin* win);

/* Action entries for popup menu entries above */
static GtkActionEntry folder_menu_actions[]=
{
    {"NewTab", "tab-new", N_("Open in New T_ab"), NULL, NULL, G_CALLBACK(on_open_in_new_tab)},
    {"NewWin", GTK_STOCK_NEW, N_("Open in New Win_dow"), NULL, NULL, G_CALLBACK(on_open_in_new_win)},
    {"Search", GTK_STOCK_FIND, NULL, NULL, NULL, NULL},
    {"Term", "utilities-terminal", N_("Open in Termina_l"), NULL, NULL, G_CALLBACK(on_open_folder_in_terminal)},
};

#define GET_MAIN_WIN(page)   FM_MAIN_WIN(gtk_widget_get_toplevel(GTK_WIDGET(page)))

enum {
    CHDIR,
    OPEN_DIR,
    STATUS,
    GOT_FOCUS,
    LOADED,
    SIDE_PANE_BUILT,
    N_SIGNALS
};

static guint signals[N_SIGNALS];

static void fm_tab_page_finalize(GObject *object);
static void fm_tab_page_chdir_without_history(FmTabPage* page, FmPath* path);
static void on_folder_fs_info(FmFolder* folder, FmTabPage* page);
static void on_folder_start_loading(FmFolder* folder, FmTabPage* page);
static void on_folder_finish_loading(FmFolder* folder, FmTabPage* page);
static void on_folder_removed(FmFolder* folder, FmTabPage* page);
static void on_folder_unmount(FmFolder* folder, FmTabPage* page);
static gboolean side_unmount_land(FmFolder* folder, FmTabPage* page);
static void on_side_places_item_popup(GtkTreeView* view, GtkUIManager* ui,
                                      GtkActionGroup* act_grp, FmFileInfo* fi,
                                      FmTabPage* page);
static void on_folder_content_changed(FmFolder* folder, FmTabPage* page);
static FmJobErrorAction on_folder_error(FmFolder* folder, GError* err, FmJobErrorSeverity severity, FmTabPage* page);

static void on_folder_view_sel_changed(FmFolderView* fv, gint n_sel, FmTabPage* page);
static void rawsel_attach(GtkWidget* w, FmTabPage* page);
static void rawsel_detach(GtkWidget* w);
static void cut_note_active_page(FmTabPage* page);
static void cut_forget_page(FmTabPage* page);
static void paste_note(FmTabPage* page);
static void paste_reveal_install(void);
#if FM_CHECK_VERSION(1, 2, 0)
static void  on_folder_view_columns_changed(FmFolderView *fv, FmTabPage *page);
#endif
static gboolean on_folder_view_focus_in(GtkWidget *widget, GdkEvent *event, FmTabPage *page);
static char* format_status_text(FmTabPage* page);

/* forward decls for the drop-rebuild hook (defined further down, near the zoom code) */
static guint zoom_global_get(FmStandardViewMode mode);
static guint zoom_desired(FmTabPage* page, FmStandardViewMode mode);
static void zoom_regenerate(FmTabPage* page, FmStandardViewMode mode, guint size);
static void zoom_set_model(FmTabPage* page, FmFolderView* fv, FmFolderModel* model);
static void name_trunc_update(FmTabPage* page); /* shortened names at zoom level S */
static gboolean labels_for_new_view = FALSE; /* set while zoom_regenerate() updates the labels of a view it has just made */
static void icon_square_install_hook(void);
static void on_view_gap_changed(FmAppConfig* cfg, FmTabPage* page);
static void view_labels_update(FmTabPage* page); /* font + shortened names of the file view labels */
static void on_view_font_changed(FmAppConfig* cfg, FmTabPage* page);
static void on_search_strip_width_changed(FmAppConfig* cfg, FmTabPage* page);
static void on_folder_marks_changed(FmAppConfig* cfg, FmTabPage* page);
static void side_pane_labels_update(FmTabPage* page);
static void on_side_pane_mode_labels(FmSidePane* sp, FmTabPage* page);
static void on_side_font_changed(FmAppConfig* cfg, FmTabPage* page);
static void on_side_padding_changed(FmAppConfig* cfg, FmTabPage* page);
static void on_side_width_changed(FmAppConfig* cfg, FmTabPage* page);
static void on_drag_end_child_added(GtkContainer* c, GtkWidget* child, FmTabPage* page);
static void on_drag_end_child_removed(GtkContainer* c, GtkWidget* child, FmTabPage* page);
static void _detach_drag_end(GtkWidget* w, FmTabPage* page);
static gboolean open_folder_func(GAppLaunchContext* ctx, GList* folder_infos, gpointer user_data, GError** err);
/* pcmanfm.c: like fm_launch_files_simple(), but .desktop files are opened, not run */
void pcmanfm_launch_files(GtkWindow* parent, GList* files, FmLaunchFolderFunc func, gpointer user_data);
static void dnd_install_hooks(void);

#if GTK_CHECK_VERSION(3, 0, 0)
static void fm_tab_page_destroy(GtkWidget *page);
#else
static void fm_tab_page_destroy(GtkObject *page);
#endif

static void fm_tab_page_realize(GtkWidget *page);
static void fm_tab_page_unrealize(GtkWidget *page);

static GQuark popup_qdata;

G_DEFINE_TYPE(FmTabPage, fm_tab_page, GTK_TYPE_HPANED)

static void fm_tab_page_class_init(FmTabPageClass *klass)
{
    GObjectClass *g_object_class = G_OBJECT_CLASS(klass);
    GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(klass);
#if GTK_CHECK_VERSION(3, 0, 0)
    widget_class->destroy = fm_tab_page_destroy;
#else
    GtkObjectClass *gtk_object_class = GTK_OBJECT_CLASS(klass);
    gtk_object_class->destroy = fm_tab_page_destroy;
#endif
    g_object_class->finalize = fm_tab_page_finalize;
    widget_class->realize = fm_tab_page_realize;
    widget_class->unrealize = fm_tab_page_unrealize;

    /* signals that current working directory is changed. */
    signals[CHDIR] =
        g_signal_new("chdir",
                    G_TYPE_FROM_CLASS(klass),
                    G_SIGNAL_RUN_FIRST,
                    G_STRUCT_OFFSET (FmTabPageClass, chdir),
                    NULL, NULL,
                    g_cclosure_marshal_VOID__POINTER,
                    G_TYPE_NONE, 1, G_TYPE_POINTER);

#if 0
    /* FIXME: is this really needed? */
    /* signals that the user wants to open a new dir. */
    signals[OPEN_DIR] =
        g_signal_new("open-dir",
                    G_TYPE_FROM_CLASS(klass),
                    G_SIGNAL_RUN_FIRST,
                    G_STRUCT_OFFSET (FmTabPageClass, open_dir),
                    NULL, NULL,
                    g_cclosure_marshal_VOID__UINT_POINTER,
                    G_TYPE_NONE, 2, G_TYPE_UINT, G_TYPE_POINTER);
#endif

    /* emit when the status bar message is changed */
    signals[STATUS] =
        g_signal_new("status",
                    G_TYPE_FROM_CLASS(klass),
                    G_SIGNAL_RUN_FIRST,
                    G_STRUCT_OFFSET (FmTabPageClass, status),
                    NULL, NULL,
                    g_cclosure_marshal_VOID__UINT_POINTER,
                    G_TYPE_NONE, 2, G_TYPE_UINT, G_TYPE_POINTER);
    /* folder view received the focus */
    signals[GOT_FOCUS] =
        g_signal_new("got-focus",
                    G_TYPE_FROM_CLASS(klass),
                    G_SIGNAL_RUN_FIRST,
                    G_STRUCT_OFFSET (FmTabPageClass, got_focus),
                    NULL, NULL,
                    g_cclosure_marshal_VOID__VOID,
                    G_TYPE_NONE, 0);
    /* the folder finished loading */
    signals[LOADED] =
        g_signal_new("loaded",
                    G_TYPE_FROM_CLASS(klass),
                    G_SIGNAL_RUN_FIRST,
                    G_STRUCT_OFFSET (FmTabPageClass, loaded),
                    NULL, NULL,
                    g_cclosure_marshal_VOID__VOID,
                    G_TYPE_NONE, 0);
    /* the deferred side pane has been built */
    signals[SIDE_PANE_BUILT] =
        g_signal_new("side-pane-built",
                    G_TYPE_FROM_CLASS(klass),
                    G_SIGNAL_RUN_FIRST,
                    G_STRUCT_OFFSET (FmTabPageClass, side_pane_built),
                    NULL, NULL,
                    g_cclosure_marshal_VOID__VOID,
                    G_TYPE_NONE, 0);

    popup_qdata = g_quark_from_static_string("tab-page::popup-filelist");

    dnd_install_hooks();
    fm_undo_init(); /* watch libfm's move and trash jobs for undo */
}

/* ---- a vertical scrollbar that is always there ----
 *
 * The vertical scrollbar of the folder view does not live inside the view
 * any more. Every folder view sits in a "pane": a grid with the view, a
 * plain GtkScrollbar of its own on the right, and one below it that only
 * search tabs show (see search_strip_update()), driven by the view's
 * adjustments. The view's own vertical scrollbar is switched off
 * (GTK_POLICY_EXTERNAL: no scrollbar, but the view still scrolls with
 * wheel, keys and the adjustment), and so is its horizontal one in search
 * tabs, where the pane's bottom bar replaces it. In regular tabs the
 * horizontal policy is exactly what it was before the bottom bar existed:
 * the view's own overlay bar, essentially never visible. libfm sets the
 * policy again whenever the view mode changes, so it is watched.
 * Anything that moves a view between containers has to move its pane,
 * see view_unit().
 */
#define VIEW_PANE_KEY "fm-view-pane"   /* set on the pane: its folder view */
#define VIEW_HBAR_KEY "fm-view-hbar"   /* on the folder view: its bottom scrollbar */
#define VIEW_SEARCH_KEY "fm-view-search" /* on the folder view: TRUE in a search tab */

/* Vertical: no scrollbar of the view's own (the pane has one). Horizontal:
 * in a search tab likewise, the pane's bottom bar replaces it; in a regular
 * tab as it always was, except never "NEVER", because then the view demands
 * the width of its widest content as its minimum and pushes the scrollbar
 * out of a narrow window. "EXTERNAL" in a regular tab is left over from a
 * search tab and becomes "AUTOMATIC" again. */
static void on_view_policy_changed(GObject* sw, GParamSpec* pspec, gpointer user_data)
{
    GtkPolicyType h, v, want_h;
    gboolean search = GPOINTER_TO_INT(g_object_get_data(sw, VIEW_SEARCH_KEY));

    gtk_scrolled_window_get_policy(GTK_SCROLLED_WINDOW(sw), &h, &v);
    want_h = search ? GTK_POLICY_EXTERNAL
             : (h == GTK_POLICY_NEVER || h == GTK_POLICY_EXTERNAL)
                   ? GTK_POLICY_AUTOMATIC : h;
    if (h != want_h || v != GTK_POLICY_EXTERNAL)
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw),
                                       want_h, GTK_POLICY_EXTERNAL);
}

/* libfm decodes no pictures while a scrollbar is dragged, see thumb_gate() */
static void thumb_set_hold(gpointer owner, gboolean hold);

static gboolean on_bar_press(GtkWidget* bar, GdkEventButton* ev, gpointer data)
{
    thumb_set_hold(bar, TRUE);
    return FALSE;
}

/* also for a lost grab, and for a bar that goes away while it is held */
static void on_bar_let_go(GtkWidget* bar)
{
    thumb_set_hold(bar, FALSE);
}

static gboolean on_bar_release(GtkWidget* bar, GdkEvent* ev, gpointer data)
{
    on_bar_let_go(bar);
    return FALSE;
}

static void watch_bar_drag(GtkWidget* bar)
{
    g_signal_connect(bar, "button-press-event", G_CALLBACK(on_bar_press), NULL);
    g_signal_connect(bar, "button-release-event", G_CALLBACK(on_bar_release), NULL);
    g_signal_connect(bar, "grab-broken-event", G_CALLBACK(on_bar_release), NULL);
    g_signal_connect(bar, "unmap", G_CALLBACK(on_bar_let_go), NULL);
}

/* ---- empty strip left of the search results ----
 *
 * Search results fill the whole list view, width and height, so there
 * is no empty area to press in and start rubber-band selecting. In
 * search tabs the pane gets a narrow empty strip between the side pane
 * and the list (see view_pane_new()).
 *
 * The strip is not part of the tree view. Its presses, drag motion,
 * releases and scrolls are handed to the tree view shifted to the
 * left of its bin window, so they land on no row: the tree view
 * clears the selection and starts its own rubber band, exactly as a
 * press in empty area below the rows does, and dragging into the list
 * selects. A right press likewise gets the empty-area menu.
 *
 * GTK's band never selects the row it starts beside, though: its
 * selection range update does nothing while start and end row are the
 * same, and after that only rows the band expands into are added, so
 * pressing beside the top row and dragging down left the top row
 * unselected. So once a left press in the strip has moved far enough
 * to be a drag, and the drag covers the row beside the press, that
 * row is selected here first and the band expands from it. A plain
 * click still only clears the selection.
 *
 * Plain hover motion is not handed over: nothing in the list is
 * hovered from the strip. The strip is hidden outside search tabs,
 * see search_strip_update().
 *
 * The strip runs beside the column headers too, so a press there is
 * above the bin window: it is forwarded beside the top row instead,
 * since GtkTreeView does not survive a press with a negative y (an
 * _gtk_tree_path_new_from_rbtree assertion, then a segfault in the
 * handler). */
#define VIEW_STRIP_KEY "fm-view-strip" /* on the folder view: its strip */
#define VIEW_STRIP_ACTIVE_KEY "fm-view-strip-active" /* on the strip: a press of ours is down */
#define VIEW_STRIP_PRESS_KEY "fm-view-strip-press" /* on the strip: the left press, see below */
extern int fm_search_strip_width; /* app-config.c: Preferences > Display, under 5 = no strip */

/* a left press in the strip, until it turns into a drag or is released */
typedef struct
{
    GtkTreeRowReference* row; /* the row beside the press */
    int x, y;                 /* where in the strip it was pressed */
    int by;                   /* the press in bin window coordinates */
    int row_y, row_h;         /* that row in bin window coordinates */
} StripPress;

static void strip_press_free(gpointer data)
{
    StripPress* press = data;

    gtk_tree_row_reference_free(press->row);
    g_free(press);
}

static GtkWidget* search_strip_inner(FmFolderView* fv)
{
    GtkWidget* inner = GTK_IS_BIN(fv) ? gtk_bin_get_child(GTK_BIN(fv)) : NULL;

    if (inner && GTK_IS_VIEWPORT(inner))
        inner = gtk_bin_get_child(GTK_BIN(inner));
    return inner;
}

static gboolean search_strip_event(GtkWidget* strip, GdkEvent* event,
                                   FmFolderView* fv)
{
    GtkWidget* inner = search_strip_inner(fv);
    GdkEvent* copy;
    GdkWindow* bin;
    double ex, ey;
    int tx, ty, bx, by;

    if (!inner || !GTK_IS_TREE_VIEW(inner))
        return FALSE;
    switch (event->type)
    {
    case GDK_BUTTON_PRESS:
    case GDK_2BUTTON_PRESS:
    case GDK_3BUTTON_PRESS:
    case GDK_BUTTON_RELEASE:
        ex = event->button.x;
        ey = event->button.y;
        break;
    case GDK_MOTION_NOTIFY:
        ex = event->motion.x;
        ey = event->motion.y;
        break;
    case GDK_SCROLL:
        ex = event->scroll.x;
        ey = event->scroll.y;
        break;
    default:
        return FALSE;
    }
    if (event->type == GDK_MOTION_NOTIFY
        && !g_object_get_data(G_OBJECT(strip), VIEW_STRIP_ACTIVE_KEY))
        return TRUE; /* hover: not handed over, see above */
    if (!gtk_widget_translate_coordinates(strip, inner, (int)ex, (int)ey, &tx, &ty))
        return FALSE;
    gtk_tree_view_convert_widget_to_bin_window_coords(GTK_TREE_VIEW(inner),
                                                      tx, ty, &bx, &by);
    if (event->type == GDK_BUTTON_PRESS || event->type == GDK_2BUTTON_PRESS
        || event->type == GDK_3BUTTON_PRESS)
        bx = tx; /* left of the bin window, on no row, even scrolled sideways:
                  * the converted x would land on the scrolled columns.
                  * Motion keeps the converted x, so the band's edge
                  * follows the pointer. */
    bin = gtk_tree_view_get_bin_window(GTK_TREE_VIEW(inner));
    if (!bin)
        return FALSE;
    /* beside the column headers by is negative, see above; the
     * autoscroll still sees the real pointer position through the
     * device, so dragging above the header still scrolls up */
    by = CLAMP(by, 0, MAX(0, gdk_window_get_height(bin) - 1));
    if (event->type == GDK_BUTTON_PRESS && event->button.button == 1)
    {
        /* remember the row beside the press, to select it once this
         * turns into a drag, see above; above the first row or below
         * the last one it is that row */
        GtkTreePath *path = NULL, *start = NULL, *end = NULL, *other;
        GdkRectangle rect;
        StripPress* press;

        if (!gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(inner), 0, by,
                                           &path, NULL, NULL, NULL))
        {
            gtk_tree_view_get_visible_range(GTK_TREE_VIEW(inner),
                                            &start, &end);
            path = by < 0 ? start : end;
            other = by < 0 ? end : start;
            if (other)
                gtk_tree_path_free(other);
        }
        if (path)
        {
            gtk_tree_view_get_background_area(GTK_TREE_VIEW(inner), path,
                                              NULL, &rect);
            press = g_new(StripPress, 1);
            press->row = gtk_tree_row_reference_new(
                gtk_tree_view_get_model(GTK_TREE_VIEW(inner)), path);
            press->x = (int)ex;
            press->y = (int)ey;
            press->by = by;
            press->row_y = rect.y;
            press->row_h = rect.height;
            g_object_set_data_full(G_OBJECT(strip), VIEW_STRIP_PRESS_KEY,
                                   press, strip_press_free);
            gtk_tree_path_free(path);
        }
    }
    else if (event->type == GDK_MOTION_NOTIFY)
    {
        StripPress* press = g_object_get_data(G_OBJECT(strip),
                                              VIEW_STRIP_PRESS_KEY);

        /* a drag now, and it covers the row beside the press */
        if (press && gtk_drag_check_threshold(strip, press->x, press->y,
                                              (int)ex, (int)ey)
            && MIN(press->by, by) < press->row_y + press->row_h
            && MAX(press->by, by) >= press->row_y)
        {
            GtkTreePath* path = gtk_tree_row_reference_get_path(press->row);

            if (path)
            {
                gtk_tree_selection_select_path(
                    gtk_tree_view_get_selection(GTK_TREE_VIEW(inner)), path);
                gtk_tree_path_free(path);
            }
            g_object_set_data(G_OBJECT(strip), VIEW_STRIP_PRESS_KEY, NULL);
        }
    }
    if (event->type == GDK_BUTTON_PRESS || event->type == GDK_2BUTTON_PRESS
        || event->type == GDK_3BUTTON_PRESS)
        g_object_set_data(G_OBJECT(strip), VIEW_STRIP_ACTIVE_KEY,
                          GINT_TO_POINTER(1));
    else if (event->type == GDK_BUTTON_RELEASE)
    {
        g_object_set_data(G_OBJECT(strip), VIEW_STRIP_ACTIVE_KEY, NULL);
        g_object_set_data(G_OBJECT(strip), VIEW_STRIP_PRESS_KEY, NULL);
    }
    copy = gdk_event_copy(event);
    /* The copy owns a reference to the strip's window. Swap it for a
     * reference to the bin window: merely overwriting the pointer
     * would make gdk_event_free() drop a reference the bin window
     * never gave us, finalizing it under the tree view after a few
     * forwarded events. */
    switch (copy->type)
    {
    case GDK_MOTION_NOTIFY:
        if (copy->motion.window)
            g_object_unref(copy->motion.window);
        copy->motion.window = g_object_ref(bin);
        copy->motion.x = bx;
        copy->motion.y = by;
        copy->motion.is_hint = FALSE;
        break;
    case GDK_SCROLL:
        if (copy->scroll.window)
            g_object_unref(copy->scroll.window);
        copy->scroll.window = g_object_ref(bin);
        copy->scroll.x = bx;
        copy->scroll.y = by;
        break;
    default:
        if (copy->button.window)
            g_object_unref(copy->button.window);
        copy->button.window = g_object_ref(bin);
        copy->button.x = bx;
        copy->button.y = by;
        break;
    }
    gtk_widget_event(inner, copy);
    gdk_event_free(copy);
    return TRUE;
}

/* Show the strip and the bottom scrollbar in search tabs only. The strip
 * also needs the list view and a width of at least 5; the bottom bar shows
 * in every search tab. Outside search the bottom bar is hidden and the
 * horizontal policy goes back to the regular one, so a regular tab looks
 * exactly as it did before the bottom bar existed. Called from
 * view_labels_update(), which runs after each change of the view, its
 * model, its zoom or its columns, so both follow the tab in and out of
 * search results. */
static void search_strip_update(FmTabPage* page)
{
    GtkWidget* strip = page->folder_view
        ? g_object_get_data(G_OBJECT(page->folder_view), VIEW_STRIP_KEY) : NULL;
    GtkWidget* hbar = page->folder_view
        ? g_object_get_data(G_OBJECT(page->folder_view), VIEW_HBAR_KEY) : NULL;
    GtkWidget* inner;
    FmPath* cwd;
    gboolean search = FALSE, show = FALSE;

    if (!strip && !hbar)
        return;
    inner = search_strip_inner(page->folder_view);
    cwd = fm_tab_page_get_cwd(page);
    if (cwd)
    {
        char* disp = fm_path_display_name(cwd, TRUE);

        search = disp && g_str_has_prefix(disp, "search:");
        g_free(disp);
    }
    show = search && inner && GTK_IS_TREE_VIEW(inner)
           && fm_search_strip_width >= 5;
    if (strip)
    {
        if (show)
            gtk_widget_set_size_request(strip, fm_search_strip_width, -1);
        if (show != gtk_widget_get_visible(strip))
        {
            if (show)
                gtk_widget_show(strip);
            else
                gtk_widget_hide(strip);
        }
    }
    if (hbar)
    {
        gboolean was = GPOINTER_TO_INT(g_object_get_data(
                           G_OBJECT(page->folder_view), VIEW_SEARCH_KEY));

        if (search != was)
        {
            /* the policy handler reads this flag, so set it first */
            g_object_set_data(G_OBJECT(page->folder_view), VIEW_SEARCH_KEY,
                              GINT_TO_POINTER(search));
            gtk_scrolled_window_set_policy(
                GTK_SCROLLED_WINDOW(page->folder_view),
                search ? GTK_POLICY_EXTERNAL : GTK_POLICY_AUTOMATIC,
                GTK_POLICY_EXTERNAL);
        }
        if (search != gtk_widget_get_visible(hbar))
        {
            if (search)
                gtk_widget_show(hbar);
            else
                gtk_widget_hide(hbar);
        }
    }
}

/* "changed::search_strip_width" of app_config, connected per page */
static void on_search_strip_width_changed(FmAppConfig* cfg, FmTabPage* page)
{
    search_strip_update(page);
}

/* ---- the looks of the scrollbars next to the file view and in Preferences ----
 *
 * Trough uses @theme_base_color — the same token as the file list / zoom-button
 * "view" background elsewhere in this program — so the gutter matches the view
 * instead of the window chrome. The slider keeps the theme's colours.
 *
 * A vertical bar with nothing to scroll (GTK draws a full-length slider then)
 * keeps its place and width; only the slider is hidden. */
#if GTK_CHECK_VERSION(3, 20, 0)
#define BAR_CLASS "fm-bar"
#define BAR_IDLE_CLASS "fm-bar-idle"

static void on_bar_range_changed(GtkAdjustment* adj, GtkWidget* bar)
{
    GtkStyleContext* style = gtk_widget_get_style_context(bar);
    gboolean idle = gtk_adjustment_get_upper(adj) - gtk_adjustment_get_lower(adj)
                    <= gtk_adjustment_get_page_size(adj) + 0.5;

    if (idle == gtk_style_context_has_class(style, BAR_IDLE_CLASS))
        return;
    if (idle)
        gtk_style_context_add_class(style, BAR_IDLE_CLASS);
    else
        gtk_style_context_remove_class(style, BAR_IDLE_CLASS);
    gtk_widget_queue_draw(bar);
}
#endif

void fm_scrollbar_style(GtkWidget* bar, GtkWidget* sw)
{
#if GTK_CHECK_VERSION(3, 20, 0)
    static GtkCssProvider* css = NULL;
    GtkAdjustment* adj = gtk_range_get_adjustment(GTK_RANGE(bar));

    (void)sw; /* colour comes from the theme token, not a draw-time sample */

    if (!css)
    {
        css = gtk_css_provider_new();
        /* theme_base_color = file-view background (see .fm-zoom-button in main-win).
         * Transparent + cairo fill fails on modern themes: get_background_color is
         * alpha 0 (CSS backgrounds), and the real view sits under a viewport. */
        gtk_css_provider_load_from_data(css,
            "scrollbar." BAR_CLASS ", scrollbar." BAR_CLASS " contents,"
            " scrollbar." BAR_CLASS " trough {"
            " background-color: @theme_base_color; background-image: none;"
            " box-shadow: none; border-color: transparent; border-style: none; }"
            "scrollbar." BAR_IDLE_CLASS " slider { background: none; box-shadow: none;"
            " border-color: transparent; outline-color: transparent; }", -1, NULL);
        /* above the user's gtk.css and the rules of the Preferences dialog */
        gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
                                                  GTK_STYLE_PROVIDER(css),
                                                  FM_CSS_PRIORITY_APP + 2);
    }
    gtk_style_context_add_class(gtk_widget_get_style_context(bar), BAR_CLASS);
    if (gtk_orientable_get_orientation(GTK_ORIENTABLE(bar)) != GTK_ORIENTATION_VERTICAL)
        return;
    g_signal_connect_object(adj, "changed", G_CALLBACK(on_bar_range_changed), bar, 0);
    on_bar_range_changed(adj, bar);
#endif
}

/* The range of a view can change while GTK is in the middle of a layout, and
 * a scrollbar outside the view may then keep its old slider, which cannot be
 * dragged properly until a scroll updates it. So lay the bar out once more
 * when things are quiet. */
#define BAR_REFRESH_KEY "fm-bar-refresh" /* on a bar: an idle is pending */

static gboolean bar_refresh_idle(gpointer bar)
{
    g_object_set_data(G_OBJECT(bar), BAR_REFRESH_KEY, NULL);
    gtk_widget_queue_resize(GTK_WIDGET(bar));
    return G_SOURCE_REMOVE;
}

static void on_bar_adjustment_changed(GtkAdjustment* adj, GtkWidget* bar)
{
    if (g_object_get_data(G_OBJECT(bar), BAR_REFRESH_KEY))
        return;
    g_object_set_data(G_OBJECT(bar), BAR_REFRESH_KEY, GINT_TO_POINTER(1));
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, bar_refresh_idle,
                    g_object_ref(bar), g_object_unref);
}

static void watch_bar_range(GtkWidget* bar)
{
    g_signal_connect_object(gtk_range_get_adjustment(GTK_RANGE(bar)), "changed",
                            G_CALLBACK(on_bar_adjustment_changed), bar, 0);
}

/* Put @fv into a new pane with a scrollbar next to it; returns the pane.
 * The pane also holds the search strip, hidden until search_strip_update()
 * shows it in a search tab. */
static GtkWidget* view_pane_new(FmFolderView* fv)
{
    GtkScrolledWindow* sw = GTK_SCROLLED_WINDOW(fv);
    GtkWidget *pane, *bar, *hbar, *strip;
    GtkPolicyType h, v;

    gtk_scrolled_window_get_policy(sw, &h, &v);
    gtk_scrolled_window_set_policy(sw, h == GTK_POLICY_NEVER ? GTK_POLICY_AUTOMATIC : h,
                                   GTK_POLICY_EXTERNAL);
    g_signal_connect(sw, "notify::vscrollbar-policy", G_CALLBACK(on_view_policy_changed), NULL);
    g_signal_connect(sw, "notify::hscrollbar-policy", G_CALLBACK(on_view_policy_changed), NULL);

    bar = gtk_scrollbar_new(GTK_ORIENTATION_VERTICAL,
                            gtk_scrolled_window_get_vadjustment(sw));
    hbar = gtk_scrollbar_new(GTK_ORIENTATION_HORIZONTAL,
                             gtk_scrolled_window_get_hadjustment(sw));
    strip = gtk_event_box_new();
    gtk_event_box_set_visible_window(GTK_EVENT_BOX(strip), FALSE);
    /* main-win.c show_all()s new tab pages: keep both hidden until
     * search_strip_update() shows them in a search tab, or they
     * flash in folder tabs until the folder finishes loading */
    gtk_widget_set_no_show_all(hbar, TRUE);
    gtk_widget_set_no_show_all(strip, TRUE);
    gtk_widget_set_size_request(strip, MAX(fm_search_strip_width, 0), -1);
    gtk_widget_add_events(strip, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK
                                  | GDK_POINTER_MOTION_MASK | GDK_SCROLL_MASK);
    g_signal_connect(strip, "button-press-event",
                     G_CALLBACK(search_strip_event), fv);
    g_signal_connect(strip, "button-release-event",
                     G_CALLBACK(search_strip_event), fv);
    g_signal_connect(strip, "motion-notify-event",
                     G_CALLBACK(search_strip_event), fv);
    g_signal_connect(strip, "scroll-event",
                     G_CALLBACK(search_strip_event), fv);
    g_object_set_data(G_OBJECT(fv), VIEW_STRIP_KEY, strip);
    g_object_set_data(G_OBJECT(fv), VIEW_HBAR_KEY, hbar);
    /* a grid, so the horizontal bar runs under the view only: the cells
     * under the strip and under the vertical bar stay empty */
    pane = gtk_grid_new();
    gtk_widget_set_hexpand(GTK_WIDGET(fv), TRUE);
    gtk_widget_set_vexpand(GTK_WIDGET(fv), TRUE);
    /* The order of these calls matters: keep the view last. GtkGrid lays
     * out its children newest first, so the view is sized before the two
     * scrollbars. The icon views set the adjustments while being sized; a
     * scrollbar laid out before that misses the change and shows a full
     * height slider until the first scroll. */
    watch_bar_drag(bar);
    fm_scrollbar_style(bar, GTK_WIDGET(sw));
    fm_scrollbar_style(hbar, GTK_WIDGET(sw));
    watch_bar_drag(hbar);
    watch_bar_range(bar);
    watch_bar_range(hbar);
    gtk_grid_attach(GTK_GRID(pane), hbar, 1, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(pane), bar, 2, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(pane), strip, 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(pane), GTK_WIDGET(fv), 1, 0, 1, 1);
    g_object_set_data(G_OBJECT(pane), VIEW_PANE_KEY, fv);
    gtk_widget_show(bar);
    gtk_widget_show(pane); /* strip and bottom bar stay hidden until a search tab */
    return pane;
}

/* The widget to put into / take out of a container for @view: its pane. */
static GtkWidget* view_unit(GtkWidget* view)
{
    GtkWidget* p = gtk_widget_get_parent(view);

    if (p && g_object_get_data(G_OBJECT(p), VIEW_PANE_KEY) == (gpointer)view)
        return p;
    return view;
}

/* The folder view for a child of page->views (the opposite of view_unit()). */
static GtkWidget* view_of_unit(GtkWidget* unit)
{
    GtkWidget* v = g_object_get_data(G_OBJECT(unit), VIEW_PANE_KEY);

    return v ? v : unit;
}

/* ---- drag-and-drop debug output ----
 *
 * Off by default. Start pcmanfm with PCMANFM_DND_DEBUG=1 (from a terminal) to
 * get the trace on stderr. The time in front of each line is in milliseconds
 * since the last drag-begin. */
static gint64 dnd_t0 = 0;

void fm_dnd_log(const char* fmt, ...) G_GNUC_PRINTF(1, 2);
void fm_dnd_log(const char* fmt, ...)
{
    static int enabled = -1;
    va_list ap;
    char* msg;

    if (enabled < 0)
    {
        const char* e = g_getenv("PCMANFM_DND_DEBUG");

        enabled = e && e[0] && e[0] != '0';
    }
    if (!enabled)
        return;
    va_start(ap, fmt);
    msg = g_strdup_vprintf(fmt, ap);
    va_end(ap);
    g_printerr("[dnd %9.1f] %s\n",
               dnd_t0 ? (g_get_monotonic_time() - dnd_t0) / 1000.0 : 0.0, msg);
    g_free(msg);
}
#define DND_LOG(...) fm_dnd_log(__VA_ARGS__)

/* ---- refresh view after drag-and-drop ----
 *
 * After a drag and drop (a cancelled one, a drop on another program, a drop
 * that never got answered under Wayland) the view can be left with stale input
 * state: a "pressed" mouse button and old press coordinates that nobody
 * released, a rubber band that is still being drawn, a drag highlight. That
 * shows as ghost selection boxes and files getting selected while the mouse is
 * merely clicked or moved.
 *
 * Two ways, chosen by fm_drop_rebuild_full (Preferences > Advanced, key
 * drop_rebuild_view):
 *  - rebuild: a new view widget is made the way a zoom change does it, at the
 *    same icon size. The model is not touched, so the thumbnails stay.
 *  - light refresh: the view widget stays as it is. It
 *  1. ends a pending button press / rubber band by delivering button-release
 *     events to the view, positioned outside of it so that they cannot
 *     activate or select anything,
 *  2. removes drag highlights,
 *  3. lays the view out again and repaints it, and updates the hover state.
 * It runs 150 ms after the drag ends.
 * Step 1 is skipped only if a new drag is open. The pointer's reported button
 * state is deliberately NOT consulted: after a broken drag it can be the stale
 * thing itself, and a refresh 150 ms after drag-end cannot race a real click.
 * There is no item limit for either.
 */

#define DROP_REBUILD_KEY   "fm-drop-rebuild-id"
#define DRAG_END_ATTACHED  "fm-drag-end-attached"

extern gboolean fm_drop_rebuild;       /* app-config.c: Preferences > Advanced */
extern gboolean fm_drop_rebuild_full;  /* app-config.c: hidden key drop_rebuild_full */

static GdkDragContext* dnd_active; /* see "drag and drop that cannot get stuck" below */
static void drop_refresh_now(FmTabPage* page);

/* The file view or side pane view the pointer was last over during a drag
 * (weak), and whether the last drag ended without a drop. A drop that is
 * refused leaves the TARGET view as stale as the source one, so it is
 * refreshed too, see on_view_drag_end(). */
static GtkWidget* dnd_target_view = NULL;
static gboolean dnd_target_inside = FALSE;     /* the last thing seen of the pointer was a motion over it */
static gboolean dnd_end_without_drop = FALSE;
static gboolean dnd_failed_with_error = FALSE; /* drag-failed said "error" (Wayland) or "no target" (X11): nobody took the drop. Not "user cancelled" (Escape) */
extern gboolean fm_drop_complete_failed;       /* app-config.c: Preferences > Advanced */

static void dnd_target_view_set(GtkWidget* w)
{
    if (w == dnd_target_view)
        return;
    dnd_target_inside = FALSE;
    if (dnd_target_view)
        g_object_remove_weak_pointer(G_OBJECT(dnd_target_view), (gpointer*)&dnd_target_view);
    dnd_target_view = w;
    if (w)
        g_object_add_weak_pointer(G_OBJECT(w), (gpointer*)&dnd_target_view);
}

#if GTK_CHECK_VERSION(3, 20, 0)
static GtkWidget* view_inner_widget(FmTabPage* page);
static GtkTreeView* side_pane_view(FmTabPage* page); /* defined with the side pane code below */

/* the window the rows of the inner view are drawn into */
static GdkWindow* drop_view_bin_window(GtkWidget* inner)
{
    GdkWindow* win = gtk_widget_get_window(inner);
    GList* kids;
    GdkWindow* bin = NULL;

    if (GTK_IS_TREE_VIEW(inner))
        return gtk_tree_view_get_bin_window(GTK_TREE_VIEW(inner));
    if (!win)
        return NULL;
    kids = gdk_window_get_children(win); /* the icon views draw into a child of their window */
    if (kids)
        bin = kids->data;
    g_list_free(kids);
    return bin ? bin : win;
}

static void drop_release_buttons(GtkWidget* inner, GdkWindow* bin, GdkDevice* ptr)
{
    guint button;

    for (button = 1; button <= 3; button++)
    {
        GdkEvent* ev = gdk_event_new(GDK_BUTTON_RELEASE);

        ev->button.window = g_object_ref(bin);
        ev->button.send_event = TRUE;
        ev->button.time = GDK_CURRENT_TIME;
        ev->button.x = ev->button.y = -1;      /* outside of every row */
        ev->button.x_root = ev->button.y_root = -1;
        ev->button.state = 0;
        ev->button.button = button;
        gdk_event_set_device(ev, ptr);
        gtk_widget_event(inner, ev);
        gdk_event_free(ev);
    }
}

/* a motion event at the real pointer position: hover state of the rows */
static void drop_refresh_hover(GtkWidget* inner, GdkWindow* bin, GdkDevice* ptr)
{
    gint x, y, w, h;
    GdkEvent* ev;

    gdk_window_get_device_position(bin, ptr, &x, &y, NULL);
    w = gdk_window_get_width(bin);
    h = gdk_window_get_height(bin);
    if (x < 0 || y < 0 || x >= w || y >= h)
        return; /* the pointer is somewhere else */
    ev = gdk_event_new(GDK_MOTION_NOTIFY);
    ev->motion.window = g_object_ref(bin);
    ev->motion.send_event = TRUE;
    ev->motion.time = GDK_CURRENT_TIME;
    ev->motion.x = x;
    ev->motion.y = y;
    ev->motion.state = 0;
    gdk_event_set_device(ev, ptr);
    gtk_widget_event(inner, ev);
    gdk_event_free(ev);
}

static void drop_soft_refresh(FmTabPage* page)
{
    GtkWidget* inner = view_inner_widget(page);
    GdkWindow* bin;
    GdkSeat* seat;
    GdkDevice* ptr;

    if (!inner || !gtk_widget_get_realized(inner))
        return;
    bin = drop_view_bin_window(inner);
    seat = gdk_display_get_default_seat(gtk_widget_get_display(inner));
    ptr = seat ? gdk_seat_get_pointer(seat) : NULL;

    if (bin && ptr && !dnd_active)
    {
        DND_LOG("view refresh: releasing stale button state on %s %p",
                G_OBJECT_TYPE_NAME(inner), (void*)inner);
        drop_release_buttons(inner, bin, ptr);
    }
    else
        DND_LOG("view refresh: button state left alone (%s)",
                dnd_active ? "a drag is open" : (bin ? "no pointer" : "no bin window"));
    gtk_drag_unhighlight(inner);
    if (GTK_IS_TREE_VIEW(inner))
        gtk_tree_view_set_drag_dest_row(GTK_TREE_VIEW(inner), NULL, GTK_TREE_VIEW_DROP_BEFORE);
    gtk_widget_queue_resize(inner);   /* layout again, from the cached row sizes */
    gtk_widget_queue_draw(inner);
    if (bin && ptr && !dnd_active)
        drop_refresh_hover(inner, bin, ptr);
}

/* The same light refresh for the places or directory tree view of the side
 * pane. It is a drop target (files onto a place, files between the bookmarks
 * to bookmark them), so a refused or unanswered drop can leave it with a
 * stale drag destination row and highlight, and libfm's places view also
 * remembers the row that was pressed until the button is released: the
 * synthetic releases outside of every row clear that without activating
 * anything. No queue_resize here, the width of the pane is not ours to
 * renegotiate after a drop. */
static void drop_soft_refresh_side(FmTabPage* page)
{
    GtkTreeView* view = side_pane_view(page);
    GtkWidget* inner = view ? GTK_WIDGET(view) : NULL;
    GdkWindow* bin;
    GdkSeat* seat;
    GdkDevice* ptr;

    if (!inner || !gtk_widget_get_realized(inner))
        return;
    bin = drop_view_bin_window(inner);
    seat = gdk_display_get_default_seat(gtk_widget_get_display(inner));
    ptr = seat ? gdk_seat_get_pointer(seat) : NULL;

    if (bin && ptr && !dnd_active)
    {
        DND_LOG("side pane refresh: releasing stale button state on %s %p",
                G_OBJECT_TYPE_NAME(inner), (void*)inner);
        drop_release_buttons(inner, bin, ptr);
    }
    else
        DND_LOG("side pane refresh: button state left alone (%s)",
                dnd_active ? "a drag is open" : (bin ? "no pointer" : "no bin window"));
    gtk_drag_unhighlight(inner);
    gtk_tree_view_set_drag_dest_row(view, NULL, GTK_TREE_VIEW_DROP_BEFORE);
    gtk_widget_queue_draw(inner);
    if (bin && ptr && !dnd_active)
        drop_refresh_hover(inner, bin, ptr);
}

#else
static void drop_soft_refresh(FmTabPage* page) { } /* needs GTK 3.20 (GdkSeat) */
static void drop_soft_refresh_side(FmTabPage* page) { }
#endif

/* what a refresh is: rebuild the view widget (keeping the thumbnails), or only
 * the light refresh */
static void drop_refresh_now(FmTabPage* page)
{
    FmStandardViewMode mode;

    drop_soft_refresh_side(page); /* the side pane is never rebuilt, only refreshed */
    if (!page->folder_view || !FM_IS_STANDARD_VIEW(page->folder_view))
        return;
    if (!fm_drop_rebuild_full)
    {
        drop_soft_refresh(page);
        return;
    }
    mode = fm_standard_view_get_mode(FM_STANDARD_VIEW(page->folder_view));
    if (zoom_global_get(mode) == 0)
        return; /* mode has no zoom level - nothing to rebuild with */
    DND_LOG("view rebuild: new view widget (mode %d, size %u), thumbnails kept",
            (int)mode, zoom_desired(page, mode));
    /* same rebuild as a zoom change, but with the current size */
    {
        gint64 t0 = g_get_monotonic_time();

        zoom_regenerate(page, mode, zoom_desired(page, mode));
        DND_LOG("view rebuild: took %.0f ms, %d rows",
                (g_get_monotonic_time() - t0) / 1000.0,
                page->folder_view && fm_folder_view_get_model(page->folder_view)
                ? gtk_tree_model_iter_n_children(GTK_TREE_MODEL(fm_folder_view_get_model(page->folder_view)), NULL) : 0);
    }
}

static gboolean drop_rebuild_idle(gpointer data)
{
    FmTabPage* page = data;

    g_object_set_data(G_OBJECT(page), DROP_REBUILD_KEY, NULL); /* un-debounce */
    if (g_source_is_destroyed(g_main_current_source()))
        return FALSE;
    if (!fm_drop_rebuild) /* switched off while it was waiting */
        return FALSE;
    if (!gtk_widget_get_realized(GTK_WIDGET(page))) /* closed meanwhile */
        return FALSE;
    drop_refresh_now(page);
    return FALSE;
}

static void schedule_drop_rebuild(FmTabPage* page)
{
    guint id;

    if (!fm_drop_rebuild)
        return; /* switched off in Preferences > Advanced: nothing is refreshed after a drag and drop */
    if (g_object_get_data(G_OBJECT(page), DROP_REBUILD_KEY))
        return; /* already scheduled */
    id = g_timeout_add_full(G_PRIORITY_DEFAULT, 150, drop_rebuild_idle,
                            g_object_ref(page), g_object_unref); /* the page stays valid until it fires */
    g_object_set_data(G_OBJECT(page), DROP_REBUILD_KEY, GUINT_TO_POINTER(id));
}

static gboolean widget_in_views(GtkWidget* w, FmTabPage* page)
{
    while (w)
    {
        if (w == GTK_WIDGET(page->views))
            return TRUE;
        w = gtk_widget_get_parent(w);
    }
    return FALSE;
}

static gboolean widget_in_side_pane(GtkWidget* w, FmTabPage* page)
{
    while (w)
    {
        if (page->side_pane && w == GTK_WIDGET(page->side_pane))
            return TRUE;
        w = gtk_widget_get_parent(w);
    }
    return FALSE;
}

void fm_undo_note_drop_list(FmPathList* files); /* undo.c */

/* Sometimes a drop that was hovering over one of our own file views is not taken
 * by anybody (Wayland: cancelled with an error, X11: "no target"), and nothing happens.
 * We know the files (the selection of the source view, which a drag does not
 * touch) and where the pointer was (the last file view it moved over, and no
 * drag-leave after that), so the drop is done here. Only for an error: a drag
 * the user aborted with Escape, or dropped outside of every file view, is left alone.
 *  - the destination is the folder the target view shows, never a folder icon
 *    under the pointer (there is no way to ask the view which item that was),
 *  - move if everything is on the destination's file system, else copy, which
 *    is what a plain drop does; Ctrl/Shift/Alt cannot be known afterwards,
 *  - files already in that folder, and folders into themselves, are skipped.
 * The job is libfm's own move/copy job, so progress, errors and undo (Ctrl+Z)
 * work as for any other drop. */
static void complete_failed_drop(GtkWidget* src_widget)
{
    GtkWidget* sv = gtk_widget_get_ancestor(src_widget, fm_standard_view_get_type());
    FmTabPage* target = (FmTabPage*)gtk_widget_get_ancestor(dnd_target_view, FM_TYPE_TAB_PAGE);
    FmPath* dest = target ? fm_tab_page_get_cwd(target) : NULL;
    GtkWidget* top = target ? gtk_widget_get_toplevel(GTK_WIDGET(target)) : NULL;
    FmFileInfoList* sel;
    FmPathList* paths;
    GFile* df;
    GFileInfo* di;
    char* dest_fs = NULL;
    char* uri;
    gboolean same_fs = TRUE;
    GList* l;

    if (!sv || !dest || !GTK_IS_WINDOW(top))
        return;
    if (widget_in_side_pane(dnd_target_view, target))
    {
        DND_LOG("failed drop: not completed, the target was the side pane, "
                "not the folder the page shows");
        return;
    }
    uri = fm_path_to_uri(dest);
    if (g_str_has_prefix(uri, "search:") || g_str_has_prefix(uri, "trash:") || g_str_has_prefix(uri, "menu:"))
    {
        DND_LOG("failed drop: not completed, %s is not a place to drop to", uri);
        g_free(uri);
        return;
    }
    g_free(uri);
    sel = fm_folder_view_dup_selected_files(FM_FOLDER_VIEW(sv));
    if (!sel)
        return;
    paths = fm_path_list_new();
    for (l = fm_file_info_list_peek_head_link(sel); l; l = l->next)
    {
        FmPath* p = fm_file_info_get_path(l->data);
        FmPath* parent = fm_path_get_parent(p);

        if ((parent && fm_path_equal(parent, dest)) || fm_path_has_prefix(dest, p))
            continue; /* already there, or into itself */
        fm_path_list_push_tail(paths, p);
    }
    fm_file_info_list_unref(sel);
    if (fm_path_list_is_empty(paths))
    {
        DND_LOG("failed drop: nothing to do (the files are in %p's folder already)", (void*)target);
        fm_path_list_unref(paths);
        return;
    }
    /* same file system? then move, else copy */
    df = fm_path_to_gfile(dest);
    di = g_file_query_info(df, "id::filesystem", G_FILE_QUERY_INFO_NONE, NULL, NULL);
    if (di)
    {
        dest_fs = g_strdup(g_file_info_get_attribute_string(di, "id::filesystem"));
        g_object_unref(di);
    }
    for (l = fm_path_list_peek_head_link(paths); l && same_fs && dest_fs; l = l->next)
    {
        GFile* sf = fm_path_to_gfile(l->data);
        GFileInfo* si = g_file_query_info(sf, "id::filesystem", G_FILE_QUERY_INFO_NONE, NULL, NULL);
        const char* fs = si ? g_file_info_get_attribute_string(si, "id::filesystem") : NULL;

        same_fs = fs && strcmp(fs, dest_fs) == 0;
        if (si)
            g_object_unref(si);
        g_object_unref(sf);
    }
    if (!dest_fs)
        same_fs = FALSE; /* unknown: the copy cannot lose anything */
    DND_LOG("failed drop: completing it myself, %s %u file(s) into the folder of page %p",
            same_fs ? "moving" : "copying", fm_path_list_get_length(paths), (void*)target);
    fm_undo_note_drop_list(paths); /* a drop: undo.c's checks apply to it */
    if (same_fs)
        fm_move_files(GTK_WINDOW(top), paths, dest);
    else
        fm_copy_files(GTK_WINDOW(top), paths, dest);
    fm_path_list_unref(paths);
    g_free(dest_fs);
    g_object_unref(df);
}

static void on_view_drag_end(GtkWidget* widget, GdkDragContext* ctx, FmTabPage* page)
{
    /* Guard against views moved between pages in dual-pane mode. The side
     * pane of the page is ours as well: a drag that started there, or that
     * was dropped there, leaves it as stale as a file view. */
    gboolean ours = page->views && widget_in_views(widget, page);
    gboolean side = widget_in_side_pane(widget, page);

    DND_LOG("view drag-end handler: widget %s %p, ctx %p, selected action %d%s",
            G_OBJECT_TYPE_NAME(widget), (void*)widget, (void*)ctx,
            (int)gdk_drag_context_get_selected_action(ctx),
            (!ours && !side) ? " (not our page, ignored)" : (side ? " (side pane)" : ""));
    if (!ours && !side)
        return;
    /* Optional: skip drags that ended without a drop.
       The user asked to rebuild on drops outside pcmanfm too, so leave this
       commented out unless cancelled drags turn out to be too noisy:
    if (gdk_drag_context_get_selected_action(ctx) == 0)
        return;
    */
    schedule_drop_rebuild(page);
    if (dnd_target_view) /* the other end of the drag: its view can be as confused as this one */
    {
        FmTabPage* target = (FmTabPage*)gtk_widget_get_ancestor(dnd_target_view, FM_TYPE_TAB_PAGE);

        if (target && target != page)
        {
            DND_LOG("view drag-end handler: the target page %p is refreshed too", (void*)target);
            schedule_drop_rebuild(target);
        }
    }
    if (fm_drop_complete_failed && dnd_end_without_drop && dnd_failed_with_error
        && dnd_target_view && dnd_target_inside)
        complete_failed_drop(widget);
    dnd_end_without_drop = FALSE;
    dnd_failed_with_error = FALSE;
    dnd_target_view_set(NULL);
}

/* ---- rubber band selection: no garbage, a slow autoscroll of our own ----
 *
 * libfm's icon view (ExoIconView) asks GDK for the pointer position with
 * gtk_get_current_event_device(), which is NULL when the code does not run from an
 * event. Its autoscroll runs from a timer (and the scroll adjustment's value-changed
 * handler also asks), so with the pointer outside of the view the position is garbage:
 * GDK complains with "gdk_window_get_device_position_double: assertion
 * 'GDK_IS_DEVICE (device)' failed" on every tick, and the rubber band selects and
 * deselects at random.
 * So, while a view holds the grab that libfm takes for a rubber band:
 *  - the coordinates of its pointer events are kept inside the visible part of the view,
 *    which keeps libfm from ever starting its own autoscroll, and
 *  - while the pointer is within RUBBER_ZONE pixels of the edge of the view, or beyond it,
 *    the view is scrolled (fm_rubber_scroll_speed pixels per second), either once per frame
 *    of the display (fm_rubber_scroll_sync: a tick callback of the widget's frame clock) or
 *    fm_rubber_scroll_rate times per second from a timer of ours. Each step is as long as the
 *    time since the last one, so the speed stays the same.
 *    The scrolling is done inside a synthetic motion event, so that libfm finds the pointer
 *    device when the scroll position changes under the band.
 *
 * The list view gets the same autoscroll, vertically only, since its selection is by row.
 * GtkTreeView reads the real pointer position for its band, so keeping event coordinates
 * inside does nothing there, and its own autoscroll jumps the adjustment every 150 ms by
 * however far the pointer is into the edge zone. So while its band is up, adjustment
 * changes that are not ours are put back, we scroll instead, and a synthetic motion after
 * each step makes GtkTreeView update the band selection at our rate. The scroll cache
 * stays with the icon views. */
#if GTK_CHECK_VERSION(3, 20, 0)
extern int fm_rubber_scroll_speed; /* app-config.c: pixels per second, 0 = no autoscroll */
extern int fm_rubber_scroll_rate;  /* steps per second, when not synced */
extern gboolean fm_rubber_scroll_sync; /* the steps come with the frames of the display instead */
extern gboolean fm_rubber_ramp;    /* after fm_rubber_ramp_secs seconds of uninterrupted autoscrolling ... */
extern int fm_rubber_ramp_factor;  /* ... the speed is this many times higher */
extern int fm_rubber_ramp_secs;

#define RUBBER_KEY     "fm-rubber-state"
#define RUBBER_EDGE    8  /* pixels around an invalidated part that the scroll cache renders too */
#define RUBBER_ZONE    20 /* pixels from the edge of the view where the scrolling starts */

typedef struct
{
    GtkWidget* view;  /* not owned; the running timer holds a reference to it */
    guint timer;      /* id of the timer or tick callback, 0: not running */
    gboolean synced;  /* it is a tick callback of the frame clock */
    gint64 last_us;   /* time of the last tick, 0: none yet */
    gint64 since_us;  /* time of the first tick of this uninterrupted scrolling */
    int dir_x, dir_y; /* where to scroll: -1, 0, 1 */
    gdouble px;       /* how far, in this tick */
    gboolean ramped;  /* the ramp speed was reached: held until the button is
                         released or the pointer moves back into the view */
    /* the scroll cache, see below */
    cairo_surface_t* cache; /* the visible part of the view, used as a ring along @axis */
    cairo_region_t* dirty;  /* parts to render again, in coordinates of the bin window */
    GdkWindow* bin;         /* hooked for its invalidations (a reference), NULL: cache off */
    int cw, ch;             /* size of the cache */
    int axis;               /* 0: the view scrolls sideways, 1: up and down */
    int cross;              /* bin window position on the other axis */
    int lo, hi;             /* range along @axis that the cache holds */
    gboolean stepping;      /* inside our own change of the adjustment */
    gboolean painted;       /* the view has been drawn since the step began */
    GtkAdjustment* vadj; /* list view only, owned: the adjustment being watched */
    gdouble last_v;      /* its value as we last left it */
    GtkTreeModel* quiet_model; /* weak: its row-changed handlers are blocked */
    gulong quiet_handler;      /* our counting handler on it */
    guint quiet_events;        /* row changes seen while blocked */
} RubberState;

static gboolean rubber_synth = FALSE; /* the motion event being dispatched is ours */
static gboolean rubber_update = FALSE; /* ours too, but let it through: update the band */

/* ---- thumbnail quiet while autoscrolling ----
 * Finished thumbnails arrive on the main thread and each emits
 * "row-changed" on the model. The thumbnail batching (below) blocks
 * the view's handler, but every other handler still runs, and its
 * periodic repaint invalidates the whole view under the scroll
 * cache. While the band autoscrolls, all row-changed handlers of the
 * model are blocked and that repaint is suppressed; the model data
 * still updates, and one repaint at the end shows the thumbnails.
 * rowchg_after() is exempt: it balances the emission hook that
 * marks spurious selection changes, blocking it would leak that
 * counter. Its block count is left exactly as it was. */

static void rowchg_after(GtkTreeModel* model, GtkTreePath* path,
                         GtkTreeIter* iter, gpointer data);

static void on_rubber_quiet_row_changed(GtkTreeModel* model, GtkTreePath* path,
                                        GtkTreeIter* iter, RubberState* st)
{
    st->quiet_events++;
}

/* the model of the view, with a reference, or NULL */
static GtkTreeModel* rubber_model(GtkWidget* w)
{
    GtkTreeModel* model = NULL;

    if (GTK_IS_TREE_VIEW(w))
        model = gtk_tree_view_get_model(GTK_TREE_VIEW(w));
    else if (g_object_class_find_property(G_OBJECT_GET_CLASS(w), "model"))
        g_object_get(w, "model", &model, NULL); /* already a reference */
    if (model && GTK_IS_TREE_VIEW(w))
        g_object_ref(model);
    return model;
}

static void rubber_quiet_start(RubberState* st)
{
    GtkTreeModel* model;
    guint sig;

    if (st->quiet_model)
        return;
    model = rubber_model(st->view);
    sig = g_signal_lookup("row-changed", GTK_TYPE_TREE_MODEL);
    if (!model || !sig)
    {
        g_clear_object(&model);
        return;
    }
    g_signal_handlers_block_matched(model, G_SIGNAL_MATCH_ID, sig, 0, NULL, NULL, NULL);
    g_signal_handlers_unblock_matched(model, G_SIGNAL_MATCH_ID | G_SIGNAL_MATCH_FUNC,
                                      sig, 0, NULL, (gpointer)rowchg_after, NULL);
    st->quiet_model = model;
    st->quiet_events = 0;
    st->quiet_handler = g_signal_connect(model, "row-changed",
                                         G_CALLBACK(on_rubber_quiet_row_changed), st);
    g_object_add_weak_pointer(G_OBJECT(model), (gpointer*)&st->quiet_model);
    g_object_unref(model);
    g_debug("rubber quiet: row-changed blocked");
}

/* ---- thumbnail decoding by libfm ----
 * libfm makes image thumbnails on a thread of its own, through the three functions
 * of gdk-pixbuf replaced below (which may start a glycin loader), and external
 * thumbnails through g_spawn_async(), replaced as well. Off the main thread they:
 *  - wait while a rubber band is autoscrolling,
 *  - run at the lowest CPU priority,
 *  - remember the pictures that failed, or are over libfm's pixel limit, and do not
 *    try them again until the file or the limit changes. */
extern gboolean fm_tame_thumbnailers; /* app-config.c; the low priority does not depend on it */
static gint thumb_hold;          /* atomic: autoscrolling */
static gpointer thumb_hold_owner; /* the RubberState that set it */

static GMutex thumb_fail_lock;
static GHashTable* thumb_failed; /* set of keys, also kept in thumb_fail_file */
static gchar* thumb_fail_file;

static void thumb_set_hold(gpointer owner, gboolean hold)
{
    if (hold)
        thumb_hold_owner = owner;
    else if (thumb_hold_owner != owner)
        return;
    else
        thumb_hold_owner = NULL;
    g_atomic_int_set(&thumb_hold, hold);
}

static gpointer thumb_real(const char* name)
{
    static gpointer lib; /* atomic */
    gpointer h = g_atomic_pointer_get(&lib);

    if (!h)
    {
        h = dlopen("libgdk_pixbuf-2.0.so.0", RTLD_LAZY);
        g_atomic_pointer_set(&lib, h);
    }
    return dlsym(h, name);
}

/* TRUE only on libfm's thumbnail thread, which it names "loader". "Not the main
 * thread" is not enough: GTK and GIO worker threads decode pictures too. And
 * g_main_context_is_owner() cannot even tell the main thread: it is FALSE there
 * until gtk_main() runs, so the whole program ended up at nice 19. */
static gboolean thumb_thread(void)
{
    char name[16] = "";

    if ((pid_t)syscall(SYS_gettid) == getpid())
        return FALSE; /* the main thread, in or out of its main loop */
    return prctl(PR_GET_NAME, name, 0, 0, 0) == 0 && strcmp(name, "loader") == 0;
}

/* called before decoding: TRUE on the thumbnail thread */
static gboolean thumb_gate(void)
{
    int i;

    if (!thumb_thread())
        return FALSE;
    /* bounded, so that nothing can hang on a flag left set */
    for (i = 0; i < 1200 && fm_tame_thumbnailers && g_atomic_int_get(&thumb_hold); i++)
        g_usleep(50000);
    return TRUE;
}

/* for this thread only; a loader started from it inherits the priority */
static void thumb_low_priority(void)
{
    if (setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 19) != 0)
        g_debug("thumbnail priority: %s", g_strerror(errno));
}

/* the key of source picture @path; NULL for anything else, the cached thumbnails
 * among them, which libfm reads with the same functions */
static gchar* thumb_key(const char* path)
{
    GStatBuf st;
    gchar *cache, *old, *esc, *key = NULL;

    cache = g_build_filename(g_get_user_cache_dir(), "thumbnails", "", NULL);
    old = g_build_filename(g_get_home_dir(), ".thumbnails", "", NULL);
    if (!g_str_has_prefix(path, cache) && !g_str_has_prefix(path, old) &&
        g_stat(path, &st) == 0 && S_ISREG(st.st_mode))
    {
        esc = g_strescape(path, NULL);
        key = g_strdup_printf("%d %" G_GINT64_FORMAT " %" G_GINT64_FORMAT " %s",
                              fm_config->thumbnail_max, (gint64)st.st_size,
                              (gint64)st.st_mtime, esc);
        g_free(esc);
    }
    g_free(cache);
    g_free(old);
    return key;
}

static void thumb_load_failures(void) /* with the lock held */
{
    gchar *text = NULL, **lines;
    int i;

    if (thumb_failed)
        return;
    thumb_failed = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    thumb_fail_file = g_build_filename(g_get_user_cache_dir(), "pcmanfm",
                                       "thumbnail-failures", NULL);
    if (!g_file_get_contents(thumb_fail_file, &text, NULL, NULL))
        return;
    lines = g_strsplit(text, "\n", -1);
    for (i = 0; lines[i]; i++)
        if (lines[i][0])
            g_hash_table_add(thumb_failed, g_strdup(lines[i]));
    g_strfreev(lines);
    g_free(text);
}

static gboolean thumb_has_failed(const gchar* key)
{
    gboolean found;

    if (!fm_tame_thumbnailers)
        return FALSE;
    g_mutex_lock(&thumb_fail_lock);
    thumb_load_failures();
    found = g_hash_table_contains(thumb_failed, key);
    g_mutex_unlock(&thumb_fail_lock);
    return found;
}

static void thumb_add_failure(const gchar* key)
{
    if (!fm_tame_thumbnailers)
        return;
    g_mutex_lock(&thumb_fail_lock);
    thumb_load_failures();
    if (g_hash_table_add(thumb_failed, g_strdup(key)))
    {
        gchar* dir = g_path_get_dirname(thumb_fail_file);
        FILE* f;

        g_mkdir_with_parents(dir, 0700);
        f = g_fopen(thumb_fail_file, "a");
        if (f)
        {
            fprintf(f, "%s\n", key);
            fclose(f);
        }
        g_free(dir);
    }
    g_mutex_unlock(&thumb_fail_lock);
}

GdkPixbufFormat* gdk_pixbuf_get_file_info(const gchar* filename, gint* width, gint* height)
{
    GdkPixbufFormat* (*real)(const gchar*, gint*, gint*) = thumb_real("gdk_pixbuf_get_file_info");
    GdkPixbufFormat* format;
    gchar* key = NULL;
    gint w = 0, h = 0;

    if (thumb_gate())
    {
        thumb_low_priority();
        key = thumb_key(filename);
    }
    if (!key)
        return real(filename, width, height);
    if (thumb_has_failed(key))
    {
        /* a size over any limit: libfm gives up without decoding */
        if (width)
            *width = 32768;
        if (height)
            *height = 32768;
        g_free(key);
        return NULL;
    }
    format = real(filename, &w, &h);
    if (format)
    {
        if (width)
            *width = w;
        if (height)
            *height = h;
        /* libfm's own test: it will not decode this one */
        if (fm_config->thumbnail_max > 0 &&
            (gint64)w * h > ((gint64)fm_config->thumbnail_max << 10))
            thumb_add_failure(key);
    }
    g_free(key);
    return format;
}

GdkPixbuf* gdk_pixbuf_new_from_file(const char* filename, GError** error)
{
    GdkPixbuf* (*real)(const char*, GError**) = thumb_real("gdk_pixbuf_new_from_file");
    GdkPixbuf* pix;
    GError* err = NULL;
    gchar* key = NULL;

    if (thumb_gate())
    {
        thumb_low_priority();
        key = thumb_key(filename);
    }
    if (!key)
        return real(filename, error);
    if (thumb_has_failed(key))
    {
        g_set_error_literal(error, GDK_PIXBUF_ERROR, GDK_PIXBUF_ERROR_FAILED,
                            "failed before");
        g_free(key);
        return NULL;
    }
    pix = real(filename, &err);
    /* a file that cannot be opened or a lack of memory may pass: try those again */
    if (!pix && err && err->domain == GDK_PIXBUF_ERROR &&
        err->code != GDK_PIXBUF_ERROR_INSUFFICIENT_MEMORY)
        thumb_add_failure(key);
    if (err)
        g_propagate_error(error, err);
    g_free(key);
    return pix;
}

/* External thumbnailers (video, audio, documents, pictures over the limit): libfm
 * starts them with g_spawn_async() and awaits them with g_child_watch_add(), both on
 * its thumbnail thread. Spawns from the main thread are left alone. */
static GHashTable* thumb_running; /* pid -> key; under thumb_fail_lock */

typedef struct
{
    GChildWatchFunc func;
    gpointer data;
} ThumbWatch;

/* key of the file that this command is to make a thumbnail of, or NULL */
static gchar* thumb_command_key(gchar** argv)
{
    int i;

    for (i = 1; argv[0] && argv[i]; i++)
    {
        gchar* path = g_str_has_prefix(argv[i], "file://")
                          ? g_filename_from_uri(argv[i], NULL, NULL)
                          : g_path_is_absolute(argv[i]) ? g_strdup(argv[i]) : NULL;
        gchar* key = path ? thumb_key(path) : NULL;

        g_free(path);
        if (key)
        {
            /* another thumbnailer may well succeed: one record for each */
            gchar* full = g_strconcat(key, " ", argv[0], NULL);

            g_free(key);
            return full;
        }
    }
    return NULL;
}

gboolean g_spawn_async(const gchar* dir, gchar** argv, gchar** envp, GSpawnFlags flags,
                       GSpawnChildSetupFunc setup, gpointer data, GPid* pid, GError** error)
{
    typedef gboolean (*Spawn)(const gchar*, gchar**, gchar**, GSpawnFlags,
                              GSpawnChildSetupFunc, gpointer, GPid*, GError**);
    Spawn real = (Spawn)dlsym(dlopen("libglib-2.0.so.0", RTLD_LAZY), "g_spawn_async");
    gchar* key = NULL;
    gboolean ok;

    if (thumb_gate())
    {
        thumb_low_priority(); /* inherited by the thumbnailer */
        key = thumb_command_key(argv);
    }
    if (key && thumb_has_failed(key))
    {
        g_set_error_literal(error, G_SPAWN_ERROR, G_SPAWN_ERROR_FAILED, "failed before");
        g_free(key);
        return FALSE;
    }
    ok = real(dir, argv, envp, flags, setup, data, pid, error);
    if (ok && key && pid)
    {
        g_mutex_lock(&thumb_fail_lock);
        if (!thumb_running)
            thumb_running = g_hash_table_new_full(NULL, NULL, NULL, g_free);
        g_hash_table_insert(thumb_running, GINT_TO_POINTER(*pid), key);
        key = NULL;
        g_mutex_unlock(&thumb_fail_lock);
    }
    g_free(key);
    return ok;
}

static void on_thumbnailer_exit(GPid pid, gint status, gpointer data)
{
    ThumbWatch* watch = data;
    gchar* key;

    g_mutex_lock(&thumb_fail_lock);
    key = g_strdup(g_hash_table_lookup(thumb_running, GINT_TO_POINTER(pid)));
    g_hash_table_remove(thumb_running, GINT_TO_POINTER(pid));
    g_mutex_unlock(&thumb_fail_lock);
    /* one that was killed (cancelled, timed out) is not counted */
    if (key && WIFEXITED(status) && WEXITSTATUS(status) != 0)
        thumb_add_failure(key);
    g_free(key);
    watch->func(pid, status, watch->data);
}

guint g_child_watch_add(GPid pid, GChildWatchFunc func, gpointer data)
{
    gboolean ours;
    ThumbWatch* watch;

    g_mutex_lock(&thumb_fail_lock);
    ours = thumb_running && g_hash_table_contains(thumb_running, GINT_TO_POINTER(pid));
    g_mutex_unlock(&thumb_fail_lock);
    if (!ours)
        return g_child_watch_add_full(G_PRIORITY_DEFAULT, pid, func, data, NULL);
    watch = g_new(ThumbWatch, 1);
    watch->func = func;
    watch->data = data;
    return g_child_watch_add_full(G_PRIORITY_DEFAULT, pid, on_thumbnailer_exit, watch, g_free);
}

/* libfm uses this for the small picture inside a JPEG file */
GdkPixbuf* gdk_pixbuf_new_from_stream(GInputStream* stream, GCancellable* cancellable,
                                      GError** error)
{
    GdkPixbuf* (*real)(GInputStream*, GCancellable*, GError**) =
        thumb_real("gdk_pixbuf_new_from_stream");

    if (thumb_gate())
        thumb_low_priority();
    return real(stream, cancellable, error);
}

/* While the view autoscrolls, the rubber band keeps its columns (rows, if the view
 * scrolls sideways): the pointer position that ExoIconView reads is held on that
 * axis. Its band then changes only at the edge that scrolls. */
static struct
{
    GdkWindow* win; /* bin window of the scrolling view, or NULL */
    int axis;       /* the scroll axis, as in RubberState */
    int pos;        /* held coordinate on the other axis */
} band_lock;

/* Replaces the function of GDK for the whole program, libfm included, which is how
 * ExoIconView gets the held coordinate. The result is the same as GDK's own for
 * every other window, and while nothing is scrolling. */
GdkWindow* gdk_window_get_device_position(GdkWindow* window, GdkDevice* device,
                                          gint* x, gint* y, GdkModifierType* mask)
{
    gdouble dx = 0, dy = 0;
    GdkWindow* child = gdk_window_get_device_position_double(window, device, &dx, &dy, mask);
    gint ix = (gint)(dx < 0 ? dx - 0.5 : dx + 0.5);
    gint iy = (gint)(dy < 0 ? dy - 0.5 : dy + 0.5);

    if (window == band_lock.win)
    {
        if (band_lock.axis)
            ix = band_lock.pos;
        else
            iy = band_lock.pos;
    }
    if (x)
        *x = ix;
    if (y)
        *y = iy;
    return child;
}

/* A file name or thumbnail that scrolls into view a few pixels per frame would be
 * laid out and drawn again for every one of those frames. While the scroll cache is
 * rendering, each is drawn once into a surface of its own and copied from there. */
#define CELL_CACHE_MAX 600

typedef struct
{
    cairo_surface_t* surface;
    GObject* pixbuf; /* held, so that its address is not reused for another picture */
    gpointer info;   /* FmFileInfo, likewise */
} CellImage;

typedef void (*CellRender)(GtkCellRenderer*, cairo_t*, GtkWidget*, const GdkRectangle*,
                           const GdkRectangle*, GtkCellRendererState);

static GHashTable* cell_images;
static gboolean cell_cache_on; /* only inside cache_render() */
static CellRender text_render_orig, pixbuf_render_orig;

static void cell_image_free(gpointer data)
{
    CellImage* img = data;

    cairo_surface_destroy(img->surface);
    g_clear_object(&img->pixbuf);
    if (img->info)
        fm_file_info_unref(img->info);
    g_free(img);
}

static void cell_render_cached(GtkCellRenderer* cell, cairo_t* cr, GtkWidget* widget,
                               const GdkRectangle* bg, const GdkRectangle* area,
                               GtkCellRendererState flags, gboolean is_text)
{
    CellRender render = is_text ? text_render_orig : pixbuf_render_orig;
    GObject* pixbuf = NULL;
    gpointer info = NULL;
    gchar *text = NULL, *key;
    CellImage* img;

    /* hover and focus have side effects in libfm: leave those alone */
    if (!cell_cache_on || bg->width <= 0 || bg->height <= 0 ||
        (flags & (GTK_CELL_RENDERER_PRELIT | GTK_CELL_RENDERER_FOCUSED)))
    {
        render(cell, cr, widget, bg, area, flags);
        return;
    }
    if (is_text)
        g_object_get(cell, "text", &text, NULL);
    else
        g_object_get(cell, "pixbuf", &pixbuf, "info", &info, NULL);
    key = g_strdup_printf("%p %p %p %x %d %d %d %d %d %d %s", (void*)cell, (void*)pixbuf, info,
                          flags, bg->width, bg->height, area->x - bg->x, area->y - bg->y,
                          area->width, area->height, text ? text : "");
    g_free(text);
    if (!cell_images)
        cell_images = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, cell_image_free);
    img = g_hash_table_lookup(cell_images, key);
    if (img)
    {
        g_free(key);
        g_clear_object(&pixbuf);
        if (info)
            fm_file_info_unref(info);
    }
    else
    {
        cairo_t* own;

        if (g_hash_table_size(cell_images) >= CELL_CACHE_MAX)
            g_hash_table_remove_all(cell_images);
        img = g_new0(CellImage, 1);
        img->pixbuf = pixbuf;
        img->info = info;
        img->surface = cairo_surface_create_similar(cairo_get_target(cr),
                                                    CAIRO_CONTENT_COLOR_ALPHA,
                                                    bg->width, bg->height);
        own = cairo_create(img->surface);
        cairo_translate(own, -bg->x, -bg->y);
        render(cell, own, widget, bg, area, flags);
        cairo_destroy(own);
        g_hash_table_insert(cell_images, key, img);
    }
    cairo_save(cr);
    cairo_set_source_surface(cr, img->surface, bg->x, bg->y);
    cairo_rectangle(cr, bg->x, bg->y, bg->width, bg->height);
    cairo_fill(cr);
    cairo_restore(cr);
}

static void text_render_cached(GtkCellRenderer* cell, cairo_t* cr, GtkWidget* widget,
                               const GdkRectangle* bg, const GdkRectangle* area,
                               GtkCellRendererState flags)
{
    cell_render_cached(cell, cr, widget, bg, area, flags, TRUE);
}

static void pixbuf_render_cached(GtkCellRenderer* cell, cairo_t* cr, GtkWidget* widget,
                                 const GdkRectangle* bg, const GdkRectangle* area,
                                 GtkCellRendererState flags)
{
    cell_render_cached(cell, cr, widget, bg, area, flags, FALSE);
}

/* put ourselves in front of libfm's two renderers, once per program */
static void cell_cache_hook(void)
{
    GType text = g_type_from_name("FmCellRendererText");
    GType pixbuf = g_type_from_name("FmCellRendererPixbuf");

    if (text && !text_render_orig)
    {
        GtkCellRendererClass* k = g_type_class_ref(text);

        text_render_orig = k->render;
        k->render = text_render_cached;
    }
    if (pixbuf && !pixbuf_render_orig)
    {
        GtkCellRendererClass* k = g_type_class_ref(pixbuf);

        pixbuf_render_orig = k->render;
        k->render = pixbuf_render_cached;
    }
}

static void rubber_quiet_stop(RubberState* st)
{
    GtkTreeModel* model = st->quiet_model;
    guint sig;

    if (!model)
    {
        st->quiet_handler = 0;
        return;
    }
    st->quiet_model = NULL;
    g_object_remove_weak_pointer(G_OBJECT(model), (gpointer*)&st->quiet_model);
    if (st->quiet_handler)
        g_signal_handler_disconnect(model, st->quiet_handler);
    st->quiet_handler = 0;
    sig = g_signal_lookup("row-changed", GTK_TYPE_TREE_MODEL);
    g_signal_handlers_block_matched(model, G_SIGNAL_MATCH_ID | G_SIGNAL_MATCH_FUNC,
                                    sig, 0, NULL, (gpointer)rowchg_after, NULL);
    g_signal_handlers_unblock_matched(model, G_SIGNAL_MATCH_ID, sig, 0, NULL, NULL, NULL);
    g_debug("rubber quiet: %u row changes held back", st->quiet_events);
    if (st->quiet_events && !gtk_widget_in_destruction(st->view))
        gtk_widget_queue_draw(st->view); /* show the thumbnails that arrived */
    st->quiet_events = 0;
}

/* the band of @w is autoscrolling: no thumbnail repaints, see below */
static gboolean rubber_scrolling(GtkWidget* w)
{
    RubberState* st = w ? g_object_get_data(G_OBJECT(w), RUBBER_KEY) : NULL;

    return st && st->timer != 0;
}

static void rubber_timer_gone(gpointer data)
{
    g_object_unref(((RubberState*)data)->view);
}

/* ---- scroll cache ----
 *
 * gdk_window_move() invalidates the whole view, so every step of the autoscroll made the
 * icon view render every visible icon again, shaping every file name with Pango (more than
 * half of the CPU time of a drag). While we scroll, the rendered pixels are kept in a
 * surface that is used as a ring: the row of the bin window at y lives in the row y mod
 * height (columns likewise when scrolling sideways). A step renders only the strip that
 * came into view and what the view itself invalidated (rubber band edge, items whose
 * selection changed), then the ring is copied to the screen in two pieces. */

/* @v divided by @n, rounded down */
static int cache_cell(int v, int n)
{
    return v >= 0 ? v / n : -((n - 1 - v) / n);
}

/* all invalidations of the bin window pass here */
static void cache_invalidated(GdkWindow* win, cairo_region_t* region)
{
    RubberState* st = g_object_get_data(G_OBJECT(win), RUBBER_KEY);
    cairo_rectangle_int_t r, vis;
    int i, x, y;

    if (!st || !st->dirty)
        return;
    gdk_window_get_position(win, &x, &y);
    vis.x = -x;
    vis.y = -y;
    vis.width = gtk_widget_get_allocated_width(st->view);
    vis.height = gtk_widget_get_allocated_height(st->view);
    /* moving the bin window invalidates all of it: that is what the cache is for */
    if (st->stepping && cairo_region_contains_rectangle(region, &vis) == CAIRO_REGION_OVERLAP_IN)
        return;
    for (i = 0; i < cairo_region_num_rectangles(region); i++)
    {
        cairo_region_get_rectangle(region, i, &r);
        /* Scrolling up or down, the view invalidates the sides of the rubber band over their
         * whole height on every step. A side that has not moved comes 1 pixel wide, one
         * that has moved at least 2 wide (from the old place to the new one). */
        if (st->stepping && st->axis && r.width == 1)
            continue;
        /* the view invalidates the edges of the band as if they were 1 pixel wide, but a
         * theme may draw a wider border or round corners: what is not rendered again here
         * would stay in the cache and travel along with the icons */
        r.x -= RUBBER_EDGE;
        r.y -= RUBBER_EDGE;
        r.width += 2 * RUBBER_EDGE;
        r.height += 2 * RUBBER_EDGE;
        cairo_region_union_rectangle(st->dirty, &r);
    }
}

static void cache_drop(RubberState* st)
{
    if (cell_images)
        g_hash_table_remove_all(cell_images);
    if (st->bin)
    {
        if (!gdk_window_is_destroyed(st->bin))
        {
            gdk_window_set_invalidate_handler(st->bin, NULL);
            g_object_set_data(G_OBJECT(st->bin), RUBBER_KEY, NULL);
        }
        g_clear_object(&st->bin);
        gtk_widget_queue_draw(st->view); /* one clean repaint */
    }
    g_clear_pointer(&st->cache, cairo_surface_destroy);
    g_clear_pointer(&st->dirty, cairo_region_destroy);
}

static void cache_start(RubberState* st, GdkWindow* bin)
{
    cell_cache_hook();
    if (st->bin || g_getenv("PCMANFM_NO_SCROLL_CACHE"))
        return;
    st->bin = g_object_ref(bin);
    st->dirty = cairo_region_create();
    g_object_set_data(G_OBJECT(bin), RUBBER_KEY, st);
    gdk_window_set_invalidate_handler(bin, cache_invalidated);
}

/* let the view draw @region (bin window coordinates) into the ring */
static void cache_render(RubberState* st, cairo_region_t* region, int bx, int by)
{
    int len = st->axis ? st->ch : st->cw;
    cairo_rectangle_int_t ext, r;
    int k, i;

    if (cairo_region_is_empty(region))
        return;
    cairo_region_get_extents(region, &ext);
    for (k = cache_cell(st->axis ? ext.y : ext.x, len);
         k <= cache_cell(st->axis ? ext.y + ext.height - 1 : ext.x + ext.width - 1, len); k++)
    {
        cairo_t* cr = cairo_create(st->cache);

        /* from here on: bin window coordinates */
        cairo_translate(cr, st->axis ? bx : -k * len, st->axis ? -k * len : by);
        for (i = 0; i < cairo_region_num_rectangles(region); i++)
        {
            cairo_region_get_rectangle(region, i, &r);
            cairo_rectangle(cr, r.x, r.y, r.width, r.height);
        }
        cairo_clip(cr);
        cairo_rectangle(cr, st->axis ? -bx : k * len, st->axis ? k * len : -by, st->cw, st->ch);
        cairo_clip(cr);
        /* the view's background is (partly) the parent's: keep ours transparent */
        cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
        cairo_paint(cr);
        cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
        cairo_translate(cr, -bx, -by); /* widget coordinates, as the view expects them */
        cell_cache_on = TRUE;
        GTK_WIDGET_GET_CLASS(st->view)->draw(st->view, cr);
        cell_cache_on = FALSE;
        cairo_destroy(cr);
    }
}

/* runs before the view draws itself */
static gboolean on_rubber_draw(GtkWidget* w, cairo_t* cr, RubberState* st)
{
    cairo_rectangle_int_t vis;
    cairo_region_t* todo;
    int bx, by, W, H, s, len, k;

    st->painted = TRUE;
    if (!st->bin || gdk_window_is_destroyed(st->bin) || !gtk_cairo_should_draw_window(cr, st->bin))
        return FALSE;
    W = gtk_widget_get_allocated_width(w);
    H = gtk_widget_get_allocated_height(w);
    gdk_window_get_position(st->bin, &bx, &by);
    if (!st->cache || st->cw != W || st->ch != H || st->cross != (st->axis ? bx : by))
    {
        g_clear_pointer(&st->cache, cairo_surface_destroy);
        st->cache = gdk_window_create_similar_surface(gtk_widget_get_window(w), CAIRO_CONTENT_COLOR_ALPHA, W, H);
        st->cw = W;
        st->ch = H;
        st->cross = st->axis ? bx : by;
        st->lo = st->hi = 0;
    }
    vis.x = -bx;
    vis.y = -by;
    vis.width = W;
    vis.height = H;
    s = st->axis ? -by : -bx;
    len = st->axis ? H : W;

    /* to render: what was invalidated, and all of the view that the ring does not hold */
    cairo_region_intersect_rectangle(st->dirty, &vis);
    todo = cairo_region_create_rectangle(&vis);
    if (st->hi > st->lo)
    {
        cairo_rectangle_int_t have = vis;

        if (st->axis)
        {
            have.y = st->lo;
            have.height = st->hi - st->lo;
        }
        else
        {
            have.x = st->lo;
            have.width = st->hi - st->lo;
        }
        cairo_region_subtract_rectangle(todo, &have);
    }
    cairo_region_union(todo, st->dirty);
    cache_render(st, todo, bx, by);
    cairo_region_destroy(todo);
    cairo_region_destroy(st->dirty);
    st->dirty = cairo_region_create();
    st->lo = s;
    st->hi = s + len;

    for (k = cache_cell(s, len); k <= cache_cell(s + len - 1, len); k++)
    {
        int ox = st->axis ? 0 : k * len + bx;
        int oy = st->axis ? k * len + by : 0;

        cairo_save(cr);
        cairo_rectangle(cr, 0, 0, W, H);
        cairo_clip(cr);
        cairo_set_source_surface(cr, st->cache, ox, oy);
        cairo_rectangle(cr, ox, oy, W, H);
        cairo_fill(cr);
        cairo_restore(cr);
    }
    return TRUE;
}

static void rubber_stop(RubberState* st)
{
    rubber_quiet_stop(st);
    thumb_set_hold(st, FALSE);
    if (st->bin && band_lock.win == st->bin)
        band_lock.win = NULL;
    cache_drop(st);
    if (st->timer)
    {
        guint id = st->timer;

        st->timer = 0;
        if (st->synced)
            gtk_widget_remove_tick_callback(st->view, id);
        else
            g_source_remove(id); /* releases the reference to the view */
    }
}

/* the view can still be scrolled in direction @dir */
static gboolean rubber_can_scroll(GtkAdjustment* adj, int dir)
{
    gdouble value = gtk_adjustment_get_value(adj);

    if (dir < 0)
        return value > gtk_adjustment_get_lower(adj) + 0.01;
    if (dir > 0)
        return value < gtk_adjustment_get_upper(adj) - gtk_adjustment_get_page_size(adj) - 0.01;
    return FALSE;
}

static void rubber_axis(GtkAdjustment* adj, gdouble* pos, int* dir);

/* a rubber band is up in @w: libfm holds a grab for the icon views, the list view
 * knows itself */
static gboolean rubber_active(GtkWidget* w)
{
    if (GTK_IS_TREE_VIEW(w))
        return gtk_tree_view_is_rubber_banding_active(GTK_TREE_VIEW(w));
    return gtk_widget_has_grab(w);
}

/* the list view's own autoscroll, and anything else that moves the view while its
 * band is up, is put back: only our steps may scroll it, see above */
static void on_rubber_vadj_changed(GtkAdjustment* adj, RubberState* st)
{
    gdouble value = gtk_adjustment_get_value(adj);

    if (st->stepping || !rubber_active(st->view))
    {
        st->last_v = value;
        return;
    }
    if (value != st->last_v)
    {
        st->stepping = TRUE;
        gtk_adjustment_set_value(adj, st->last_v);
        st->stepping = FALSE;
    }
}

static void rubber_watch_vadj(RubberState* st, GtkAdjustment* vadj)
{
    if (!vadj || st->vadj == vadj)
        return;
    if (st->vadj)
    {
        g_signal_handlers_disconnect_by_func(st->vadj, on_rubber_vadj_changed, st);
        g_object_unref(st->vadj);
    }
    st->vadj = g_object_ref(vadj);
    st->last_v = gtk_adjustment_get_value(vadj);
    g_signal_connect(vadj, "value-changed", G_CALLBACK(on_rubber_vadj_changed), st);
}

/* one step of the autoscroll, while the pointer is at the edge of the view; @now is the time
 * in microseconds; FALSE: it is over */
static gboolean rubber_step(RubberState* st, gint64 now)
{
    GtkWidget* w = st->view;
    GtkAdjustment *hadj, *vadj;
    GdkSeat* seat;
    GdkDevice* ptr;
    GdkWindow* bin;
    GdkModifierType mask = 0;
    GdkEvent* ev;
    gdouble px, speed = fm_rubber_scroll_speed;
    gint bx = 0, by = 0;

    if (!gtk_widget_get_realized(w) || !rubber_active(w) || speed <= 0)
    {
        st->ramped = FALSE; /* released, or the view is gone */
        goto stop;
    }
    hadj = gtk_scrollable_get_hadjustment(GTK_SCROLLABLE(w));
    vadj = gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(w));
    seat = gdk_display_get_default_seat(gtk_widget_get_display(w));
    ptr = seat ? gdk_seat_get_pointer(seat) : NULL;
    bin = drop_view_bin_window(w);
    if (!hadj || !vadj || !ptr || !bin)
        goto stop;
    gdk_window_get_device_position(bin, ptr, &bx, &by, &mask);
    if (!(mask & GDK_BUTTON1_MASK))
    {
        st->ramped = FALSE; /* released */
        goto stop;
    }
    /* The motion event that would stop the scrolling can sit in the
     * queue while the program is busy (thumbnailers, a folder with
     * thousands of pictures): decide from where the pointer is now,
     * not from the direction the last handled motion left behind.
     * Back inside the view, out of the edge zone, the scrolling
     * stops here, without waiting for that event. */
    {
        gdouble pos_x = bx, pos_y = by;
        int dx, dy;

        if (GTK_IS_TREE_VIEW(w)) /* bin window y is in the visible part, not the whole list */
            pos_y += gtk_adjustment_get_value(vadj);
        rubber_axis(hadj, &pos_x, &dx);
        rubber_axis(vadj, &pos_y, &dy);
        if (GTK_IS_TREE_VIEW(w))
            dx = 0; /* the selection is by row */
        if (!dx && !dy)
        {
            st->ramped = FALSE; /* back into the view */
            st->since_us = now;
            goto stop;
        }
        st->dir_x = dx;
        st->dir_y = dy;
    }
    if (!rubber_can_scroll(hadj, st->dir_x))
        st->dir_x = 0;
    if (!rubber_can_scroll(vadj, st->dir_y))
        st->dir_y = 0;
    if (!st->dir_x && !st->dir_y)
        goto stop; /* a motion of the pointer starts it again */
    if (!st->last_us) /* the first frame only sets the time */
    {
        st->last_us = st->since_us = now;
        return TRUE;
    }
    /* the timer is stopped whenever the scrolling is interrupted (the pointer leaves the
       edge zone, the end is reached, the button is released), so this counts uninterrupted
       time. Once reached, the ramp speed is held (st->ramped) even if the timer stops and
       starts again while the pointer is still outside the view: moving the pointer a bit
       back towards the view must not drop the speed to the slowest again. It is given up
       only when the button is released or the pointer moves back into the view. */
    if (fm_rubber_ramp && (st->ramped ||
                           now - st->since_us >= (gint64)fm_rubber_ramp_secs * 1000000))
    {
        st->ramped = TRUE;
        speed *= fm_rubber_ramp_factor;
    }
    px = speed * (now - st->last_us) / 1000000.0;
    st->last_us = now;
    st->px = MIN(px, speed * 0.25); /* not a jump after the program has been busy */

    ev = gdk_event_new(GDK_MOTION_NOTIFY);
    ev->motion.window = g_object_ref(bin);
    ev->motion.send_event = TRUE;
    ev->motion.time = GDK_CURRENT_TIME;
    ev->motion.x = bx;
    ev->motion.y = by;
    ev->motion.state = mask;
    gdk_event_set_device(ev, ptr);
    rubber_synth = TRUE;
    st->axis = st->dir_y ? 1 : 0;
    if (!GTK_IS_TREE_VIEW(w))
        cache_start(st, bin);
    thumb_set_hold(st, TRUE);
    /* hold the other axis where it is when the scrolling begins */
    if (!GTK_IS_TREE_VIEW(w) && st->bin == bin && band_lock.win != bin)
    {
        band_lock.axis = st->axis;
        band_lock.pos = st->axis ? bx : by;
        band_lock.win = bin;
    }
    st->painted = FALSE;
    gtk_main_do_event(ev); /* on_rubber_motion() does the scrolling; "current event" is set while it runs */
    rubber_synth = FALSE;
    gdk_event_free(ev);
#ifdef GDK_WINDOWING_X11
    /* Paint now, unless libfm has done so while scrolling (1.3.2 does, later sources leave
     * it to GTK). The frame clock of GTK paces itself at 60 Hz unless a compositor tells it
     * the refresh rate, whatever fm_rubber_scroll_rate says. (A window that waits for the
     * compositor is frozen, so this does nothing then.) */
    if (!st->synced && !st->painted && gtk_widget_get_realized(w) && GDK_IS_X11_DISPLAY(gtk_widget_get_display(w)))
    {
        G_GNUC_BEGIN_IGNORE_DEPRECATIONS
        gdk_window_process_updates(gtk_widget_get_window(w), TRUE);
        G_GNUC_END_IGNORE_DEPRECATIONS
        gdk_display_flush(gtk_widget_get_display(w));
    }
#endif
    return TRUE;

stop:
    rubber_quiet_stop(st);
    thumb_set_hold(st, FALSE);
    if (st->bin && band_lock.win == st->bin)
        band_lock.win = NULL;
    cache_drop(st);
    st->timer = 0; /* the source or callback ends with the return */
    return FALSE;
}

/* the timer: fm_rubber_scroll_rate times per second */
static gboolean rubber_timer_tick(gpointer data)
{
    if (g_source_is_destroyed(g_main_current_source()))
        return G_SOURCE_REMOVE;
    return rubber_step(data, g_get_monotonic_time());
}

/* the tick callback: once per frame of the display */
static gboolean rubber_frame_tick(GtkWidget* w, GdkFrameClock* clock, gpointer data)
{
    return rubber_step(data, gdk_frame_clock_get_frame_time(clock));
}

static void rubber_start(RubberState* st)
{
    rubber_quiet_start(st);
    if (st->timer)
        return;
    st->last_us = 0;
    st->synced = fm_rubber_scroll_sync;
    if (st->synced)
        st->timer = gtk_widget_add_tick_callback(st->view, rubber_frame_tick, st, NULL);
    else
    {
        g_object_ref(st->view);
        st->timer = g_timeout_add_full(G_PRIORITY_DEFAULT,
                                       MAX(1, (guint)(1000.0 / CLAMP(fm_rubber_scroll_rate, 10, 500) + 0.5)),
                                       rubber_timer_tick, st, rubber_timer_gone);
    }
}

/* keep @pos (a coordinate in the scrolled window of the view) inside the visible part and
 * tell whether it is in the zone where the scrolling starts */
static void rubber_axis(GtkAdjustment* adj, gdouble* pos, int* dir)
{
    gdouble value = gtk_adjustment_get_value(adj);
    gdouble page = gtk_adjustment_get_page_size(adj);
    gdouble range = gtk_adjustment_get_upper(adj) - gtk_adjustment_get_lower(adj);
    gdouble rel = *pos - value; /* where in the visible part */

    *dir = 0;
    if (range > page + 0.5)
    {
        if (rel < RUBBER_ZONE)
            *dir = -1;
        else if (rel > page - RUBBER_ZONE)
            *dir = 1;
    }
    if (page > 4)
        *pos = CLAMP(*pos, value + 1, value + page - 2);
}

/* before the view's own handler */
static gboolean on_rubber_motion(GtkWidget* w, GdkEventMotion* ev, RubberState* st)
{
    GtkAdjustment *hadj, *vadj;
    gdouble x, y;
    int dx, dy;

    if (rubber_update) /* let the list view update its band selection */
        return FALSE;
    if (!rubber_active(w))
    {
        st->ramped = FALSE;
        rubber_stop(st);
        return FALSE;
    }
    hadj = gtk_scrollable_get_hadjustment(GTK_SCROLLABLE(w));
    vadj = gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(w));
    if (!hadj || !vadj)
        return FALSE;
    if (rubber_synth) /* our timer: scroll here, inside the event */
    {
        st->stepping = TRUE;
        if (st->dir_x)
            gtk_adjustment_set_value(hadj, gtk_adjustment_get_value(hadj) + st->dir_x * st->px);
        if (st->dir_y)
            gtk_adjustment_set_value(vadj, gtk_adjustment_get_value(vadj) + st->dir_y * st->px);
        st->stepping = FALSE;
        if (GTK_IS_TREE_VIEW(w))
        {
            /* GtkTreeView updates its band selection from the real pointer
             * position and the new scroll position, but only when it gets a
             * motion event: give it one, or the selection would only catch
             * up on its own 150 ms autoscroll timer */
            GdkEvent* upd = gdk_event_copy((GdkEvent*)ev);

            rubber_update = TRUE;
            gtk_widget_event(w, upd);
            rubber_update = FALSE;
            gdk_event_free(upd);
        }
        return TRUE; /* the view's handler has nothing to do: the pointer has not moved */
    }
    if (GTK_IS_TREE_VIEW(w))
    {
        /* bin window y is where in the visible part, not in the whole
         * list, and only vertically: the selection is by row, and the
         * strip left of the search results is always at the left edge */
        rubber_watch_vadj(st, vadj);
        y = ev->y + gtk_adjustment_get_value(vadj);
        rubber_axis(vadj, &y, &dy);
        dx = 0;
        /* the event's coordinates can lag behind the autoscroll, as
         * below: ask the device where the pointer is now */
        {
            GdkWindow* bin = drop_view_bin_window(w);
            GdkDevice* device = gdk_event_get_device((GdkEvent*)ev);

            if (bin && device)
            {
                gint bx, by;
                gdouble py;

                gdk_window_get_device_position(bin, device, &bx, &by, NULL);
                py = by + gtk_adjustment_get_value(vadj);
                rubber_axis(vadj, &py, &dy);
            }
        }
        ev->y = y - gtk_adjustment_get_value(vadj);
    }
    else
    {
        x = ev->x;
        y = ev->y;
        rubber_axis(hadj, &x, &dx);
        rubber_axis(vadj, &y, &dy);
        /* The event's coordinates can lag behind the autoscroll: by the
         * time it is handled the view has scrolled on, so a pointer still
         * outside the view can look as if it had moved back into it,
         * stopping the timer and dropping the speed to the slowest.
         * Ask the device where the pointer is now, and decide the
         * direction from that. */
        {
            GdkWindow* bin = drop_view_bin_window(w);
            GdkDevice* device = gdk_event_get_device((GdkEvent*)ev);

            if (bin && device)
            {
                gint bx, by;
                gdouble px, py;

                gdk_window_get_device_position(bin, device, &bx, &by, NULL);
                px = bx;
                py = by;
                rubber_axis(hadj, &px, &dx);
                rubber_axis(vadj, &py, &dy);
            }
        }
        ev->x = x;
        ev->y = y;
    }
    st->dir_x = dx;
    st->dir_y = dy;
    if (fm_rubber_scroll_speed > 0 && (dx || dy))
        rubber_start(st);
    else
    {
        st->ramped = FALSE; /* back into the view: the held speed is given up */
        st->since_us = g_get_monotonic_time();
        rubber_stop(st);
    }
    /* While the band is held, a motion changes nothing that the next step does not
     * pick up, and libfm would hit-test every file for it. */
    if (st->timer && st->bin && band_lock.win == st->bin)
        return TRUE;
    return FALSE;
}

/* No wheel scrolling while a rubber band is up: the view only moves by the autoscroll above.
 * Connected to the icon views and the list view, so it runs before their own handlers (the
 * compact view scrolls by itself) and before the scrolled window gets the event. */
static gboolean on_rubber_scroll(GtkWidget* w, GdkEventScroll* ev, gpointer unused)
{
    if (GTK_IS_TREE_VIEW(w))
        return gtk_tree_view_is_rubber_banding_active(GTK_TREE_VIEW(w));
    return gtk_widget_has_grab(w); /* see on_rubber_motion() */
}

static void rubber_state_free(gpointer data)
{
    RubberState* st = data; /* the view is going away, so is its bin window */

    rubber_quiet_stop(st);
    if (st->vadj)
        g_signal_handlers_disconnect_by_func(st->vadj, on_rubber_vadj_changed, st);
    g_clear_object(&st->vadj);
    g_clear_object(&st->bin);
    g_clear_pointer(&st->cache, cairo_surface_destroy);
    g_clear_pointer(&st->dirty, cairo_region_destroy);
    thumb_set_hold(st, FALSE);
    g_free(data);
}

/* The release that ends libfm's rubber band may never come (grab broken, view
 * hidden), and libfm would keep its GTK grab: end the band ourselves. */
static void rubber_abandon(GtkWidget* w)
{
    GdkSeat* seat = gdk_display_get_default_seat(gtk_widget_get_display(w));
    GdkDevice* ptr = seat ? gdk_seat_get_pointer(seat) : NULL;
    GdkWindow* bin;

    if (GTK_IS_TREE_VIEW(w) || !gtk_widget_has_grab(w) || !ptr)
        return;
    bin = drop_view_bin_window(w);
    if (bin)
        drop_release_buttons(w, bin, ptr);
}

static gboolean on_rubber_grab_broken(GtkWidget* w, GdkEvent* ev, gpointer unused)
{
    if (!ev->grab_broken.keyboard)
        rubber_abandon(w);
    return FALSE;
}

static void rubber_attach(GtkWidget* w)
{
    RubberState* st;
    gboolean icons = strcmp(G_OBJECT_TYPE_NAME(w), "ExoIconView") == 0;

    if (icons || GTK_IS_TREE_VIEW(w))
        g_signal_connect(w, "scroll-event", G_CALLBACK(on_rubber_scroll), NULL);
    if ((!icons && !GTK_IS_TREE_VIEW(w))
        || g_object_get_data(G_OBJECT(w), RUBBER_KEY))
        return;
    st = g_new0(RubberState, 1);
    st->view = w;
    g_object_set_data_full(G_OBJECT(w), RUBBER_KEY, st, rubber_state_free);
    g_signal_connect(w, "motion-notify-event", G_CALLBACK(on_rubber_motion), st);
    g_signal_connect(w, "draw", G_CALLBACK(on_rubber_draw), st);
    g_signal_connect(w, "grab-broken-event", G_CALLBACK(on_rubber_grab_broken), NULL);
    g_signal_connect(w, "unmap", G_CALLBACK(rubber_abandon), NULL);
    if (GTK_IS_TREE_VIEW(w))
        rubber_watch_vadj(st, gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(w)));
}

static void rubber_detach(GtkWidget* w)
{
    RubberState* st = g_object_get_data(G_OBJECT(w), RUBBER_KEY);

    g_signal_handlers_disconnect_by_func(w, on_rubber_scroll, NULL); /* nothing on other widgets */
    if (!st)
        return;
    rubber_stop(st);
    g_signal_handlers_disconnect_by_func(w, on_rubber_motion, st);
    g_signal_handlers_disconnect_by_func(w, on_rubber_draw, st);
    g_signal_handlers_disconnect_by_func(w, on_rubber_grab_broken, NULL);
    g_signal_handlers_disconnect_by_func(w, rubber_abandon, NULL);
    if (st->vadj)
    {
        g_signal_handlers_disconnect_by_func(st->vadj, on_rubber_vadj_changed, st);
        g_object_unref(st->vadj);
        st->vadj = NULL;
    }
    g_object_set_data(G_OBJECT(w), RUBBER_KEY, NULL); /* frees st */
}
#else
static void rubber_attach(GtkWidget* w) { }
static void rubber_detach(GtkWidget* w) { }
static gboolean rubber_scrolling(GtkWidget* w) { return FALSE; }
#endif

/* ---- double click and Enter on a selection of several files ----
 *
 * libfm opens, on any activation of the view (double click, Enter, single
 * click mode), the WHOLE selection: fm_folder_view_item_clicked() only looks at
 * the activated item when nothing is selected. So a double click on one file
 * of a selection opens all of them, or, depending on whether the view has
 * already narrowed the selection down to the clicked file, one or a few. With
 * a selection of thousands of files that freezes the computer.
 *
 * The inner view's own activation signal ("item-activated" of the icon views,
 * "row-activated" of the list) is handled by libfm alone, and "clicked" comes
 * after the launch, so the handler of libfm is blocked here and a handler of
 * ours gets the signal instead. With fewer than two files selected it hands
 * over to libfm unchanged. Otherwise:
 *  - the pointer (double click, single click mode): only the file under the
 *    pointer is opened; the selection stays as it is;
 *  - the keyboard (Enter): all selected files are opened, but nothing if one
 *    of them is a folder, and above fm_open_confirm_limit files only after a
 *    confirmation (Preferences > Advanced; 0 = no question).
 * Which of the two it was is told by the event that is being handled.
 * Attached to every view that libfm makes, see _attach_drag_end(). */

extern int fm_open_confirm_limit; /* app-config.c */

#define GATE_KEY "fm-activate-gate" /* on the inner view: the id of the signal whose libfm handler is blocked */

static FmFileInfo* gate_info_at(FmFolderView* fv, GtkTreePath* path)
{
    FmFolderModel* model = fm_folder_view_get_model(fv);
    GtkTreeIter it;
    FmFileInfo* fi = NULL;

    if (model && path && gtk_tree_model_get_iter(GTK_TREE_MODEL(model), &it, path))
        gtk_tree_model_get(GTK_TREE_MODEL(model), &it, FM_FOLDER_MODEL_COL_INFO, &fi, -1);
    return fi; /* not a new reference */
}

static gboolean gate_confirm(GtkWidget* top, guint n)
{
    GtkWidget* dlg = gtk_message_dialog_new(GTK_WINDOW(top), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
                                            GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE,
                                            ngettext("Open %u selected file?", "Open %u selected files?", n), n);
    gint resp;

    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dlg), "%s",
                                             _("Each of them is opened with its default application."));
    gtk_dialog_add_buttons(GTK_DIALOG(dlg), _("_Cancel"), GTK_RESPONSE_CANCEL,
                           _("_Open"), GTK_RESPONSE_OK, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_CANCEL); /* a second Enter must not confirm */
    resp = gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
    return resp == GTK_RESPONSE_OK;
}

static void gate_launch(FmFolderView* fv, GtkWidget* top, FmFileInfoList* files, FmFileInfo* clicked)
{
    pcmanfm_launch_files(GTK_WINDOW(top), fm_file_info_list_peek_head_link(files), open_folder_func, top);
    g_signal_emit_by_name(fv, "clicked", FM_FV_ACTIVATED, clicked); /* as libfm does after launching */
}

/* Enter on several selected files: all of them, unless one is a folder, and above
 * fm_open_confirm_limit files after a question. @clicked: the item that was
 * activated, if any, only passed on to the "clicked" signal. */
static void gate_open_selected(FmFolderView* fv, GtkWidget* top, FmFileInfo* clicked)
{
    FmFileInfoList* files = fm_folder_view_dup_selected_files(fv);
    GList* l;
    gboolean has_dir = FALSE;
    guint n;

    if (!files)
        return;
    n = fm_file_info_list_get_length(files);
    for (l = fm_file_info_list_peek_head_link(files); l; l = l->next)
        if (fm_file_info_is_dir(FM_FILE_INFO(l->data)))
        {
            has_dir = TRUE;
            break;
        }
    if (!has_dir && (fm_open_confirm_limit <= 0 || n <= (guint)fm_open_confirm_limit
                     || gate_confirm(top, n)))
        gate_launch(fv, top, files, clicked);
    fm_file_info_list_unref(files);
}

extern gboolean fm_edit_desktop_files; /* app-config.c, Preferences > General */

static void gate_activated(GtkTreePath* path, FmTabPage* page)
{
    FmFolderView* fv = page->folder_view;
    GtkWidget* top;
    GdkEvent* ev;
    gboolean by_key;
    FmFileInfo* fi;
    FmFileInfoList* files;

    if (!fv)
        return;
    top = gtk_widget_get_toplevel(GTK_WIDGET(fv));
    if (fm_folder_view_get_n_selected_files(fv) < 2 || !G_TYPE_CHECK_INSTANCE_TYPE(top, fm_main_win_get_type()))
    {
        if (fm_edit_desktop_files && G_TYPE_CHECK_INSTANCE_TYPE(top, fm_main_win_get_type()))
        {
            /* libfm would run a .desktop file: do what it does (the selection, or else the activated
             * item, is launched, then "clicked" is sent), but through pcmanfm_launch_files() */
            gboolean handled = FALSE;

            files = fm_folder_view_dup_selected_files(fv);
            fi = gate_info_at(fv, path);
            if (!files && fi)
            {
                files = fm_file_info_list_new();
                fm_file_info_list_push_tail(files, fi);
            }
            if (files)
            {
                GList* l;

                for (l = fm_file_info_list_peek_head_link(files); l && !handled; l = l->next)
                    handled = fm_file_info_is_desktop_entry(FM_FILE_INFO(l->data))
                              && fm_path_is_native(fm_file_info_get_path(FM_FILE_INFO(l->data)));
                if (handled)
                {
                    g_object_ref(fv);
                    gate_launch(fv, top, files, fi);
                    g_object_unref(fv);
                }
                fm_file_info_list_unref(files);
            }
            if (handled)
                return;
        }
        fm_folder_view_item_clicked(fv, path, FM_FV_ACTIVATED); /* what libfm would have done */
        return;
    }
    ev = gtk_get_current_event();
    by_key = ev && (ev->type == GDK_KEY_PRESS || ev->type == GDK_KEY_RELEASE);
    if (ev)
        gdk_event_free(ev);
    g_object_ref(fv); /* the dialog runs a main loop */
    fi = gate_info_at(fv, path);
    if (!by_key)
    {
        if (fi)
        {
            files = fm_file_info_list_new();
            fm_file_info_list_push_tail(files, fi);
            gate_launch(fv, top, files, fi);
            fm_file_info_list_unref(files);
        }
    }
    else
        gate_open_selected(fv, top, fi);
    g_object_unref(fv);
}

static void gate_icon_activated(GtkWidget* view, GtkTreePath* path, FmTabPage* page)
{
    gate_activated(path, page);
}

static void gate_row_activated(GtkWidget* view, GtkTreePath* path, GtkTreeViewColumn* col, FmTabPage* page)
{
    gate_activated(path, page);
}

/* The menu key, Shift+F10 and Ctrl+Menu: libfm's handler of the view (on_key_press) would show
 * its own file or folder menu. With "classic right click menu" off the menu of main-win.c is
 * shown instead, and the key goes no further. */
extern gboolean fm_classic_context_menu; /* app-config.c */
void fm_main_win_ctx_menu_key(FmMainWin* win, FmFolderView* fv); /* main-win.c */

/* Enter with several files selected. ExoIconView only activates the item that has the
 * keyboard cursor, and a selection made with a rubber band or Ctrl+A leaves the cursor
 * unset (until a click or arrow key sets it): then Enter did nothing at all. So the key is
 * taken here, before the view sees it, whenever two or more files are selected. */
static gboolean gate_key_press(GtkWidget* view, GdkEventKey* ev, FmTabPage* page)
{
    FmFolderView* fv = page->folder_view;
    GtkWidget* top;
    guint mod;

    if (!fv)
        return FALSE;
    mod = ev->state & gtk_accelerator_get_default_mod_mask();
    if (!fm_classic_context_menu
        && ((ev->keyval == GDK_KEY_Menu && (mod == 0 || mod == GDK_CONTROL_MASK))
            || (ev->keyval == GDK_KEY_F10 && mod == GDK_SHIFT_MASK)))
    {
        top = gtk_widget_get_toplevel(GTK_WIDGET(fv));
        if (G_TYPE_CHECK_INSTANCE_TYPE(top, fm_main_win_get_type()))
        {
            fm_main_win_ctx_menu_key(FM_MAIN_WIN(top), fv);
            return TRUE;
        }
        return FALSE;
    }
    if (ev->keyval != GDK_KEY_Return && ev->keyval != GDK_KEY_KP_Enter && ev->keyval != GDK_KEY_ISO_Enter)
        return FALSE;
    if (mod)
        return FALSE;
    top = gtk_widget_get_toplevel(GTK_WIDGET(fv));
    if (fm_folder_view_get_n_selected_files(fv) < 2 || !G_TYPE_CHECK_INSTANCE_TYPE(top, fm_main_win_get_type()))
        return FALSE;
    g_object_ref(fv);
    gate_open_selected(fv, top, NULL);
    g_object_unref(fv);
    return TRUE;
}

static void gate_attach(GtkWidget* w, FmTabPage* page)
{
    const char* name;
    GCallback cb;
    guint id;

    if (g_object_get_data(G_OBJECT(w), GATE_KEY))
        return;
    if (strcmp(G_OBJECT_TYPE_NAME(w), "ExoIconView") == 0)
    {
        name = "item-activated";
        cb = G_CALLBACK(gate_icon_activated);
    }
    else if (GTK_IS_TREE_VIEW(w))
    {
        name = "row-activated";
        cb = G_CALLBACK(gate_row_activated);
    }
    else
        return;
    id = g_signal_lookup(name, G_OBJECT_TYPE(w));
    /* block what is connected now (libfm's handler); ours is connected after that. If nothing
       was connected there is nothing to take over: leave the view alone */
    if (!id || g_signal_handlers_block_matched(w, G_SIGNAL_MATCH_ID | G_SIGNAL_MATCH_UNBLOCKED,
                                               id, 0, NULL, NULL, NULL) == 0)
    {
        g_debug("activate gate: no handler of \"%s\" to take over on %s", name, G_OBJECT_TYPE_NAME(w));
        return;
    }
    g_object_set_data(G_OBJECT(w), GATE_KEY, GUINT_TO_POINTER(id));
    g_signal_connect(w, name, cb, page);
    g_signal_connect(w, "key-press-event", G_CALLBACK(gate_key_press), page);
}

static void gate_detach(GtkWidget* w, FmTabPage* page)
{
    gpointer id = g_object_get_data(G_OBJECT(w), GATE_KEY);

    if (!id)
        return;
    g_object_set_data(G_OBJECT(w), GATE_KEY, NULL);
    g_signal_handlers_disconnect_by_func(w, gate_icon_activated, page);
    g_signal_handlers_disconnect_by_func(w, gate_row_activated, page);
    g_signal_handlers_disconnect_by_func(w, gate_key_press, page);
    g_signal_handlers_unblock_matched(w, G_SIGNAL_MATCH_ID, GPOINTER_TO_UINT(id), 0, NULL, NULL, NULL);
}

static void _attach_drag_end(GtkWidget* w, FmTabPage* page)
{
    if (g_object_get_data(G_OBJECT(w), DRAG_END_ATTACHED))
        return;
    g_object_set_data(G_OBJECT(w), DRAG_END_ATTACHED, GINT_TO_POINTER(1));
    rubber_attach(w);
    rawsel_attach(w, page);
    gate_attach(w, page);
    g_signal_connect(w, "drag-end", G_CALLBACK(on_view_drag_end), page);
    if (GTK_IS_CONTAINER(w))
    {
        GList *children = gtk_container_get_children(GTK_CONTAINER(w)), *l;
        for (l = children; l; l = l->next)
            _attach_drag_end(l->data, page);
        g_list_free(children);
        g_signal_connect(w, "add", G_CALLBACK(on_drag_end_child_added), page);
        g_signal_connect(w, "remove", G_CALLBACK(on_drag_end_child_removed), page);
    }
}

static void _detach_drag_end(GtkWidget* w, FmTabPage* page)
{
    if (!g_object_get_data(G_OBJECT(w), DRAG_END_ATTACHED))
        return;
    g_object_set_data(G_OBJECT(w), DRAG_END_ATTACHED, NULL);
    rubber_detach(w);
    rawsel_detach(w);
    gate_detach(w, page);
    g_signal_handlers_disconnect_by_func(w, on_view_drag_end, page);
    g_signal_handlers_disconnect_by_func(w, on_drag_end_child_added, page);
    g_signal_handlers_disconnect_by_func(w, on_drag_end_child_removed, page);
    if (GTK_IS_CONTAINER(w))
    {
        GList *children = gtk_container_get_children(GTK_CONTAINER(w)), *l;
        for (l = children; l; l = l->next)
            _detach_drag_end(l->data, page);
        g_list_free(children);
    }
}

static void on_drag_end_child_added(GtkContainer* c, GtkWidget* child, FmTabPage* page)
{
    _attach_drag_end(child, page);
}

static void on_drag_end_child_removed(GtkContainer* c, GtkWidget* child, FmTabPage* page)
{
    _detach_drag_end(child, page);
}

/* ---- drag and drop that cannot get stuck ----
 *
 * Under Wayland (GTK 3) a drag whose drop failed, for instance a drop onto the
 * folder it came from or onto something that doesn't accept it, often never
 * ends: the compositor doesn't answer, so GTK emits neither "drag-failed" nor
 * "drag-end". The drag then stays pending: the view keeps a half finished drag
 * and rubber band state, and the old drop can even be completed minutes or
 * hours later by the next drag.
 *
 * So every drag that starts in this program is remembered (its source
 * GdkDragContext) until it ends, and a drag that is still open when
 *  - a mouse button is pressed (impossible during a real drag, the pointer is
 *    grabbed, so that drag has to be a dead one),
 *  - a new drag begins, or
 *  - a few seconds have passed after a drop on one of our own views
 * is cancelled with gtk_drag_cancel(), which makes GTK emit "drag-failed" and
 * "drag-end" and release everything; the view refresh after drag-end
 * (see on_view_drag_end()) then cleans the view.
 *
 * This is done with emission hooks, which see the signals of all widgets
 * before their handlers and don't change what these do.
 */
#define DND_DROP_TIMEOUT_S   5  /* a performed drop (on us or anyone else) should end the drag by then */
#define DND_CANCEL_WAIT_MS   1500 /* after gtk_drag_cancel() drag-end should come by then, else we emit it */
#define DND_MAX_AGE_S        5  /* a drop later than this after drag-begin is refused (see undo.c) */
#define DND_RECENT_US        (3 * G_USEC_PER_SEC)

static GdkDragContext* dnd_active = NULL;  /* source context of the open drag */
static gint64 dnd_activity = 0;            /* last drag-begin / drag-data-get */
static guint dnd_watchdog_id = 0;

static GtkWidget* dnd_src_widget = NULL;  /* the widget the open drag came from (weak) */
static gint64 dnd_drop_time = 0;          /* when the open drag was dropped, 0 = not yet */
/* On Wayland the target's "dnd-finished", and so our drag-end, can arrive a few
 * milliseconds after the drop, BEFORE libfm's drop target has got the data and
 * emits "files-dropped". That drop is still the drag's own: for a short while
 * after a drag ended normally after a drop it counts as open (dnd_is_active()). */
static gint64 dnd_last_end_time = 0;
static gint64 dnd_last_age = 0;       /* drag-begin to drop of that drag */
#define DND_END_GRACE_S 5

static void dnd_schedule_check(guint seconds);

/* Signals of the GdkDragContext itself. Unlike the widget signals these also
 * tell about a drop onto a window that is not ours (a browser, say): there
 * "drop-performed" is the only sign we get that the drop has happened. */
static void on_ctx_drop_performed(GdkDragContext* ctx, guint time, gpointer data)
{
    gboolean ours = ctx == dnd_active;

    DND_LOG("ctx %p: drop-performed (%s), selected action %d, suggested action %d",
            (void*)ctx, ours ? "our open drag" : "NOT the open drag",
            (int)gdk_drag_context_get_selected_action(ctx),
            (int)gdk_drag_context_get_suggested_action(ctx));
    if (!ours)
        return;
    dnd_drop_time = g_get_monotonic_time();
    DND_LOG("  -> watchdog armed, %d s to get drag-end", DND_DROP_TIMEOUT_S);
    dnd_schedule_check(DND_DROP_TIMEOUT_S);
}

static void on_ctx_dnd_finished(GdkDragContext* ctx, gpointer data)
{
    DND_LOG("ctx %p: dnd-finished (the target says it is done with the drop)", (void*)ctx);
}

static void on_ctx_cancel(GdkDragContext* ctx, int reason, gpointer data)
{
    DND_LOG("ctx %p: cancel, reason %d (0 no target, 1 user cancelled, 2 error)",
            (void*)ctx, reason);
}

static void dnd_ctx_connect(GdkDragContext* ctx)
{
    GType t = G_OBJECT_TYPE(ctx);

    if (g_signal_lookup("drop-performed", t))
        g_signal_connect(ctx, "drop-performed", G_CALLBACK(on_ctx_drop_performed), NULL);
    if (g_signal_lookup("dnd-finished", t))
        g_signal_connect(ctx, "dnd-finished", G_CALLBACK(on_ctx_dnd_finished), NULL);
    if (g_signal_lookup("cancel", t))
        g_signal_connect(ctx, "cancel", G_CALLBACK(on_ctx_cancel), NULL);
}

static void dnd_ctx_disconnect(GdkDragContext* ctx)
{
    g_signal_handlers_disconnect_by_func(ctx, on_ctx_drop_performed, NULL);
    g_signal_handlers_disconnect_by_func(ctx, on_ctx_dnd_finished, NULL);
    g_signal_handlers_disconnect_by_func(ctx, on_ctx_cancel, NULL);
}

/* A drag we have cancelled with gtk_drag_cancel() and are waiting for the
 * drag-end of. If it does not come (on Wayland it may not: GTK waits for an
 * animation or for a compositor reply that never arrives) we emit "drag-end"
 * on the source widget ourselves, which is what lets libfm's view drop its
 * half finished drag state. */
typedef struct
{
    GdkDragContext* ctx;
    GtkWidget* widget; /* weak */
    guint timer;
} DndKill;

static DndKill* dnd_kill = NULL;

static void dnd_kill_free(DndKill* k)
{
    if (dnd_kill == k)
        dnd_kill = NULL;
    if (k->timer)
        g_source_remove(k->timer);
    if (k->widget)
        g_object_remove_weak_pointer(G_OBJECT(k->widget), (gpointer*)&k->widget);
    dnd_ctx_disconnect(k->ctx);
    g_object_unref(k->ctx);
    g_free(k);
}

static gboolean dnd_kill_timeout(gpointer data)
{
    DndKill* k = data;

    k->timer = 0; /* this source is removed by returning FALSE */
    if (dnd_kill == k)
        dnd_kill = NULL; /* so that our own drag-end hook does not free k under us */
    if (dnd_active)
        DND_LOG("ctx %p: no drag-end %d ms after gtk_drag_cancel(), but another drag is open "
                "now: NOT emitting drag-end by hand", (void*)k->ctx, DND_CANCEL_WAIT_MS);
    else if (k->widget && GTK_IS_WIDGET(k->widget))
    {
        DND_LOG("ctx %p: no drag-end %d ms after gtk_drag_cancel(): EMITTING drag-end by hand on %s %p",
                (void*)k->ctx, DND_CANCEL_WAIT_MS, G_OBJECT_TYPE_NAME(k->widget), (void*)k->widget);
        g_signal_emit_by_name(k->widget, "drag-end", k->ctx);
        DND_LOG("  -> hand-made drag-end done");
    }
    else
        DND_LOG("ctx %p: no drag-end %d ms after gtk_drag_cancel() and the source widget is gone",
                (void*)k->ctx, DND_CANCEL_WAIT_MS);
    dnd_kill_free(k);
    return FALSE;
}

/* The files the open drag was started with, and their identity (device and
 * inode) then. A rename or "mv" from outside while the drag is open can put
 * another file under the same name; it is noticed when the drop asks for the
 * data, see dnd_verify_sources(). */
typedef struct { GFile* file; char* id; } DndSrcFile;
static GPtrArray* dnd_src_files = NULL;

static void dnd_src_file_free(gpointer p)
{
    DndSrcFile* f = p;

    g_object_unref(f->file);
    g_free(f->id);
    g_free(f);
}

static void dnd_src_files_free(void)
{
    if (dnd_src_files)
    {
        g_ptr_array_free(dnd_src_files, TRUE);
        dnd_src_files = NULL;
    }
}

/* is one of our own drags open? (used by undo.c to tell stale drops) */
static int dnd_state(void);
/* 0: no drag of ours, 1: a drag is open (or just ended after a drop) and not too
 * old, 2: its drop came later than DND_MAX_AGE_S after drag-begin */
int fm_tab_page_drag_state(void)
{
    return dnd_state();
}

int fm_tab_page_drag_max_age(void)
{
    return DND_MAX_AGE_S;
}

gboolean fm_tab_page_drag_active(void)
{
    return dnd_state() == 1;
}

static void dnd_forget(void)
{
    dnd_src_files_free();
    if (dnd_watchdog_id)
    {
        g_source_remove(dnd_watchdog_id);
        dnd_watchdog_id = 0;
    }
    if (dnd_src_widget)
    {
        g_object_remove_weak_pointer(G_OBJECT(dnd_src_widget), (gpointer*)&dnd_src_widget);
        dnd_src_widget = NULL;
    }
    if (dnd_active)
    {
        dnd_ctx_disconnect(dnd_active);
        g_object_unref(dnd_active);
        dnd_active = NULL;
    }
    dnd_drop_time = 0;
}

static void dnd_cancel_stale(const char* why)
{
#if GTK_CHECK_VERSION(3, 16, 0)
    GdkDragContext* ctx = dnd_active;
    GtkWidget* src = dnd_src_widget;
    DndKill* k;

    if (!ctx)
        return;
    DND_LOG("CANCELLING stale drag ctx %p (%s): open for %.1f s, drop-performed %s",
            (void*)ctx, why, (g_get_monotonic_time() - dnd_t0) / 1e6,
            dnd_drop_time ? "seen" : "never seen");
    if (dnd_kill)
        dnd_kill_free(dnd_kill);
    k = g_new0(DndKill, 1);
    k->ctx = g_object_ref(ctx);
    k->widget = src;
    if (src)
        g_object_add_weak_pointer(G_OBJECT(src), (gpointer*)&k->widget);
    dnd_kill = k;
    dnd_active = NULL; /* the drag-end this causes must not find it again */
    dnd_drop_time = 0;
    dnd_src_files_free();
    if (dnd_watchdog_id)
    {
        g_source_remove(dnd_watchdog_id);
        dnd_watchdog_id = 0;
    }
    if (dnd_src_widget)
    {
        g_object_remove_weak_pointer(G_OBJECT(dnd_src_widget), (gpointer*)&dnd_src_widget);
        dnd_src_widget = NULL;
    }
    k->timer = g_timeout_add(DND_CANCEL_WAIT_MS, dnd_kill_timeout, k);
    gtk_drag_cancel(ctx); /* emits drag-failed and drag-end, we hope */
    DND_LOG("gtk_drag_cancel() returned, waiting up to %d ms for drag-end", DND_CANCEL_WAIT_MS);
    g_object_unref(ctx); /* the reference dnd_active had */
#else
    dnd_forget();
#endif
}

/* a popup menu (libfm's "Copy here / Move here" question) is waiting for the user */
static gboolean dnd_popup_menu_visible(void)
{
    GList *tops = gtk_window_list_toplevels(), *l;
    gboolean found = FALSE;

    for (l = tops; l && !found; l = l->next)
    {
        GtkWidget* w = l->data;

        if (GTK_IS_BIN(w) && gtk_widget_get_visible(w))
        {
            GtkWidget* child = gtk_bin_get_child(GTK_BIN(w));

            found = child && GTK_IS_MENU(child);
        }
    }
    g_list_free(tops);
    return found;
}

static gboolean dnd_watchdog(gpointer data)
{
    dnd_watchdog_id = 0;
    if (!dnd_active)
        return FALSE;
    DND_LOG("watchdog fired, drag ctx %p still open (popup menu %s)", (void*)dnd_active,
            dnd_popup_menu_visible() ? "visible, waiting" : "not visible");
    if (dnd_popup_menu_visible()) /* the user is still choosing, look again later */
        dnd_watchdog_id = g_timeout_add_seconds(3, dnd_watchdog, NULL);
    else
        dnd_cancel_stale("no drag-end after the drop");
    return FALSE;
}

static void dnd_schedule_check(guint seconds)
{
    if (dnd_watchdog_id)
        g_source_remove(dnd_watchdog_id);
    dnd_watchdog_id = g_timeout_add_seconds(seconds, dnd_watchdog, NULL);
}

/* ---- a drag of a file the view is wrong about ----
 *
 * After a rename the view keeps showing the old name until libfm has noticed
 * the change in the folder, which can take a while under load. A drag started
 * from that stale item would move "OLD_NAME", which is gone, and fail - or,
 * if two files swapped their names, would move the other file. Dragging is
 * therefore refused (the drag is cancelled and the folder reloaded, so that
 * the next try sees the truth) when a selected file
 *  - is not there any more (renamed, deleted or moved from outside, ...), or
 *  - has a name that was recently vacated and taken again (a swap) - this
 *    cannot be told from the disk alone, so it is refused for a few seconds, or
 *  - has a recently renamed name and its size or modification time differ
 *    from what the view shows, i.e. it is another file now.
 * Only local files are looked at, a stat on a remote one could stall the UI,
 * and at most DND_CHECK_MAX of the selected ones. */
#define DND_RENAME_MAX_AGE_S 300  /* renames this recent are checked in detail */
#define DND_SWAP_SETTLE_S    5    /* a swapped name is not trusted for this long */
#define DND_CHECK_MAX        500

int fm_undo_name_state(GFile* file, guint seconds); /* undo.c: 0 none, 1 renamed, 2 reused */
void fm_undo_forget_drag_sources(void);              /* undo.c */
void fm_undo_note_drag_source(GFile* file, const char* id);

typedef struct
{
    GdkDragContext* ctx;
    FmFolder* folder;
} DndStale;

static gboolean dnd_file_is_stale(FmFileInfo* fi)
{
    GFile* gf = fm_path_to_gfile(fm_file_info_get_path(fi));
    GFileInfo* gi;
    GError* err = NULL;
    gboolean stale = FALSE;

    if (g_file_is_native(gf))
    {
        gi = g_file_query_info(gf, "standard::type,standard::size,time::modified",
                               G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, &err);
        if (!gi)
        {
            /* other errors (permissions...) are not our business */
            stale = g_error_matches(err, G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
            g_clear_error(&err);
        }
        else
        {
            if (fm_undo_name_state(gf, DND_SWAP_SETTLE_S) == 2)
                stale = TRUE;
            else if (fm_undo_name_state(gf, DND_RENAME_MAX_AGE_S) != 0
                     && g_file_info_get_file_type(gi) != G_FILE_TYPE_SYMBOLIC_LINK)
            {
                guint64 shown_mtime = (guint64)fm_file_info_get_mtime(fi);

                if (shown_mtime != 0
                    && shown_mtime != g_file_info_get_attribute_uint64(gi, "time::modified"))
                    stale = TRUE;
                else if (g_file_info_get_file_type(gi) == G_FILE_TYPE_REGULAR
                         && (guint64)fm_file_info_get_size(fi) != g_file_info_get_size(gi))
                    stale = TRUE;
            }
            g_object_unref(gi);
        }
    }
    g_object_unref(gf);
    return stale;
}

static gboolean dnd_stale_idle(gpointer user_data)
{
    DndStale* d = user_data;

    if (d->ctx == dnd_active)
        dnd_cancel_stale("a dragged file is not what the view shows");
    if (d->folder)
    {
        fm_folder_reload(d->folder);
        g_object_unref(d->folder);
    }
    g_object_unref(d->ctx);
    g_free(d);
    return FALSE;
}

static void dnd_check_stale_selection(GtkWidget* w, GdkDragContext* ctx)
{
    GtkWidget* sv = w ? gtk_widget_get_ancestor(w, fm_standard_view_get_type()) : NULL;
    FmFileInfoList* sel;
    GList* l;
    gboolean stale = FALSE;
    int n = 0;

    /* A new drag: what was noted for the one before is void. Otherwise a drag that cannot be
     * noted below (not from a file view, nothing selected) would keep the files of the last
     * one, and its drop would be "corrected" to those. */
    dnd_src_files_free();
    fm_undo_forget_drag_sources();
    if (!sv)
        return;
    sel = fm_folder_view_dup_selected_files(FM_FOLDER_VIEW(sv));
    if (!sel)
        return;
    for (l = fm_file_info_list_peek_head_link(sel); l && !stale && n < DND_CHECK_MAX;
         l = l->next, n++)
        stale = dnd_file_is_stale(l->data);
    if (!stale)
    {
        /* remember what exactly is being dragged */
        dnd_src_files_free();
        fm_undo_forget_drag_sources();
        dnd_src_files = g_ptr_array_new_with_free_func(dnd_src_file_free);
        for (l = fm_file_info_list_peek_head_link(sel), n = 0; l; l = l->next, n++)
        {
            DndSrcFile* f = g_new0(DndSrcFile, 1);
            GFileInfo* gi;

            f->file = fm_path_to_gfile(fm_file_info_get_path(l->data));
            /* every file is noted (undo.c needs the whole list), but only the
               first DND_CHECK_MAX are looked at on the disk */
            if (n < DND_CHECK_MAX && g_file_is_native(f->file)
                && (gi = g_file_query_info(f->file, "id::file",
                                           G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL)))
            {
                f->id = g_strdup(g_file_info_get_attribute_string(gi, "id::file"));
                g_object_unref(gi);
            }
            fm_undo_note_drag_source(f->file, f->id); /* even without an id */
            if (n < DND_CHECK_MAX)
                g_ptr_array_add(dnd_src_files, f);
            else
                dnd_src_file_free(f);
        }
    }
    fm_file_info_list_unref(sel);
    if (stale)
    {
        DndStale* d = g_new0(DndStale, 1);
        FmFolder* folder = fm_folder_view_get_folder(FM_FOLDER_VIEW(sv));

        d->ctx = g_object_ref(ctx);
        d->folder = folder ? g_object_ref(folder) : NULL;
        /* not from inside the drag-begin emission */
        g_idle_add(dnd_stale_idle, d);
    }
}

static void dnd_unselect_all(GtkWidget* sv)
{
    GtkWidget* child = GTK_IS_BIN(sv) ? gtk_bin_get_child(GTK_BIN(sv)) : NULL;

    if (!child)
        return;
    if (GTK_IS_TREE_VIEW(child))
        gtk_tree_selection_unselect_all(gtk_tree_view_get_selection(GTK_TREE_VIEW(child)));
    else if (g_signal_lookup("unselect-all", G_OBJECT_TYPE(child))) /* icon views */
        g_signal_emit_by_name(child, "unselect-all");
}

/* The drop asks for the data: is every dragged file still the one the drag
 * started with? If not, nothing must be moved: the selection is emptied (the
 * data is made from the selection, so it is empty then), the drag cancelled
 * and the folder reloaded. */
static void dnd_verify_sources(GtkWidget* w, GdkDragContext* ctx)
{
    GtkWidget* sv = w ? gtk_widget_get_ancestor(w, fm_standard_view_get_type()) : NULL;
    gboolean bad = FALSE;
    guint i;

    DND_LOG("drag-data-get: data requested, verifying %u source files",
            dnd_src_files ? dnd_src_files->len : 0);
    if (!dnd_src_files || !sv)
        return;
    for (i = 0; i < dnd_src_files->len && !bad; i++)
    {
        DndSrcFile* f = g_ptr_array_index(dnd_src_files, i);
        GError* err = NULL;
        GFileInfo* gi;

        if (!g_file_is_native(f->file))
            continue;
        gi = g_file_query_info(f->file, "id::file", G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, &err);
        if (!gi)
            bad = g_error_matches(err, G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
        else
        {
            const char* now = g_file_info_get_attribute_string(gi, "id::file");

            bad = f->id && now && strcmp(f->id, now) != 0;
            g_object_unref(gi);
        }
        g_clear_error(&err);
    }
    if (!bad)
        return;
    DND_LOG("drag-data-get: a dragged file is not what it was, emptying the selection");
    dnd_src_files_free(); /* once is enough */
    dnd_unselect_all(sv);
    {
        DndStale* d = g_new0(DndStale, 1);
        FmFolder* folder = fm_folder_view_get_folder(FM_FOLDER_VIEW(sv));

        d->ctx = g_object_ref(ctx);
        d->folder = folder ? g_object_ref(folder) : NULL;
        g_idle_add(dnd_stale_idle, d);
    }
}

/* The final safeguard: a drag takes a moment, not seconds. If more than
 * DND_MAX_AGE_S passed between drag-begin and the drop, the drag is taken as
 * dead and its drop is stopped (see undo.c, "stale drop"). The age ends at the
 * drop, so a long "overwrite?" question or "Copy here / Move here" menu
 * afterwards does not count. */
static int dnd_state(void)
{
    gint64 now = g_get_monotonic_time();
    gint64 age;

    if (!dnd_active)
    {
        if (!dnd_last_end_time || now - dnd_last_end_time >= DND_END_GRACE_S * G_USEC_PER_SEC)
            return 0;
        /* it ended a moment ago after a drop (Wayland: before libfm's drop target
           has got the data), so this drop is still its own */
        if (dnd_last_age >= DND_MAX_AGE_S * G_USEC_PER_SEC)
        {
            DND_LOG("drop REFUSED: the drag took %.1f s from begin to drop (limit %d s)",
                    dnd_last_age / 1e6, DND_MAX_AGE_S);
            return 2;
        }
        DND_LOG("drag counts as open: it ended %.0f ms ago after a drop (grace period)",
                (now - dnd_last_end_time) / 1000.0);
        return 1;
    }
    age = (dnd_drop_time ? dnd_drop_time : now) - dnd_t0;
    if (age >= DND_MAX_AGE_S * G_USEC_PER_SEC)
    {
        DND_LOG("drop REFUSED: the drag took %.1f s from begin to drop (limit %d s)",
                age / 1e6, DND_MAX_AGE_S);
        return 2;
    }
    return 1;
}

/* ---- what a drag offers to other applications ----
 *
 * libfm (FmDndSrc) sets up the drag source with the URI list, the same list
 * again as several kinds of text, its private pointer target and the actions
 * move, copy, link and ask. Signal does not accept a drag that also offers
 * the text targets (it does accept it from Thunar, which offers only the URI
 * list), so the text targets (text/plain, UTF8_STRING ...) are not offered.
 * The cost: dropping files on a text field no longer pastes their paths.
 * From the environment:
 *   PCMANFM_DND_TEXT=1       offer the text targets again
 * and, for experiments only:
 *   PCMANFM_DND_NOFMLIST=1   don't offer libfm's private target (application/x-fmlist-ptr);
 *                            pcmanfm's own drops then go through the URI list
 *   PCMANFM_DND_ACTIONS=copy | copymove | move   offer only these actions */
static gboolean dnd_env_flag(const char* name)
{
    const char* e = g_getenv(name);

    return e && e[0] && e[0] != '0';
}

static void dnd_tweak_source(GtkWidget* w)
{
    static int parsed = 0;
    static gboolean notext, nofmlist;
    static GdkDragAction actions;
    GtkTargetList* tl;
    GtkTargetEntry* table;
    gint i, n_table = 0;

    if (!parsed)
    {
        const char* a = g_getenv("PCMANFM_DND_ACTIONS");

        parsed = 1;
        notext = !dnd_env_flag("PCMANFM_DND_TEXT");
        nofmlist = dnd_env_flag("PCMANFM_DND_NOFMLIST");
        actions = 0;
        if (a && strcmp(a, "copy") == 0)
            actions = GDK_ACTION_COPY;
        else if (a && strcmp(a, "move") == 0)
            actions = GDK_ACTION_MOVE;
        else if (a && strcmp(a, "copymove") == 0)
            actions = GDK_ACTION_COPY | GDK_ACTION_MOVE;
    }
    if ((!notext && !nofmlist && !actions) || !GTK_IS_WIDGET(w)
        || g_object_get_data(G_OBJECT(w), "fm-dnd-tweaked"))
        return;
    tl = gtk_drag_source_get_target_list(w); /* NULL: not a drag source */
    if (!tl)
        return;
    g_object_set_data(G_OBJECT(w), "fm-dnd-tweaked", GINT_TO_POINTER(1));
    /* GtkTargetList is opaque in GTK 3: get its entries as a table */
    table = gtk_target_table_new_from_list(tl, &n_table);
    for (i = 0; i < n_table; i++)
    {
        const char* name = table[i].target;

        if ((notext && (g_str_has_prefix(name, "text/plain")
                        || strcmp(name, "UTF8_STRING") == 0
                        || strcmp(name, "COMPOUND_TEXT") == 0
                        || strcmp(name, "TEXT") == 0
                        || strcmp(name, "STRING") == 0))
            || (nofmlist && strcmp(name, "application/x-fmlist-ptr") == 0))
            gtk_target_list_remove(tl, gdk_atom_intern(name, FALSE));
    }
    gtk_target_table_free(table, n_table);
    if (actions)
    {
        gtk_target_list_ref(tl);
        gtk_drag_source_set(w, GDK_BUTTON1_MASK, NULL, 0, actions);
        gtk_drag_source_set_target_list(w, tl);
        gtk_target_list_unref(tl);
    }
    DND_LOG("changed what %s %p offers (no text: %d, no fmlist: %d, actions: %d)",
            G_OBJECT_TYPE_NAME(w), (void*)w, notext, nofmlist, (int)actions);
}

static gboolean dnd_hook_drag_begin(GSignalInvocationHint* ihint, guint n,
                                    const GValue* pv, gpointer data)
{
    GdkDragContext* ctx = n > 1 ? g_value_get_object(&pv[1]) : NULL;
    GtkWidget* w = n > 0 ? g_value_get_object(&pv[0]) : NULL;

    if (!ctx)
        return TRUE;
    if (dnd_active && dnd_active != ctx)
        dnd_cancel_stale("a new drag began");
    if (dnd_active != ctx)
    {
        dnd_active = g_object_ref(ctx);
        dnd_t0 = g_get_monotonic_time();
        dnd_drop_time = 0;
        dnd_last_end_time = 0;
        dnd_src_widget = GTK_IS_WIDGET(w) ? w : NULL;
        if (dnd_src_widget)
            g_object_add_weak_pointer(G_OBJECT(dnd_src_widget), (gpointer*)&dnd_src_widget);
        dnd_ctx_connect(ctx);
        dnd_target_view_set(NULL); /* a new drag: nothing is known about its target yet */
        dnd_end_without_drop = FALSE;
        dnd_failed_with_error = FALSE;
        DND_LOG("drag-begin: ctx %p (%s) from %s %p", (void*)ctx, G_OBJECT_TYPE_NAME(ctx),
                w ? G_OBJECT_TYPE_NAME(w) : "?", (void*)w);
        {
            GList *tl = gdk_drag_context_list_targets(ctx), *l;
            GString* names = g_string_new(NULL);

            for (l = tl; l; l = l->next)
            {
                char* name = gdk_atom_name(GDK_POINTER_TO_ATOM(l->data));

                g_string_append_printf(names, "%s%s", names->len ? ", " : "", name ? name : "?");
                g_free(name);
            }
            DND_LOG("  offers targets: %s; source actions: %d (1 default, 2 copy, 4 move, 8 link, 32 ask)",
                    names->str, (int)gdk_drag_context_get_actions(ctx));
            g_string_free(names, TRUE);
        }
    }
    dnd_activity = g_get_monotonic_time();
    dnd_check_stale_selection(w, ctx);
    return TRUE;
}

static gboolean dnd_hook_drag_end(GSignalInvocationHint* ihint, guint n,
                                  const GValue* pv, gpointer data)
{
    GdkDragContext* ctx = n > 1 ? g_value_get_object(&pv[1]) : NULL;

    if (!ctx)
        return TRUE;
    if (ctx == dnd_active)
    {
        DND_LOG("drag-end: ctx %p ended normally (drop-performed %s)", (void*)ctx,
                dnd_drop_time ? "was seen" : "was NOT seen");
        dnd_end_without_drop = (dnd_drop_time == 0);
        if (dnd_drop_time)
        {
            dnd_last_end_time = g_get_monotonic_time();
            dnd_last_age = dnd_drop_time - dnd_t0;
        }
        dnd_forget();
    }
    else if (dnd_kill && ctx == dnd_kill->ctx)
    {
        DND_LOG("drag-end: ctx %p arrived after our gtk_drag_cancel(), good", (void*)ctx);
        dnd_end_without_drop = TRUE;
        dnd_kill_free(dnd_kill);
    }
    else
        DND_LOG("drag-end: ctx %p is not the open drag (already handled or foreign)", (void*)ctx);
    return TRUE;
}

/* where the pointer is during a drag: logged when the widget under it changes,
 * and on every drag-leave (a leave that never comes leaves the target with
 * the state of the last drag) */
static gboolean dnd_hook_drag_motion(GSignalInvocationHint* ihint, guint n,
                                     const GValue* pv, gpointer data)
{
    static GtkWidget* last = NULL;
    GtkWidget* w = n > 0 ? g_value_get_object(&pv[0]) : NULL;
    FmTabPage* tp = w ? (FmTabPage*)gtk_widget_get_ancestor(w, FM_TYPE_TAB_PAGE) : NULL;

    if (tp && ((tp->views && widget_in_views(w, tp)) || widget_in_side_pane(w, tp)))
        /* a file view or the side pane: not the notebook around them */
    {
        dnd_target_view_set(w);
        dnd_target_inside = TRUE;
    }
    if (w != last)
    {
        DND_LOG("drag-motion now over %s %p (toplevel %p)", w ? G_OBJECT_TYPE_NAME(w) : "-",
                (void*)w, w ? (void*)gtk_widget_get_toplevel(w) : NULL);
        last = w; /* only compared, never used as a widget */
    }
    return TRUE;
}

static gboolean dnd_hook_drag_leave(GSignalInvocationHint* ihint, guint n,
                                    const GValue* pv, gpointer data)
{
    GtkWidget* w = n > 0 ? g_value_get_object(&pv[0]) : NULL;

    DND_LOG("drag-leave from %s %p", w ? G_OBJECT_TYPE_NAME(w) : "-", (void*)w);
    if (w && w == dnd_target_view)
        dnd_target_inside = FALSE; /* a motion that follows (the pointer is still there) sets it again */
    return TRUE;
}

static gboolean dnd_hook_drag_failed(GSignalInvocationHint* ihint, guint n,
                                     const GValue* pv, gpointer data)
{
    GdkDragContext* ctx = n > 1 ? g_value_get_object(&pv[1]) : NULL;

    DND_LOG("drag-failed: ctx %p, result %d (0 success, 1 no target, 2 user cancelled, 3 timeout, 4 grab broken, 5 error)",
            (void*)ctx, n > 2 ? g_value_get_enum(&pv[2]) : -1);
    dnd_failed_with_error = (n > 2 && (g_value_get_enum(&pv[2]) == GTK_DRAG_RESULT_ERROR
                                       || g_value_get_enum(&pv[2]) == GTK_DRAG_RESULT_NO_TARGET));
    return TRUE;
}

static gboolean dnd_hook_drag_data_get(GSignalInvocationHint* ihint, guint n,
                                       const GValue* pv, gpointer data)
{
    if (dnd_active && n > 1 && g_value_get_object(&pv[1]) == dnd_active)
    {
        GtkSelectionData* sd = n > 2 ? g_value_get_boxed(&pv[2]) : NULL;

        if (sd)
        {
            char* name = gdk_atom_name(gtk_selection_data_get_target(sd));

            DND_LOG("drag-data-get: the receiver asks for target \"%s\"", name ? name : "?");
            g_free(name);
        }
        dnd_activity = g_get_monotonic_time();
        dnd_verify_sources(g_value_get_object(&pv[0]), dnd_active);
    }
    return TRUE;
}

/* something was dropped on one of our widgets while one of our drags is open */
static gboolean dnd_hook_drag_drop(GSignalInvocationHint* ihint, guint n,
                                   const GValue* pv, gpointer data)
{
    if (dnd_active)
    {
        DND_LOG("drag-drop on one of our own widgets (%s), watchdog armed (%d s)",
                n > 0 && g_value_get_object(&pv[0]) ? G_OBJECT_TYPE_NAME(g_value_get_object(&pv[0])) : "?",
                DND_DROP_TIMEOUT_S);
        if (!dnd_drop_time)
            dnd_drop_time = g_get_monotonic_time();
        dnd_schedule_check(DND_DROP_TIMEOUT_S);
    }
    return TRUE;
}

static gboolean dnd_hook_button_press(GSignalInvocationHint* ihint, guint n,
                                      const GValue* pv, gpointer data)
{
    GdkEvent* ev = n > 1 ? g_value_get_boxed(&pv[1]) : NULL;

    if (ev && ev->type == GDK_BUTTON_PRESS && n > 0)
        dnd_tweak_source(g_value_get_object(&pv[0])); /* before a drag can begin */
    if (!dnd_active || !ev || ev->type != GDK_BUTTON_PRESS)
        return TRUE;
    /* no button press can reach a widget during a real drag */
    if (g_get_monotonic_time() - dnd_activity < DND_RECENT_US)
    {
        DND_LOG("button press while the drag is open, but there was activity recently: giving it 3 s");
        dnd_schedule_check(3); /* the data may still be on its way: give it a moment */
    }
    else
        dnd_cancel_stale("a button was pressed while it was still open");
    return TRUE;
}

static void dnd_install_hooks(void)
{
    static gboolean done = FALSE;
    GType widget_type = GTK_TYPE_WIDGET;

    if (done)
        return;
    done = TRUE;
    g_signal_add_emission_hook(g_signal_lookup("drag-begin", widget_type), 0,
                               dnd_hook_drag_begin, NULL, NULL);
    g_signal_add_emission_hook(g_signal_lookup("drag-end", widget_type), 0,
                               dnd_hook_drag_end, NULL, NULL);
    g_signal_add_emission_hook(g_signal_lookup("drag-failed", widget_type), 0,
                               dnd_hook_drag_failed, NULL, NULL);
    g_signal_add_emission_hook(g_signal_lookup("drag-motion", widget_type), 0,
                               dnd_hook_drag_motion, NULL, NULL);
    g_signal_add_emission_hook(g_signal_lookup("drag-leave", widget_type), 0,
                               dnd_hook_drag_leave, NULL, NULL);
    g_signal_add_emission_hook(g_signal_lookup("drag-data-get", widget_type), 0,
                               dnd_hook_drag_data_get, NULL, NULL);
    g_signal_add_emission_hook(g_signal_lookup("drag-drop", widget_type), 0,
                               dnd_hook_drag_drop, NULL, NULL);
    g_signal_add_emission_hook(g_signal_lookup("button-press-event", widget_type), 0,
                               dnd_hook_button_press, NULL, NULL);
}

static void fm_tab_page_finalize(GObject *object)
{
    FmTabPage *page;
    int i;

    g_return_if_fail(object != NULL);
    g_return_if_fail(FM_IS_TAB_PAGE(object));
    cut_forget_page(FM_TAB_PAGE(object));

    page = (FmTabPage*)object;

    for(i = 0; i < FM_STATUS_TEXT_NUM; ++i)
        g_free(page->status_text[i]);

#if FM_CHECK_VERSION(1, 0, 2)
    g_free(page->filter_pattern);
#endif

    G_OBJECT_CLASS(fm_tab_page_parent_class)->finalize(object);
}

static void free_folder(FmTabPage* page)
{
    /* page might be just loaded so stop updating it in any case */
    g_object_set_data(G_OBJECT(page), "fm-thumb-batch", NULL);
    if(page->update_scroll_id)
    {
        g_source_remove(page->update_scroll_id);
        page->update_scroll_id = 0;
    }
    if(page->folder)
    {
        g_signal_handlers_disconnect_by_func(page->folder, on_folder_start_loading, page);
        g_signal_handlers_disconnect_by_func(page->folder, on_folder_finish_loading, page);
        g_signal_handlers_disconnect_by_func(page->folder, on_folder_fs_info, page);
        g_signal_handlers_disconnect_by_func(page->folder, on_folder_error, page);
        g_signal_handlers_disconnect_by_func(page->folder, on_folder_content_changed, page);
        g_signal_handlers_disconnect_by_func(page->folder, on_folder_removed, page);
        g_signal_handlers_disconnect_by_func(page->folder, on_folder_unmount, page);
        g_object_unref(page->folder);
        page->folder = NULL;
#if FM_CHECK_VERSION(1, 2, 0)
        if (page->want_focus)
            fm_path_unref(page->want_focus);
        page->want_focus = NULL;
#endif
    }
}

/* workaround on FmStandardView: it should forward focus-in events but doesn't do */
static void on_folder_view_add(GtkContainer *container, GtkWidget *child, FmTabPage *page)
{
    g_signal_connect(child, "focus-in-event",
                     G_CALLBACK(on_folder_view_focus_in), page);
}

static void on_folder_view_remove(GtkContainer *container, GtkWidget *child, FmTabPage *page)
{
    g_signal_handlers_disconnect_by_func(child, on_folder_view_focus_in, page);
}

static void _connect_focus_in(FmFolderView *folder_view, FmTabPage *page)
{
    GList *children, *l;

    g_signal_connect(folder_view, "focus-in-event",
                     G_CALLBACK(on_folder_view_focus_in), page);
    g_signal_connect(folder_view, "add",
                     G_CALLBACK(on_folder_view_add), page);
    g_signal_connect(folder_view, "remove",
                     G_CALLBACK(on_folder_view_remove), page);
    children = gtk_container_get_children(GTK_CONTAINER(folder_view));
    for (l = children; l; l = l->next)
        g_signal_connect(l->data, "focus-in-event",
                         G_CALLBACK(on_folder_view_focus_in), page);
    g_list_free(children);
}

static void _disconnect_focus_in(FmFolderView *folder_view, FmTabPage *page)
{
    GList *children, *l;

    g_signal_handlers_disconnect_by_func(folder_view, on_folder_view_focus_in, page);
    g_signal_handlers_disconnect_by_func(folder_view, on_folder_view_add, page);
    g_signal_handlers_disconnect_by_func(folder_view, on_folder_view_remove, page);
    children = gtk_container_get_children(GTK_CONTAINER(folder_view));
    for (l = children; l; l = l->next)
        g_signal_handlers_disconnect_by_func(l->data, on_folder_view_focus_in, page);
    g_list_free(children);
}

#if FM_CHECK_VERSION(1, 2, 0)
static void on_home_path_changed(FmAppConfig *cfg, FmSidePane *sp)
{
    if (cfg->home_path && cfg->home_path[0])
        fm_side_pane_set_home_dir(sp, cfg->home_path);
    else
        fm_side_pane_set_home_dir(sp, fm_get_home_dir());
}
#endif

/* libfm-gtk3 on_sel_changed_idle() returns TRUE after clearing its timeout
   id, so a coalesced sel-changed leaves an anonymous 100 ms timeout that
   fm_standard_view_dispose cannot remove. Keep the disposed view alive
   until that timeout has fired (twice at most) and died, otherwise it
   reads the cached selection lists out of freed memory and unrefs garbage. */
static gboolean folder_view_unref_later(gpointer data)
{
    g_object_unref(data);
    return FALSE;
}

#if GTK_CHECK_VERSION(3, 0, 0)
void fm_tab_page_destroy(GtkWidget *object)
#else
void fm_tab_page_destroy(GtkObject *object)
#endif
{
    FmTabPage* page = FM_TAB_PAGE(object);

    g_debug("fm_tab_page_destroy, folder: %s",
            page->folder ? fm_path_get_basename(fm_folder_get_path(page->folder)) : "(none)");
    g_signal_handlers_disconnect_by_func(app_config, on_view_font_changed, page);
    g_signal_handlers_disconnect_by_func(app_config, on_search_strip_width_changed, page);
    g_signal_handlers_disconnect_by_func(app_config, on_view_gap_changed, page);
    g_signal_handlers_disconnect_by_func(app_config, on_folder_marks_changed, page);
    g_signal_handlers_disconnect_by_func(app_config, on_side_font_changed, page);
    g_signal_handlers_disconnect_by_func(app_config, on_side_padding_changed, page);
    g_signal_handlers_disconnect_by_func(app_config, on_side_width_changed, page);
    free_folder(page);
    if(page->nav_history)
    {
        g_object_unref(page->nav_history);
        page->nav_history = NULL;
    }
    if(page->folder_view)
    {
        /* tab page may be inactive now and there is a chance it does not contain
           own view therefore we have to destroy own folder view widget manually */
        GtkWidget *fv = view_unit(GTK_WIDGET(page->folder_view));
        GtkWidget *parent = gtk_widget_get_parent(fv);
        GList *panes, *l;

        if (parent)
        {
            panes = gtk_container_get_children(GTK_CONTAINER(page->views));
            for (l = panes; l; l = l->next)
                if ((GtkWidget*)l->data == fv)
                    break;
            if (l == NULL)
                gtk_container_remove(GTK_CONTAINER(parent), fv);
            g_list_free(panes);
        }

        g_signal_handlers_disconnect_by_func(page->folder_view, on_folder_view_sel_changed, page);
#if FM_CHECK_VERSION(1, 2, 0)
        g_signal_handlers_disconnect_by_func(page->folder_view, on_folder_view_columns_changed, page);
#endif
#if FM_CHECK_VERSION(1, 2, 0)
        if (page->side_pane)
            g_signal_handlers_disconnect_by_func(app_config, on_home_path_changed, page->side_pane);
#endif
        _disconnect_focus_in(page->folder_view, page);
        /* delayed unref, see folder_view_unref_later(); G_PRIORITY_LOW is
           below the anonymous libfm timeout's priority 200, so that one
           always fires first, even if the main loop was blocked */
        g_timeout_add_full(G_PRIORITY_LOW, 300, folder_view_unref_later,
                           page->folder_view, NULL);
        page->folder_view = NULL;
    }
#if FM_CHECK_VERSION(1, 0, 2)
    g_strfreev(page->columns);
    page->columns = NULL;
#endif
    g_object_set_data(G_OBJECT(page), "fm-thumb-batch", NULL);
    if(page->update_scroll_id)
    {
        g_source_remove(page->update_scroll_id);
        page->update_scroll_id = 0;
    }
    if (page->side_pane)
    {
        g_signal_handlers_disconnect_by_func(page->side_pane, on_side_pane_mode_labels, page);
#if FM_CHECK_VERSION(1, 2, 0)
        fm_side_pane_set_popup_updater(page->side_pane, NULL, NULL);
#endif
    }
    if (page->dd)
    {
        g_object_unref(page->dd);
        page->dd = NULL;
    }
    
    {
        gpointer id = g_object_get_data(G_OBJECT(page), DROP_REBUILD_KEY);
        if (id)
        {
            g_source_remove(GPOINTER_TO_UINT(id));
            g_object_set_data(G_OBJECT(page), DROP_REBUILD_KEY, NULL);
        }
    }
    if (page->views)
        _detach_drag_end(GTK_WIDGET(page->views), page);    

#if GTK_CHECK_VERSION(3, 0, 0)
    if(GTK_WIDGET_CLASS(fm_tab_page_parent_class)->destroy)
        (*GTK_WIDGET_CLASS(fm_tab_page_parent_class)->destroy)(object);
#else
    if(GTK_OBJECT_CLASS(fm_tab_page_parent_class)->destroy)
        (*GTK_OBJECT_CLASS(fm_tab_page_parent_class)->destroy)(object);
#endif
}

static void on_folder_content_changed(FmFolder* folder, FmTabPage* page)
{
    /* update status text */
    g_free(page->status_text[FM_STATUS_TEXT_NORMAL]);
    page->status_text[FM_STATUS_TEXT_NORMAL] = format_status_text(page);
    g_signal_emit(page, signals[STATUS], 0,
                  (guint)FM_STATUS_TEXT_NORMAL,
                  page->status_text[FM_STATUS_TEXT_NORMAL]);
}

/* "2,9 GiB" -> "2,9GiB": a copy of the size text without any white space (also no-break spaces) */
static G_GNUC_UNUSED char* size_text_compact(const char* size_str)
{
    GString* out = g_string_new(NULL);
    const char* p;

    for (p = size_str; *p; p = g_utf8_next_char(p))
    {
        gunichar c = g_utf8_get_char(p);

        if (!g_unichar_isspace(c))
            g_string_append_unichar(out, c);
    }
    return g_string_free(out, FALSE);
}

/* The right hand part of the status bar (FM_STATUS_TEXT_FS_INFO): the size of the
 * selected file(s) while there is one ("File size: 675,5 KiB"), else the free space
 * of the volume. The left part keeps name and type only. */
#define STATUS_FREE_KEY     "fm-status-free"     /* char*: "Free space: ..." of the volume */
#define STATUS_SEL_SIZE_KEY "fm-status-sel-size" /* char*: size of the selection, or none */

static void status_right_update(FmTabPage* page)
{
    const char* sel = g_object_get_data(G_OBJECT(page), STATUS_SEL_SIZE_KEY);
    const char* want = sel ? sel : g_object_get_data(G_OBJECT(page), STATUS_FREE_KEY);

    if (g_strcmp0(page->status_text[FM_STATUS_TEXT_FS_INFO], want) == 0)
        return; /* nothing new */
    g_free(page->status_text[FM_STATUS_TEXT_FS_INFO]);
    page->status_text[FM_STATUS_TEXT_FS_INFO] = g_strdup(want);
    g_signal_emit(page, signals[STATUS], 0, (guint)FM_STATUS_TEXT_FS_INFO,
                  page->status_text[FM_STATUS_TEXT_FS_INFO]);
}

/* ---- timing of the selection change handlers ----
 * Run with PCMANFM_SEL_PROFILE=1 G_MESSAGES_DEBUG=all from a terminal. For every selection
 * change of two or more items one line is printed with where the time went. Above the
 * size limit (or with the limit at 0) the size work is done anyway, and thrown away, so that
 * its cost can be seen without raising the limit. The times are in milliseconds. */
static gboolean sel_profile_on(void)
{
    static int on = -1;

    if (on < 0)
    {
        const char* e = g_getenv("PCMANFM_SEL_PROFILE");

        on = (e && *e && strcmp(e, "0") != 0);
    }
    return on;
}

#define SEL_MS_SINCE(t) ((g_get_monotonic_time() - (t)) / 1000.0)
static gint64 sel_prof_prev_enter = 0;  /* when the previous call began */
static double sel_prof_prev_total = 0;  /* and how long it took: the rest of the gap is spent elsewhere (libfm, GTK, drawing) */

/* ---- staged size calculation for selections above the limit ----
 *
 * Collecting a big selection (fm_folder_view_dup_selected_files()) takes long and cannot be
 * interrupted. With "staged size calculation" it is not done on every selection change
 * but once the program has been idle for STAGED_IDLE_US:
 *  - the right hand part of the status bar says "Waiting for idle";
 *  - anything that is not idle starts the wait again: moving the pointer over a window of
 *    this program (any of them), pressing a key or a button, the mouse wheel, scrolling the
 *    view (so also dragging a scroll bar, or a rubber band that scrolls), and of course a
 *    change of the selection, which also drops the job. The pointer is looked at
 *    every STAGED_POLL_MS, because widgets without a motion event mask get no motion
 *    events; the rest is noticed by emission hooks;
 *  - then "Calculating Size" is shown in red, and STAGED_PAINT_US later, if still idle, the
 *    work is done in one go (the delay is for the message to get painted before the program
 *    stops answering), and the size replaces the message. */
extern gboolean fm_sel_size_staged; /* app-config.c */

#define STAGED_KEY      "fm-staged-size"
#define STAGED_N_KEY    "fm-staged-size-n"  /* GINT: number of selected items of the last staged job, kept after it is done */
#define STAGED_IDLE_US  300000 /* how long nothing may happen */
#define STAGED_POLL_MS  50
#define STAGED_PAINT_US 60000

typedef struct
{
    guint timer;           /* 0: not running */
    int phase;             /* 1: waiting for idle, 2: "Calculating Size" is shown */
    gint64 activity_us;    /* last activity seen by this job */
    gint64 shown_us;       /* when phase 2 began */
    GdkWindow* last_win;   /* where the pointer was at the last look (only the windows of this program count) */
    gint last_x, last_y;
    gboolean have_ptr;
} StagedSize;

static gint64 staged_activity_us = 0; /* last key, button, wheel or scrolling, in any window of the program */

static void staged_note_activity(void)
{
    staged_activity_us = g_get_monotonic_time();
}

static gboolean staged_hook(GSignalInvocationHint* ihint, guint n, const GValue* pv, gpointer data)
{
    staged_activity_us = g_get_monotonic_time();
    return TRUE; /* stay installed */
}

static void staged_hooks_install(void)
{
    static const char* const names[] = { "key-press-event", "button-press-event", "button-release-event",
                                         "scroll-event", "motion-notify-event" };
    static gboolean done = FALSE;
    guint i;

    if (done)
        return;
    done = TRUE;
    g_type_class_ref(GTK_TYPE_WIDGET); /* a signal is only known once the class is set up */
    for (i = 0; i < G_N_ELEMENTS(names); i++)
    {
        guint id = g_signal_lookup(names[i], GTK_TYPE_WIDGET);

        if (id)
            g_signal_add_emission_hook(id, 0, staged_hook, NULL, NULL);
    }
}

static void staged_cancel(FmTabPage* page)
{
    StagedSize* st = g_object_get_data(G_OBJECT(page), STAGED_KEY);

    if (!st)
        return;
    if (st->timer)
    {
        guint id = st->timer;

        st->timer = 0;
        g_source_remove(id); /* releases the reference to the page */
    }
    g_object_set_data(G_OBJECT(page), STAGED_KEY, NULL); /* frees st */
}

/* the pointer has moved over a window of this program since the last look */
static gboolean staged_pointer_moved(StagedSize* st, GtkWidget* w)
{
    GdkSeat* seat = gdk_display_get_default_seat(gtk_widget_get_display(w));
    GdkDevice* ptr = seat ? gdk_seat_get_pointer(seat) : NULL;
    gint x = 0, y = 0;
    GdkWindow* win = ptr ? gdk_device_get_window_at_position(ptr, &x, &y) : NULL; /* NULL: not over this program */
    gboolean moved = st->have_ptr && win && (win != st->last_win || x != st->last_x || y != st->last_y);

    st->have_ptr = TRUE;
    st->last_win = win;
    st->last_x = x;
    st->last_y = y;
    return moved;
}

static void staged_set_text(FmTabPage* page, char* text) /* takes the string */
{
    g_object_set_data_full(G_OBJECT(page), STATUS_SEL_SIZE_KEY, text, g_free);
    status_right_update(page);
}

/* the big call, in one go */
static void staged_run(FmTabPage* page)
{
    gint64 t0 = g_get_monotonic_time();
    FmFileInfoList* files = fm_folder_view_dup_selected_files(page->folder_view);
    goffset sum = 0;
    guint n = files ? fm_file_info_list_get_length(files) : 0;
    char size_str[128];
    GList* l;

    if (files)
    {
        for (l = fm_file_info_list_peek_head_link(files); l; l = l->next)
            if (!fm_file_info_is_dir(l->data)) /* folders count as 0, see below */
                sum += fm_file_info_get_size(l->data);
        fm_file_info_list_unref(files);
    }
    fm_file_size_to_str(size_str, sizeof(size_str), sum, fm_config->si_unit);
    if (sel_profile_on())
        g_debug("selprof staged: n=%u, collected and added up in %.2f ms", n, SEL_MS_SINCE(t0));
    staged_set_text(page, g_strdup_printf(_("Selected size: %s"), size_str));
}

static gboolean staged_tick(gpointer data)
{
    FmTabPage* page = data;
    StagedSize* st = g_object_get_data(G_OBJECT(page), STAGED_KEY);
    gint64 now = g_get_monotonic_time(), last;

    if (!st || g_source_is_destroyed(g_main_current_source()))
        return FALSE;
    if (!page->folder_view)
    {
        st->timer = 0;
        staged_cancel(page);
        return FALSE;
    }
    /* a page that is not shown (another tab) waits, as if there were activity */
    if (!gtk_widget_get_mapped(GTK_WIDGET(page)) || staged_pointer_moved(st, GTK_WIDGET(page)))
        st->activity_us = now;
    last = MAX(st->activity_us, staged_activity_us);
    if (st->phase == 1)
    {
        if (now - last >= STAGED_IDLE_US)
        {
            st->phase = 2;
            st->shown_us = now;
            staged_set_text(page, g_markup_printf_escaped("<span foreground=\"#DF0824\">%s</span>", _("Calculating Size")));
        }
    }
    else if (last > st->shown_us) /* not idle after all */
    {
        st->phase = 1;
        st->activity_us = now;
        staged_set_text(page, g_strdup(_("Waiting for idle")));
    }
    else if (now - st->shown_us >= STAGED_PAINT_US)
    {
        st->timer = 0; /* this source ends with the return */
        staged_cancel(page);
        staged_run(page);
        return FALSE;
    }
    return TRUE;
}

static void staged_start(FmTabPage* page, gint n_sel)
{
    StagedSize* st = g_new0(StagedSize, 1);

    staged_cancel(page);
    g_object_set_data(G_OBJECT(page), STAGED_N_KEY, GINT_TO_POINTER(n_sel));
    st->phase = 1;
    st->activity_us = g_get_monotonic_time();
    g_object_set_data_full(G_OBJECT(page), STAGED_KEY, st, g_free);
    st->timer = g_timeout_add_full(G_PRIORITY_DEFAULT, STAGED_POLL_MS, staged_tick,
                                   g_object_ref(page), g_object_unref);
}

/* ---- which "selection changed" signals are real ----
 *
 * libfm's icon view emits "selection-changed" also when a row of a selected file changes
 * (a new thumbnail for instance, see exo_icon_view_row_changed()), without the selection
 * having changed. libfm passes that on as "sel-changed" (at most every 200 ms), and
 * there is no argument to tell the two apart. But the false ones are emitted from inside
 * the model's "row-changed" emission, which can be marked: an emission hook runs before the
 * handlers of the model (the icon view's among them), an "after" handler runs after them.
 * An emission hook on the icon view's own signal runs before libfm's handler, which calls
 * our on_folder_view_sel_changed() directly, so that the flags are right by then.
 * The page remembers whether real and/or false raw signals have arrived since the
 * last "sel-changed"; the list view (tree selection) does not have false ones. */
#define RAWSEL_PAGE_KEY "fm-rawsel-page" /* on the icon view: its page */
#define RAWSEL_REAL_KEY "fm-rawsel-real" /* on the page: a real raw signal since the last handled "sel-changed" */
#define RAWSEL_SPUR_KEY "fm-rawsel-spur" /* on the page: a false one */
#define ROWCHG_MARK     "fm-rowchg-after" /* on a model: the "after" handler is connected */

static int rowchg_depth = 0; /* "row-changed" emissions of marked models in progress */

static gboolean rowchg_hook(GSignalInvocationHint* ihint, guint n, const GValue* pv, gpointer data)
{
    GObject* model = n > 0 ? g_value_get_object(&pv[0]) : NULL;

    if (model && g_object_get_data(model, ROWCHG_MARK))
        rowchg_depth++;
    return TRUE;
}

static void rowchg_after(GtkTreeModel* model, GtkTreePath* path, GtkTreeIter* iter, gpointer data)
{
    if (rowchg_depth > 0)
        rowchg_depth--;
}

/* the model of the page is marked and gets the "after" handler; not for one that is in the
   middle of an emission (its after handler would not run for it), the hook only counts the
   marked ones, so the count stays right either way */
static void rowchg_ensure_model(FmTabPage* page)
{
    GObject* model = page->folder_view ? (GObject*)fm_folder_view_get_model(page->folder_view) : NULL;

    if (model && !g_object_get_data(model, ROWCHG_MARK))
    {
        g_object_set_data(model, ROWCHG_MARK, GINT_TO_POINTER(1));
        g_signal_connect_after(model, "row-changed", G_CALLBACK(rowchg_after), NULL);
    }
}

static gboolean rawsel_hook(GSignalInvocationHint* ihint, guint n, const GValue* pv, gpointer data)
{
    GObject* view = n > 0 ? g_value_get_object(&pv[0]) : NULL;
    FmTabPage* page = view ? g_object_get_data(view, RAWSEL_PAGE_KEY) : NULL;

    if (page)
    {
        rowchg_ensure_model(page);
        g_object_set_data(G_OBJECT(page), rowchg_depth > 0 ? RAWSEL_SPUR_KEY : RAWSEL_REAL_KEY, GINT_TO_POINTER(1));
    }
    return TRUE;
}

static void rawsel_attach(GtkWidget* w, FmTabPage* page)
{
    static gboolean installed = FALSE;

    if (strcmp(G_OBJECT_TYPE_NAME(w), "ExoIconView") != 0)
        return;
    if (!installed)
    {
        guint id = g_signal_lookup("selection-changed", G_OBJECT_TYPE(w));

        installed = TRUE;
        if (id)
            g_signal_add_emission_hook(id, 0, rawsel_hook, NULL, NULL);
        g_type_default_interface_ref(GTK_TYPE_TREE_MODEL); /* the signal is only known once the interface is set up */
        id = g_signal_lookup("row-changed", GTK_TYPE_TREE_MODEL);
        if (id)
            g_signal_add_emission_hook(id, 0, rowchg_hook, NULL, NULL);
    }
    g_object_set_data(G_OBJECT(w), RAWSEL_PAGE_KEY, page);
}

static void rawsel_detach(GtkWidget* w)
{
    g_object_set_data(G_OBJECT(w), RAWSEL_PAGE_KEY, NULL);
}

extern int fm_sel_size_limit; /* app-config.c */

static void on_folder_view_sel_changed(FmFolderView* fv, gint n_sel, FmTabPage* page)
{
    cut_note_active_page(page);
    staged_hooks_install(); /* to know about activity (staged size calculation) */
    {
        /* If all the raw signals since the last call were false ones (a row of a selected file
           has changed, a new thumbnail for instance), the selection is the same. A staged
           calculation, or its result, with the same number of selected items stays. */
        gboolean raw_real = g_object_get_data(G_OBJECT(page), RAWSEL_REAL_KEY) != NULL;
        gboolean raw_spur = g_object_get_data(G_OBJECT(page), RAWSEL_SPUR_KEY) != NULL;

        g_object_set_data(G_OBJECT(page), RAWSEL_REAL_KEY, NULL);
        g_object_set_data(G_OBJECT(page), RAWSEL_SPUR_KEY, NULL);
        if (raw_spur && !raw_real && n_sel > 1
            && n_sel == GPOINTER_TO_INT(g_object_get_data(G_OBJECT(page), STAGED_N_KEY)))
            return;
    }
    g_object_set_data(G_OBJECT(page), STAGED_N_KEY, NULL);
    staged_cancel(page); /* what was waiting belongs to the previous selection */
    gboolean prof = sel_profile_on();
    gboolean want_staged = FALSE;
    gint64 t_enter = prof ? g_get_monotonic_time() : 0, t_mark = 0;
    double ms_dup = 0, ms_sum = 0, ms_mod = 0, ms_unref = 0, ms_emit = 0, ms_right = 0;
    const char* what = "";
    char* msg = page->status_text[FM_STATUS_TEXT_SELECTED_FILES];
    char* right = NULL; /* the size, for the right hand part of the status bar */
    GString *str;
    g_free(msg);

    if(n_sel > 0)
    {
        str = g_string_sized_new(64);
        /* FIXME: display total size of all selected files. */
        if(n_sel == 1) /* only one file is selected */
        {
            FmFileInfoList* files = fm_folder_view_dup_selected_files(fv);
            FmFileInfo* fi = fm_file_info_list_peek_head(files);
            const char* size_str = fm_file_info_get_disp_size(fi);
#if FM_CHECK_VERSION(1, 2, 0)
            GList *l;
#endif
            if(size_str)
                right = g_strdup_printf(_("File size: %s"), size_str);
            /* Note to translators: this is the information (name, type)
               about the selected file in the status bar */
            g_string_printf(str, _("%s;%s"),
                        fm_file_info_get_disp_name(fi),
                        fm_file_info_get_desc(fi));
#if FM_CHECK_VERSION(1, 2, 0)
            /* ---- statusbar plugins support ---- */
            CHECK_MODULES();
            for (l = _tab_page_modules; l; l = l->next)
            {
                FmTabPageStatusInit *module = l->data;
                char *message = module->sel_message(files, n_sel);
                if (message && message[0])
                {
                    g_string_append_c(str, ' ');
                    g_string_append(str, message);
                }
                g_free(message);
            }
#endif
            fm_file_info_list_unref(files);
        }
        else
        {
            FmFileInfoList* files;
            goffset sum;
            GList *l;
            char size_str[128];
            gboolean shown = n_sel <= fm_sel_size_limit;

            g_string_printf(str, ngettext("%d item selected", "%d items selected", n_sel), n_sel);
            /* don't count if too many files are selected, that isn't lightweight
               (Preferences > Advanced; 0: never) */
            what = shown ? "shown" : "probe, not shown";
            if (!shown && fm_sel_size_staged)
            {
                right = g_strdup(_("Waiting for idle"));
                want_staged = TRUE; /* see staged_start() */
                what = "staged";
            }
            if (shown || (prof && !want_staged)) /* when profiling the work is done above the limit too, and thrown away */
            {
                sum = 0;
                if (prof)
                    t_mark = g_get_monotonic_time();
                files = fm_folder_view_dup_selected_files(fv);
                if (prof)
                {
                    ms_dup = SEL_MS_SINCE(t_mark);
                    t_mark = g_get_monotonic_time();
                }
                for (l = fm_file_info_list_peek_head_link(files); l; l = l->next)
                {
                    /* the size of a folder is not known unless its content is
                       counted, which we cannot afford: folders count as 0 */
                    if (!fm_file_info_is_dir(l->data))
                        sum += fm_file_info_get_size(l->data);
                }
                fm_file_size_to_str(size_str, sizeof(size_str), sum,
                                    fm_config->si_unit);
                if (prof)
                {
                    ms_sum = SEL_MS_SINCE(t_mark);
                    t_mark = g_get_monotonic_time();
                }
                if (shown)
                {
                    right = g_strdup_printf(_("Selected size: %s"), size_str);
#if FM_CHECK_VERSION(1, 2, 0)
                    /* ---- statusbar plugins support ---- */
                    CHECK_MODULES();
                    for (l = _tab_page_modules; l; l = l->next)
                    {
                        FmTabPageStatusInit *module = l->data;
                        char *message = module->sel_message(files, n_sel);
                        if (message && message[0])
                        {
                            g_string_append_c(str, ' ');
                            g_string_append(str, message);
                        }
                        g_free(message);
                    }
#endif
                }
                if (prof)
                {
                    ms_mod = SEL_MS_SINCE(t_mark);
                    t_mark = g_get_monotonic_time();
                }
                fm_file_info_list_unref(files);
                if (prof)
                    ms_unref = SEL_MS_SINCE(t_mark);
            }
            /* FIXME: can we show some more info on selection?
               that isn't lightweight if a lot of files are selected */
        }
        msg = g_string_free(str, FALSE);
    }
    else
        msg = NULL;
    page->status_text[FM_STATUS_TEXT_SELECTED_FILES] = msg;
    if (prof)
        t_mark = g_get_monotonic_time();
    g_signal_emit(page, signals[STATUS], 0,
                  (guint)FM_STATUS_TEXT_SELECTED_FILES, msg);
    if (prof)
    {
        ms_emit = SEL_MS_SINCE(t_mark);
        t_mark = g_get_monotonic_time();
    }
    g_object_set_data_full(G_OBJECT(page), STATUS_SEL_SIZE_KEY, right, g_free); /* NULL: the free space is shown */
    status_right_update(page);
    if (want_staged)
        staged_start(page, n_sel);
    if (prof && n_sel >= 2)
    {
        double total = SEL_MS_SINCE(t_enter);
        double gap = sel_prof_prev_enter ? (t_enter - sel_prof_prev_enter) / 1000.0 : 0;

        ms_right = SEL_MS_SINCE(t_mark);
        g_debug("selprof tab: n=%d (%s) | collect files %.2f, add up %.2f, plugins %.2f, free list %.2f"
                " | status text %.2f, status right %.2f"
                " | handler total %.2f | since previous call %.2f, of which elsewhere (libfm/GTK/drawing) %.2f",
                n_sel, what, ms_dup, ms_sum, ms_mod, ms_unref, ms_emit, ms_right,
                total, gap, gap > sel_prof_prev_total ? gap - sel_prof_prev_total : 0.0);
        sel_prof_prev_total = total;
    }
    if (prof)
        sel_prof_prev_enter = t_enter;
}

#if FM_CHECK_VERSION(1, 2, 0)
static void  on_folder_view_columns_changed(FmFolderView *fv, FmTabPage *page)
{
    GSList *columns = fm_folder_view_get_columns(fv), *l;
    char **cols;
    guint i;

    view_labels_update(page); /* the list's columns (and their renderers) may be new */
    if (columns == NULL)
        return;
    i = g_slist_length(columns);
    cols = g_new(char *, i+1);
    for (i = 0, l = columns; l; i++, l = l->next)
    {
        FmFolderViewColumnInfo *info = l->data;

        if (info->width > 0)
            cols[i] = g_strdup_printf("%s:%d",
                                      fm_folder_model_col_get_name(info->col_id),
                                      info->width);
        else
            cols[i] = g_strdup(fm_folder_model_col_get_name(info->col_id));
    }
    g_slist_free(columns);
    cols[i] = NULL; /* terminate the list */
    if (page->own_config)
    {
        g_strfreev(page->columns);
        page->columns = cols;
        fm_app_config_save_config_for_path(fm_folder_view_get_cwd(fv),
                                           page->sort_type, page->sort_by, -1,
                                           page->show_hidden, cols);
    }
    else
    {
        g_strfreev(app_config->columns);
        app_config->columns = cols;
        pcmanfm_save_config(FALSE);
    }
}
#endif

static gboolean on_folder_view_focus_in(GtkWidget *widget, GdkEvent *event, FmTabPage *page)
{
    cut_note_active_page(page);
    g_signal_emit(page, signals[GOT_FOCUS], 0);
    return FALSE;
}

static FmJobErrorAction on_folder_error(FmFolder* folder, GError* err, FmJobErrorSeverity severity, FmTabPage* page)
{
    GtkWindow* win = GTK_WINDOW(GET_MAIN_WIN(page));
    if(err->domain == G_IO_ERROR && err->code == G_IO_ERROR_NOT_MOUNTED)
    {
        /* unmounted from the side pane: move to the fixed location, and
         * do not mount it again below */
        if(side_unmount_land(folder, page))
            return FM_JOB_CONTINUE;
        if(severity < FM_JOB_ERROR_CRITICAL)
        {
            FmPath* path = fm_folder_get_path(folder);
            if(fm_mount_path(win, path, TRUE))
                return FM_JOB_RETRY;
        }
    }
    if(severity >= FM_JOB_ERROR_MODERATE)
    {
        /* Only show more severe errors to the users and
         * ignore milder errors. Otherwise too many error
         * message boxes can be annoying.
         * This fixes bug #3411298- Show "Permission denied" when switching to super user mode.
         * https://sourceforge.net/tracker/?func=detail&aid=3411298&group_id=156956&atid=801864
         * */
        fm_show_error(win, NULL, err->message);
    }
    return FM_JOB_CONTINUE;
}

static void fm_tab_page_realize(GtkWidget *page)
{
    GTK_WIDGET_CLASS(fm_tab_page_parent_class)->realize(page);
    if (FM_TAB_PAGE(page)->busy)
        fm_set_busy_cursor(page);
}

static void fm_tab_page_unrealize(GtkWidget *page)
{
    if (FM_TAB_PAGE(page)->busy)
        fm_unset_busy_cursor(page);
    GTK_WIDGET_CLASS(fm_tab_page_parent_class)->unrealize(page);
}

static void _tab_set_busy_cursor(FmTabPage* page)
{
    page->busy = TRUE;
    if (gtk_widget_get_realized(GTK_WIDGET(page)))
        fm_set_busy_cursor(GTK_WIDGET(page));
}

static void _tab_unset_busy_cursor(FmTabPage* page)
{
    page->busy = FALSE;
    if (gtk_widget_get_realized(GTK_WIDGET(page)))
        fm_unset_busy_cursor(GTK_WIDGET(page));
}

#if FM_CHECK_VERSION(1, 0, 2)
static gboolean fm_tab_page_path_filter(FmFileInfo *file, gpointer user_data)
{
    FmTabPage *page;
    const char *disp_name;
    char *casefold, *key;
    gboolean result;

    g_return_val_if_fail(FM_IS_TAB_PAGE(user_data), FALSE);
    page = (FmTabPage*)user_data;
    if (page->filter_pattern == NULL)
        return TRUE;
    disp_name = fm_file_info_get_disp_name(file);
    casefold = g_utf8_casefold(disp_name, -1);
    key = g_utf8_normalize(casefold, -1, G_NORMALIZE_ALL);
    g_free(casefold);
    result = (fnmatch(page->filter_pattern, key, 0) == 0);
    g_free(key);
    return result;
}
#endif

/* ---- startup veil and folder veil ----
 *
 * Showing a folder is not one step: the view is shown, rebuilt (per-folder
 * view mode / icon size are applied after it was created), scrolled and shown
 * again, which is visible as icons > nothing > icons. So the file view is kept
 * invisible (opacity 0, so it is still laid out and drawn, just not seen)
 * until a moment after its folder has finished loading, and then faded in.
 * GTK draws widget opacity itself: no compositor is needed.
 *
 * There are two kinds, with their own settings:
 *  - the startup veil: the first tab of the process / of every new window,
 *  - the folder veil: every folder change and every reload of a tab.
 * The folder veil is not used for incremental folders (search://): their rows
 * arrive over time and are meant to be seen right away.
 *
 * A folder can take many seconds to load. The veil is not lifted by a timeout
 * while the folder is still loading (a non-incremental folder shows an empty
 * view meanwhile anyway); only after VEIL_MAX_LOAD_MS, in case no
 * "finish-loading" ever comes. A new navigation or reload starts the veil over. */
extern gboolean fm_startup_veil; /* app-config.c */
extern gint fm_startup_veil_ms;   /* fade-in time, 0 = none */
extern gint fm_startup_veil_settle_ms; /* quiet time before the fade starts */
extern gboolean fm_folder_veil;
extern gboolean fm_folder_veil_wait_settle; /* off = do not wait for the settle time */
extern gint fm_folder_veil_ms;
extern gint fm_folder_veil_settle_ms;

#if GTK_CHECK_VERSION(3, 8, 0)
#define VEIL_KEY        "fm-startup-veil"   /* a veil is active (set while hidden, until the fade starts) */
#define VEIL_NAV_KEY    "fm-veil-nav"       /* it is a folder veil: use the folder settings */
#define VEIL_START_KEY  "fm-veil-start"     /* when it began, in ms of monotonic time (wrapping) */
#define VEIL_LOADED_KEY "fm-veil-loaded"    /* the folder has finished loading */
#define VEIL_LIFT_ID    "fm-veil-lift-id"   /* the pending (debounced) lift */
#define VEIL_TIMEOUT_ID "fm-veil-timeout-id"
#define VEIL_FADE_ID    "fm-veil-fade-id"
#define VEIL_FADE_KEY   "fm-veil-fade-step"
#define VEIL_SA_KEY     "fm-veil-size-allocate"
#define VEIL_MIN_MS      2000   /* never lift by timeout before this ... */
#define VEIL_MAX_LOAD_MS 60000  /* ... and not while the folder is loading, but never wait longer than this */
#define VEIL_POLL_MS     250
#define VEIL_FADE_STEP_MS 16

static gint veil_fade_ms(FmTabPage* page)
{
    return g_object_get_data(G_OBJECT(page), VEIL_NAV_KEY) ? fm_folder_veil_ms : fm_startup_veil_ms;
}

static gint veil_settle_ms(FmTabPage* page)
{
    if (!g_object_get_data(G_OBJECT(page), VEIL_NAV_KEY))
        return fm_startup_veil_settle_ms;
    /* "Wait for settle" unchecked in Preferences: fade in as soon as
     * the folder is loaded, whatever the settle time is set to */
    return fm_folder_veil_wait_settle ? fm_folder_veil_settle_ms : 0;
}

/* remove a pending timeout source that was stored under @key and drop its reference */
static void veil_clear_source(FmTabPage* page, const char* key)
{
    guint id = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(page), key));

    if (id)
    {
        g_object_set_data(G_OBJECT(page), key, NULL);
        g_source_remove(id);
        g_object_unref(page); /* the reference the source held */
    }
}

/* fade the view in: smoothstep from 0 to 1 */
static gboolean veil_fade_cb(gpointer data)
{
    FmTabPage* page = FM_TAB_PAGE(data);
    guint step = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(page), VEIL_FADE_KEY)) + 1;
    gint fade_ms = MAX(veil_fade_ms(page), 1);
    gboolean more = (gint)(step * VEIL_FADE_STEP_MS) < fade_ms;

    g_object_set_data(G_OBJECT(page), VEIL_FADE_KEY, GUINT_TO_POINTER(step));
    if (page->views)
    {
        double t = more ? (double)(step * VEIL_FADE_STEP_MS) / fade_ms : 1.0;

        gtk_widget_set_opacity(GTK_WIDGET(page->views), t * t * (3.0 - 2.0 * t));
    }
    if (more)
        return TRUE;
    g_object_set_data(G_OBJECT(page), VEIL_FADE_ID, NULL);
    g_object_unref(page); /* the reference taken when the fade was started */
    return FALSE;
}

/* the view may be shown: start the fade-in. The caller has already cleared the
 * source it is running from. */
static void veil_do_lift(FmTabPage* page)
{
    if (!g_object_get_data(G_OBJECT(page), VEIL_KEY))
        return;
    g_object_set_data(G_OBJECT(page), VEIL_KEY, NULL);
    veil_clear_source(page, VEIL_TIMEOUT_ID);
    veil_clear_source(page, VEIL_LIFT_ID);
    veil_clear_source(page, VEIL_FADE_ID);
    g_object_set_data(G_OBJECT(page), VEIL_FADE_KEY, NULL);
    if (!page->views)
        return;
    if (veil_fade_ms(page) <= 0) /* no fade: show it at once */
        gtk_widget_set_opacity(GTK_WIDGET(page->views), 1.0);
    else
    {
        guint id = g_timeout_add(VEIL_FADE_STEP_MS, veil_fade_cb, g_object_ref(page));

        g_object_set_data(G_OBJECT(page), VEIL_FADE_ID, GUINT_TO_POINTER(id));
    }
}

static gboolean veil_lift_cb(gpointer data)
{
    FmTabPage* page = FM_TAB_PAGE(data);

    g_object_set_data(G_OBJECT(page), VEIL_LIFT_ID, NULL);
    veil_do_lift(page);
    g_object_unref(page); /* the reference taken when it was scheduled */
    return FALSE;
}

/* safety net, polled: lifts the veil if the folder never reports that it is
 * loaded, but waits for a folder that is still loading */
static gboolean veil_timeout_cb(gpointer data)
{
    FmTabPage* page = FM_TAB_PAGE(data);

    if (g_object_get_data(G_OBJECT(page), VEIL_KEY))
    {
        guint now = (guint)(g_get_monotonic_time() / 1000);
        guint elapsed = now - GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(page), VEIL_START_KEY));
        gboolean loading = page->folder && !fm_folder_is_loaded(page->folder);

        if (elapsed < VEIL_MIN_MS || (loading && elapsed < VEIL_MAX_LOAD_MS))
            return TRUE;
        g_object_set_data(G_OBJECT(page), VEIL_TIMEOUT_ID, NULL);
        veil_do_lift(page);
    }
    else
        g_object_set_data(G_OBJECT(page), VEIL_TIMEOUT_ID, NULL);
    g_object_unref(page); /* the reference taken when it was started */
    return FALSE;
}

static void veil_on_size_allocate(GtkWidget* w, GdkRectangle* alloc, FmTabPage* page);
static void veil_schedule_lift(FmTabPage* page);

/* hide the view and start waiting for the folder; starts over if a veil is active */
static void veil_begin(FmTabPage* page, gboolean folder_veil)
{
    guint id;

    if (!page->views)
        return;
    veil_clear_source(page, VEIL_TIMEOUT_ID);
    veil_clear_source(page, VEIL_LIFT_ID);
    veil_clear_source(page, VEIL_FADE_ID);
    g_object_set_data(G_OBJECT(page), VEIL_FADE_KEY, NULL);
    g_object_set_data(G_OBJECT(page), VEIL_KEY, GINT_TO_POINTER(1));
    g_object_set_data(G_OBJECT(page), VEIL_NAV_KEY, folder_veil ? GINT_TO_POINTER(1) : NULL);
    g_object_set_data(G_OBJECT(page), VEIL_LOADED_KEY, NULL);
    g_object_set_data(G_OBJECT(page), VEIL_START_KEY, GUINT_TO_POINTER((guint)(g_get_monotonic_time() / 1000)));
    gtk_widget_set_opacity(GTK_WIDGET(page->views), 0.0);
    if (!g_object_get_data(G_OBJECT(page), VEIL_SA_KEY))
    {
        g_object_set_data(G_OBJECT(page), VEIL_SA_KEY, GINT_TO_POINTER(1));
        g_signal_connect(page->views, "size-allocate", G_CALLBACK(veil_on_size_allocate), page);
    }
    id = g_timeout_add(VEIL_POLL_MS, veil_timeout_cb, g_object_ref(page));
    g_object_set_data(G_OBJECT(page), VEIL_TIMEOUT_ID, GUINT_TO_POINTER(id));
}

/* show the view at once and forget about any veil or fade */
static void veil_cancel(FmTabPage* page)
{
    veil_clear_source(page, VEIL_TIMEOUT_ID);
    veil_clear_source(page, VEIL_LIFT_ID);
    veil_clear_source(page, VEIL_FADE_ID);
    g_object_set_data(G_OBJECT(page), VEIL_KEY, NULL);
    g_object_set_data(G_OBJECT(page), VEIL_FADE_KEY, NULL);
    if (page->views)
        gtk_widget_set_opacity(GTK_WIDGET(page->views), 1.0);
}

static gboolean veil_next = FALSE; /* the next page created is the first tab of a new window */

/* called by the main window just before it adds the first tab of a new window */
void fm_tab_page_veil_next(void)
{
    veil_next = TRUE;
}

static void veil_apply(FmTabPage* page)
{
    static gboolean used = FALSE;

    /* the first tab of the process, and the first tab of every window opened later */
    if (!fm_startup_veil || (used && !veil_next))
        return;
    used = TRUE;
    veil_next = FALSE;
    veil_begin(page, FALSE);
}

/* The size buttons (S, M, L, H) were pressed: the view is rebuilt with the new
 * icon size; hide it meanwhile and fade it in, with the folder veil settings. */
void fm_tab_page_veil_view_change(FmTabPage* page, guint new_size)
{
    if (!fm_folder_veil || new_size == fm_tab_page_get_zoom_size(page))
        return; /* disabled, or nothing is going to change */
    if (g_object_get_data(G_OBJECT(page), VEIL_KEY))
        return; /* a veil is active already and covers the change */
    veil_begin(page, TRUE);
    veil_schedule_lift(page); /* nothing is loading: count down right away */
}

/* a folder is going to be loaded (a new folder, or a reload): hide the view until it is ready */
static void veil_folder_start(FmTabPage* page, gboolean incremental)
{
    if (incremental)
    {
        veil_cancel(page); /* search results are meant to be seen as they come in */
        return;
    }
    if (!fm_folder_veil)
        return;
    if (g_object_get_data(G_OBJECT(page), VEIL_KEY) &&
        !g_object_get_data(G_OBJECT(page), VEIL_LOADED_KEY))
        return; /* a veil is already waiting for this load (e.g. the startup veil) */
    veil_begin(page, TRUE);
}

/* (re)start the countdown to showing the view; every rebuild or resize that
 * happens meanwhile starts it again, so the view is shown only when it is quiet */
static void veil_restart(FmTabPage* page)
{
    guint id;

    if (!g_object_get_data(G_OBJECT(page), VEIL_KEY))
        return;
    veil_clear_source(page, VEIL_LIFT_ID);
    id = g_timeout_add(MAX(veil_settle_ms(page), 0), veil_lift_cb, g_object_ref(page));
    g_object_set_data(G_OBJECT(page), VEIL_LIFT_ID, GUINT_TO_POINTER(id));
}

/* the folder has been loaded: from now on the view may be shown once it settles */
static void veil_schedule_lift(FmTabPage* page)
{
    if (!g_object_get_data(G_OBJECT(page), VEIL_KEY))
        return;
    g_object_set_data(G_OBJECT(page), VEIL_LOADED_KEY, GINT_TO_POINTER(1));
    veil_restart(page);
}

/* something happened to the view (rebuild, resize): wait for it to settle again */
static void veil_touch(FmTabPage* page)
{
    if (g_object_get_data(G_OBJECT(page), VEIL_LOADED_KEY))
        veil_restart(page);
}

static void veil_on_size_allocate(GtkWidget* w, GdkRectangle* alloc, FmTabPage* page)
{
    veil_touch(page);
}
#else
void fm_tab_page_veil_next(void) { }
void fm_tab_page_veil_view_change(FmTabPage* page, guint new_size) { }
static void veil_apply(FmTabPage* page) { }
static void veil_folder_start(FmTabPage* page, gboolean incremental) { }
static void veil_schedule_lift(FmTabPage* page) { }
static void veil_touch(FmTabPage* page) { }
#endif

static void on_folder_start_loading(FmFolder* folder, FmTabPage* page)
{
    FmFolderView* fv = page->folder_view;
    /* g_debug("start-loading"); */
    /* FIXME: this should be set on toplevel parent */
    _tab_set_busy_cursor(page);

    /* hide the view until the folder is loaded and settled (new folder or reload) */
#if FM_CHECK_VERSION(1, 0, 2)
    veil_folder_start(page, fm_folder_is_incremental(folder));
#else
    veil_folder_start(page, FALSE);
#endif

#if FM_CHECK_VERSION(1, 0, 2)
    if(fm_folder_is_incremental(folder))
    {
        /* create a model for the folder and set it to the view
           it is delayed for non-incremental folders since adding rows into
           model is much faster without handlers connected to its signals */
        FmFolderModel* model = fm_folder_model_new(folder, page->show_hidden);
        if (page->filter_pattern)
        {
            fm_folder_model_add_filter(model, fm_tab_page_path_filter, page);
            fm_folder_model_apply_filters(model);
        }
        zoom_set_model(page, fv, model); /* created with the wanted icon size; also updates the labels */
        fm_folder_model_set_sort(model, page->sort_by, page->sort_type);
        g_object_unref(model);
    }
    else
#endif
        fm_folder_view_set_model(fv, NULL);
}

/* ---- smoother loading of many thumbnails ----
 *
 * Every thumbnail that libfm finishes loading is announced to the folder view
 * with its own "row-changed" signal, and each of them makes an icon view
 * invalidate and re-layout the item and repaint. For hundreds of thumbnails
 * arriving within a second or two this shows up as flickering and stutter.
 *
 * So, for a little while after a big folder has been shown in an icon view,
 * the view's own row-changed handler is blocked and the view is repainted a
 * few times per second instead (painting asks the model for the current icons,
 * so thumbnails appear as they arrive). The handler is released again as soon
 * as no more changes arrive. Row insertions and deletions are never blocked.
 * If the view's handler can't be found, nothing is changed at all.
 */
#define THUMB_BATCH_KEY "fm-thumb-batch"
#define THUMB_BATCH_TICK_MS 120
#define THUMB_BATCH_MIN_ROWS 60
#define THUMB_BATCH_MIN_US 1000000   /* keep going at least this long ... */
#define THUMB_BATCH_QUIET_US 400000  /* ... until this long without changes */
#define THUMB_BATCH_MAX_US 10000000  /* but never longer than this */

typedef struct
{
    FmTabPage* page;
    GtkTreeModel* model; /* weak pointers */
    GtkWidget* view;
    guint sig_row_changed;
    gulong own_handler;
    guint tick_id;
    gboolean blocked;
    guint n_events, n_drawn;
    gint64 start, last_event;
} ThumbBatch;

static void thumb_batch_free(gpointer data)
{
    ThumbBatch* tb = data;

    if (tb->tick_id)
        g_source_remove(tb->tick_id);
    if (tb->model)
    {
        if (tb->blocked && tb->view)
            g_signal_handlers_unblock_matched(tb->model, G_SIGNAL_MATCH_ID | G_SIGNAL_MATCH_DATA,
                                              tb->sig_row_changed, 0, NULL, NULL, tb->view);
        if (tb->own_handler)
            g_signal_handler_disconnect(tb->model, tb->own_handler);
        g_object_remove_weak_pointer(G_OBJECT(tb->model), (gpointer*)&tb->model);
    }
    if (tb->view)
    {
        if (!rubber_scrolling(tb->view))
            gtk_widget_queue_draw(tb->view); /* show whatever arrived last */
        g_object_remove_weak_pointer(G_OBJECT(tb->view), (gpointer*)&tb->view);
    }
    g_free(tb);
}

static void on_thumb_batch_row_changed(GtkTreeModel* model, GtkTreePath* path,
                                       GtkTreeIter* iter, ThumbBatch* tb)
{
    tb->n_events++;
    tb->last_event = g_get_monotonic_time();
}

static gboolean thumb_batch_tick(gpointer data)
{
    ThumbBatch* tb = data;
    FmTabPage* page = tb->page;
    gint64 now = g_get_monotonic_time();
    gboolean done = !tb->model || !tb->view || !page->folder_view
                    || (GtkTreeModel*)fm_folder_view_get_model(page->folder_view) != tb->model;

    if (!done)
    {
        if (tb->n_events != tb->n_drawn)
        {
            tb->n_drawn = tb->n_events;
            if (!rubber_scrolling(tb->view))
                gtk_widget_queue_draw(tb->view);
        }
        done = (now - tb->start > THUMB_BATCH_MIN_US && now - tb->last_event > THUMB_BATCH_QUIET_US)
               || now - tb->start > THUMB_BATCH_MAX_US;
    }
    if (done)
    {
        g_debug("thumbnail batching done: %u row changes in %.1f s",
                tb->n_events, (now - tb->start) / 1e6);
        tb->tick_id = 0; /* we are returning FALSE, so don't remove it again */
        g_object_set_data(G_OBJECT(page), THUMB_BATCH_KEY, NULL); /* frees tb, unblocks */
        return FALSE;
    }
    return TRUE;
}

static void thumb_batch_start(FmTabPage* page)
{
    FmTabPage* p = page;
    GtkTreeModel* model;
    GtkWidget* inner;
    ThumbBatch* tb;
    guint sig = g_signal_lookup("row-changed", GTK_TYPE_TREE_MODEL);

    g_object_set_data(G_OBJECT(p), THUMB_BATCH_KEY, NULL); /* stop a previous one */
    if (!p->folder_view || !GTK_IS_BIN(p->folder_view))
        return;
    model = (GtkTreeModel*)fm_folder_view_get_model(p->folder_view);
    inner = gtk_bin_get_child(GTK_BIN(p->folder_view));
    if (inner && GTK_IS_VIEWPORT(inner))
        inner = gtk_bin_get_child(GTK_BIN(inner));
    /* the detailed list view copes fine, this is for the icon views */
    if (!model || !inner || GTK_IS_TREE_VIEW(inner)
        || gtk_tree_model_iter_n_children(model, NULL) < THUMB_BATCH_MIN_ROWS)
        return;

    if (g_signal_handlers_block_matched(model, G_SIGNAL_MATCH_ID | G_SIGNAL_MATCH_DATA,
                                        sig, 0, NULL, NULL, inner) == 0)
        return; /* the view's handler wasn't found: leave everything as it is */

    tb = g_new0(ThumbBatch, 1);
    tb->page = p;
    tb->model = model;
    tb->view = inner;
    tb->sig_row_changed = sig;
    tb->blocked = TRUE;
    tb->start = tb->last_event = g_get_monotonic_time();
    g_object_add_weak_pointer(G_OBJECT(model), (gpointer*)&tb->model);
    g_object_add_weak_pointer(G_OBJECT(inner), (gpointer*)&tb->view);
    tb->own_handler = g_signal_connect(model, "row-changed",
                                       G_CALLBACK(on_thumb_batch_row_changed), tb);
    tb->tick_id = g_timeout_add(THUMB_BATCH_TICK_MS, thumb_batch_tick, tb);
    g_object_set_data_full(G_OBJECT(p), THUMB_BATCH_KEY, tb, thumb_batch_free);
    g_debug("thumbnail batching started (%d rows)", gtk_tree_model_iter_n_children(model, NULL));
}

/* After a zoom only the thumbnails of the visible rows are loaded; the others
 * are loaded when they scroll into view, i.e. later and one at a time. So while
 * the view is being scrolled, batching is kept running (or started). */
static void on_view_scrolled(GtkAdjustment* adj, FmTabPage* page)
{
    ThumbBatch* tb;

    staged_note_activity(); /* scrolling is not idle (staged size calculation) */

    if (!page->folder_view)
        return;
    tb = g_object_get_data(G_OBJECT(page), THUMB_BATCH_KEY);
    if (tb && tb->model && tb->view
        && (GtkTreeModel*)fm_folder_view_get_model(page->folder_view) == tb->model)
        tb->start = tb->last_event = g_get_monotonic_time(); /* keep batching */
    else
        thumb_batch_start(page);
}

/* ---- icon size: three levels (small, medium, extra large) ----
 *
 * The size is kept in the global libfm config (one value per view mode) or, if
 * the settings of the folder are preserved, in the folder's own settings
 * ("IconSize"). Zooming live is unreliable, so a size change rebuilds the view:
 * the config value is set while the view is created (the view reads it then),
 * and put back afterwards without telling the other views. What size each
 * page's view was built with is remembered in qdata.
 */
#define ZOOM_APPLIED_KEY "fm-zoom-applied"
#define ZOOM_MODE_KEY "fm-zoom-mode"
#define ZOOM_FOLDER_KEY "IconSize"


static guint zoom_global_get(FmStandardViewMode mode)
{
    switch (mode)
    {
    case FM_FV_ICON_VIEW:
        return fm_config->big_icon_size;
    case FM_FV_COMPACT_VIEW:
    case FM_FV_LIST_VIEW:
        return fm_config->small_icon_size;
    case FM_FV_THUMBNAIL_VIEW:
        return fm_config->thumbnail_size;
    default:
        return 0;
    }
}

static void zoom_global_set(FmStandardViewMode mode, guint size)
{
    switch (mode)
    {
    case FM_FV_ICON_VIEW:
        fm_config->big_icon_size = size;
        break;
    case FM_FV_COMPACT_VIEW:
    case FM_FV_LIST_VIEW:
        fm_config->small_icon_size = size;
        break;
    case FM_FV_THUMBNAIL_VIEW:
        fm_config->thumbnail_size = size;
        break;
    default:
        break;
    }
}

/* Per-window icon size. Every window starts with level M (64); a size chosen
 * with the zoom buttons is kept for that window and view mode only, so other
 * windows (and the next launch) are not affected. The value lives in qdata of
 * the toplevel window; a folder with preserved settings still wins over it. */
#define ZOOM_WINDOW_DEFAULT ((guint)fm_zoom_sizes[1]) /* level M */

static const char* zoom_window_key(FmStandardViewMode mode)
{
    switch (mode)
    {
    case FM_FV_ICON_VIEW:      return "fm-win-zoom-icon";
    case FM_FV_COMPACT_VIEW:   return "fm-win-zoom-compact";
    case FM_FV_THUMBNAIL_VIEW: return "fm-win-zoom-thumb";
    case FM_FV_LIST_VIEW:      return "fm-win-zoom-list";
    default:                   return NULL;
    }
}

static GtkWidget* zoom_window_of(FmTabPage* page)
{
    GtkWidget* top = gtk_widget_get_toplevel(GTK_WIDGET(page));

    return (top && gtk_widget_is_toplevel(top) && GTK_IS_WINDOW(top)) ? top : NULL;
}

/* size for pages of this window in this mode; 0 if the mode has no zoom */
static guint zoom_window_get(FmTabPage* page, FmStandardViewMode mode)
{
    GtkWidget* top;
    const char* key = zoom_window_key(mode);
    guint size;

    if (!key || zoom_global_get(mode) == 0)
        return 0;
    top = zoom_window_of(page);
    size = top ? GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(top), key)) : 0;
    return size ? size : ZOOM_WINDOW_DEFAULT;
}

static void zoom_window_set(FmTabPage* page, FmStandardViewMode mode, guint size)
{
    GtkWidget* top = zoom_window_of(page);
    const char* key = zoom_window_key(mode);

    if (top && key)
        g_object_set_data(G_OBJECT(top), key, GUINT_TO_POINTER(size));
}

#if FM_CHECK_VERSION(1, 2, 0)
static gboolean zoom_folder_get(FmPath* path, guint* size)
{
    FmFolderConfig* fc;
    gint val = 0;
    gboolean ok = FALSE;

    if (!path)
        return FALSE;
    fc = fm_folder_config_open(path);
    if (!fm_folder_config_is_empty(fc)
        && fm_folder_config_get_integer(fc, ZOOM_FOLDER_KEY, &val) && val > 0)
    {
        *size = (guint)val;
        ok = TRUE;
    }
    fm_folder_config_close(fc, NULL);
    return ok;
}

/* only for folders that already have settings of their own */
static gboolean zoom_folder_set(FmPath* path, guint size)
{
    FmFolderConfig* fc;
    gboolean ok = FALSE;

    if (!path)
        return FALSE;
    fc = fm_folder_config_open(path);
    if (!fm_folder_config_is_empty(fc))
    {
        fm_folder_config_set_integer(fc, ZOOM_FOLDER_KEY, (gint)size);
        ok = TRUE;
    }
    fm_folder_config_close(fc, NULL);
    if (ok)
        pcmanfm_save_config(FALSE);
    return ok;
}
#endif

/* the size this page should show its folder with */
static guint zoom_desired(FmTabPage* page, FmStandardViewMode mode)
{
#if FM_CHECK_VERSION(1, 2, 0)
    guint size = 0;

    if (page->own_config && page->folder
        && zoom_folder_get(fm_folder_get_path(page->folder), &size))
        return size;
#endif
    return zoom_window_get(page, mode);
}

/* ---- shortened file names at zoom level S ----
 *
 * In the smallest zoom level (icon size below 44, level S of main-win.c) the
 * name of a file is shown as its first NAME_TRUNC_KEEP characters, an ellipsis
 * and the extension. Only the displayed text changes: the model, sorting,
 * the status bar and the real names are untouched. Search tabs (search://) and
 * the side pane are left alone; only the name column / name renderer of the
 * folder view is touched.
 *
 * The text is replaced with a cell data function on the name renderer, which
 * runs after the view's own "text" attribute mapping. libfm re-creates the
 * inner view (and so the renderers) on every zoom, view mode or drop rebuild,
 * therefore name_trunc_update() is called after each of those. The state that
 * was applied is remembered on the inner view widget.
 *
 * The same data function also colors the label of folders that carry a mark
 * (View > Folder Marks, see folder-marks.c): only the text color of the label
 * of that one renderer is set, nothing else of the row. So the data function
 * is always installed; shortening is switched by the state on the inner view.
 */
#if GTK_CHECK_VERSION(3, 0, 0)
#define NAME_TRUNC_KEEP     15
#define NAME_TRUNC_MAX_SIZE ((guint)((fm_zoom_sizes[0] + fm_zoom_sizes[1]) / 2)) /* icon sizes below it are level S */
#define NAME_TRUNC_STATE    "fm-name-trunc"
#define NAME_TRUNC_HOOKED   "fm-name-trunc-hooked"
/* 0: a selected row keeps the theme's selection colors, unless its color
 * carries LABEL_MARK_ALSO_SELECTED; 1: every mark color is drawn on
 * selected rows too */
#define LABEL_MARK_ON_SELECTED 0
#define LABEL_MARK_ALSO_SELECTED 0x02000000u /* bit in the LABEL_MARK_RGB value: paint this one on selected rows too (cut and copied files, and folder/file marks when enabled) */
#define LABEL_MARK_RGB      "fm-label-mark-rgb"     /* on a renderer: 0x01RRGGBB while the row being drawn is marked */

/* the extension starts at the last '.'; folders and ".dotfiles" have none */
static const char* name_ext_start(const char* name, gboolean is_dir)
{
    const char* dot = is_dir ? NULL : strrchr(name, '.');

    return (dot && dot != name) ? dot : NULL;
}

/* "A-very-long-file-name.txt" -> "A-very-long-fil" "\u2026" ".txt"; NULL if the name is short enough */
static char* shorten_name(const char* name, gboolean is_dir)
{
    const char* dot = name_ext_start(name, is_dir);
    const char* cut;
    glong stem_len = dot ? g_utf8_pointer_to_offset(name, dot) : g_utf8_strlen(name, -1);

    if (stem_len <= NAME_TRUNC_KEEP)
        return NULL;
    cut = g_utf8_offset_to_pointer(name, NAME_TRUNC_KEEP);
    return g_strdup_printf("%.*s\xe2\x80\xa6%s", (int)(cut - name), name, dot ? dot : "");
}

/* ExoIconView (libfm's bundled icon view) does not implement
 * gtk_cell_layout_get_cells(), and FmStandardView keeps its renderers private.
 * So the cell layout interface of ExoIconView is patched once, before the
 * first view is made: pack_start/pack_end/clear are wrapped (a slot exo leaves
 * empty is just skipped) to keep a list of the packed renderers on the view,
 * and get_cells returns that list. */
#define EXO_CELLS_KEY "fm-exo-cells"
static void (*exo_pack_start_orig)(GtkCellLayout*, GtkCellRenderer*, gboolean);
static void (*exo_pack_end_orig)(GtkCellLayout*, GtkCellRenderer*, gboolean);
static void (*exo_clear_orig)(GtkCellLayout*);
static GList* (*exo_get_cells_orig)(GtkCellLayout*);

static void exo_cells_remember(GtkCellLayout* layout, GtkCellRenderer* cell)
{
    GList* cells = g_object_steal_data(G_OBJECT(layout), EXO_CELLS_KEY);

    g_object_set_data_full(G_OBJECT(layout), EXO_CELLS_KEY, g_list_append(cells, cell),
                           (GDestroyNotify)g_list_free);
}

static void exo_pack_start(GtkCellLayout* layout, GtkCellRenderer* cell, gboolean expand)
{
    if (exo_pack_start_orig)
        exo_pack_start_orig(layout, cell, expand);
    exo_cells_remember(layout, cell);
}

static void exo_pack_end(GtkCellLayout* layout, GtkCellRenderer* cell, gboolean expand)
{
    if (exo_pack_end_orig)
        exo_pack_end_orig(layout, cell, expand);
    exo_cells_remember(layout, cell);
}

static void exo_clear(GtkCellLayout* layout)
{
    if (exo_clear_orig)
        exo_clear_orig(layout);
    g_object_set_data(G_OBJECT(layout), EXO_CELLS_KEY, NULL); /* frees the list */
}

static GList* exo_get_cells(GtkCellLayout* layout)
{
    GList* mine = g_object_get_data(G_OBJECT(layout), EXO_CELLS_KEY);

    if (!mine && exo_get_cells_orig)
        return exo_get_cells_orig(layout);
    return g_list_copy(mine);
}

/* Called once from fm_tab_page_init(), before the first folder view exists:
 * a throw-away icon view makes ExoIconView's type exist so it can be patched. */
static void name_trunc_install_hooks(void)
{
    static gboolean tried = FALSE;
    GtkWidget *dummy, *inner;
    GtkCellLayoutIface* iface;

    if (tried)
        return;
    tried = TRUE;
    dummy = GTK_WIDGET(fm_standard_view_new(FM_FV_ICON_VIEW, NULL, NULL));
    g_object_ref_sink(dummy);
    inner = GTK_IS_BIN(dummy) ? gtk_bin_get_child(GTK_BIN(dummy)) : NULL;
    if (inner && GTK_IS_VIEWPORT(inner))
        inner = gtk_bin_get_child(GTK_BIN(inner));
    if (inner && GTK_IS_CELL_LAYOUT(inner) && !GTK_IS_TREE_VIEW(inner))
    {
        iface = g_type_interface_peek(G_OBJECT_GET_CLASS(inner), GTK_TYPE_CELL_LAYOUT);
        if (iface)
        {
            exo_pack_start_orig = iface->pack_start;
            exo_pack_end_orig = iface->pack_end;
            exo_clear_orig = iface->clear;
            exo_get_cells_orig = iface->get_cells;
            iface->pack_start = exo_pack_start;
            iface->pack_end = exo_pack_end;
            iface->clear = exo_clear;
            iface->get_cells = exo_get_cells;
        }
    }
    gtk_widget_destroy(dummy);
    g_object_unref(dummy);
}

/* ---- painting the mark color ----
 *
 * libfm's text renderer does not take the "foreground" or "markup" of
 * GtkCellRendererText into account (the labels stayed uncolored), so the color
 * is applied at the end instead: the "render" function of the renderer's class
 * is wrapped (like the cell layout of ExoIconView above). For a marked row the
 * label is drawn as usual into a temporary group, and the group is then painted
 * in the mark color with its own alpha as the mask. That does not depend on how
 * the renderer builds its text. Selected rows are drawn unchanged unless their
 * color carries LABEL_MARK_ALSO_SELECTED, so they keep the theme's selection
 * colors (LABEL_MARK_ON_SELECTED). The wrapper is a plain pass-through for every
 * renderer that has no LABEL_MARK_RGB set (all the other text in the program).
 * Only the exact class of the label renderers is patched, and only once. */
typedef void (*LabelRenderFunc)(GtkCellRenderer*, cairo_t*, GtkWidget*,
                                const GdkRectangle*, const GdkRectangle*, GtkCellRendererState);
static GHashTable* label_render_orig = NULL; /* GtkCellRendererClass* -> original render */

extern gboolean fm_icon_label_bg; /* app-config.c */
extern guint fm_icon_label_bg_rgb; /* app-config.c, 0xRRGGBB */
extern gint fm_icon_label_bg_ext_left; /* app-config.c, pixels past the hitbox, -10..50 */
extern gint fm_icon_label_bg_ext_right;
extern gint fm_icon_label_bg_ext_top;
extern gint fm_icon_label_bg_ext_bottom;


/* ---- automatic icon and label background ----
 *
 * The theme's background color behind the icon view, shifted by the
 * configured number of levels: the square lighter by 6 and the label
 * darker by 5, unless those deltas are changed in the preferences.
 * When that color is so close to white or black that one of the two
 * shifts does not fit, both change, scaled from the same deltas: on
 * white the square takes half its delta in the other direction, on
 * black the label's delta changes sign and the square takes half of
 * its own. At the defaults: -3 / -5 on white, +3 / +5 on black. */

#define ICON_AUTO_BG_KEY "fm-auto-bg"       /* the background of a view, + 1 */
#define ICON_AUTO_FRAME_KEY "fm-auto-frame" /* the frame it was looked up in */

extern gboolean fm_square_bg_auto, fm_icon_label_bg_auto; /* app-config.c */
extern gint fm_square_bg_auto_delta; /* app-config.c, -50..50, 6 by default */
extern gint fm_icon_label_bg_auto_delta; /* -5 by default */
extern guint fm_square_bg_rgb; /* app-config.c, 0xRRGGBB */

static GtkWidget* icon_auto_view = NULL; /* last view drawn, for the preferences */

#define ICON_BG_PROBE 32   /* side of the scratch surface, pixels */
#define ICON_BG_LAYERS 32  /* more than the widgets around a view */

/* paints @ctx's background, color or image, as the theme would */
static void icon_bg_paint(GtkStyleContext* ctx, cairo_t* cr)
{
    gtk_render_background(ctx, cr, 0, 0, ICON_BG_PROBE, ICON_BG_PROBE);
}

/* the "stack" node of a notebook has no widget of its own to ask, and many
 * themes give it the background seen behind the pages */
static void icon_bg_paint_notebook_stack(GtkWidget* notebook, cairo_t* cr)
{
    GtkWidgetPath* path = gtk_widget_path_copy(gtk_widget_get_path(notebook));
    GtkWidgetPath* nodes = gtk_widget_path_new();
    GtkStyleContext* ctx = gtk_style_context_new();

    /* GTK styles the real node as the only child, tab bar shown or not: with
     * a "header" sibling here, other rules match than the ones on screen */
    gtk_widget_path_append_type(nodes, G_TYPE_NONE);
    gtk_widget_path_iter_set_object_name(nodes, -1, "stack");
    gtk_widget_path_append_with_siblings(path, nodes, 0);
    gtk_style_context_set_screen(ctx, gtk_widget_get_screen(notebook));
    gtk_style_context_set_path(ctx, path);
    gtk_style_context_set_parent(ctx, gtk_widget_get_style_context(notebook));
    icon_bg_paint(ctx, cr);
    g_object_unref(ctx);
    gtk_widget_path_unref(nodes);
    gtk_widget_path_unref(path);
}

/* The color behind @view, as 0xRRGGBB. The theme backgrounds of everything
 * around it are painted on a small scratch surface, outermost first, and
 * the theme's base color is painted over them: that is the background
 * actually seen behind the icons, and the ancestors alone give the window
 * chrome instead (see below). The result is read back from the surface.
 * Done once per frame, not once per icon. */
static guint icon_theme_bg(GtkWidget* view)
{
    GdkFrameClock* clock = gtk_widget_get_frame_clock(view);
    gint64 frame = clock ? gdk_frame_clock_get_frame_counter(clock) + 1 : 0;
    gint64* seen = g_object_get_data(G_OBJECT(view), ICON_AUTO_FRAME_KEY);
    guint rgb = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(view), ICON_AUTO_BG_KEY));
    GtkWidget* layers[ICON_BG_LAYERS];
    GtkWidget* w;
    cairo_surface_t* surface;
    cairo_t* cr;
    const unsigned char* row;
    GdkRGBA base;
    int n = 0;

    if (rgb && frame && seen && *seen == frame)
        return rgb - 1;
    for (w = view; w && n < ICON_BG_LAYERS; w = gtk_widget_get_parent(w))
        layers[n++] = w;
    surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, ICON_BG_PROBE, ICON_BG_PROBE);
    cr = cairo_create(surface);
    cairo_set_source_rgb(cr, 1.0, 1.0, 1.0); /* if nothing is opaque */
    cairo_paint(cr);
    while (n > 0)
    {
        GtkStyleContext* ctx;

        w = layers[--n];
        ctx = gtk_widget_get_style_context(w);
        /* the normal state: not the backdrop or insensitive shade */
        gtk_style_context_save(ctx);
        gtk_style_context_set_state(ctx, GTK_STATE_FLAG_NORMAL);
        icon_bg_paint(ctx, cr);
        gtk_style_context_restore(ctx);
        if (GTK_IS_NOTEBOOK(w))
            icon_bg_paint_notebook_stack(w, cr);
    }
    /* Painting the ancestors does not reproduce the view's background: it
     * returns the window chrome, a good step lighter than the view on a
     * dark theme, so the label (a few levels darker than that wrong
     * baseline) still came out lighter than the background around it.
     * The background behind the icons is the theme's base color, the same
     * token the scrollbar trough and the checked zoom button already use
     * for the view background, so paint it over the probe. A theme with
     * no such named color, or a translucent one, keeps the ancestor
     * result underneath. */
    if (gtk_style_context_lookup_color(gtk_widget_get_style_context(view),
                                       "theme_base_color", &base)
        && base.alpha > 0.0)
    {
        cairo_set_source_rgba(cr, base.red, base.green, base.blue,
                              MIN(base.alpha, 1.0));
        cairo_paint(cr);
    }
    cairo_destroy(cr);
    cairo_surface_flush(surface);
    /* the middle pixel, clear of borders and rounded corners */
    row = cairo_image_surface_get_data(surface)
        + ICON_BG_PROBE / 2 * cairo_image_surface_get_stride(surface);
    rgb = ((const guint32*)row)[ICON_BG_PROBE / 2] & 0xffffff;
    cairo_surface_destroy(surface);
    seen = g_new(gint64, 1);
    *seen = frame;
    g_object_set_data_full(G_OBJECT(view), ICON_AUTO_FRAME_KEY, seen, g_free);
    g_object_set_data(G_OBJECT(view), ICON_AUTO_BG_KEY, GUINT_TO_POINTER(rgb + 1));
    if (icon_auto_view != view && gtk_widget_get_mapped(view))
    {
        if (icon_auto_view)
            g_object_remove_weak_pointer(G_OBJECT(icon_auto_view), (gpointer*)&icon_auto_view);
        icon_auto_view = view;
        g_object_add_weak_pointer(G_OBJECT(view), (gpointer*)&icon_auto_view);
    }
    return rgb;
}

/* the automatic color of the label background (@label) or of the square */
static guint icon_auto_rgb(GtkWidget* view, gboolean label)
{
    guint bg = icon_theme_bg(view), out = 0;
    int r = (bg >> 16) & 0xff, g = (bg >> 8) & 0xff, b = bg & 0xff;
    int light = (MAX(r, MAX(g, b)) + MIN(r, MIN(g, b))) / 2;
    int d, i;

    if (light + fm_square_bg_auto_delta > 255)
        d = label ? fm_icon_label_bg_auto_delta
                  : -fm_square_bg_auto_delta / 2;
    else if (light + fm_icon_label_bg_auto_delta < 0)
        d = label ? -fm_icon_label_bg_auto_delta
                  : fm_square_bg_auto_delta / 2;
    else
        d = label ? fm_icon_label_bg_auto_delta : fm_square_bg_auto_delta;
    for (i = 16; i >= 0; i -= 8)
        out |= (guint)CLAMP((int)((bg >> i) & 0xff) + d, 0, 255) << i;
    return out;
}

/* the same for the preferences: ask the icon view drawn last, or, if none
 * was (opened from the desktop), a window that is never shown */
guint fm_icon_auto_preview_rgb(gboolean label)
{
    GtkWidget* dummy;
    guint rgb;

    if (icon_auto_view)
        return icon_auto_rgb(icon_auto_view, label);
    dummy = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    rgb = icon_auto_rgb(dummy, label);
    gtk_widget_destroy(dummy);
    return rgb;
}

/* GTK clips every cell renderer to its cell, and cairo cannot give back the
 * clip from before that. So the icon view's draw function is wrapped, and its
 * clip is kept here while it draws: the area that really is being redrawn,
 * which is what a label background reaching past its cell may paint in. */
static gboolean (*label_view_draw_orig)(GtkWidget*, cairo_t*);
static cairo_rectangle_list_t* label_view_clip;
static cairo_matrix_t label_view_matrix; /* the coordinates of that list */

static gboolean label_view_draw(GtkWidget* view, cairo_t* cr)
{
    cairo_rectangle_list_t* outer_clip = label_view_clip;
    cairo_matrix_t outer_matrix = label_view_matrix;
    gboolean handled;

    label_view_clip = cairo_copy_clip_rectangle_list(cr);
    cairo_get_matrix(cr, &label_view_matrix);
    handled = label_view_draw_orig(view, cr);
    cairo_rectangle_list_destroy(label_view_clip);
    label_view_clip = outer_clip;
    label_view_matrix = outer_matrix;
    return handled;
}

/* once per program; TRUE if it was just done */
static gboolean label_view_draw_hook(GtkWidget* view)
{
    GtkWidgetClass* k = GTK_WIDGET_GET_CLASS(view);

    if (label_view_draw_orig || !k->draw)
        return FALSE;
    label_view_draw_orig = k->draw;
    k->draw = label_view_draw;
    return TRUE;
}

static void label_cell_render(GtkCellRenderer* cell, cairo_t* cr, GtkWidget* widget,
                              const GdkRectangle* background_area, const GdkRectangle* cell_area,
                              GtkCellRendererState flags)
{
    LabelRenderFunc orig = g_hash_table_lookup(label_render_orig, GTK_CELL_RENDERER_GET_CLASS(cell));
    guint rgb = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(cell), LABEL_MARK_RGB));

    if (!orig)
        return;
    if (fm_icon_label_bg && strcmp(G_OBJECT_TYPE_NAME(widget), "ExoIconView") == 0)
    {
        /* "Icon label background": paint the label's hitbox in its own
         * color, before the label itself, extended on each side by
         * fm_icon_label_bg_ext_left/right/top/bottom pixels (the
         * "Label background extension" settings; left 3, right 0,
         * top -2 and bottom 1 by default, and negative shrinks
         * it). The hitbox is the box ExoIconView
         * hit-tests for the rubber band: the size the renderer
         * reports for itself, placed by its alignment and padding
         * within the cell area. Hover reaches a few pixels further
         * left than that box, which is what a left extension of a
         * few pixels is for. The offsets
         * get_size() reports cannot be used for the placing: the
         * renderer clamps them at 0, ExoIconView does not, so a
         * label nearly as wide as its cell is hit-tested a few
         * pixels further left (and up) than get_size() says. It is
         * not quite the selection rectangle, which is padded around
         * the text, so the text sticks out past its right and
         * bottom edges by that padding. A selected label paints its
         * selection background over this. */
        int x, y, w, h, xpad, ypad;
        gfloat xalign, yalign;

        GTK_CELL_RENDERER_GET_CLASS(cell)->get_size(cell, widget, cell_area,
                                                    &x, &y, &w, &h);
        gtk_cell_renderer_get_alignment(cell, &xalign, &yalign);
        gtk_cell_renderer_get_padding(cell, &xpad, &ypad);
        if (gtk_widget_get_direction(widget) == GTK_TEXT_DIR_RTL)
            xalign = 1.0f - xalign;
        x = (int)(xalign * (cell_area->width - w - 2 * xpad));
        y = (int)(yalign * (cell_area->height - h - 2 * ypad));
        guint label_rgb = fm_icon_label_bg_auto ? icon_auto_rgb(widget, TRUE)
                                                : fm_icon_label_bg_rgb;

        if (w + fm_icon_label_bg_ext_left + fm_icon_label_bg_ext_right > 0 &&
            h + fm_icon_label_bg_ext_top + fm_icon_label_bg_ext_bottom > 0)
        {
            cairo_save(cr);
            cairo_set_source_rgb(cr, ((label_rgb >> 16) & 0xff) / 255.0,
                                     ((label_rgb >> 8) & 0xff) / 255.0,
                                     (label_rgb & 0xff) / 255.0);
            /* A positive extension reaches past the cell, which is all that
             * the clip lets through here: swap it for the view's own clip.
             * Rectangle by rectangle, not their extents: during a rubber
             * band scroll the dirty area can be L-shaped, and painting
             * between its parts would cover labels that are not redrawn. */
            if (fm_icon_label_bg_ext_left > 0 || fm_icon_label_bg_ext_right > 0 ||
                fm_icon_label_bg_ext_top > 0 || fm_icon_label_bg_ext_bottom > 0)
            {
                if (label_view_draw_hook(widget))
                    gtk_widget_queue_draw(widget); /* this frame started unhooked */
                else if (label_view_clip && label_view_clip->status == CAIRO_STATUS_SUCCESS)
                {
                    cairo_matrix_t cell_matrix;
                    int i;

                    cairo_get_matrix(cr, &cell_matrix);
                    cairo_reset_clip(cr);
                    cairo_set_matrix(cr, &label_view_matrix);
                    for (i = 0; i < label_view_clip->num_rectangles; i++)
                    {
                        const cairo_rectangle_t* r = &label_view_clip->rectangles[i];

                        cairo_rectangle(cr, r->x, r->y, r->width, r->height);
                    }
                    cairo_clip(cr);
                    cairo_set_matrix(cr, &cell_matrix);
                }
            }
            cairo_rectangle(cr, cell_area->x + x - fm_icon_label_bg_ext_left,
                            cell_area->y + y - fm_icon_label_bg_ext_top,
                            w + fm_icon_label_bg_ext_left + fm_icon_label_bg_ext_right,
                            h + fm_icon_label_bg_ext_top + fm_icon_label_bg_ext_bottom);
            cairo_fill(cr);
            cairo_restore(cr);
        }
    }
    if (!rgb || ((flags & GTK_CELL_RENDERER_SELECTED) && !LABEL_MARK_ON_SELECTED && !(rgb & LABEL_MARK_ALSO_SELECTED)))
    {
        orig(cell, cr, widget, background_area, cell_area, flags);
        return;
    }
    if (flags & GTK_CELL_RENDERER_SELECTED) /* only for LABEL_MARK_ALSO_SELECTED rows, see above */
    {
        /* A selected cell is drawn with its selection background, so masking it as a whole would
         * fill the background with the color. Instead: the label alone (drawn as not selected) is
         * the mask; it is cut out of the normally drawn selected cell, and the colored label is
         * put into the hole. The selection background keeps its theme color, and the antialiased
         * edges of the letters blend correctly. */
        cairo_pattern_t *text, *sel;

        cairo_push_group(cr);
        orig(cell, cr, widget, background_area, cell_area, flags & ~GTK_CELL_RENDERER_SELECTED);
        text = cairo_pop_group(cr);
        cairo_push_group(cr);
        orig(cell, cr, widget, background_area, cell_area, flags);
        cairo_set_operator(cr, CAIRO_OPERATOR_DEST_OUT);
        cairo_mask(cr, text);
        cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
        cairo_set_source_rgb(cr, ((rgb >> 16) & 0xff) / 255.0, ((rgb >> 8) & 0xff) / 255.0, (rgb & 0xff) / 255.0);
        cairo_mask(cr, text);
        sel = cairo_pop_group(cr);
        cairo_set_source(cr, sel);
        cairo_paint(cr);
        cairo_pattern_destroy(sel);
        cairo_pattern_destroy(text);
        return;
    }
    cairo_push_group(cr);
    orig(cell, cr, widget, background_area, cell_area, flags);
    {
        cairo_pattern_t* label = cairo_pop_group(cr);

        cairo_set_source_rgb(cr, ((rgb >> 16) & 0xff) / 255.0, ((rgb >> 8) & 0xff) / 255.0, (rgb & 0xff) / 255.0);
        cairo_mask(cr, label);
        cairo_pattern_destroy(label);
    }
}

static void label_render_hook(GtkCellRenderer* r)
{
    GtkCellRendererClass* k = GTK_CELL_RENDERER_GET_CLASS(r);

    if (!label_render_orig)
        label_render_orig = g_hash_table_new(g_direct_hash, g_direct_equal);
    if (!k->render || k->render == label_cell_render
        || g_hash_table_contains(label_render_orig, k))
        return;
    g_hash_table_insert(label_render_orig, k, (gpointer)k->render);
    k->render = label_cell_render;
}


/* ---- label color of cut and copied files ----
 *
 * Files that were cut (Ctrl+X, "Cut" in libfm's popup menu, another program's
 * cut) get the label color of Preferences > Display > "Cut file color" until
 * the cut is over. libfm tells us nothing about a cut, but it puts the files
 * on the clipboard as "x-special/gnome-copied-files" ("cut" or "copy" in the
 * first line, one URI per line after it). So the clipboard is watched instead:
 * after each change of its owner the data is requested and, if it says "cut",
 * the URIs are the set of cut files. That covers every way of starting a cut
 * and every way of ending one: a Copy, a new cut, other text copied, a paste
 * of the cut files (libfm empties the clipboard then) or another program
 * taking the clipboard over. A cut that is no longer on the clipboard has no
 * mark, there is nothing else to clean up. The color is painted by
 * label_cell_render() like a folder mark and wins over it.
 *
 * Copied files are tracked the same way and get "Copied file color". There is
 * one clipboard, so what is marked is either cut or copied (cut_is_copy). A
 * paste ends a cut, but a copy stays: it can be pasted again. */
extern guint fm_cut_label_rgb; /* app-config.c, 0xRRGGBB */
extern guint fm_copy_label_rgb;
extern gboolean fm_cut_label_on, fm_copy_label_on; /* the checkboxes */
extern gboolean fm_color_marks_on_selected; /* "Enable color marks on selected files" */

static GHashTable* cut_paths = NULL; /* FmPath* (own reference) -> itself; NULL = nothing marked */
static gboolean cut_is_copy = FALSE; /* cut_paths are copied, not cut */

/* One file can have several paths: "~/Downloads" may be a symlink to a folder on
 * another disk, and another program may name the real one. So files are also
 * compared with the symlinks of their folders followed. The name itself is kept:
 * a symlink and what it points to are two items. Both tables are made when first
 * needed and dropped when the clipboard changes. */
static GHashTable* cut_real_paths = NULL; /* cut_paths with real folders */
static GHashTable* cut_real_dirs = NULL;  /* FmPath* of a folder -> its real FmPath* */

static void cut_real_forget(void)
{
    if (cut_real_paths)
        g_hash_table_destroy(cut_real_paths);
    if (cut_real_dirs)
        g_hash_table_destroy(cut_real_dirs);
    cut_real_paths = cut_real_dirs = NULL;
}

/* a new reference */
static FmPath* cut_real_path(FmPath* path)
{
    FmPath* parent = fm_path_get_parent(path);
    FmPath* dir;

    if (!parent || !fm_path_is_native(path))
        return fm_path_ref(path);
    if (!cut_real_dirs)
        cut_real_dirs = g_hash_table_new_full((GHashFunc)fm_path_hash, (GEqualFunc)fm_path_equal,
                                              (GDestroyNotify)fm_path_unref, (GDestroyNotify)fm_path_unref);
    dir = g_hash_table_lookup(cut_real_dirs, parent);
    if (!dir) /* once per folder: this runs while labels are drawn */
    {
        char* str = fm_path_to_str(parent);
        char* real = realpath(str, NULL);

        dir = real ? fm_path_new_for_path(real) : fm_path_ref(parent);
        g_hash_table_insert(cut_real_dirs, fm_path_ref(parent), dir);
        free(real);
        g_free(str);
    }
    return fm_path_new_child(dir, fm_path_get_basename(path));
}

static gboolean cut_is_marked(FmPath* path)
{
    FmPath* real;
    gboolean found;

    if (g_hash_table_contains(cut_paths, path))
        return TRUE;
    if (!cut_real_paths)
    {
        GHashTableIter it;
        gpointer marked;

        cut_real_paths = g_hash_table_new_full((GHashFunc)fm_path_hash, (GEqualFunc)fm_path_equal,
                                               (GDestroyNotify)fm_path_unref, NULL);
        g_hash_table_iter_init(&it, cut_paths);
        while (g_hash_table_iter_next(&it, &marked, NULL))
            g_hash_table_add(cut_real_paths, cut_real_path(marked));
    }
    real = cut_real_path(path);
    found = g_hash_table_contains(cut_real_paths, real);
    fm_path_unref(real);
    return found;
}
static gint64 cut_set_time = 0; /* when cut_paths was set (monotonic, microseconds) */

static void cut_files_received(GtkClipboard* cb, GtkSelectionData* sel, gpointer user_data)
{
    GHashTable* fresh = NULL;
    gboolean is_copy = FALSE;
    gint len = sel ? gtk_selection_data_get_length(sel) : -1;

    g_debug("cut: clipboard data received, %d bytes", len);
    if (len > 0)
    {
        char* text = g_strndup((const char*)gtk_selection_data_get_data(sel), len);
        char** lines = g_strsplit(text, "\n", -1);
        char** line;

        g_debug("cut: first line '%s', %u lines", lines[0] ? lines[0] : "(none)", g_strv_length(lines));

        if (lines[0] && (strcmp(g_strstrip(lines[0]), "cut") == 0 || strcmp(lines[0], "copy") == 0))
        {
            is_copy = strcmp(lines[0], "copy") == 0;
            fresh = g_hash_table_new_full((GHashFunc)fm_path_hash, (GEqualFunc)fm_path_equal,
                                          (GDestroyNotify)fm_path_unref, NULL);
            for (line = lines + 1; *line; line++)
            {
                FmPath* path;

                g_strstrip(*line);
                if (!**line)
                    continue;
                path = fm_path_new_for_uri(*line);
                if (path)
                    g_hash_table_replace(fresh, path, path); /* the table owns the reference */
            }
        }
        g_strfreev(lines);
        g_free(text);
    }
    if (fresh && g_hash_table_size(fresh) == 0)
    {
        g_hash_table_destroy(fresh);
        fresh = NULL;
    }
    g_debug("cut: %u cut file(s) on the clipboard now", fresh ? g_hash_table_size(fresh) : 0);
    if (!fresh && !cut_paths)
        return; /* no cut before, none now: nothing to redraw */
    /* Right after a cut the clipboard briefly reports no files (a few ms later; far
     * faster than a person could copy something else). That is not a real release, ignore it. */
    if (!fresh && g_get_monotonic_time() - cut_set_time < 150 * 1000)
        return;
    if (cut_paths)
        g_hash_table_destroy(cut_paths);
    cut_paths = fresh;
    cut_is_copy = is_copy;
    cut_real_forget();
    cut_set_time = g_get_monotonic_time();
    fm_config_emit_changed(fm_config, "cut_files"); /* every tab page redraws its labels */
}

static void cut_request_clipboard(GtkClipboard* cb)
{
    gtk_clipboard_request_contents(cb, gdk_atom_intern_static_string("x-special/gnome-copied-files"),
                                   cut_files_received, NULL);
}

/* Reading the data of our own clipboard (what libfm put there) disturbs it: right
 * after the read it was reported as owned by nobody, and pasting into another
 * pcmanfm window failed. Asking for the list of targets is harmless, and so is
 * reading what another program put there. So, for our own cuts, the files are
 * not read back: the actions "Cut", "Copy" and "Paste" (Ctrl+X, Ctrl+C, Ctrl+V,
 * the menus and the popups all activate GtkActions of these names) are noticed
 * as they are activated, and the selection of the file view in use is taken
 * then; the next change of the clipboard, if it is ours, confirms it. */
static FmTabPage* cut_active_page = NULL; /* the page whose view had the focus or a selection change last; not referenced */

static void cut_note_active_page(FmTabPage* page)
{
    cut_active_page = page;
}

static void cut_forget_page(FmTabPage* page)
{
    if (cut_active_page == page)
        cut_active_page = NULL;
}

static int cut_pending_kind = 0; /* what was activated last: 0 nothing, 1 Cut, 2 Copy */
static GHashTable* cut_pending = NULL; /* what was selected then, like cut_paths */
static gint64 cut_pending_time = 0;

static void cut_set_replace(GHashTable* fresh, gboolean is_copy)
{
    if (!fresh && !cut_paths)
        return;
    if (cut_paths)
        g_hash_table_destroy(cut_paths);
    cut_paths = fresh;
    cut_is_copy = is_copy;
    cut_real_forget();
    cut_set_time = g_get_monotonic_time();
    fm_config_emit_changed(fm_config, "cut_files"); /* every tab page redraws its labels */
}

static gboolean cut_clear_idle(gpointer data)
{
    if (!cut_is_copy)
        cut_set_replace(NULL, FALSE);
    return FALSE;
}

/* The window of ours that got the last click or key press, popup menus not
 * counted. Asking which window is active is not enough: none is, for a moment,
 * while an entry of a context menu is being activated. */
static GtkWidget* cut_input_window = NULL; /* weak pointer */

static gboolean cut_input_hook(GSignalInvocationHint* hint, guint n, const GValue* params, gpointer data)
{
    GObject* w = n > 0 ? g_value_get_object(&params[0]) : NULL;
    GtkWidget* top = w && GTK_IS_WIDGET(w) ? gtk_widget_get_toplevel(GTK_WIDGET(w)) : NULL;

    if (top && top != cut_input_window && GTK_IS_WINDOW(top)
        && gtk_window_get_window_type(GTK_WINDOW(top)) == GTK_WINDOW_TOPLEVEL)
    {
        if (cut_input_window)
            g_object_remove_weak_pointer(G_OBJECT(cut_input_window), (gpointer*)&cut_input_window);
        cut_input_window = top;
        g_object_add_weak_pointer(G_OBJECT(top), (gpointer*)&cut_input_window);
    }
    return TRUE;
}

/* the page whose window the user is working in; NULL e.g. for an action on the
 * desktop, where the selection of some file manager tab must not be taken */
static FmTabPage* cut_page_in_use(void)
{
    GtkWidget* top = cut_active_page ? gtk_widget_get_toplevel(GTK_WIDGET(cut_active_page)) : NULL;

    return (top && top == cut_input_window) ? cut_active_page : NULL;
}

/* runs for every GtkAction "activate" of the program, before the handlers */
static gboolean cut_action_hook(GSignalInvocationHint* hint, guint n, const GValue* params, gpointer data)
{
    GtkAction* act = (n > 0 && G_VALUE_HOLDS_OBJECT(&params[0])) ? g_value_get_object(&params[0]) : NULL;
    const char* name = act ? gtk_action_get_name(act) : NULL;
    FmTabPage* page;

    if (!name)
        return TRUE;
    if (strcmp(name, "Paste") == 0 || strcmp(name, "PasteRename") == 0)
    {
        paste_note(cut_page_in_use());
        if (cut_paths && !cut_is_copy)
        {
            g_debug("cut: action Paste, the cut is over");
            g_idle_add(cut_clear_idle, NULL); /* libfm empties the clipboard after moving cut files */
        }
        return TRUE;
    }
    if (strcmp(name, "Cut") == 0 || strcmp(name, "Copy") == 0)
    {
        FmFolderView* fv;
        FmPathList* sel;

        page = cut_page_in_use();
        fv = page ? fm_tab_page_get_folder_view(page) : NULL;
        sel = fv ? fm_folder_view_dup_selected_file_paths(fv) : NULL;
        if (cut_pending)
            g_hash_table_destroy(cut_pending);
        cut_pending = NULL;
        if (sel)
        {
            GList* l;

            cut_pending = g_hash_table_new_full((GHashFunc)fm_path_hash, (GEqualFunc)fm_path_equal,
                                                (GDestroyNotify)fm_path_unref, NULL);
            for (l = fm_path_list_peek_head_link(sel); l; l = l->next)
            {
                FmPath* path = fm_path_ref((FmPath*)l->data);

                g_hash_table_replace(cut_pending, path, path);
            }
            fm_path_list_unref(sel);
        }
        cut_pending_kind = strcmp(name, "Cut") == 0 ? 1 : 2;
        cut_pending_time = g_get_monotonic_time();
        g_debug("cut: action %s, %u file(s) selected", name, cut_pending ? g_hash_table_size(cut_pending) : 0);
    }
    return TRUE;
}

static void cut_targets_received(GtkClipboard* cb, GdkAtom* atoms, gint n, gpointer user_data)
{
    gboolean ours = GPOINTER_TO_INT(user_data);
    GdkAtom gnome = gdk_atom_intern_static_string("x-special/gnome-copied-files");
    gboolean has_files = FALSE;
    gint i;

    for (i = 0; i < n; i++)
        if (atoms[i] == gnome)
            has_files = TRUE;
    g_debug("cut: %s clipboard, %d targets, files: %s", ours ? "our" : "foreign", n, has_files ? "yes" : "no");
    if (ours)
    {
        gboolean fresh = cut_pending_kind && g_get_monotonic_time() - cut_pending_time < 3 * G_USEC_PER_SEC;

        if (!has_files)
        {
            /* e.g. "Copy Path" or text copied in an entry: the files are not on the
             * clipboard anymore (the time limit: see cut_files_received()) */
            if (n > 0 && !fresh && g_get_monotonic_time() - cut_set_time > 150 * 1000)
                cut_set_replace(NULL, FALSE);
            return;
        }
        if (!fresh)
            return; /* e.g. the same clipboard announced again: nothing new */
        if (cut_pending && g_hash_table_size(cut_pending) > 0)
        {
            GHashTable* set = cut_pending;

            cut_pending = NULL;
            cut_set_replace(set, cut_pending_kind == 2);
        }
        else /* no files known: whatever was marked is not on the clipboard anymore */
            cut_set_replace(NULL, FALSE);
        cut_pending_kind = 0;
    }
    else if (has_files)
        cut_request_clipboard(cb); /* from another program: its data can be read safely */
    else
        cut_set_replace(NULL, FALSE); /* something else was copied, or nothing is left (n == 0): no cut anymore. When
                                  there is nothing offered, pasting is not possible here either, so the mark
                                  would promise something that cannot happen. */
}

static void on_cut_clipboard_owner_change(GtkClipboard* cb, GdkEventOwnerChange* ev, gpointer user_data)
{
    GdkWindow* owner = gdk_selection_owner_get_for_display(gdk_display_get_default(), GDK_SELECTION_CLIPBOARD);
    /* GDK also has a (foreign) window object for another program's owner window */
    gboolean ours = owner && gdk_window_get_window_type(owner) != GDK_WINDOW_FOREIGN;

    g_debug("cut: clipboard owner changed, owned by this process: %s", ours ? "yes" : "no");
    gtk_clipboard_request_targets(cb, cut_targets_received, GINT_TO_POINTER(ours));
}

/* once, from fm_tab_page_init() */
static void cut_watch_install(void)
{
    static gboolean done = FALSE;
    GtkClipboard* cb;

    if (done)
        return;
    done = TRUE;
    if (g_getenv("FM_NO_CUT_WATCH")) /* for testing: the watcher is off, nothing touches the clipboard */
        return;
    paste_reveal_install();
    g_type_class_ref(GTK_TYPE_ACTION);
    g_type_class_ref(GTK_TYPE_WIDGET);
    g_signal_add_emission_hook(g_signal_lookup("button-press-event", GTK_TYPE_WIDGET), 0, cut_input_hook, NULL, NULL);
    g_signal_add_emission_hook(g_signal_lookup("key-press-event", GTK_TYPE_WIDGET), 0, cut_input_hook, NULL, NULL);
    g_signal_add_emission_hook(g_signal_lookup("activate", GTK_TYPE_ACTION), 0, cut_action_hook, NULL, NULL);
    cb = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
    g_signal_connect(cb, "owner-change", G_CALLBACK(on_cut_clipboard_owner_change), NULL);
    cut_request_clipboard(cb); /* something may have been cut in another program already */
}

/* A window that does not have the focus shows no cut at all (like Thunar does): the
 * clipboard changes of other programs only reach us once we have the focus again, so
 * a cut shown in an unfocused window could be long gone. The windows are asked to
 * redraw when they gain or lose the focus; the signal is connected the first time
 * a window draws while there is a cut. */
/* 0x01RRGGBB if @path is cut or copied right now, else 0; also in a window that
 * does not have the focus, e.g. while copying in another program */
static guint cut_label_rgb(FmPath* path)
{
    if (!cut_paths || !(cut_is_copy ? fm_copy_label_on : fm_cut_label_on)
        || !path || !cut_is_marked(path))
        return 0;
    return 0x01000000u | LABEL_MARK_ALSO_SELECTED
           | ((cut_is_copy ? fm_copy_label_rgb : fm_cut_label_rgb) & 0xffffff); /* shown on selected rows too */
}

/* 0x01RRGGBB if @path carries a folder/file mark, else 0; with
 * "Enable color marks on selected files" the color is also painted on a
 * selected row, like the cut and copied file colors */
static guint folder_mark_label_rgb(FmPath* path)
{
    guint rgb = (path && !fm_folder_marks_is_empty())
        ? fm_folder_marks_get(path) : 0;

    if (rgb && fm_color_marks_on_selected)
        rgb |= LABEL_MARK_ALSO_SELECTED;
    return rgb;
}

/* @data: the inner view widget */
static void name_trunc_data_func(GtkCellLayout* layout, GtkCellRenderer* cell,
                                 GtkTreeModel* model, GtkTreeIter* it, gpointer data)
{
    GtkWidget* view = GTK_WIDGET(data);
    FmFileInfo* fi = NULL;
    guint rgb = 0;

    /* COL_INFO is a plain pointer (not referenced) */
    gtk_tree_model_get(model, it, FM_FOLDER_MODEL_COL_INFO, &fi, -1);
    if (!fi)
        return;
    if (g_object_get_data(G_OBJECT(view), NAME_TRUNC_STATE)) /* level S */
    {
        char* shortened = shorten_name(fm_file_info_get_disp_name(fi), fm_file_info_is_dir(fi));

        if (shortened)
        {
            g_object_set(cell, "text", shortened, NULL);
            g_free(shortened);
        }
        /* else: keep the text the view's attribute mapping has just set */
    }
    /* folder mark: only remembered on the renderer here; it is painted by
       label_cell_render() below. The data function runs right before each row
       is drawn, so the value always belongs to the row about to be rendered. */
    rgb = cut_label_rgb(fm_file_info_get_path(fi)); /* a cut or copied file wins over its mark */
    if (!rgb)
        rgb = folder_mark_label_rgb(fm_file_info_get_path(fi));
    if (rgb)
        g_object_set_data(G_OBJECT(cell), LABEL_MARK_RGB, GUINT_TO_POINTER(rgb));
    else if (g_object_get_data(G_OBJECT(cell), LABEL_MARK_RGB))
        g_object_set_data(G_OBJECT(cell), LABEL_MARK_RGB, NULL);
}

/* The edit entry of a renderer is filled from its "text", i.e. with the
 * shortened name, and confirming it would rename the file to that. Put the
 * real name back (and select the part before the extension, as usual). */
static void on_name_editing_started(GtkCellRenderer* cell, GtkCellEditable* editable,
                                    const char* path_str, gpointer user_data)
{
    GtkWidget* view = GTK_WIDGET(user_data);
    GtkTreeModel* model = NULL;
    GtkTreeIter it;
    FmFileInfo* fi = NULL;

    g_object_get(view, "model", &model, NULL);
    if (model && GTK_IS_ENTRY(editable)
        && gtk_tree_model_get_iter_from_string(model, &it, path_str))
    {
        gtk_tree_model_get(model, &it, FM_FOLDER_MODEL_COL_INFO, &fi, -1);
        if (fi)
        {
            const char* name = fm_file_info_get_disp_name(fi);

            if (g_strcmp0(gtk_entry_get_text(GTK_ENTRY(editable)), name) != 0)
            {
                const char* dot = name_ext_start(name, fm_file_info_is_dir(fi));

                gtk_entry_set_text(GTK_ENTRY(editable), name);
                gtk_editable_select_region(GTK_EDITABLE(editable), 0,
                                           dot ? (gint)g_utf8_pointer_to_offset(name, dot) : -1);
            }
        }
    }
    if (model)
        g_object_unref(model);
}

/* Set the data function on one text renderer and hook its rename entry.
 * Done once per renderer: setting a cell data function makes the icon views
 * measure all their items again, and this is reached on every update of the
 * view while a folder loads, which showed as flicker. */
static gboolean label_hook_installed; /* set when a renderer was hooked just now, see name_trunc_update() */

static void name_trunc_set_cell(GtkCellLayout* layout, GtkCellRenderer* r, GtkWidget* view)
{
    if (g_object_get_data(G_OBJECT(r), NAME_TRUNC_HOOKED))
        return;
    g_object_set_data(G_OBJECT(r), NAME_TRUNC_HOOKED, GINT_TO_POINTER(1));
    label_render_hook(r);
    gtk_cell_layout_set_cell_data_func(layout, r, name_trunc_data_func, view, NULL);
    g_signal_connect(r, "editing-started", G_CALLBACK(on_name_editing_started), view);
    label_hook_installed = TRUE;
}

/* Set the data function on the text renderers of @layout.
 * @only_name: the layout's cell area has several text renderers (a list
 * column); only the renderer showing the name is used then. Returns whether
 * a renderer was handled. */
static gboolean name_trunc_apply(GtkCellLayout* layout, GtkWidget* view, gboolean only_name)
{
    GList* cells = gtk_cell_layout_get_cells(layout), *l;
    GtkCellArea* area = only_name ? gtk_cell_layout_get_area(layout) : NULL;
    gboolean done = FALSE;

    for (l = cells; l; l = l->next)
    {
        GtkCellRenderer* r = l->data;

        if (!GTK_IS_CELL_RENDERER_TEXT(r))
            continue;
        if (area && gtk_cell_area_attribute_get_column(area, r, "text") != (gint)FM_FOLDER_MODEL_COL_NAME)
            continue;
        name_trunc_set_cell(layout, r, view);
        done = TRUE;
    }
    g_list_free(cells);
    return done;
}

/* Only normal folders at level S; not search tabs (same "search:" test as
 * on_search_page_loaded() in main-win.c) and not views without a zoom. */
static gboolean name_trunc_wanted(FmTabPage* page)
{
    FmPath* cwd;
    char* disp;
    guint size;
    gboolean search;

    if (!page->folder_view || !FM_IS_STANDARD_VIEW(page->folder_view))
        return FALSE;
    size = zoom_desired(page, fm_standard_view_get_mode(FM_STANDARD_VIEW(page->folder_view)));
    if (size == 0 || size >= NAME_TRUNC_MAX_SIZE)
        return FALSE;
    cwd = fm_tab_page_get_cwd(page);
    if (!cwd)
        return FALSE;
    disp = fm_path_display_name(cwd, TRUE);
    search = g_str_has_prefix(disp, "search:");
    g_free(disp);
    return !search;
}

/* The items of an icon view keep the sizes measured with the old text, so tell
 * the view that all rows changed once. */
static void name_trunc_refresh_rows(GtkWidget* inner)
{
    GtkTreeModel* model = NULL;
    GtkTreeIter it;

    g_object_get(inner, "model", &model, NULL);
    if (model && gtk_tree_model_get_iter_first(model, &it))
    {
        do
        {
            GtkTreePath* tp = gtk_tree_model_get_path(model, &it);

            gtk_tree_model_row_changed(model, tp, &it);
            gtk_tree_path_free(tp);
        }
        while (gtk_tree_model_iter_next(model, &it));
    }
    if (model)
        g_object_unref(model);
    gtk_widget_queue_resize(inner);
}

static void name_trunc_update(FmTabPage* page)
{
    GtkWidget* inner;
    gboolean want, was, done = FALSE;

    if (!page->folder_view || !GTK_IS_BIN(page->folder_view))
        return;
    inner = gtk_bin_get_child(GTK_BIN(page->folder_view));
    if (inner && GTK_IS_VIEWPORT(inner))
        inner = gtk_bin_get_child(GTK_BIN(inner));
    if (!inner)
        return;
    want = name_trunc_wanted(page);
    was = g_object_get_data(G_OBJECT(inner), NAME_TRUNC_STATE) != NULL;
    label_hook_installed = FALSE;
    /* the data function is needed in any case (folder marks), the shortening
       is switched by NAME_TRUNC_STATE below */

    if (GTK_IS_TREE_VIEW(inner))
    {
        GList* cols = gtk_tree_view_get_columns(GTK_TREE_VIEW(inner)), *l;

        for (l = cols; l; l = l->next)
            if (name_trunc_apply(GTK_CELL_LAYOUT(l->data), inner, TRUE))
                done = TRUE;
        /* could not find the name column by its attribute: use the first column */
        if (!done && cols)
            done = name_trunc_apply(GTK_CELL_LAYOUT(cols->data), inner, FALSE);
        g_list_free(cols);
    }
    else if (GTK_IS_CELL_LAYOUT(inner)) /* icon, compact and thumbnail views: one text renderer */
        done = name_trunc_apply(GTK_CELL_LAYOUT(inner), inner, FALSE); /* see name_trunc_install_hooks() */
    if (!done)
        return; /* nothing found: do not remember a state, try again next time */
    g_object_set_data(G_OBJECT(inner), NAME_TRUNC_STATE, want ? GINT_TO_POINTER(1) : NULL);
    if (want != was)
        name_trunc_refresh_rows(inner);
    else if (want || label_hook_installed) /* nothing changed otherwise: no redraw */
        gtk_widget_queue_draw(inner);
}

/* ---- font of the file view labels ----
 *
 * app_config->view_font (a Pango font description, NULL = system font) is
 * applied with one shared CSS provider that is added to the style context of
 * the inner view widget of each file view only. The side pane, the desktop,
 * the column headers and the rest of the window keep their fonts. Changing the
 * option reloads the provider, which restyles every attached view at once; the
 * item sizes of the icon views are then measured again. */
#define VIEW_FONT_ATTACHED "fm-view-font"
static GtkCssProvider* view_font_provider = NULL;
static char* view_font_loaded = NULL; /* the font the provider was built from */

/* CSS for the font; every part may be left out (NULL or 0) */
static char* view_font_css(const char* family, double size, gboolean size_px, int weight, const char* style)
{
    GString* css = g_string_new("* {");
    char num[G_ASCII_DTOSTR_BUF_SIZE];

    if (family && *family)
    {
        char** names = g_strsplit(family, ",", -1);
        gboolean first = TRUE;
        int i;

        for (i = 0; names[i]; i++)
        {
            const char* p;

            g_strstrip(names[i]);
            if (!names[i][0])
                continue;
            g_string_append(css, first ? " font-family: \"" : ", \"");
            first = FALSE;
            for (p = names[i]; *p; p++)
            {
                if (*p == '"' || *p == '\\')
                    g_string_append_c(css, '\\');
                g_string_append_c(css, *p);
            }
            g_string_append_c(css, '"');
        }
        g_strfreev(names);
        if (!first)
            g_string_append_c(css, ';');
    }
    if (size > 0)
    {
        g_ascii_formatd(num, sizeof(num), "%.2f", size); /* always '.', whatever the locale */
        g_string_append_printf(css, " font-size: %s%s;", num, size_px ? "px" : "pt");
    }
    if (weight > 0)
        g_string_append_printf(css, " font-weight: %d;", weight);
    if (style)
        g_string_append_printf(css, " font-style: %s;", style);
    g_string_append(css, " }");
    return g_string_free(css, FALSE);
}

static char* view_font_to_css(const char* font)
{
    PangoFontDescription* desc;
    PangoFontMask set;
    const char* style = NULL;
    char* css;

    if (!font || !*font)
        return g_strdup("");
    desc = pango_font_description_from_string(font);
    set = pango_font_description_get_set_fields(desc);
    if (set & PANGO_FONT_MASK_STYLE)
    {
        switch (pango_font_description_get_style(desc))
        {
        case PANGO_STYLE_ITALIC: style = "italic"; break;
        case PANGO_STYLE_OBLIQUE: style = "oblique"; break;
        default: style = "normal"; break;
        }
    }
    css = view_font_css((set & PANGO_FONT_MASK_FAMILY) ? pango_font_description_get_family(desc) : NULL,
                        (set & PANGO_FONT_MASK_SIZE) ? pango_font_description_get_size(desc) / (double)PANGO_SCALE : 0,
                        pango_font_description_get_size_is_absolute(desc),
                        (set & PANGO_FONT_MASK_WEIGHT) ? (int)pango_font_description_get_weight(desc) : 0,
                        style);
    pango_font_description_free(desc);
    return css;
}

static void view_font_reload(void)
{
    const char* font = (app_config->view_font && app_config->view_font[0]) ? app_config->view_font : NULL;
    char* css;

    if (view_font_provider && g_strcmp0(view_font_loaded, font) == 0)
        return;
    if (!view_font_provider)
        view_font_provider = gtk_css_provider_new();
    css = view_font_to_css(font);
    gtk_css_provider_load_from_data(view_font_provider, css, -1, NULL);
    g_free(css);
    g_free(view_font_loaded);
    view_font_loaded = g_strdup(font);
}

static GtkWidget* view_inner_widget(FmTabPage* page)
{
    GtkWidget* inner;

    if (!page->folder_view || !GTK_IS_BIN(page->folder_view))
        return NULL;
    inner = gtk_bin_get_child(GTK_BIN(page->folder_view));
    if (inner && GTK_IS_VIEWPORT(inner))
        inner = gtk_bin_get_child(GTK_BIN(inner));
    return inner;
}

/* attach the provider to the current inner view (it is re-created by libfm
 * on zoom, view mode and drop rebuilds, see name_trunc_update()) */
static void view_font_apply(FmTabPage* page)
{
    GtkWidget* inner = view_inner_widget(page);

    if (!inner)
        return;
    view_font_reload();
    if (g_object_get_data(G_OBJECT(inner), VIEW_FONT_ATTACHED))
        return;
    g_object_set_data(G_OBJECT(inner), VIEW_FONT_ATTACHED, GINT_TO_POINTER(1));
    gtk_style_context_add_provider(gtk_widget_get_style_context(inner),
                                   GTK_STYLE_PROVIDER(view_font_provider),
                                   FM_CSS_PRIORITY_APP);
    if (view_font_loaded) /* a custom font: the rows were measured with the old one */
    {
        if (labels_for_new_view) /* a new view has measured nothing yet: re-layout is enough, no signal for every row */
            gtk_widget_queue_resize(inner);
        else
            name_trunc_refresh_rows(inner);
    }
}

/* "changed::view_font" of app_config, connected per page */
static void on_view_font_changed(FmAppConfig* cfg, FmTabPage* page)
{
    GtkWidget* inner = view_inner_widget(page);
    gboolean attached = inner && g_object_get_data(G_OBJECT(inner), VIEW_FONT_ATTACHED);

    view_font_apply(page); /* reloads the provider, which restyles the attached views */
    if (attached)
        name_trunc_refresh_rows(inner);
}

/* ---- folder marks in the side pane ----
 *
 * The places view and the directory tree get the same treatment as the file
 * view: a data function on their text renderer records the mark of the row's
 * folder, and label_cell_render() (above) paints it. In the places view that
 * covers the entries that are folders (standard places and bookmarks), in the
 * directory tree every folder. The row of the current folder is selected, so
 * its mark is painted on the selection only with "Enable color marks on
 * selected files" (see folder_mark_label_rgb()).
 * The tree view is replaced when the side pane mode changes, which is why this
 * runs on "mode-changed" and, as a safety net, whenever the file view labels
 * are updated; each renderer is only hooked once. */
#define SIDE_LABEL_HOOKED "fm-side-label-hooked"
#define SIDE_EJECT_HIDDEN "fm-side-eject-hidden"
#define SIDE_POPUP_HOOKED "fm-side-popup-hooked"
#define SIDE_FONT_ATTACHED "fm-side-font"
#define SIDE_DRAG_END_ATTACHED "fm-side-drag-end-attached"
#define SIDE_YPAD_BASE "fm-side-ypad-base" /* original ypad + 1, so 0 is known too */

/* Side pane padding (Preferences > Display): the setting is added to the
 * ypad libfm gave the renderer, remembered the first time, so 0 restores
 * the original spacing exactly. TRUE when the ypad actually changed. */
static gboolean side_renderer_padding_apply(GtkCellRenderer* r)
{
    gpointer base_data = g_object_get_data(G_OBJECT(r), SIDE_YPAD_BASE);
    guint base, want, cur;

    if (!base_data)
    {
        g_object_get(r, "ypad", &base, NULL);
        g_object_set_data(G_OBJECT(r), SIDE_YPAD_BASE, GUINT_TO_POINTER(base + 1));
    }
    else
        base = GPOINTER_TO_UINT(base_data) - 1;
    want = base + CLAMP(fm_side_pane_padding, 0, 50);
    g_object_get(r, "ypad", &cur, NULL);
    if (cur == want)
        return FALSE;
    g_object_set(r, "ypad", want, NULL);
    return TRUE;
}

/* the font of the side pane labels: one shared CSS provider on the tree view,
 * like the file view font above, built from app_config->side_pane_font */
static GtkCssProvider* side_font_provider = NULL;
static char* side_font_loaded = NULL; /* the font the provider was built from */

static void side_font_reload(void)
{
    const char* font = (app_config->side_pane_font && app_config->side_pane_font[0]) ? app_config->side_pane_font : NULL;
    char* css;

    if (side_font_provider && g_strcmp0(side_font_loaded, font) == 0)
        return;
    if (!side_font_provider)
        side_font_provider = gtk_css_provider_new();
    css = font ? view_font_to_css(font)
               : view_font_css(NULL, SIDE_FONT_DEFAULT_SIZE, FALSE, 0, NULL); /* system font, size 7 */
    gtk_css_provider_load_from_data(side_font_provider, css, -1, NULL);
    g_free(css);
    g_free(side_font_loaded);
    side_font_loaded = g_strdup(font);
}

/* The places view shows an eject button on the row of every mounted drive. It
 * is a pixbuf renderer without any attribute mapping (libfm fills it with a
 * data function of its own), unlike the icon renderer. It is kept invisible:
 * its data function is replaced by one that only says "not visible", so no
 * space is reserved for it and clicking there does nothing. Mounting and
 * unmounting stay in the right click menu. */
static void side_hide_cell_func(GtkCellLayout* layout, GtkCellRenderer* cell,
                                GtkTreeModel* model, GtkTreeIter* it, gpointer data)
{
    g_object_set(cell, "visible", FALSE, NULL);
}

static gboolean side_renderer_has_content(GtkCellLayout* col, GtkCellRenderer* r)
{
    GtkCellArea* area = gtk_cell_layout_get_area(col);
    static const char* const props[] = { "pixbuf", "gicon", "icon-name", "surface", "stock-id" };
    guint i;

    for (i = 0; area && i < G_N_ELEMENTS(props); i++)
        if (gtk_cell_area_attribute_get_column(area, r, props[i]) >= 0)
            return TRUE;
    return FALSE;
}

static void side_label_data_func(GtkCellLayout* layout, GtkCellRenderer* cell,
                                 GtkTreeModel* model, GtkTreeIter* it, gpointer data)
{
    FmPath* path = NULL;
    guint rgb = 0;

    if (FM_IS_PLACES_MODEL(model))
    {
        FmPlacesItem* item = NULL;

        gtk_tree_model_get(model, it, FM_PLACES_MODEL_COL_INFO, &item, -1);
        if (item && fm_places_item_get_type(item) != FM_PLACES_ITEM_NONE) /* not a separator */
            path = fm_places_item_get_path(item);
    }
    else if (FM_IS_DIR_TREE_MODEL(model))
        path = fm_dir_tree_row_get_file_path(FM_DIR_TREE_MODEL(model), it);
    rgb = folder_mark_label_rgb(path);
    if (rgb)
        g_object_set_data(G_OBJECT(cell), LABEL_MARK_RGB, GUINT_TO_POINTER(rgb));
    else if (g_object_get_data(G_OBJECT(cell), LABEL_MARK_RGB))
        g_object_set_data(G_OBJECT(cell), LABEL_MARK_RGB, NULL);
}

/* the places or directory tree view inside the side pane (it is a child
 * somewhere below the pane's title and scrolled window) */
static void side_find_view(GtkWidget* w, gpointer data)
{
    GtkWidget** found = data;

    if (*found)
        return;
    if (GTK_IS_TREE_VIEW(w))
    {
        GtkTreeModel* model = gtk_tree_view_get_model(GTK_TREE_VIEW(w));

        if (model && (FM_IS_PLACES_MODEL(model) || FM_IS_DIR_TREE_MODEL(model)))
            *found = w;
        return;
    }
    if (GTK_IS_CONTAINER(w))
        gtk_container_forall(GTK_CONTAINER(w), side_find_view, data);
}

static GtkTreeView* side_pane_view(FmTabPage* page)
{
    GtkWidget* found = NULL;

    if (page->side_pane)
        side_find_view(GTK_WIDGET(page->side_pane), &found);
    return found ? GTK_TREE_VIEW(found) : NULL;
}

/* Symbolic icons in the side pane: while the bundled icon theme is
 * the one chosen in Preferences > Themes, a row whose icon has a file in
 * the theme's symbolic/places or symbolic/devices shows that one instead of
 * libfm's colored pixbuf. Places icons are painted in the color of the
 * label, on the selected row too. Devices icons keep their own colors:
 * the blue outline is the icon, and only the label text takes the theme
 * color. Other rows (trash, ...) keep their icon.
 * Returns the category the icon was found in, or NULL. */
static const char* side_symbolic_category(const char* dir, const char* name)
{
    static const char* const categories[] = { "places", "devices" };
    static GHashTable* cache = NULL; /* file -> found; asked on every draw */
    guint i;

    if (!cache)
        cache = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    for (i = 0; i < G_N_ELEMENTS(categories); i++)
    {
        char* file = g_strdup_printf("%s/symbolic/%s/%s-symbolic.svg",
                                     dir, categories[i], name);
        gpointer found;

        if (g_hash_table_lookup_extended(cache, file, NULL, &found))
            g_free(file);
        else
        {
            found = GINT_TO_POINTER(g_file_test(file, G_FILE_TEST_IS_REGULAR));
            g_hash_table_insert(cache, file, found);
        }
        if (GPOINTER_TO_INT(found))
            return categories[i];
    }
    return NULL;
}

/* libfm gives bookmarks the plain folder icon, also for Downloads etc. */
static const char* side_special_dir_icon(FmPath* path)
{
    static const struct { GUserDirectory dir; const char* name; } special[] = {
        { G_USER_DIRECTORY_DOCUMENTS, "folder-documents" },
        { G_USER_DIRECTORY_DOWNLOAD, "folder-download" },
        { G_USER_DIRECTORY_MUSIC, "folder-music" },
        { G_USER_DIRECTORY_PICTURES, "folder-pictures" },
        { G_USER_DIRECTORY_PUBLIC_SHARE, "folder-publicshare" },
        { G_USER_DIRECTORY_TEMPLATES, "folder-templates" },
        { G_USER_DIRECTORY_VIDEOS, "folder-videos" },
    };
    char* str = fm_path_to_str(path);
    const char* name = NULL;
    guint i;

    for (i = 0; !name && i < G_N_ELEMENTS(special); i++)
    {
        const char* dir = g_get_user_special_dir(special[i].dir);

        /* an unset one points to the home folder */
        if (dir && g_strcmp0(dir, g_get_home_dir()) != 0 && strcmp(dir, str) == 0)
            name = special[i].name;
    }
    g_free(str);
    return name;
}

extern gint fm_side_pane_icon_size; /* app-config.c */

/* rendered side pane icons, by theme dir, name, size, scale and
 * the color they were recolored with; NULL value: no such icon */
static GHashTable* side_icon_cache = NULL;

static void side_icon_cache_free(gpointer pix)
{
    if (pix)
        g_object_unref(pix);
}

static void side_icon_data_func(GtkCellLayout* layout, GtkCellRenderer* cell,
                                GtkTreeModel* model, GtkTreeIter* it, gpointer data)
{
    const char* dir = pcmanfm_icon_theme_dir(); /* NULL: another theme */
    const char* const* names;
    const char* name = NULL;
    const char* category = NULL;
    FmIcon* icon = NULL;
    FmPath* path = NULL;
    char* symbolic;
    GtkIconInfo* info;
    GtkStyleContext* style;
    GtkStateFlags state;
    GdkPixbuf* pix;
    /* our setting: fm_config->pane_icon_size can read 24, libfm's default,
     * while rows are drawn */
    int i, px = fm_side_pane_icon_size;

    /* libfm's "pixbuf" is already set for this row, so returning keeps it */
    if (!dir)
        return;
    if (FM_IS_PLACES_MODEL(model))
    {
        FmPlacesItem* item = NULL;

        gtk_tree_model_get(model, it, FM_PLACES_MODEL_COL_INFO, &item, -1);
        if (item && fm_places_item_get_type(item) != FM_PLACES_ITEM_NONE)
        {
            icon = fm_places_item_get_icon(item);
            path = fm_places_item_get_path(item);
        }
    }
    else if (FM_IS_DIR_TREE_MODEL(model))
    {
        FmFileInfo* fi = NULL;

        gtk_tree_model_get(model, it, FM_DIR_TREE_MODEL_COL_INFO, &fi, -1);
        if (fi)
        {
            icon = fm_file_info_get_icon(fi);
            path = fm_file_info_get_path(fi);
        }
    }
    if (!icon || !G_IS_THEMED_ICON(icon))
        return;
    names = g_themed_icon_get_names(G_THEMED_ICON(icon));
    if (path && (g_strcmp0(names[0], "folder") == 0
                 || g_strcmp0(names[0], "inode-directory") == 0))
    {
        const char* special = side_special_dir_icon(path);

        if (special && (category = side_symbolic_category(dir, special)))
            name = special;
    }
    for (i = 0; !name && names[i]; i++)
        if ((category = side_symbolic_category(dir, names[i])))
            name = names[i];
    if (!name)
        return;
    /* this runs to measure every row and again to draw them, and
     * on every redraw: look the icon up and render it once, then
     * serve the pixbuf from the cache */
    {
        gboolean devices = g_strcmp0(category, "devices") == 0;
        GdkRGBA fg = { 0, 0, 0, 1 };
        char* key;
        gpointer cached;

        style = NULL;
        if (!devices)
        {
            style = gtk_widget_get_style_context(GTK_WIDGET(data));
            state = gtk_widget_get_state_flags(GTK_WIDGET(data)) & ~GTK_STATE_FLAG_SELECTED;
            if (gtk_tree_selection_iter_is_selected(
                    gtk_tree_view_get_selection(GTK_TREE_VIEW(data)), it))
                state |= GTK_STATE_FLAG_SELECTED;
            gtk_style_context_save(style);
            gtk_style_context_set_state(style, state);
            gtk_style_context_get_color(style, state, &fg);
        }
        key = g_strdup_printf("%s|%s|%d|%d|%u,%u,%u,%u", dir, name, px,
                              gtk_widget_get_scale_factor(GTK_WIDGET(data)),
                              (guint)(fg.red * 65535), (guint)(fg.green * 65535),
                              (guint)(fg.blue * 65535), (guint)(fg.alpha * 65535));
        if (!side_icon_cache)
            side_icon_cache = g_hash_table_new_full(g_str_hash, g_str_equal,
                                                    g_free, side_icon_cache_free);
        if (g_hash_table_lookup_extended(side_icon_cache, key, NULL, &cached))
        {
            g_free(key);
            if (style)
                gtk_style_context_restore(style);
            if (cached)
                g_object_set(cell, "pixbuf", cached, NULL);
            return;
        }
        symbolic = g_strconcat(name, "-symbolic", NULL);
        /* painted here rather than by "icon-name": the size is then exact */
        info = gtk_icon_theme_lookup_icon(gtk_icon_theme_get_default(), symbolic, px,
                                          GTK_ICON_LOOKUP_FORCE_SIZE);
        g_free(symbolic);
        pix = NULL;
        if (info)
        {
            if (devices)
                /* as drawn, blue outline and all; no symbolic recoloring */
                pix = gtk_icon_info_load_icon(info, NULL);
            else
                pix = gtk_icon_info_load_symbolic_for_context(info, style, NULL, NULL);
            g_object_unref(info);
        }
        if (style)
            gtk_style_context_restore(style);
        g_hash_table_insert(side_icon_cache, key, pix); /* cache owns it */
        if (pix)
            g_object_set(cell, "pixbuf", pix, NULL);
    }
}

#define SIDE_ICON_HOOKED "fm-side-icon-hooked"

/* ---- the side pane right click menu, without libfm's menu ----
 * libfm builds its own popup for a right click in the places view and in
 * the directory tree, and only lets us add the Open entries to it (the
 * item-popup signal, _update_sidepane_popup() below): its font is not the
 * context menu font and its place is not the pointer. So with "classic
 * right click menu" off the right button (and the menu key / Shift+F10)
 * is taken here, before the view's own handler, and our menu is shown
 * instead: the Open entries, and what libfm's menu had for the row (a
 * bookmark, a volume, a mount, the trash). It is tagged like the file
 * view menu (fm_main_win_ctx_menu_tag(), main-win.c), so the context menu
 * style in Preferences > Display covers it too.
 * Bookmarks cannot be dragged (see the drag source above), so besides
 * Move Up and Move Down there are moves of 5 and of 20 places; a move
 * that would go past the end lands on the first/last bookmark instead.
 * The row is read when the menu is made and what the entries need is
 * copied into the context below (the bookmark is looked up again by name
 * and path when an entry is used), so the menu does not depend on the
 * row still being there. */
static void side_unmount_note(FmPath* path); /* below, with on_folder_unmount() */

#define SIDE_MENU_ATTACHED "fm-side-menu-attached"
#define SIDE_MENU_ACTION   "fm-side-menu-action"
#define SIDE_MENU_CTX      "fm-side-menu-ctx"

enum SideMenuAction
{
    SIDE_MENU_NEW_TAB,
    SIDE_MENU_NEW_WIN,
    SIDE_MENU_TERMINAL,
    SIDE_MENU_RENAME_BM,
    SIDE_MENU_REMOVE_BM,
    SIDE_MENU_MOVE_BM_UP,
    SIDE_MENU_MOVE_BM_UP_5,
    SIDE_MENU_MOVE_BM_UP_20,
    SIDE_MENU_MOVE_BM_DOWN,
    SIDE_MENU_MOVE_BM_DOWN_5,
    SIDE_MENU_MOVE_BM_DOWN_20,
    SIDE_MENU_MOUNT,
    SIDE_MENU_UNMOUNT,
    SIDE_MENU_EJECT,
    SIDE_MENU_FORMAT,
    SIDE_MENU_EMPTY_TRASH
};

struct SideMenuCtx
{
    gint ref_count;
    FmTabPage* page;    /* weak: the tab may go while the menu is up */
    GtkWidget* view;    /* weak, ditto */
    FmPath* path;       /* the folder of the row, when it is one */
    gboolean is_bookmark;
    gboolean is_trash;
    gboolean is_volume;
    gboolean is_mount;
    FmBookmarks* bookmarks;     /* bookmark rows */
    FmPlacesModel* places_model;
    FmPath* bookmark_path;
    char* bookmark_name;
    gint bookmark_index;        /* among the bookmarks, when the menu was made */
    gint bookmark_count;
    GVolume* volume;            /* volume rows */
    GMount* mount;              /* mount rows, and mounted volumes */
    char* device;               /* volume rows that can be formatted */
    gint x, y;                  /* where the menu goes, screen coordinates */
};

static void on_side_menu_activate(GtkMenuItem* item, struct SideMenuCtx* ctx);

static void side_menu_ctx_ref(struct SideMenuCtx* ctx)
{
    ctx->ref_count++;
}

static void side_menu_ctx_unref(struct SideMenuCtx* ctx)
{
    if (--ctx->ref_count > 0)
        return;
    if (ctx->page)
        g_object_remove_weak_pointer(G_OBJECT(ctx->page), (gpointer*)&ctx->page);
    if (ctx->view)
        g_object_remove_weak_pointer(G_OBJECT(ctx->view), (gpointer*)&ctx->view);
    if (ctx->path)
        fm_path_unref(ctx->path);
    if (ctx->bookmarks)
        g_object_unref(ctx->bookmarks);
    if (ctx->places_model)
        g_object_unref(ctx->places_model);
    if (ctx->bookmark_path)
        fm_path_unref(ctx->bookmark_path);
    g_free(ctx->bookmark_name);
    if (ctx->volume)
        g_object_unref(ctx->volume);
    if (ctx->mount)
        g_object_unref(ctx->mount);
    g_free(ctx->device);
    g_free(ctx);
}

static FmMainWin* side_menu_win(struct SideMenuCtx* ctx)
{
    GtkWidget* top = ctx->page ? gtk_widget_get_toplevel(GTK_WIDGET(ctx->page)) : NULL;

    return top && IS_FM_MAIN_WIN(top) ? FM_MAIN_WIN(top) : NULL;
}

static GtkWindow* side_menu_parent(struct SideMenuCtx* ctx)
{
    FmMainWin* win = side_menu_win(ctx);

    return win ? GTK_WINDOW(win) : NULL;
}

static void side_menu_add(GtkWidget* menu, const char* label, gboolean mnemonic,
                          gboolean sensitive, enum SideMenuAction action,
                          struct SideMenuCtx* ctx)
{
    GtkWidget* item = mnemonic ? gtk_menu_item_new_with_mnemonic(label)
                               : gtk_menu_item_new_with_label(label);

    g_object_set_data(G_OBJECT(item), SIDE_MENU_ACTION, GINT_TO_POINTER(action));
    gtk_widget_set_sensitive(item, sensitive);
    g_signal_connect(item, "activate", G_CALLBACK(on_side_menu_activate), ctx);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
}

/* The bookmark of the menu, looked up again: it may have been moved,
 * renamed or removed since the menu was made. The item belongs to the
 * list, which the caller frees with side_menu_bookmark_list_free(). */
static FmBookmarkItem* side_menu_bookmark(struct SideMenuCtx* ctx, gint* index,
                                          GList** list_out)
{
    GList *list, *l;
    FmBookmarkItem* found = NULL;
    gint found_index = -1, i = 0;

    *list_out = NULL;
    if (index)
        *index = -1;
    if (!ctx->bookmarks || !ctx->bookmark_path)
        return NULL;
    list = fm_bookmarks_get_all(ctx->bookmarks);
    *list_out = list;
    for (l = list; l; l = l->next, i++)
    {
        FmBookmarkItem* item = (FmBookmarkItem*)l->data;

        if (!item || !item->path || !fm_path_equal(item->path, ctx->bookmark_path) ||
            g_strcmp0(item->name, ctx->bookmark_name) != 0)
            continue;
        if (i == ctx->bookmark_index)
        {
            found = item;
            found_index = i;
            break;
        }
        if (!found)
        {
            found = item;
            found_index = i;
        }
    }
    if (index)
        *index = found_index;
    return found;
}

static void side_menu_bookmark_list_free(GList* list)
{
    g_list_free_full(list, (GDestroyNotify)fm_bookmark_item_unref);
}

/* Move the bookmark @delta places, clamped to the first/last bookmark.
 * The row of the places model is moved by hand too, as libfm's own Move
 * Up/Down did: reordering the bookmarks does not move the row. */
static void side_menu_bookmark_move(struct SideMenuCtx* ctx, gint delta)
{
    GList* list = NULL;
    gint index = -1, count, target;
    FmBookmarkItem* item = side_menu_bookmark(ctx, &index, &list);

    if (!item)
    {
        side_menu_bookmark_list_free(list);
        return;
    }
    count = (gint)g_list_length(list);
    target = CLAMP(index + delta, 0, count - 1);
    if (target != index)
    {
        if (ctx->places_model)
        {
            GtkTreeModel* model = GTK_TREE_MODEL(ctx->places_model);
            GtkTreePath* sep = fm_places_model_get_separator_path(ctx->places_model);
            gint sep_index = sep ? gtk_tree_path_get_indices(sep)[0] : -1;
            GtkTreePath *src_path, *dest_path;
            GtkTreeIter src, dest;

            src_path = gtk_tree_path_new_from_indices(sep_index + 1 + index, -1);
            dest_path = gtk_tree_path_new_from_indices(sep_index + 1 + target, -1);
            if (sep_index >= 0 &&
                gtk_tree_model_get_iter(model, &src, src_path) &&
                gtk_tree_model_get_iter(model, &dest, dest_path))
            {
                FmPlacesItem* row = NULL;

                gtk_tree_model_get(model, &src, FM_PLACES_MODEL_COL_INFO, &row, -1);
                /* only the row of this bookmark: the list may have
                 * changed under the menu */
                if (row && fm_places_item_get_bookmark_item(row) &&
                    fm_path_equal(fm_places_item_get_path(row), ctx->bookmark_path) &&
                    g_strcmp0(fm_places_item_get_bookmark_item(row)->name,
                              ctx->bookmark_name) == 0)
                {
                    if (target < index)
                        gtk_list_store_move_before(GTK_LIST_STORE(model), &src, &dest);
                    else
                        gtk_list_store_move_after(GTK_LIST_STORE(model), &src, &dest);
                }
            }
            gtk_tree_path_free(src_path);
            gtk_tree_path_free(dest_path);
            if (sep)
                gtk_tree_path_free(sep);
        }
        fm_bookmarks_reorder(ctx->bookmarks, item, target);
    }
    side_menu_bookmark_list_free(list);
}

static void on_side_menu_activate(GtkMenuItem* item, struct SideMenuCtx* ctx)
{
    enum SideMenuAction action =
        GPOINTER_TO_INT(g_object_get_data(G_OBJECT(item), SIDE_MENU_ACTION));
    GtkWindow* parent;

    /* the menu is destroyed from an idle (see below), which can run in
     * the nested main loop of a dialog or of mounting: keep the context */
    side_menu_ctx_ref(ctx);
    parent = side_menu_parent(ctx);
    switch (action)
    {
    case SIDE_MENU_NEW_TAB:
        if (side_menu_win(ctx) && ctx->path)
            fm_main_win_add_tab(side_menu_win(ctx), ctx->path);
        break;
    case SIDE_MENU_NEW_WIN:
        if (side_menu_win(ctx) && ctx->path)
            fm_main_win_add_win(side_menu_win(ctx), ctx->path);
        break;
    case SIDE_MENU_TERMINAL:
        if (ctx->path)
            pcmanfm_open_folder_in_terminal(parent, ctx->path);
        break;
    case SIDE_MENU_RENAME_BM:
    {
        GList* list = NULL;
        FmBookmarkItem* bm = side_menu_bookmark(ctx, NULL, &list);

        if (bm)
        {
            char* new_name = fm_get_user_input(parent,
                                               g_dgettext("libfm", "Rename Bookmark Item"),
                                               g_dgettext("libfm", "Enter a new name:"),
                                               bm->name);

            if (new_name)
            {
                if (strcmp(new_name, bm->name) != 0)
                    fm_bookmarks_rename(ctx->bookmarks, bm, new_name);
                g_free(new_name);
            }
        }
        side_menu_bookmark_list_free(list);
        break;
    }
    case SIDE_MENU_REMOVE_BM:
    {
        GList* list = NULL;
        FmBookmarkItem* bm = side_menu_bookmark(ctx, NULL, &list);

        if (bm)
            fm_bookmarks_remove(ctx->bookmarks, bm);
        side_menu_bookmark_list_free(list);
        break;
    }
    case SIDE_MENU_MOVE_BM_UP:      side_menu_bookmark_move(ctx, -1);  break;
    case SIDE_MENU_MOVE_BM_UP_5:    side_menu_bookmark_move(ctx, -5);  break;
    case SIDE_MENU_MOVE_BM_UP_20:   side_menu_bookmark_move(ctx, -20); break;
    case SIDE_MENU_MOVE_BM_DOWN:    side_menu_bookmark_move(ctx, 1);   break;
    case SIDE_MENU_MOVE_BM_DOWN_5:  side_menu_bookmark_move(ctx, 5);   break;
    case SIDE_MENU_MOVE_BM_DOWN_20: side_menu_bookmark_move(ctx, 20);  break;
    case SIDE_MENU_MOUNT:
        if (ctx->volume)
        {
            GMount* mnt = g_volume_get_mount(ctx->volume);

            if (mnt)
                g_object_unref(mnt); /* mounted meanwhile */
            else
                fm_mount_volume(parent, ctx->volume, TRUE);
        }
        break;
    case SIDE_MENU_UNMOUNT:
        if (ctx->mount)
        {
            if (ctx->path)
                side_unmount_note(ctx->path);
            fm_unmount_mount(parent, ctx->mount, TRUE);
        }
        break;
    case SIDE_MENU_EJECT:
        if (ctx->volume)
        {
            if (ctx->path)
                side_unmount_note(ctx->path);
            fm_eject_volume(parent, ctx->volume, TRUE);
        }
        break;
    case SIDE_MENU_FORMAT:
        if (ctx->device && fm_config->format_cmd && fm_config->format_cmd[0])
        {
            FmPath* path = fm_path_new_for_path(ctx->device);
            FmPathList* paths = fm_path_list_new();

            fm_path_list_push_tail(paths, path);
            fm_path_unref(path);
            fm_launch_command_simple(parent, NULL, 0, fm_config->format_cmd, paths);
            fm_path_list_unref(paths);
        }
        break;
    case SIDE_MENU_EMPTY_TRASH:
        fm_empty_trash(parent);
        break;
    }
    side_menu_ctx_unref(ctx);
}

static gboolean side_menu_destroy_idle(gpointer menu)
{
    gtk_widget_destroy(GTK_WIDGET(menu));
    return G_SOURCE_REMOVE;
}

/* Not destroyed here: selection-done comes before the entry is activated,
 * and the entry needs the context. An idle is soon enough. */
static void on_side_menu_selection_done(GtkMenu* menu, gpointer unused)
{
    GtkWidget* widget = gtk_menu_get_attach_widget(menu);

    if (widget) /* it may be gone already, and detached with it */
        g_object_weak_unref(G_OBJECT(widget), (GWeakNotify)gtk_menu_detach, menu);
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, side_menu_destroy_idle,
                    g_object_ref(menu), (GDestroyNotify)g_object_unref);
}

/* The size the menu will have, from its entries, as ctx_menu_size() in
 * main-win.c: gtk_widget_get_preferred_size() has nothing to tell about
 * a menu that has not been shown yet, and this one is made fresh for
 * every popup. Clamping with that size is how the bottom entries of a
 * bookmark menu ended up below the screen when the window sat at its
 * bottom edge. */
static void side_menu_size(GtkWidget* menu, gint* w, gint* h)
{
    GtkStyleContext* sc = gtk_widget_get_style_context(menu);
    GtkBorder pad;
    GList *kids = gtk_container_get_children(GTK_CONTAINER(menu)), *l;
    gint mw = 0, sh = 0;

    gtk_style_context_get_padding(sc, gtk_style_context_get_state(sc), &pad);
    for (l = kids; l; l = l->next)
    {
        gint cmin, cnat, hmin, hnat;

        if (!gtk_widget_get_visible(GTK_WIDGET(l->data)))
            continue;
        gtk_widget_get_preferred_width(GTK_WIDGET(l->data), &cmin, &cnat);
        gtk_widget_get_preferred_height_for_width(GTK_WIDGET(l->data), cnat,
                                                  &hmin, &hnat);
        mw = MAX(mw, cnat);
        sh += hnat;
    }
    g_list_free(kids);
    *w = mw + pad.left + pad.right;
    *h = sh + pad.top + pad.bottom;
}

/* the side pane view on the screen: its top left corner and its size */
static gboolean side_menu_view_rect(struct SideMenuCtx* ctx, GdkRectangle* r)
{
    GtkWidget* top;
    GtkAllocation a;
    gint tx, ty, ox, oy;

    if (!ctx->view)
        return FALSE;
    top = gtk_widget_get_toplevel(ctx->view);
    if (!top || !gtk_widget_get_window(top) ||
        !gtk_widget_translate_coordinates(ctx->view, top, 0, 0, &tx, &ty))
        return FALSE;
    gdk_window_get_origin(gtk_widget_get_window(top), &ox, &oy);
    gtk_widget_get_allocation(ctx->view, &a);
    r->x = ox + tx;
    r->y = oy + ty;
    r->width = a.width;
    r->height = a.height;
    return TRUE;
}

static void side_menu_position(GtkMenu* menu, gint* x, gint* y,
                               gboolean* push_in, gpointer data)
{
    struct SideMenuCtx* ctx = data;
    GdkScreen* screen = gtk_widget_get_screen(GTK_WIDGET(menu));
    GdkRectangle area, view;
    gint w, h, n;

    side_menu_size(GTK_WIDGET(menu), &w, &h);
    *x = ctx->x;
    *y = ctx->y;
    /* the monitor work area, not the whole monitor: a panel at the
     * bottom is not room for menu entries */
    n = gdk_screen_get_monitor_at_point(screen, *x, *y);
    gdk_screen_get_monitor_workarea(screen, n, &area);
    if (*x + w > area.x + area.width)
        *x = area.x + area.width - w;
    if (*x < area.x)
        *x = area.x;
    /* vertically inside the side pane view too, like the file view menu
     * inside the file view (ctx_menu_position() in main-win.c): with the
     * window at the bottom of the screen, the bottom of the view is the
     * last line the entries can still be reached on */
    if (side_menu_view_rect(ctx, &view))
    {
        if (*y + h > view.y + view.height)
            *y = view.y + view.height - h;
        if (*y < view.y)
            *y = view.y;
    }
    /* and in any case inside the work area, which wins when the menu is
     * taller than the view */
    if (*y + h > area.y + area.height)
        *y = area.y + area.height - h;
    if (*y < area.y)
        *y = area.y;
    *push_in = FALSE;
}

/* Where a submenu of this menu (Marks) is kept inside, in screen
 * coordinates: the same bounds side_menu_position() puts the menu
 * itself in. Across, the monitor work area, as the submenu sits to the
 * right of the menu, over the file view, and not inside the narrow
 * side pane; down, the side pane view. Handed to
 * fm_main_win_ctx_menu_tag(), whose ctx_submenu_placed() (main-win.c)
 * flips the submenu to the left of its item when it does not fit on
 * the right and moves it up when it would run past the bottom, with
 * the work area winning again there when it is taller than the view. */
static void side_menu_submenu_area(struct SideMenuCtx* ctx, GtkWidget* menu,
                                   GdkRectangle* area)
{
    /* the menu is not attached to the view yet, so its screen would be
     * the default one */
    GdkScreen* screen = gtk_widget_get_screen(ctx->view ? ctx->view : menu);
    GdkRectangle view;
    gint n = gdk_screen_get_monitor_at_point(screen, ctx->x, ctx->y);

    gdk_screen_get_monitor_workarea(screen, n, area);
    if (side_menu_view_rect(ctx, &view))
    {
        area->y = view.y;
        area->height = view.height;
    }
}

/* The menu for the row @it of @model, or NULL when the row has nothing
 * to offer (a directory tree row that is not a folder yet, say). */
static GtkWidget* side_menu_build(FmTabPage* page, GtkTreeView* view,
                                  GtkTreeModel* model, GtkTreeIter* it,
                                  GtkTreePath* row_path, gint x, gint y)
{
    struct SideMenuCtx* ctx = g_new0(struct SideMenuCtx, 1);
    GtkWidget* menu;
    gboolean have_specific = FALSE;

    ctx->ref_count = 1;
    ctx->page = page;
    g_object_add_weak_pointer(G_OBJECT(page), (gpointer*)&ctx->page);
    ctx->view = GTK_WIDGET(view);
    g_object_add_weak_pointer(G_OBJECT(view), (gpointer*)&ctx->view);
    ctx->x = x;
    ctx->y = y;

    if (FM_IS_PLACES_MODEL(model))
    {
        FmPlacesItem* item = NULL;
        FmFileInfo* fi;
        FmPath* item_path;

        gtk_tree_model_get(model, it, FM_PLACES_MODEL_COL_INFO, &item, -1);
        if (!item)
        {
            side_menu_ctx_unref(ctx);
            return NULL;
        }
        fi = fm_places_item_get_info(item);
        item_path = fm_places_item_get_path(item);
        if (fi && fm_file_info_is_dir(fi) && item_path)
            ctx->path = fm_path_ref(item_path);
        switch (fm_places_item_get_type(item))
        {
        case FM_PLACES_ITEM_PATH:
        {
            FmBookmarkItem* bm = fm_places_item_get_bookmark_item(item);

            if (bm)
            {
                GtkTreePath* sep =
                    fm_places_model_get_separator_path(FM_PLACES_MODEL(model));
                gint sep_index = sep ? gtk_tree_path_get_indices(sep)[0] : -1;

                ctx->is_bookmark = TRUE;
                ctx->bookmarks =
                    g_object_ref(fm_places_model_get_bookmarks(FM_PLACES_MODEL(model)));
                ctx->places_model = g_object_ref(FM_PLACES_MODEL(model));
                ctx->bookmark_path = fm_path_ref(bm->path);
                ctx->bookmark_name = g_strdup(bm->name);
                ctx->bookmark_index =
                    gtk_tree_path_get_indices(row_path)[0] - sep_index - 1;
                ctx->bookmark_count =
                    gtk_tree_model_iter_n_children(model, NULL) - sep_index - 1;
                if (sep)
                    gtk_tree_path_free(sep);
                have_specific = TRUE;
            }
            else if (item_path && fm_path_is_trash_root(item_path))
            {
                ctx->is_trash = TRUE;
                have_specific = TRUE;
            }
            break;
        }
        case FM_PLACES_ITEM_VOLUME:
        {
            GVolume* vol = fm_places_item_get_volume(item);

            if (vol)
            {
                ctx->is_volume = TRUE;
                ctx->volume = g_object_ref(vol);
                ctx->mount = g_volume_get_mount(vol);
                /* Format is for an unmounted local volume, and only
                 * when a format command is set, as in libfm's menu */
                if (!ctx->mount && fm_config->format_cmd && fm_config->format_cmd[0])
                {
                    char* device = g_volume_get_identifier(
                        vol, G_VOLUME_IDENTIFIER_KIND_UNIX_DEVICE);

                    if (device && device[0] == '/')
                        ctx->device = device;
                    else
                        g_free(device);
                }
                have_specific = TRUE;
            }
            break;
        }
        case FM_PLACES_ITEM_MOUNT:
        {
            GMount* mnt = fm_places_item_get_mount(item);

            ctx->is_mount = TRUE;
            if (mnt)
                ctx->mount = g_object_ref(mnt);
            have_specific = TRUE;
            break;
        }
        default:
            break;
        }
        /* a mounted volume/mount: the root from the mount itself, the
         * item's file info can still be empty (filled in by a job).
         * This is also the path noted for on_folder_unmount(). */
        if (!ctx->path && ctx->mount)
        {
            GFile* root = g_mount_get_root(ctx->mount);

            if (root)
            {
                ctx->path = fm_path_new_for_gfile(root);
                g_object_unref(root);
            }
        }
    }
    else if (FM_IS_DIR_TREE_MODEL(model))
    {
        FmFileInfo* fi = NULL;

        gtk_tree_model_get(model, it, FM_DIR_TREE_MODEL_COL_INFO, &fi, -1);
        if (fi && fm_file_info_is_dir(fi) && fm_file_info_get_path(fi))
            ctx->path = fm_path_ref(fm_file_info_get_path(fi));
    }

    if (!ctx->path && !have_specific)
    {
        side_menu_ctx_unref(ctx);
        return NULL;
    }

    menu = gtk_menu_new();
    g_object_set_data_full(G_OBJECT(menu), SIDE_MENU_CTX, ctx,
                           (GDestroyNotify)side_menu_ctx_unref);
    if (ctx->path)
    {
        /* the labels of _update_sidepane_popup(), so the two menus read
         * the same; [2] is the Search placeholder, whose label is NULL,
         * Term is [3] */
        side_menu_add(menu, _(folder_menu_actions[0].label), TRUE, TRUE,
                      SIDE_MENU_NEW_TAB, ctx);
        side_menu_add(menu, _(folder_menu_actions[1].label), TRUE, TRUE,
                      SIDE_MENU_NEW_WIN, ctx);
        if (pcmanfm_can_open_path_in_terminal(ctx->path))
            side_menu_add(menu, _(folder_menu_actions[3].label), TRUE, TRUE,
                          SIDE_MENU_TERMINAL, ctx);
        if (have_specific)
            gtk_menu_shell_append(GTK_MENU_SHELL(menu),
                                  gtk_separator_menu_item_new());
    }
    if (ctx->is_bookmark)
    {
        gboolean up = ctx->bookmark_index > 0;
        gboolean down = ctx->bookmark_index < ctx->bookmark_count - 1;

        side_menu_add(menu, g_dgettext("libfm", "_Rename Bookmark Item"), TRUE, TRUE,
                      SIDE_MENU_RENAME_BM, ctx);
        side_menu_add(menu, g_dgettext("libfm", "Re_move from Bookmarks"), TRUE, TRUE,
                      SIDE_MENU_REMOVE_BM, ctx);
        side_menu_add(menu, g_dgettext("libfm", "Move Bookmark _Up"), TRUE, up,
                      SIDE_MENU_MOVE_BM_UP, ctx);
        side_menu_add(menu, _("Move Bookmark Up 5"), FALSE, up,
                      SIDE_MENU_MOVE_BM_UP_5, ctx);
        side_menu_add(menu, _("Move Bookmark Up 20"), FALSE, up,
                      SIDE_MENU_MOVE_BM_UP_20, ctx);
        side_menu_add(menu, g_dgettext("libfm", "Move Bookmark _Down"), TRUE, down,
                      SIDE_MENU_MOVE_BM_DOWN, ctx);
        side_menu_add(menu, _("Move Bookmark Down 5"), FALSE, down,
                      SIDE_MENU_MOVE_BM_DOWN_5, ctx);
        side_menu_add(menu, _("Move Bookmark Down 20"), FALSE, down,
                      SIDE_MENU_MOVE_BM_DOWN_20, ctx);
    }
    else if (ctx->is_trash)
    {
        side_menu_add(menu, g_dgettext("libfm", "_Empty Trash Can"), TRUE, TRUE,
                      SIDE_MENU_EMPTY_TRASH, ctx);
    }
    else if (ctx->is_volume)
    {
        if (ctx->mount)
            side_menu_add(menu, g_dgettext("libfm", "_Unmount Volume"), TRUE,
                          g_mount_can_unmount(ctx->mount), SIDE_MENU_UNMOUNT, ctx);
        else
            side_menu_add(menu, g_dgettext("libfm", "_Mount Volume"), TRUE,
                          g_volume_can_mount(ctx->volume), SIDE_MENU_MOUNT, ctx);
        if (g_volume_can_eject(ctx->volume))
            side_menu_add(menu, g_dgettext("libfm", "_Eject Removable Media"), TRUE,
                          TRUE, SIDE_MENU_EJECT, ctx);
        if (ctx->device)
            side_menu_add(menu, g_dgettext("libfm", "_Format Volume"), TRUE, TRUE,
                          SIDE_MENU_FORMAT, ctx);
    }
    else if (ctx->is_mount)
    {
        side_menu_add(menu, g_dgettext("libfm", "_Unmount Volume"), TRUE,
                      ctx->mount && g_mount_can_unmount(ctx->mount),
                      SIDE_MENU_UNMOUNT, ctx);
    }
    /* "Marks", as in the file view menu, for the folder of the row */
    if (ctx->path && side_menu_win(ctx))
    {
        GtkWidget* marks = fm_main_win_marks_item_new(side_menu_win(ctx), ctx->path);

        if (marks)
        {
            gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
            gtk_menu_shell_append(GTK_MENU_SHELL(menu), marks);
        }
    }
    gtk_widget_show_all(menu);
    {
        GdkRectangle area;

        side_menu_submenu_area(ctx, menu, &area);
        fm_main_win_ctx_menu_tag(menu, &area);
    }
    return menu;
}

static gboolean side_menu_show(FmTabPage* page, GtkTreeView* view,
                               GtkTreeModel* model, GtkTreeIter* it,
                               GtkTreePath* row_path, gint x, gint y,
                               guint button, guint32 time)
{
    GtkWidget* menu = side_menu_build(page, view, model, it, row_path, x, y);

    if (!menu)
        return FALSE;
    gtk_menu_attach_to_widget(GTK_MENU(menu), GTK_WIDGET(view), NULL);
    /* the view may be destroyed while the menu is up (unmounting does
     * that), detach the menu then, as libfm did */
    g_object_weak_ref(G_OBJECT(view), (GWeakNotify)gtk_menu_detach, menu);
    g_signal_connect(menu, "selection-done",
                     G_CALLBACK(on_side_menu_selection_done), NULL);
    gtk_menu_popup(GTK_MENU(menu), NULL, NULL, side_menu_position,
                   g_object_get_data(G_OBJECT(menu), SIDE_MENU_CTX), button, time);
    return TRUE;
}

static gboolean on_side_menu_button_press(GtkWidget* widget, GdkEventButton* evt,
                                          FmTabPage* page)
{
    GtkTreeView* view = GTK_TREE_VIEW(widget);
    GtkTreeModel* model = gtk_tree_view_get_model(view);
    GtkTreePath* path = NULL;
    GtkTreeIter it;
    GtkWidgetClass* parent_class;

    if (fm_classic_context_menu || evt->button != 3 || !model)
        return FALSE; /* libfm's menu */
    if (!gtk_tree_view_get_path_at_pos(view, evt->x, evt->y, &path, NULL, NULL, NULL))
        return FALSE; /* empty space: libfm shows nothing there either */
    if (!gtk_tree_model_get_iter(model, &it, path) ||
        (FM_IS_PLACES_MODEL(model) &&
         fm_places_model_iter_is_separator(FM_PLACES_MODEL(model), &it)))
    {
        gtk_tree_path_free(path);
        return FALSE;
    }
    /* the selection and the focus, as the view's own handler would do
     * before showing its menu, but not that handler: it would show
     * libfm's menu. The parent of both views is GtkTreeView. */
    g_object_ref(page);
    g_object_ref(widget);
    g_object_ref(model);
    parent_class = g_type_class_peek_parent(G_OBJECT_GET_CLASS(widget));
    if (parent_class && parent_class->button_press_event)
        parent_class->button_press_event(widget, evt);
    side_menu_show(page, view, model, &it, path,
                   (gint)evt->x_root, (gint)evt->y_root, 3, evt->time);
    gtk_tree_path_free(path);
    g_object_unref(model);
    g_object_unref(widget);
    g_object_unref(page);
    return TRUE; /* also when the row had no menu: not libfm's either */
}

static gboolean on_side_menu_key_press(GtkWidget* widget, GdkEventKey* evt,
                                       FmTabPage* page)
{
    GtkTreeView* view = GTK_TREE_VIEW(widget);
    GtkTreeModel* model;
    GtkTreeIter it;
    GtkTreePath* path;
    GtkTreeViewColumn* col;
    GdkRectangle cell;
    GtkWidget* top;
    gint wx, wy, tx, ty, ox, oy, x, y;
    guint mod = evt->state & gtk_accelerator_get_default_mod_mask();

    if (fm_classic_context_menu)
        return FALSE;
    if (!((evt->keyval == GDK_KEY_Menu && !mod) ||
          (evt->keyval == GDK_KEY_F10 && mod == GDK_SHIFT_MASK)))
        return FALSE;
    if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(view),
                                         &model, &it))
        return FALSE;
    if (FM_IS_PLACES_MODEL(model) &&
        fm_places_model_iter_is_separator(FM_PLACES_MODEL(model), &it))
        return FALSE;
    path = gtk_tree_model_get_path(model, &it);
    gtk_tree_view_scroll_to_cell(view, path, NULL, FALSE, 0, 0);
    col = gtk_tree_view_get_column(view, 0);
    gtk_tree_view_get_cell_area(view, path, col, &cell);
    gtk_tree_view_convert_bin_window_to_widget_coords(view, cell.x, cell.y, &wx, &wy);
    wx += cell.width / 2;
    wy += cell.height;
    top = gtk_widget_get_toplevel(widget);
    if (top && gtk_widget_get_window(top) &&
        gtk_widget_translate_coordinates(widget, top, wx, wy, &tx, &ty))
    {
        gdk_window_get_origin(gtk_widget_get_window(top), &ox, &oy);
        x = ox + tx;
        y = oy + ty;
    }
    else
    {
        x = wx;
        y = wy;
    }
    side_menu_show(page, view, model, &it, path, x, y, 0, evt->time);
    gtk_tree_path_free(path);
    return TRUE;
}

static void side_pane_labels_update(FmTabPage* page)
{
    GtkTreeView* view = side_pane_view(page);
    GList* cols, *l;
    gboolean hooked = FALSE;

    if (!view)
        return;
    /* libfm.conf is written with pane_icon_size at the libfm default
     * 24 (the real setting is ours, in pcmanfm.conf, mirrored into
     * fm_config at load), and libfm's file monitor reloads that file
     * after a save, putting 24 back into fm_config. A places view built
     * after that gets an icon renderer with a fixed height of 24, so
     * its rows are taller than the first tab's, whose renderer was
     * built before the first save. Put our size back and tell libfm,
     * so every renderer takes it. */
    if (fm_config->pane_icon_size != fm_side_pane_icon_size)
    {
        fm_config->pane_icon_size = fm_side_pane_icon_size;
        fm_config_emit_changed(fm_config, "pane_icon_size");
        hooked = TRUE;
    }
    /* No drags out of the side pane. libfm makes the places view a model
     * drag source so that bookmarks can be reordered by dragging (only
     * bookmarks, the model refuses the drives and the other places), and
     * that is given up here: bookmarks are still reordered with the Move
     * Up/Down entries of the right click menu, by 1, 5 or 20 places. Only
     * the source is unset, the drop
     * target libfm set up stays, so dropping files onto a place and
     * dropping them between the bookmarks to bookmark them still work.
     * Done on every update, not once: the tree view is replaced when the
     * mode changes, and libfm may set the source up again. */
    gtk_tree_view_unset_rows_drag_source(view);
    gtk_drag_source_unset(GTK_WIDGET(view));
    if (!g_object_get_data(G_OBJECT(view), SIDE_DRAG_END_ATTACHED))
    {
        /* the stale drag-and-drop cleanup of the file views, for the side
         * pane: only the drag-end handler, not _attach_drag_end(), whose
         * activation gate and rubber band are for file views and would
         * break the places view */
        g_object_set_data(G_OBJECT(view), SIDE_DRAG_END_ATTACHED, GINT_TO_POINTER(1));
        g_signal_connect(view, "drag-end", G_CALLBACK(on_view_drag_end), page);
        DND_LOG("side pane view %s %p: drag source disabled, drag-end cleanup attached",
                G_OBJECT_TYPE_NAME(view), (void*)view);
    }
    /* Unmount/Eject in the places menu: note them ourselves, on the view's
     * own "item-popup", not only through _update_sidepane_popup() below */
    if (FM_IS_PLACES_MODEL(gtk_tree_view_get_model(view))
        && !g_object_get_data(G_OBJECT(view), SIDE_POPUP_HOOKED)
        && g_signal_lookup("item-popup", G_OBJECT_TYPE(view)))
    {
        g_object_set_data(G_OBJECT(view), SIDE_POPUP_HOOKED, GINT_TO_POINTER(1));
        g_signal_connect(view, "item-popup",
                         G_CALLBACK(on_side_places_item_popup), page);
    }
    if (!g_object_get_data(G_OBJECT(view), SIDE_MENU_ATTACHED)) /* once per tree view */
    {
        /* our right click menu instead of libfm's, unless the classic
         * menu is on; connected here, so before the view's own handler */
        g_object_set_data(G_OBJECT(view), SIDE_MENU_ATTACHED, GINT_TO_POINTER(1));
        g_signal_connect(view, "button-press-event",
                         G_CALLBACK(on_side_menu_button_press), page);
        g_signal_connect(view, "key-press-event",
                         G_CALLBACK(on_side_menu_key_press), page);
    }
    if (!g_object_get_data(G_OBJECT(view), SIDE_FONT_ATTACHED)) /* once per tree view */
    {
        side_font_reload();
        g_object_set_data(G_OBJECT(view), SIDE_FONT_ATTACHED, GINT_TO_POINTER(1));
        gtk_style_context_add_provider(gtk_widget_get_style_context(GTK_WIDGET(view)),
                                       GTK_STYLE_PROVIDER(side_font_provider),
                                       FM_CSS_PRIORITY_APP);
        hooked = TRUE; /* redraw below */
    }
    cols = gtk_tree_view_get_columns(view);
    for (l = cols; l; l = l->next)
    {
        GtkCellLayout* col = GTK_CELL_LAYOUT(l->data);
        GList* cells = gtk_cell_layout_get_cells(col), *c;

        for (c = cells; c; c = c->next)
        {
            GtkCellRenderer* r = c->data;

            if (GTK_IS_CELL_RENDERER_PIXBUF(r) && FM_IS_PLACES_MODEL(gtk_tree_view_get_model(view))
                && !g_object_get_data(G_OBJECT(r), SIDE_EJECT_HIDDEN)
                && !side_renderer_has_content(col, r)) /* the eject button, not the row icon */
            {
                g_object_set_data(G_OBJECT(r), SIDE_EJECT_HIDDEN, GINT_TO_POINTER(1));
                gtk_cell_layout_set_cell_data_func(col, r, side_hide_cell_func, NULL, NULL);
                g_object_set(r, "visible", FALSE, NULL);
                hooked = TRUE;
                continue;
            }
            if (GTK_IS_CELL_RENDERER_PIXBUF(r) && side_renderer_has_content(col, r))
            {
                /* the row icon: its fixed size is the row height, and
                 * libfm took it from fm_config->pane_icon_size when the
                 * view was built, which can read 24 (see above) */
                gint fw = 0, fh = 0;

                gtk_cell_renderer_get_fixed_size(r, &fw, &fh);
                if (fw != fm_side_pane_icon_size || fh != fm_side_pane_icon_size)
                {
                    if (FM_IS_CELL_RENDERER_PIXBUF(r))
                        fm_cell_renderer_pixbuf_set_fixed_size(
                            FM_CELL_RENDERER_PIXBUF(r),
                            fm_side_pane_icon_size, fm_side_pane_icon_size);
                    else
                        gtk_cell_renderer_set_fixed_size(r, fm_side_pane_icon_size,
                                                         fm_side_pane_icon_size);
                    hooked = TRUE; /* side pane icon renderer fixed size */
                }
            }
            if (side_renderer_padding_apply(r)) /* icon and text renderer alike */
                hooked = TRUE;
            if (GTK_IS_CELL_RENDERER_PIXBUF(r) && side_renderer_has_content(col, r)
                && !g_object_get_data(G_OBJECT(r), SIDE_ICON_HOOKED))
            {
                g_object_set_data(G_OBJECT(r), SIDE_ICON_HOOKED, GINT_TO_POINTER(1));
                gtk_cell_layout_set_cell_data_func(col, r, side_icon_data_func, view, NULL);
                hooked = TRUE;
            }
            if (!GTK_IS_CELL_RENDERER_TEXT(r) || g_object_get_data(G_OBJECT(r), SIDE_LABEL_HOOKED))
                continue;
            g_object_set_data(G_OBJECT(r), SIDE_LABEL_HOOKED, GINT_TO_POINTER(1));
            label_render_hook(r);
            gtk_cell_layout_set_cell_data_func(col, r, side_label_data_func, NULL, NULL);
            hooked = TRUE;
        }
        g_list_free(cells);
    }
    g_list_free(cols);
    if (hooked)
    {
        /* row heights may have been measured before the hooks above
         * landed; throw the cached heights away and measure again */
        gtk_tree_view_columns_autosize(view);
        gtk_widget_queue_resize(GTK_WIDGET(view));
        gtk_widget_queue_draw(GTK_WIDGET(view));
    }
}

static void on_side_pane_mode_labels(FmSidePane* sp, FmTabPage* page)
{
    side_pane_labels_update(page);
}

/* "changed::side_pane_font" of app_config, connected per page. The provider is
 * shared and attached to the tree view, so reloading it restyles every side
 * pane; the rows have to be measured again for the new font. */
static void on_side_font_changed(FmAppConfig* cfg, FmTabPage* page)
{
    GtkTreeView* view = side_pane_view(page);

    side_font_reload();
    if (!view)
        return;
    side_pane_labels_update(page); /* attaches the provider if this view did not have it yet */
    gtk_tree_view_columns_autosize(view);
    gtk_widget_queue_resize(GTK_WIDGET(view));
}

/* "changed::side_pane_padding" of app_config, connected per page: the rows
 * have to be measured again for the new padding */
static void on_side_padding_changed(FmAppConfig* cfg, FmTabPage* page)
{
    GtkTreeView* view = side_pane_view(page);

    if (!view)
        return;
    side_pane_labels_update(page); /* applies the padding to the renderers */
    gtk_tree_view_columns_autosize(view);
    gtk_widget_queue_resize(GTK_WIDGET(view));
}

/* "changed::folder_marks" of app_config, connected per page: only the colors
 * change, so a redraw is enough (the data functions run on each draw) */
static void on_folder_marks_changed(FmAppConfig* cfg, FmTabPage* page)
{
    GtkWidget* inner = view_inner_widget(page);
    GtkTreeView* side = side_pane_view(page);

    if (inner)
        gtk_widget_queue_draw(inner);
    if (side)
        gtk_widget_queue_draw(GTK_WIDGET(side));
}
#else /* GTK 2: not supported */
static void cut_watch_install(void) { }
static void cut_note_active_page(FmTabPage* page) { }
static void cut_forget_page(FmTabPage* page) { }
static void paste_note(FmTabPage* page) { }
static void paste_reveal_install(void) { }
static void on_folder_marks_changed(FmAppConfig* cfg, FmTabPage* page) { }
static void side_pane_labels_update(FmTabPage* page) { }
static void on_side_pane_mode_labels(FmSidePane* sp, FmTabPage* page) { }
static void on_side_font_changed(FmAppConfig* cfg, FmTabPage* page) { }
static void on_side_padding_changed(FmAppConfig* cfg, FmTabPage* page) { }
static void name_trunc_update(FmTabPage* page) { }
static void name_trunc_install_hooks(void) { }
static void view_font_apply(FmTabPage* page) { }
static void on_view_font_changed(FmAppConfig* cfg, FmTabPage* page) { }
static void on_search_strip_width_changed(FmAppConfig* cfg, FmTabPage* page) { }
#endif

/* ---- extra space between the icons ----
 *
 * The room to start a rubber band in. libfm sets its own spacing when it makes
 * a view and again when the icon size changes; whatever it sets is kept as the
 * base (noticed through "notify") and the user's extra pixels are added to it.
 * The list view (a GtkTreeView) has no such spacing and is left alone. */
extern gint fm_view_column_gap, fm_view_row_gap; /* app-config.c */

/* what was last set here, + 1; 0 = nothing yet */
#define GAP_COLUMN_SET "fm-gap-column-set"
#define GAP_ROW_SET    "fm-gap-row-set"
#define GAP_COLUMN_BASE "fm-gap-column-base" /* libfm's spacing */
#define GAP_ROW_BASE    "fm-gap-row-base"

/* A value other than the one set here is libfm's and becomes the new base. The
 * value itself is compared, because "notify" for our own change can arrive late. */
static void view_spacing_set(GtkWidget* view, const char* prop, const char* set_key,
                             const char* base_key, gint gap)
{
    gint now = 0, base;

    g_object_get(view, prop, &now, NULL);
    if (now + 1 != GPOINTER_TO_INT(g_object_get_data(G_OBJECT(view), set_key)))
        g_object_set_data(G_OBJECT(view), base_key, GINT_TO_POINTER(now));
    base = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(view), base_key));
    g_object_set_data(G_OBJECT(view), set_key, GINT_TO_POINTER(base + gap + 1));
    if (now != base + gap)
        g_object_set(view, prop, base + gap, NULL);
}

static void on_view_column_spacing(GtkWidget* view, GParamSpec* ps, gpointer unused)
{
    view_spacing_set(view, "column-spacing", GAP_COLUMN_SET, GAP_COLUMN_BASE, fm_view_column_gap);
}

static void on_view_row_spacing(GtkWidget* view, GParamSpec* ps, gpointer unused)
{
    view_spacing_set(view, "row-spacing", GAP_ROW_SET, GAP_ROW_BASE, fm_view_row_gap);
}

static void view_spacing_apply(FmTabPage* page)
{
    GtkWidget* view = page->folder_view ? gtk_bin_get_child(GTK_BIN(page->folder_view)) : NULL;

    if (!view || strcmp(G_OBJECT_TYPE_NAME(view), "ExoIconView") != 0)
        return;
    if (!g_object_get_data(G_OBJECT(view), "fm-gap-hooked")) /* a new view */
    {
        g_object_set_data(G_OBJECT(view), "fm-gap-hooked", GINT_TO_POINTER(1));
        g_signal_connect(view, "notify::column-spacing", G_CALLBACK(on_view_column_spacing), NULL);
        g_signal_connect(view, "notify::row-spacing", G_CALLBACK(on_view_row_spacing), NULL);
    }
    on_view_column_spacing(view, NULL, NULL);
    on_view_row_spacing(view, NULL, NULL);
}

static void on_view_gap_changed(FmAppConfig* cfg, FmTabPage* page)
{
    view_spacing_apply(page);
    if (cell_images) /* painted under the old settings */
        g_hash_table_remove_all(cell_images);
    if (page->folder_view)
        gtk_widget_queue_draw(GTK_WIDGET(page->folder_view)); /* square_icons */
}

/* ---- square icons ----
 *
 * The empty bands of a wide or tall thumbnail, and the transparent parts of
 * a theme icon, look like free room but belong to the item: a rubber band
 * can only be started outside the icon's square slot. So, with "Make icons
 * square" on, the icon renderer's "render" is wrapped and in the icon views
 * every picture is drawn centred on a square of the "Icon background
 * color", the size of its slot. That square is the real boundary. The
 * label background is painted in label_cell_render() above, in its
 * own color. A selected icon's square is filled with the theme
 * selection color instead, the one its label gets. */
extern gboolean fm_square_icons; /* app-config.c */
extern gboolean fm_icon_label_bg; /* app-config.c */
extern guint fm_square_bg_rgb;    /* app-config.c, 0xRRGGBB */
extern guint fm_icon_label_bg_rgb; /* app-config.c, 0xRRGGBB */

#define ICON_SQUARE_KEY "fm-icon-square" /* cached on the icon itself */
#define ICON_SQUARE_RGB_KEY "fm-icon-square-rgb" /* its color, + 1; 0 = nothing cached */
#define ICON_SQUARE_SEL_KEY "fm-icon-square-sel" /* the selected square, cached likewise */
#define ICON_SQUARE_SEL_RGB_KEY "fm-icon-square-sel-rgb" /* its color, + 1 */

static void (*icon_square_render_orig)(GtkCellRenderer*, cairo_t*, GtkWidget*, const GdkRectangle*,
                                       const GdkRectangle*, GtkCellRendererState);

/* The theme selection color, as a selected label gets it.
 * libfm's label renderer adds the "view" style class to the
 * view's style context before asking for the background color
 * in the selected state (the insensitive state for an
 * insensitive cell), so it paints .view:selected. Asking the
 * bare icon view node instead gives whatever the theme puts on
 * iconview:selected, which in Breeze is a dark slate while the
 * label strip is the selection blue: the square and the label
 * of one selected item in two different colors. So ask the
 * same way the label renderer does. A theme that paints the
 * selection with an image instead of a color reports no
 * background color; fall back to its named selected background
 * color, and failing that to the square color. A translucent
 * color is blended over the square color. */
static guint icon_square_selected_rgb(GtkCellRenderer* cell, GtkWidget* widget,
                                      GtkCellRendererState flags, guint square)
{
    GtkStyleContext* ctx = gtk_widget_get_style_context(widget);
    GdkRGBA c;
    guint r, g, b;

    (void)cell; /* the flags carry the state the label renderer uses */
    gtk_style_context_save(ctx);
    gtk_style_context_add_class(ctx, GTK_STYLE_CLASS_VIEW);
    gtk_style_context_get_background_color(ctx,
                                          (flags & GTK_CELL_RENDERER_INSENSITIVE)
                                              ? GTK_STATE_FLAG_INSENSITIVE
                                              : GTK_STATE_FLAG_SELECTED,
                                          &c);
    if (c.alpha <= 0.0
        && !gtk_style_context_lookup_color(ctx, "theme_selected_bg_color", &c))
    {
        gtk_style_context_restore(ctx);
        return square;
    }
    gtk_style_context_restore(ctx);
    if (c.alpha > 1.0)
        c.alpha = 1.0;
    r = (guint)((c.red * c.alpha
                 + ((square >> 16) & 0xff) / 255.0 * (1.0 - c.alpha)) * 255.0 + 0.5);
    g = (guint)((c.green * c.alpha
                 + ((square >> 8) & 0xff) / 255.0 * (1.0 - c.alpha)) * 255.0 + 0.5);
    b = (guint)((c.blue * c.alpha
                 + (square & 0xff) / 255.0 * (1.0 - c.alpha)) * 255.0 + 0.5);
    return (MIN(r, 255) << 16) | (MIN(g, 255) << 8) | MIN(b, 255);
}

static GdkPixbuf* icon_squared(GdkPixbuf* pix, int side, guint rgb, gboolean selected)
{
    int w = gdk_pixbuf_get_width(pix), h = gdk_pixbuf_get_height(pix);
    int dw = w, dh = h;
    GdkPixbuf* sq;
    /* the normal and the selected square are cached apart, so
     * selecting and deselecting does not remake either */
    const char* key = selected ? ICON_SQUARE_SEL_KEY : ICON_SQUARE_KEY;
    const char* rgb_key = selected ? ICON_SQUARE_SEL_RGB_KEY : ICON_SQUARE_RGB_KEY;

    if (w == side && h == side && !gdk_pixbuf_get_has_alpha(pix))
        return NULL; /* fills its slot already, no background would show */
    if (w > side || h > side)
    {
        /* bigger than its slot: shrink it to fit instead of leaving it out */
        double scale = MIN((double)side / w, (double)side / h);

        dw = MAX(1, (int)(w * scale + 0.5));
        dh = MAX(1, (int)(h * scale + 0.5));
    }
    sq = g_object_get_data(G_OBJECT(pix), key);
    if (sq && gdk_pixbuf_get_width(sq) == side
        && GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(pix), rgb_key)) == rgb + 1)
        return sq;
    sq = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, side, side);
    if (!sq)
        return NULL;
    gdk_pixbuf_fill(sq, (rgb << 8) | 0xff);
    gdk_pixbuf_composite(pix, sq, (side - dw) / 2, (side - dh) / 2, dw, dh,
                         (side - dw) / 2, (side - dh) / 2,
                         (double)dw / w, (double)dh / h,
                         (dw == w && dh == h) ? GDK_INTERP_NEAREST : GDK_INTERP_BILINEAR, 255);
    g_object_set_data_full(G_OBJECT(pix), key, sq, g_object_unref);
    g_object_set_data(G_OBJECT(pix), rgb_key, GUINT_TO_POINTER(rgb + 1));
    return sq;
}

/* Wide video thumbnails leave a band empty above and below the picture. The
 * upper one has the episode number, for a name like "Show.S01E04", and the
 * lower one the size; without a number they have the size and the date. Neither is shown in a folder with more items than
 * the preference allows; names are read at idle time. */
extern gboolean fm_video_labels; /* app-config.c */
extern gint fm_video_labels_max;
#define VIDEO_EPISODE_MAX_NAMES 4096

static GHashTable* video_episodes; /* name -> episode + 1, or -1 for none */
static GHashTable* video_pending;  /* name -> the view that asked */
static guint video_parse_id;

static gboolean video_parse_idle(gpointer unused)
{
    static GRegex* re;
    GHashTableIter it;
    gpointer name, view;
    GMatchInfo* m = NULL;
    int value = -1;

    g_hash_table_iter_init(&it, video_pending);
    if (!g_hash_table_iter_next(&it, &name, &view)) /* one name a turn */
    {
        video_parse_id = 0;
        return G_SOURCE_REMOVE;
    }
    if (!re)
        re = g_regex_new("(?<![a-z0-9])s[0-9]{1,2}[ ._-]?e([0-9]{1,3})(?![0-9])",
                         G_REGEX_CASELESS, 0, NULL);
    if (g_regex_match(re, name, 0, &m))
    {
        char* digits = g_match_info_fetch(m, 1);

        value = atoi(digits) + 1;
        g_free(digits);
    }
    g_match_info_free(m);
    if (g_hash_table_size(video_episodes) >= VIDEO_EPISODE_MAX_NAMES)
        g_hash_table_remove_all(video_episodes);
    g_hash_table_insert(video_episodes, g_strdup(name), GINT_TO_POINTER(value));
    if (cell_images) /* cells painted while the answer was not known */
        g_hash_table_remove_all(cell_images);
    gtk_widget_queue_draw(view);
    g_hash_table_iter_remove(&it);
    return G_SOURCE_CONTINUE;
}

#define VIDEO_EPISODE_UNKNOWN (-2)

/* the episode number, -1 if there is none, or VIDEO_EPISODE_UNKNOWN */
static int video_episode(GtkWidget* view, const char* name)
{
    int value;

    if (!video_episodes)
    {
        video_episodes = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
        video_pending = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
    }
    value = GPOINTER_TO_INT(g_hash_table_lookup(video_episodes, name));
    if (value)
        return value > 0 ? value - 1 : -1;
    if (!g_hash_table_contains(video_pending, name))
        g_hash_table_insert(video_pending, g_strdup(name), g_object_ref(view));
    if (!video_parse_id)
        video_parse_id = g_idle_add_full(G_PRIORITY_LOW, video_parse_idle, NULL, NULL);
    return VIDEO_EPISODE_UNKNOWN;
}

/* The rows and columns @layout really paints, relative to its origin. Pango's
 * ink extents can be a pixel out at small sizes, which shows. */
static gboolean video_painted_bounds(PangoLayout* layout, GdkRectangle* r)
{
    int w, h, x, y, x0, y0, x1 = -1, y1 = -1, stride;
    cairo_surface_t* mask;
    cairo_t* cr;
    const guchar* data;

    pango_layout_get_pixel_size(layout, &w, &h);
    w += 4;
    h += 4;
    mask = cairo_image_surface_create(CAIRO_FORMAT_A8, w, h);
    cr = cairo_create(mask);
    cairo_move_to(cr, 2, 2);
    pango_cairo_show_layout(cr, layout);
    cairo_destroy(cr);
    cairo_surface_flush(mask);
    data = cairo_image_surface_get_data(mask);
    stride = cairo_image_surface_get_stride(mask);
    x0 = w;
    y0 = h;
    for (y = 0; data && y < h; y++)
        for (x = 0; x < w; x++)
            if (data[y * stride + x] >= 64) /* ignore the faintest edges */
            {
                x0 = MIN(x0, x);
                x1 = MAX(x1, x);
                y0 = MIN(y0, y);
                y1 = MAX(y1, y);
            }
    cairo_surface_destroy(mask);
    if (x1 < 0)
        return FALSE;
    r->x = x0 - 2;
    r->y = y0 - 2;
    r->width = x1 - x0 + 1;
    r->height = y1 - y0 + 1;
    return TRUE;
}

/* A label once fitted and centred: finding the size and the painted pixels is
 * far too slow to redo on every repaint of every icon. */
typedef struct
{
    PangoLayout* layout; /* NULL: too small to read */
    int x, y;            /* from the box's corner to the layout's origin */
} VideoLabel;

#define VIDEO_LABELS_CACHED 1024

static void video_label_free(gpointer data)
{
    VideoLabel* label = data;

    g_clear_object(&label->layout);
    g_free(label);
}

static VideoLabel* video_label(GtkWidget* widget, const char* text,
                               int width, int height, int max)
{
    static GHashTable* labels;
    PangoContext* context = gtk_widget_get_pango_context(widget);
    char key[128];
    VideoLabel* label;
    PangoLayout* layout;
    PangoFontDescription* font;
    GdkRectangle ink = { 0, 0, 0, 0 };
    int size = MIN(height * 6 / 10, max);

    /* the serial changes with the font and the screen's text settings */
    g_snprintf(key, sizeof(key), "%p %u %d %d %d %s", (void*)context,
               pango_context_get_serial(context), width, height, max, text);
    if (!labels)
        labels = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, video_label_free);
    label = g_hash_table_lookup(labels, key);
    if (label)
        return label;
    layout = gtk_widget_create_pango_layout(widget, text);
    font = pango_font_description_copy(pango_context_get_font_description(context));
    for (; size >= 7; size--)
    {
        pango_font_description_set_absolute_size(font, size * PANGO_SCALE);
        pango_layout_set_font_description(layout, font);
        if (video_painted_bounds(layout, &ink) && ink.width <= width && ink.height <= height - 2)
            break;
    }
    pango_font_description_free(font);
    label = g_new0(VideoLabel, 1);
    if (size >= 7)
    {
        label->layout = layout;
        label->x = (width - ink.width) / 2 - ink.x;
        label->y = (height - ink.height) / 2 - ink.y;
    }
    else
        g_object_unref(layout);
    if (g_hash_table_size(labels) >= VIDEO_LABELS_CACHED)
        g_hash_table_remove_all(labels);
    g_hash_table_insert(labels, g_strdup(key), label);
    return label;
}

/* @text centred in the box, in the labels' font, as large as fits up to @max.
 * The visible glyphs are centred: the font's line also has room for
 * descenders, which digits and "MB" lack. */
static void video_band_text(GtkWidget* widget, cairo_t* cr, const char* text,
                            int x, int y, int width, int height, int max)
{
    VideoLabel* label = video_label(widget, text, width, height, max);
    GtkStyleContext* style = gtk_widget_get_style_context(widget);
    GdkRGBA color;

    if (!label->layout)
        return;
    gtk_style_context_get_color(style, gtk_style_context_get_state(style), &color);
    cairo_save(cr);
    gdk_cairo_set_source_rgba(cr, &color);
    cairo_move_to(cr, x + label->x, y + label->y);
    pango_cairo_show_layout(cr, label->layout);
    cairo_restore(cr);
}

static gboolean video_folder_is_small(GtkWidget* view)
{
    GtkTreeModel* model = NULL;
    int count;

    g_object_get(view, "model", &model, NULL);
    if (!model)
        return FALSE;
    count = gtk_tree_model_iter_n_children(model, NULL);
    g_object_unref(model);
    return count <= fm_video_labels_max;
}

/* @w x @h is the thumbnail, @side the size of its square slot */
static void video_overlay(GtkCellRenderer* cell, cairo_t* cr, GtkWidget* widget,
                          const GdkRectangle* area, int w, int h, int side)
{
    FmFileInfo* info = NULL;
    FmMimeType* mime;
    int band = (side - h) / 2, xpad, ypad, slot_x, slot_y, pic_y, below;
    gfloat xalign, yalign;

    /* 16:9 or wider (a pixel of rounding allowed); this also rules out the
     * square file type icon shown when there is no thumbnail */
    if (band <= 0 || (h - 1) * 16 > w * 9)
        return;
    g_object_get(cell, "info", &info, NULL);
    if (!info)
        return;
    mime = fm_file_info_get_mime_type(info);
    if (mime && g_str_has_prefix(fm_mime_type_get_type(mime), "video/"))
    {
        double mb = fm_file_info_get_size(info) / (fm_config->si_unit ? 1e6 : 1048576.0);
        int episode = video_episode(widget, fm_file_info_get_disp_name(info));

        /* place the slot and the picture as the renderer does */
        gtk_cell_renderer_get_alignment(cell, &xalign, &yalign);
        gtk_cell_renderer_get_padding(cell, &xpad, &ypad);
        slot_x = area->x + xpad + (int)(xalign * (area->width - side - 2 * xpad));
        slot_y = area->y + ypad + (int)(yalign * (area->height - side - 2 * ypad));
        pic_y = fm_square_icons /* padded to the slot by icon_squared() */
            ? slot_y + (side - h) / 2
            : area->y + ypad + (int)(yalign * (area->height - h - 2 * ypad));
        below = slot_y + side - (pic_y + h);

        /* The upper label is large. The lower one is kept small: at most 12px
         * up to 100px icons, 14px at 210; it sits a little under the middle,
         * where it looks centred. */
        if (episode != VIDEO_EPISODE_UNKNOWN) /* else the size could jump */
        {
            char upper[32], lower[32] = "";

            g_snprintf(lower, sizeof(lower), "%.0f MB", mb);
            if (episode >= 0)
                g_snprintf(upper, sizeof(upper), "%02d", episode);
            else
            {
                GDateTime* when = g_date_time_new_from_unix_local(fm_file_info_get_mtime(info));
                char* date = when ? g_date_time_format(when, "%Y-%m-%d") : NULL;

                g_strlcpy(upper, lower, sizeof(upper));
                g_strlcpy(lower, date ? date : "", sizeof(lower));
                g_free(date);
                if (when)
                    g_date_time_unref(when);
            }
            video_band_text(widget, cr, upper, slot_x, slot_y, side,
                            pic_y - slot_y, 48);
            if (lower[0])
                video_band_text(widget, cr, lower, slot_x,
                                pic_y + h + (below + 10) / 24, side, below,
                                12 + MAX(side - 100, 0) / 40);
        }
    }
    fm_file_info_unref(info);
}

static void icon_square_render(GtkCellRenderer* cell, cairo_t* cr, GtkWidget* widget,
                               const GdkRectangle* bg, const GdkRectangle* area,
                               GtkCellRendererState flags)
{
    GdkPixbuf *pix = NULL, *sq = NULL;
    int side = 0, pw = 0, ph = 0;
    gboolean icons = strcmp(G_OBJECT_TYPE_NAME(widget), "ExoIconView") == 0;
    /* asked first, so that a large folder costs the overlay nothing more */
    gboolean overlay = icons && fm_video_labels && video_folder_is_small(widget);

    if (overlay || (icons && fm_square_icons))
    {
        /* libfm keeps the slot size to itself; its get_size reports it */
        int x, y, h;
        GTK_CELL_RENDERER_GET_CLASS(cell)->get_size(cell, widget, NULL, &x, &y, &side, &h);
        g_object_get(cell, "pixbuf", &pix, NULL);
        if (pix)
        {
            pw = gdk_pixbuf_get_width(pix);
            ph = gdk_pixbuf_get_height(pix);
        }
        if (pix && side > 0 && fm_square_icons)
        {
            gboolean selected = (flags & GTK_CELL_RENDERER_SELECTED) != 0;
            guint rgb = fm_square_bg_auto ? icon_auto_rgb(widget, FALSE)
                                          : fm_square_bg_rgb;

            if (selected)
                rgb = icon_square_selected_rgb(cell, widget, flags, rgb);

            sq = icon_squared(pix, side, rgb, selected);
            if (selected && area->width > side)
            {
                /* Widen the selected square to the label
                 * rectangle's width, which is the cell width:
                 * paint the rectangle behind the slot, out to
                 * the label rectangle's edges, in the selection
                 * color, before the picture is drawn over it.
                 * Painted here, in the icon render, so a
                 * rubber band dirty strip repainting the icon
                 * area repaints it too; painted from the label
                 * render it was left behind by such repaints.
                 * The slot is placed in the area by the
                 * renderer's alignment and padding, as the
                 * picture itself is placed; get_size leaves
                 * the offsets unset. The rectangle's edges are
                 * the cell edges, which are the label
                 * rectangle's edges too; reaching 2px left
                 * of the cell, as the label hitbox formula
                 * suggested, put its left edge outside the
                 * label rectangle while the right edges
                 * lined up. It is painted with the clip as
                 * given, never reset: during rubber band
                 * scrolling the clip can be L-shaped, a
                 * vertical strip at the band edge plus a
                 * horizontal exposed strip, and resetting it
                 * to its extents bounding box filled the
                 * rectangle over the icon across the whole
                 * cell, while the picture was only redrawn
                 * inside the real clip, leaving the icon
                 * erased outside a narrow strip. */
                gfloat yalign;
                int xpad, ypad, slot_y;

                gtk_cell_renderer_get_alignment(cell, NULL, &yalign);
                gtk_cell_renderer_get_padding(cell, &xpad, &ypad);
                slot_y = area->y + ypad
                    + (int)(yalign * (area->height - side - 2 * ypad));
                cairo_save(cr);
                cairo_set_source_rgb(cr, ((rgb >> 16) & 0xff) / 255.0,
                                         ((rgb >> 8) & 0xff) / 255.0,
                                         (rgb & 0xff) / 255.0);
                cairo_rectangle(cr, area->x, slot_y,
                                area->width, side);
                cairo_fill(cr);
                cairo_restore(cr);
            }
        }
    }
    if (sq)
        g_object_set(cell, "pixbuf", sq, NULL);
    icon_square_render_orig(cell, cr, widget, bg, area, flags);
    if (overlay && pw > 0 && side > 0)
        video_overlay(cell, cr, widget, area, pw, ph, side);
    if (sq)
        g_object_set(cell, "pixbuf", pix, NULL);
    if (pix)
        g_object_unref(pix);
}

static void icon_square_install_hook(void)
{
    GtkCellRendererClass* klass;

    if (icon_square_render_orig)
        return;
    klass = g_type_class_ref(fm_cell_renderer_pixbuf_get_type()); /* kept for good */
    icon_square_render_orig = klass->render;
    klass->render = icon_square_render;
}

/* ---- no popup with the file name on hover ----
 *
 * libfm's text renderer sets the name of the hovered file as the tooltip of
 * the whole view each time it draws it. The tooltip is refused here, before
 * GTK's own handler can show that text. */
static gboolean on_view_query_tooltip(GtkWidget* view, gint x, gint y, gboolean keyboard,
                                      GtkTooltip* tooltip, gpointer user_data)
{
    g_signal_stop_emission_by_name(view, "query-tooltip");
    return FALSE;
}

/* once per inner view; libfm makes a new one on view mode changes */
static void view_tooltip_block(FmTabPage* page)
{
    GtkWidget* inner = page->folder_view && GTK_IS_BIN(page->folder_view)
        ? gtk_bin_get_child(GTK_BIN(page->folder_view)) : NULL;

    if (inner && GTK_IS_VIEWPORT(inner))
        inner = gtk_bin_get_child(GTK_BIN(inner));
    if (inner && !g_signal_handler_find(inner, G_SIGNAL_MATCH_FUNC, 0, 0, NULL,
                                        (gpointer)on_view_query_tooltip, NULL))
        g_signal_connect(inner, "query-tooltip", G_CALLBACK(on_view_query_tooltip), NULL);
}

/* everything that is set on the label renderers of the file view; called after each
 * change of the view, its model, its zoom or its columns */
static void view_labels_update(FmTabPage* page)
{
    search_strip_update(page); /* empty strip left of the search results */
    view_tooltip_block(page);
    view_spacing_apply(page);
    view_font_apply(page);
    name_trunc_update(page);
    side_pane_labels_update(page); /* folder marks in the side pane; a no-op once hooked */
}

/* Rebuild the view: switch to another mode and back, so that the view (with
 * its icon renderer) is created anew with the wanted size. */
static void zoom_regenerate(FmTabPage* page, FmStandardViewMode mode, guint size)
{
    FmStandardView* sv = FM_STANDARD_VIEW(page->folder_view);
    FmStandardViewMode tmp = (mode == FM_FV_LIST_VIEW) ? FM_FV_COMPACT_VIEW : FM_FV_LIST_VIEW;
    guint saved = zoom_global_get(mode);
    guint saved_tmp = zoom_global_get(tmp);
    FmFolderModel* model;
#if FM_CHECK_VERSION(1, 2, 0)
    GSList *cols, *l, *col_list = NULL;
    FmFolderViewColumnInfo* infos;
    guint n, i;

    /* the list view's columns would be reset by the mode switch */
    cols = fm_folder_view_get_columns(page->folder_view);
    n = g_slist_length(cols);
    infos = g_new(FmFolderViewColumnInfo, n + 1);
    for (i = 0, l = cols; l; i++, l = l->next)
    {
        infos[i] = *(FmFolderViewColumnInfo*)l->data;
        col_list = g_slist_append(col_list, &infos[i]);
    }
    g_slist_free(cols);
#endif

    gint64 tm0 = g_get_monotonic_time(), tm1, tm2, tm3, tm4;

    g_debug("zoom: rebuilding the view, icon size %u (global value %u)", size, saved);
    g_object_set_data(G_OBJECT(page), THUMB_BATCH_KEY, NULL);
    zoom_global_set(mode, size);   /* read by the view while it is created */
    /* The temporary mode gets the same size. Otherwise the model sees its icon
     * size change (list and compact use the small size, not the big or the
     * thumbnail one) and libfm throws away and reloads every thumbnail, twice. */
    zoom_global_set(tmp, size);
    fm_standard_view_set_mode(sv, tmp);
    tm1 = g_get_monotonic_time();
    fm_standard_view_set_mode(sv, mode);
    tm2 = g_get_monotonic_time();
    DND_LOG("zoom: temp mode %d took %.0f ms, back to mode %d took %.0f ms",
            (int)tmp, (tm1 - tm0) / 1000.0, (int)mode, (tm2 - tm1) / 1000.0);
    zoom_global_set(tmp, saved_tmp);
    zoom_global_set(mode, saved);  /* back, and the other views are not told */

#if FM_CHECK_VERSION(1, 2, 0)
    if (n > 0)
    {
        g_signal_handlers_block_by_func(page->folder_view, on_folder_view_columns_changed, page);
        fm_folder_view_set_columns(page->folder_view, col_list);
        g_signal_handlers_unblock_by_func(page->folder_view, on_folder_view_columns_changed, page);
    }
    g_slist_free(col_list);
    g_free(infos);
#endif
    model = fm_folder_view_get_model(page->folder_view);
    if (model)
        fm_folder_model_set_icon_size(model, size);
    g_object_set_data(G_OBJECT(page), ZOOM_APPLIED_KEY, GUINT_TO_POINTER(size));
    g_object_set_data(G_OBJECT(page), ZOOM_MODE_KEY, GINT_TO_POINTER((gint)mode + 1));
    tm3 = g_get_monotonic_time();
    labels_for_new_view = TRUE;
    view_labels_update(page); /* before thumb_batch_start(): the row updates must reach the view */
    labels_for_new_view = FALSE;
    tm4 = g_get_monotonic_time();
    thumb_batch_start(page);
    veil_touch(page); /* startup veil: the view was rebuilt, wait for it to settle */
    DND_LOG("zoom: columns+icon size %.0f ms, labels %.0f ms, thumb batch+veil %.0f ms",
            (tm3 - tm2) / 1000.0, (tm4 - tm3) / 1000.0, (g_get_monotonic_time() - tm4) / 1000.0);
}

/* Make the view show its folder with the size it should have. Cheap if it
 * already does; called when a folder was loaded, the view mode was changed and
 * after a size or per-folder settings change. */
void fm_tab_page_zoom_refresh(FmTabPage* page)
{
    FmStandardViewMode mode;
    guint desired, applied;
    gpointer stored_mode;

    if (!page->folder_view || !FM_IS_STANDARD_VIEW(page->folder_view))
        return;
    mode = fm_standard_view_get_mode(FM_STANDARD_VIEW(page->folder_view));
    if (zoom_global_get(mode) == 0)
    {
        view_labels_update(page);
        return;
    }
    stored_mode = g_object_get_data(G_OBJECT(page), ZOOM_MODE_KEY);
    if (!stored_mode || GPOINTER_TO_INT(stored_mode) - 1 != (gint)mode)
        applied = zoom_global_get(mode); /* first time, or the mode was changed: built with the global size */
    else
        applied = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(page), ZOOM_APPLIED_KEY));
    g_object_set_data(G_OBJECT(page), ZOOM_APPLIED_KEY, GUINT_TO_POINTER(applied));
    g_object_set_data(G_OBJECT(page), ZOOM_MODE_KEY, GINT_TO_POINTER((gint)mode + 1));

    desired = zoom_desired(page, mode);
    g_debug("zoom: view built with %u, wanted %u", applied, desired);
    if (desired != 0 && desired != applied)
        zoom_regenerate(page, mode, desired);
    view_labels_update(page);
}

/* the size the page shows (or is about to show) its folder with */
guint fm_tab_page_get_zoom_size(FmTabPage* page)
{
    if (!page->folder_view || !FM_IS_STANDARD_VIEW(page->folder_view))
        return 0;
    return zoom_desired(page, fm_standard_view_get_mode(FM_STANDARD_VIEW(page->folder_view)));
}

/* set the size for this folder if its settings are preserved, else for all */
void fm_tab_page_set_zoom_size(FmTabPage* page, guint size)
{
    FmStandardViewMode mode;

    if (!page->folder_view || !FM_IS_STANDARD_VIEW(page->folder_view))
        return;
    mode = fm_standard_view_get_mode(FM_STANDARD_VIEW(page->folder_view));
#if FM_CHECK_VERSION(1, 2, 0)
    if (page->own_config && zoom_folder_set(fm_tab_page_get_cwd(page), size))
        ;
    else
#endif
        zoom_window_set(page, mode, size);
    fm_tab_page_zoom_refresh(page);
}

/* the settings of this folder were just preserved: keep the size in use, too */
void fm_tab_page_preserve_zoom(FmTabPage* page)
{
#if FM_CHECK_VERSION(1, 2, 0)
    guint size = fm_tab_page_get_zoom_size(page);

    if (size > 0)
        zoom_folder_set(fm_tab_page_get_cwd(page), size);
#endif
}

/* new model: create it with the wanted size, too */
static void zoom_set_model(FmTabPage* page, FmFolderView* fv, FmFolderModel* model)
{
    FmStandardViewMode mode = FM_STANDARD_VIEW(fv) ? fm_standard_view_get_mode(FM_STANDARD_VIEW(fv)) : FM_FV_LIST_VIEW;
    guint desired = zoom_desired(page, mode), saved = zoom_global_get(mode);
    gboolean changed = desired != 0 && desired != saved;

    if (changed)
        zoom_global_set(mode, desired);
    view_labels_update(page); /* decided before the rows arrive: no relayout needed */
    fm_folder_view_set_model(fv, model);
    if (changed)
        zoom_global_set(mode, saved);
    if (desired != 0)
        fm_folder_model_set_icon_size(model, desired);
}

/* Set the view mode with the wanted icon size already in the global config, so
 * that the view is built with it and no rebuild is needed afterwards. */
static void zoom_set_mode(FmTabPage* page, FmStandardViewMode mode)
{
    FmStandardView* sv = FM_STANDARD_VIEW(page->folder_view);
    guint want, saved;
    gboolean prime;

    if (fm_standard_view_get_mode(sv) == mode) /* nothing is rebuilt: leave the bookkeeping alone */
        return;
    want = zoom_desired(page, mode);
    saved = zoom_global_get(mode);
    prime = want != 0 && want != saved;
    if (prime)
        zoom_global_set(mode, want);
    fm_standard_view_set_mode(sv, mode);
    if (prime)
        zoom_global_set(mode, saved);
    if (want != 0)
    {
        FmFolderModel* model = fm_folder_view_get_model(page->folder_view);

        if (model)
            fm_folder_model_set_icon_size(model, want);
        g_object_set_data(G_OBJECT(page), ZOOM_APPLIED_KEY, GUINT_TO_POINTER(want));
        g_object_set_data(G_OBJECT(page), ZOOM_MODE_KEY, GINT_TO_POINTER((gint)mode + 1));
    }
}

static gboolean update_scroll(gpointer data)
{
    FmTabPage* page = data;
    GtkScrolledWindow* scroll;
#if !FM_CHECK_VERSION(1, 0, 2)
    const FmNavHistoryItem* item;
#endif

    if (g_source_is_destroyed(g_main_current_source()))
        return FALSE;
    fm_tab_page_zoom_refresh(page);
    thumb_batch_start(page);
    scroll = GTK_SCROLLED_WINDOW(page->folder_view);
#if !FM_CHECK_VERSION(1, 0, 2)
    item = fm_nav_history_get_cur(page->nav_history);
    /* scroll to recorded position */
    gtk_adjustment_set_value(gtk_scrolled_window_get_vadjustment(scroll), item->scroll_pos);
#else
    gtk_adjustment_set_value(gtk_scrolled_window_get_vadjustment(scroll),
                             fm_nav_history_get_scroll_pos(page->nav_history));
#endif
#if FM_CHECK_VERSION(1, 2, 0)
    if (page->want_focus)
    {
        fm_folder_view_select_file_path(page->folder_view, page->want_focus);
        fm_folder_view_scroll_to_path(page->folder_view, page->want_focus, TRUE);
        fm_path_unref(page->want_focus);
        page->want_focus = NULL;
    }
    /* View > Marking of the selected file > Show marks.conf: main-win.c leaves
       the file to select on the page, it is selected once its folder is shown */
    {
        FmPath* sel = g_object_steal_data(G_OBJECT(page), "fm-select-after-load");

        if (sel)
        {
            fm_folder_view_select_file_path(page->folder_view, sel);
            fm_folder_view_scroll_to_path(page->folder_view, sel, TRUE);
            fm_path_unref(sel);
        }
    }
#endif
    page->update_scroll_id = 0;
    veil_touch(page); /* startup veil: the final layout is done, count down from here */
    return FALSE;
}

#if GTK_CHECK_VERSION(3, 0, 0)
/* ---- show what was pasted ----
 *
 * A Paste is noted by cut_action_hook(). The copy or move job that follows is
 * tagged when libfm has prepared it, with the names the target folder has at
 * that moment. When the job is finished, the pasted items are found by comparing:
 * this also finds those that got another name ("a(1).txt", or one typed in the
 * "file exists" dialog). Then the tab that pasted goes to the target folder, if
 * it is not there, selects them and scrolls to the topmost one. A tab that was
 * taken elsewhere while the job ran is left alone. */
#define PASTE_JOB_KEY "fm-paste-job"
/* libfm reports a job only after it has measured everything to copy, which can
 * take long; so a Paste is matched with its job by the files, not by time. This
 * limit is only for a Paste whose files are not known (e.g. copied on the
 * desktop). */
#define PASTE_UNKNOWN_MAX (600 * G_USEC_PER_SEC)
#define PASTE_NOTES_KEPT 8
#define REVEAL_TICK_MS 15 /* about a frame: the selection should not lag behind */
#define REVEAL_RELOAD_TICK 100 /* a file still unknown to the folder: reload it once */
#define REVEAL_GIVE_UP_TICK 270 /* select what there is (the rest may be hidden or filtered) */

gboolean fm_undo_is_drop_list(FmPathList* files); /* undo.c */

typedef struct
{
    FmTabPage* page;    /* weak pointer */
    FmPath* from;       /* the folder the page showed when Paste was chosen */
    GHashTable* before; /* name -> stamp, of the target folder; NULL: not listed */
    /* after the job */
    FmPath* dest;
    GPtrArray* files;   /* FmPath*, what to select */
    guint ticks;
    gboolean arrived, reloaded;
} PasteReveal;

typedef struct
{
    FmTabPage* page;   /* weak pointer */
    FmPath* from;      /* the folder it showed */
    GHashTable* files; /* what was on the clipboard, like cut_paths; NULL: not known */
    gint64 time;
} PasteNote;

static GList* paste_notes = NULL; /* PasteNote*, newest first: pastes still waiting for their job */

static void paste_note_free(PasteNote* p)
{
    if (p->page)
        g_object_remove_weak_pointer(G_OBJECT(p->page), (gpointer*)&p->page);
    fm_path_unref(p->from);
    if (p->files)
        g_hash_table_destroy(p->files);
    g_free(p);
}

static void paste_note(FmTabPage* page)
{
    FmPath* from = page ? fm_tab_page_get_cwd(page) : NULL;
    PasteNote* p;
    GList* old;

    if (!from)
        return;
    /* one "Paste" activates two actions of that name: keep one note */
    if (paste_notes && (p = paste_notes->data)->page == page && fm_path_equal(p->from, from)
        && g_get_monotonic_time() - p->time < G_USEC_PER_SEC / 10)
        return;
    p = g_new0(PasteNote, 1);
    p->page = page;
    g_object_add_weak_pointer(G_OBJECT(page), (gpointer*)&p->page);
    p->from = fm_path_ref(from);
    p->time = g_get_monotonic_time();
    if (cut_paths) /* a copy of it: a cut is forgotten right after this */
    {
        GHashTableIter it;
        gpointer path;

        p->files = g_hash_table_new_full((GHashFunc)fm_path_hash, (GEqualFunc)fm_path_equal,
                                         (GDestroyNotify)fm_path_unref, NULL);
        g_hash_table_iter_init(&it, cut_paths);
        while (g_hash_table_iter_next(&it, &path, NULL))
            g_hash_table_add(p->files, fm_path_ref(path));
    }
    paste_notes = g_list_prepend(paste_notes, p);
    if ((old = g_list_nth(paste_notes, PASTE_NOTES_KEPT)))
    {
        paste_note_free(old->data);
        paste_notes = g_list_delete_link(paste_notes, old);
    }
}

/* the note of the Paste that started @job, taken off the list; NULL if none */
static PasteNote* paste_note_take(FmFileOpsJob* job)
{
    FmPath* parent = fm_path_get_parent(job->dest);
    GList *n, *l;

    for (n = paste_notes; n; n = n->next)
    {
        PasteNote* p = n->data;

        /* into the shown folder, or into a folder in it */
        if (!p->page || !(fm_path_equal(job->dest, p->from) || (parent && fm_path_equal(parent, p->from))))
            continue;
        if (p->files)
        {
            for (l = fm_path_list_peek_head_link(job->srcs); l; l = l->next)
                if (!g_hash_table_contains(p->files, l->data))
                    break;
            if (l)
                continue;
        }
        else if (g_get_monotonic_time() - p->time > PASTE_UNKNOWN_MAX)
            continue;
        paste_notes = g_list_delete_link(paste_notes, n);
        return p;
    }
    return NULL;
}

static void paste_reveal_free(gpointer data)
{
    PasteReveal* r = data;

    if (r->page)
        g_object_remove_weak_pointer(G_OBJECT(r->page), (gpointer*)&r->page);
    fm_path_unref(r->from);
    if (r->dest)
        fm_path_unref(r->dest);
    if (r->before)
        g_hash_table_destroy(r->before);
    if (r->files)
        g_ptr_array_free(r->files, TRUE);
    g_free(r);
}

/* name -> a string that changes when the item is written or replaced. Local
 * folders only: listing a remote one here would freeze the window. */
static GHashTable* paste_list_folder(FmPath* dir)
{
    GFile* gf = fm_path_to_gfile(dir);
    GFileEnumerator* en = NULL;
    GHashTable* names = NULL;
    GFileInfo* gi;

    if (g_file_is_native(gf))
        en = g_file_enumerate_children(gf, "standard::name,standard::size,unix::inode,"
                                       "time::changed,time::changed-usec,time::changed-nsec",
                                       G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
    if (en)
    {
        names = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
        while ((gi = g_file_enumerator_next_file(en, NULL, NULL)))
        {
            g_hash_table_replace(names, g_strdup(g_file_info_get_name(gi)),
                g_strdup_printf("%" G_GUINT64_FORMAT ":%" G_GUINT64_FORMAT ".%u.%u:%" G_GOFFSET_FORMAT,
                    g_file_info_get_attribute_uint64(gi, "unix::inode"),
                    g_file_info_get_attribute_uint64(gi, "time::changed"),
                    g_file_info_get_attribute_uint32(gi, "time::changed-usec"),
                    g_file_info_get_attribute_uint32(gi, "time::changed-nsec"),
                    g_file_info_get_size(gi)));
            g_object_unref(gi);
        }
        g_object_unref(en);
    }
    g_object_unref(gf);
    return names;
}

/* the items of the target folder that the finished @job put there */
static GPtrArray* paste_find_results(FmFileOpsJob* job, GHashTable* before)
{
    GPtrArray* found = g_ptr_array_new_with_free_func((GDestroyNotify)fm_path_unref);
    GHashTable* after = before ? paste_list_folder(job->dest) : NULL;
    GHashTable* taken = g_hash_table_new(g_str_hash, g_str_equal);
    GList *l, *left = NULL;
    GHashTableIter it;
    gpointer name, stamp;
    guint unmatched;

    for (l = fm_path_list_peek_head_link(job->srcs); l; l = l->next)
    {
        FmPath* src = l->data;
        const char* base = fm_path_get_basename(src);
        FmPath* parent = fm_path_get_parent(src);
        /* moved onto itself: nothing changes, but it is what was pasted */
        gboolean in_place = job->type == FM_FILE_OP_MOVE && parent && fm_path_equal(parent, job->dest);
        const char* now = after ? g_hash_table_lookup(after, base) : NULL;

        if (!after) /* not listed: the names of the sources are the best guess */
            g_ptr_array_add(found, fm_path_new_child(job->dest, base));
        else if (now && !g_hash_table_contains(taken, base)
                 && (in_place || g_strcmp0(now, g_hash_table_lookup(before, base)) != 0))
        {
            g_hash_table_add(taken, (gpointer)base);
            g_ptr_array_add(found, fm_path_new_child(job->dest, base));
        }
        else
            left = g_list_prepend(left, src);
    }
    /* renamed on the way: names that were not there before */
    unmatched = g_list_length(left);
    if (after)
    {
        g_hash_table_iter_init(&it, after);
        while (unmatched > 0 && g_hash_table_iter_next(&it, &name, &stamp))
            if (!g_hash_table_contains(before, name) && !g_hash_table_contains(taken, name))
            {
                g_ptr_array_add(found, fm_path_new_child(job->dest, name));
                unmatched--;
            }
        /* a folder merged into one of the same name need not change it */
        for (l = left; l && unmatched > 0 && !fm_job_is_cancelled(FM_JOB(job)); l = l->next)
        {
            const char* base = fm_path_get_basename(l->data);
            FmPath* child = fm_path_new_child(job->dest, base);
            GFile* gf = fm_path_to_gfile(child);

            if (!fm_path_equal(child, l->data)
                && g_file_query_file_type(gf, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL) == G_FILE_TYPE_DIRECTORY)
            {
                g_ptr_array_add(found, fm_path_ref(child));
                unmatched--;
            }
            g_object_unref(gf);
            fm_path_unref(child);
        }
        g_hash_table_destroy(after);
    }
    g_list_free(left);
    g_hash_table_destroy(taken);
    return found;
}

/* select those of r->files that the view has and scroll to the first of them in
 * view order; FALSE and nothing done if some are missing, unless @partial */
static gboolean paste_select(PasteReveal* r, gboolean partial)
{
    FmFolderView* fv = r->page->folder_view;
    GtkTreeModel* model = GTK_TREE_MODEL(fm_folder_view_get_model(fv));
    GHashTable* wanted = g_hash_table_new((GHashFunc)fm_path_hash, (GEqualFunc)fm_path_equal);
    GPtrArray* shown = g_ptr_array_new(); /* in view order */
    GtkTreeIter it;
    gboolean valid, done;
    guint i;

    for (i = 0; i < r->files->len; i++)
        g_hash_table_add(wanted, g_ptr_array_index(r->files, i));
    for (valid = gtk_tree_model_get_iter_first(model, &it); valid; valid = gtk_tree_model_iter_next(model, &it))
    {
        FmFileInfo* fi = NULL;

        gtk_tree_model_get(model, &it, FM_FOLDER_MODEL_COL_INFO, &fi, -1);
        if (fi && g_hash_table_contains(wanted, fm_file_info_get_path(fi)))
            g_ptr_array_add(shown, fm_file_info_get_path(fi));
    }
    done = partial || shown->len >= g_hash_table_size(wanted);
    if (done && shown->len > 0)
    {
        fm_folder_view_unselect_all(fv);
        /* first: in the list view moving the cursor drops the rest of the selection */
        fm_folder_view_scroll_to_path(fv, g_ptr_array_index(shown, 0), TRUE);
        for (i = 0; i < shown->len; i++)
            fm_folder_view_select_file_path(fv, g_ptr_array_index(shown, i));
    }
    g_ptr_array_free(shown, TRUE);
    g_hash_table_destroy(wanted);
    return done;
}

static gboolean paste_reveal_tick(gpointer data)
{
    PasteReveal* r = data;
    FmPath* cwd = r->page ? fm_tab_page_get_cwd(r->page) : NULL;
    FmFolder* folder;
    guint i;

    if (!cwd)
        return FALSE;
    if (!r->arrived)
    {
        if (!fm_path_equal(cwd, r->dest))
        {
            if (!fm_path_equal(cwd, r->from))
                return FALSE; /* the user went somewhere else meanwhile */
            fm_tab_page_chdir(r->page, r->dest); /* pasted into another folder */
            r->arrived = TRUE;
            return TRUE; /* let the folder start loading */
        }
        r->arrived = TRUE; /* already there: go on at once */
    }
    if (!fm_path_equal(cwd, r->dest))
        return FALSE;
    folder = r->page->folder;
    /* also wait for update_scroll(), it would move the view back */
    if (!folder || !fm_folder_is_loaded(folder) || r->page->update_scroll_id
        || !r->page->folder_view || !fm_folder_view_get_model(r->page->folder_view))
        return TRUE;
    r->ticks++;
    if (paste_select(r, r->ticks >= REVEAL_GIVE_UP_TICK))
        return FALSE;
    if (r->ticks == REVEAL_RELOAD_TICK && !r->reloaded)
        for (i = 0; i < r->files->len; i++)
            if (!fm_folder_get_file_by_name(folder, fm_path_get_basename(g_ptr_array_index(r->files, i))))
            {
                r->reloaded = TRUE; /* a folder without change notices */
                fm_folder_reload(folder);
                break;
            }
    return TRUE;
}

static gboolean paste_job_prepared(GSignalInvocationHint* hint, guint n, const GValue* pv, gpointer data)
{
    GObject* obj = n > 0 ? g_value_get_object(&pv[0]) : NULL;
    FmFileOpsJob* job;
    PasteNote* p;
    PasteReveal* r;

    if (!obj || !FM_IS_FILE_OPS_JOB(obj) || !paste_notes)
        return TRUE;
    job = FM_FILE_OPS_JOB(obj);
    if ((job->type != FM_FILE_OP_COPY && job->type != FM_FILE_OP_MOVE) || !job->dest || !job->srcs
        || fm_undo_is_drop_list(job->srcs) || !(p = paste_note_take(job)))
        return TRUE;
    r = g_new0(PasteReveal, 1);
    r->page = p->page;
    g_object_add_weak_pointer(G_OBJECT(r->page), (gpointer*)&r->page);
    r->from = fm_path_ref(p->from);
    r->before = paste_list_folder(job->dest);
    g_object_set_data_full(obj, PASTE_JOB_KEY, r, paste_reveal_free);
    paste_note_free(p);
    return TRUE;
}

static gboolean paste_job_finished(GSignalInvocationHint* hint, guint n, const GValue* pv, gpointer data)
{
    GObject* obj = n > 0 ? g_value_get_object(&pv[0]) : NULL;
    PasteReveal* r = obj ? g_object_steal_data(obj, PASTE_JOB_KEY) : NULL;
    FmFileOpsJob* job;

    if (!r)
        return TRUE;
    job = FM_FILE_OPS_JOB(obj);
    r->files = paste_find_results(job, r->before);
    r->dest = fm_path_ref(job->dest);
    if (r->files->len == 0 || !r->page) /* e.g. cancelled or all skipped */
        paste_reveal_free(r);
    else
        g_timeout_add_full(G_PRIORITY_DEFAULT, REVEAL_TICK_MS, paste_reveal_tick, r, paste_reveal_free);
    return TRUE;
}

static void paste_reveal_install(void)
{
    guint id;

    g_type_class_ref(fm_file_ops_job_get_type()); /* the signals exist from now on */
    id = g_signal_lookup("prepared", fm_file_ops_job_get_type());
    if (id)
        g_signal_add_emission_hook(id, 0, paste_job_prepared, NULL, NULL);
    id = g_signal_lookup("finished", FM_TYPE_JOB);
    if (id)
        g_signal_add_emission_hook(id, 0, paste_job_finished, NULL, NULL);
}
#endif

static void on_folder_finish_loading(FmFolder* folder, FmTabPage* page)
{
    FmFolderView* fv = page->folder_view;

    veil_schedule_lift(page); /* no-op unless this is the first tab of the process */

    /* Note: most of the time, we delay the creation of the 
     * folder model and do it after the whole folder is loaded.
     * That is because adding rows into model is much faster when no handlers
     * are connected to its signals. So we detach the model from folder view
     * and create the model again when it's fully loaded. 
     * This optimization, however, is not used for FmFolder objects
     * with incremental loading (search://) */
    if(fm_folder_view_get_model(fv) == NULL)
    {
        /* create a model for the folder and set it to the view */
        FmFolderModel* model = fm_folder_model_new(folder, page->show_hidden);
        zoom_set_model(page, fv, model);
#if FM_CHECK_VERSION(1, 0, 2)
        if (page->filter_pattern)
        {
            fm_folder_model_add_filter(model, fm_tab_page_path_filter, page);
            fm_folder_model_apply_filters(model);
        }
        /* since 1.0.2 sorting should be applied on model instead of view */
        fm_folder_model_set_sort(model, page->sort_by, page->sort_type);
#endif
        g_object_unref(model);
    }
    fm_folder_query_filesystem_info(folder); /* FIXME: is this needed? */

    // fm_path_entry_set_path(entry, path);
    /* delaying scrolling since drawing folder view is delayed */
    if (page->update_scroll_id)
        g_source_remove(page->update_scroll_id);
    page->update_scroll_id = gdk_threads_add_timeout(50, update_scroll, page);

    /* update status bar */
    /* update status text */
    g_free(page->status_text[FM_STATUS_TEXT_NORMAL]);
    page->status_text[FM_STATUS_TEXT_NORMAL] = format_status_text(page);
    g_signal_emit(page, signals[STATUS], 0,
                  (guint)FM_STATUS_TEXT_NORMAL,
                  page->status_text[FM_STATUS_TEXT_NORMAL]);

    _tab_unset_busy_cursor(page);
    /* g_debug("finish-loading"); */
    g_signal_emit(page, signals[LOADED], 0);
}

/* ---- unmounting/ejecting from the side pane ----
 * That should not close the window either, whatever close_on_unmount says:
 * a view showing the unmounted folder moves to the fixed new tab location
 * (Preferences > General) instead. Unmounting done elsewhere keeps the
 * Preferences setting, so we have to know who asked. libfm does the
 * unmounting itself (its Unmount/Eject actions in the side pane menu) and
 * FmFolder only reports afterwards that the folder was unmounted, so those
 * actions are hooked below (in _update_sidepane_popup() and directly on
 * the places view) and leave a note
 * here: which mount, and when. The note is kept for a while, so that every
 * tab/window viewing that mount can use it and a slow unmount (busy dialog,
 * flushing writes) still counts; if the unmount fails, it just expires. */
extern gboolean fm_fixed_new_tab; /* app-config.c: Preferences > General */
extern char* fm_new_tab_location;

struct SideUnmount
{
    FmPath* path; /* mount asked to unmount/eject in the side pane */
    gint64 time;
};
static GList* side_unmounts = NULL; /* struct SideUnmount*, a list: two drives can go at once */

static void side_unmounts_prune(void)
{
    gint64 now = g_get_monotonic_time();
    GList* l = side_unmounts;

    while (l)
    {
        struct SideUnmount* note = l->data;
        GList* next = l->next;

        if (now - note->time >= 120 * G_USEC_PER_SEC)
        {
            fm_path_unref(note->path);
            g_free(note);
            side_unmounts = g_list_delete_link(side_unmounts, l);
        }
        l = next;
    }
}

static void side_unmount_note(FmPath* path)
{
    GList* l;

    if (!path)
        return;
    side_unmounts_prune();
    for (l = side_unmounts; l; l = l->next)
    {
        struct SideUnmount* note = l->data;

        if (fm_path_equal(note->path, path))
        {
            note->time = g_get_monotonic_time();
            return;
        }
    }
    {
        struct SideUnmount* note = g_new(struct SideUnmount, 1);

        note->path = fm_path_ref(path);
        note->time = g_get_monotonic_time();
        side_unmounts = g_list_prepend(side_unmounts, note);
    }
}

static void on_side_unmount_activate(GtkAction* act, gpointer unused)
{
    side_unmount_note(g_object_get_data(G_OBJECT(act), "fm-side-unmount-path"));
}

/* libfm's Unmount/Eject handler was connected before ours, so it runs
 * first, and the unmount can complete inside it (a busy dialog, flushing
 * writes), destroying the page before our handler leaves the note. An
 * emission hook runs before any handler, so the note is left there too;
 * the handler above only refreshes it. */
static gboolean side_unmount_activate_hook(GSignalInvocationHint* hint,
                                           guint n_param_values,
                                           const GValue* param_values,
                                           gpointer unused)
{
    GtkAction* act;

    (void)hint;
    if (n_param_values < 1)
        return TRUE;
    act = g_value_get_object(&param_values[0]);
    if (act && GTK_IS_ACTION(act))
        side_unmount_note(g_object_get_data(G_OBJECT(act),
                                            "fm-side-unmount-path"));
    return TRUE;
}

/* note libfm's Unmount/Eject in this menu, if they are there and not
 * already noted through the other popup path; the action group is made
 * fresh for every popup, so nothing piles up */
static void side_unmount_hook_actions(GtkActionGroup* act_grp, FmPath* path)
{
    static const char* const names[] = { "Unmount", "Eject" };
    static gboolean hook_installed = FALSE;
    guint i;

    if (!act_grp || !path)
        return;
    if (!hook_installed)
    {
        hook_installed = TRUE;
        g_signal_add_emission_hook(g_signal_lookup("activate", GTK_TYPE_ACTION),
                                   0, side_unmount_activate_hook, NULL, NULL);
    }
    for (i = 0; i < G_N_ELEMENTS(names); i++)
    {
        GtkAction* act = gtk_action_group_get_action(act_grp, names[i]);

        if (act && !g_object_get_data(G_OBJECT(act), "fm-side-unmount-path"))
        {
            g_object_set_data_full(G_OBJECT(act), "fm-side-unmount-path",
                                   fm_path_ref(path),
                                   (GDestroyNotify)fm_path_unref);
            g_signal_connect(act, "activate",
                             G_CALLBACK(on_side_unmount_activate), NULL);
        }
    }
}

/* the mount root of a places item, as a new reference. From the mount
 * itself, not the item's file info, which can still be empty for a
 * volume (it is filled in by an async job). */
static FmPath* side_unmount_item_path(FmPlacesItem* item)
{
    GMount* mnt = NULL;
    FmPath* path = NULL;

    if (!item)
        return NULL;
    if (fm_places_item_get_type(item) == FM_PLACES_ITEM_MOUNT)
        mnt = fm_places_item_get_mount(item);
    else if (fm_places_item_get_type(item) == FM_PLACES_ITEM_VOLUME)
    {
        GVolume* vol = fm_places_item_get_volume(item);

        if (vol)
        {
            mnt = g_volume_get_mount(vol);
            g_object_unref(vol);
        }
    }
    if (mnt)
    {
        GFile* root = g_mount_get_root(mnt);

        if (root)
        {
            path = fm_path_new_for_gfile(root);
            g_object_unref(root);
        }
        g_object_unref(mnt);
    }
    if (!path && fm_places_item_get_path(item))
        path = fm_path_ref(fm_places_item_get_path(item));
    return path;
}

/* the selected row of the places view: the row the menu is for */
static FmPath* side_unmount_selected_path(GtkTreeView* view)
{
    GtkTreeModel* model;
    GtkTreeIter it;
    FmPlacesItem* item = NULL;

    if (!view
        || !gtk_tree_selection_get_selected(gtk_tree_view_get_selection(view),
                                            &model, &it)
        || !FM_IS_PLACES_MODEL(model))
        return NULL;
    gtk_tree_model_get(model, &it, FM_PLACES_MODEL_COL_INFO, &item, -1);
    return side_unmount_item_path(item);
}

static void side_unmount_find_places_view(GtkWidget* w, gpointer data)
{
    GtkWidget** found = data;

    if (*found)
        return;
    if (GTK_IS_TREE_VIEW(w))
    {
        GtkTreeModel* model = gtk_tree_view_get_model(GTK_TREE_VIEW(w));

        if (model && FM_IS_PLACES_MODEL(model))
            *found = w;
        return;
    }
    if (GTK_IS_CONTAINER(w))
        gtk_container_forall(GTK_CONTAINER(w),
                             side_unmount_find_places_view, data);
}

static FmPath* side_unmount_pane_path(FmSidePane* sp)
{
    GtkWidget* found = NULL;

    if (sp)
        side_unmount_find_places_view(GTK_WIDGET(sp), &found);
    return found ? side_unmount_selected_path(GTK_TREE_VIEW(found)) : NULL;
}

/* "item-popup" of the places view, connected in side_pane_labels_update() */
static void on_side_places_item_popup(GtkTreeView* view, GtkUIManager* ui,
                                      GtkActionGroup* act_grp, FmFileInfo* fi,
                                      FmTabPage* page)
{
    FmPath* owned = side_unmount_selected_path(view);
    FmPath* path = owned ? owned : (fi ? fm_file_info_get_path(fi) : NULL);

    (void)ui;
    (void)page;
    side_unmount_hook_actions(act_grp, path);
    if (owned)
        fm_path_unref(owned);
}

/* the mount that is going away, if its unmount was asked for in the side
 * pane; not a new reference */
static FmPath* folder_unmount_from_side_pane(FmFolder* folder)
{
    FmPath* path = fm_folder_get_path(folder);
    GList* l;

    if (!path)
        return NULL;
    side_unmounts_prune();
    for (l = side_unmounts; l; l = l->next)
    {
        struct SideUnmount* note = l->data;

        if (fm_path_equal(path, note->path) ||
            fm_path_has_prefix(path, note->path))
            return note->path;
    }
    return NULL;
}

/* The fixed new tab location as a path (new reference), resolved the way
 * on_new_tab() in main-win.c resolves it: ~/ expanded, a location that is
 * gone falls back to home, URIs taken as they are. NULL when fixed new tab
 * locations are off, or when the location is on the mount that is going
 * away. */
static FmPath* fixed_new_tab_path(FmPath* going_away)
{
    const char* loc = fm_new_tab_location;
    FmPath* path = NULL;

    if (!fm_fixed_new_tab)
        return NULL;
    if (loc && loc[0] && strcmp(loc, "~") != 0)
    {
        char* expanded = g_str_has_prefix(loc, "~/")
            ? g_build_filename(fm_get_home_dir(), loc + 2, NULL)
            : g_strdup(loc);

        if (expanded[0] != '/' || g_file_test(expanded, G_FILE_TEST_IS_DIR))
            path = fm_path_new_for_str(expanded);
        g_free(expanded);
    }
    if (!path)
        path = fm_path_ref(fm_path_get_home());
    if (going_away &&
        (fm_path_equal(path, going_away) ||
         fm_path_has_prefix(path, going_away)))
    {
        fm_path_unref(path);
        return NULL; /* nowhere fixed to go: home, below */
    }
    return path;
}

/* Preferences > General: the alternative location at app opening, used in
 * place of the home folder after an unmount; a new reference, or NULL when
 * that option is off, the folder is gone or it is on what is going away */
static FmPath* unmount_alt_path(FmPath* going_away)
{
    FmPath* path = pcmanfm_alternative_opening_path();

    if (path && going_away &&
        (fm_path_equal(path, going_away) ||
         fm_path_has_prefix(path, going_away)))
    {
        fm_path_unref(path);
        return NULL;
    }
    return path;
}

/* where a view of a side pane unmount goes, as a new reference, or NULL
 * when this folder was not unmounted from the side pane */
static FmPath* side_unmount_target(FmFolder* folder)
{
    FmPath* going_away = folder_unmount_from_side_pane(folder);
    FmPath* fixed;
    FmPath* alt;

    if (!going_away)
        return NULL;
    /* "Change folder in the tab to Home Folder or the alt. location" is
     * selected: the alt. location comes before the fixed new tab one */
    if (!app_config->close_on_unmount)
    {
        alt = unmount_alt_path(going_away);
        if (alt)
            return alt;
    }
    fixed = fixed_new_tab_path(going_away);
    if (fixed)
        return fixed;
    /* no fixed location in effect: do not close, and go to the alt.
     * location where this would have gone home */
    alt = unmount_alt_path(going_away);
    if (alt)
        return alt;
#if FM_CHECK_VERSION(1, 2, 0)
    if (app_config->home_path && app_config->home_path[0])
        return fm_path_new_for_str(app_config->home_path);
#endif
    return fm_path_ref(fm_path_get_home());
}

/* TRUE when the view was moved: its folder was unmounted/ejected from
 * the side pane. Also used by on_folder_removed() and on_folder_error(),
 * which a subfolder view can get before, or instead of, "unmount". */
static gboolean side_unmount_land(FmFolder* folder, FmTabPage* page)
{
    FmPath* target = side_unmount_target(folder);

    if (!target)
        return FALSE;
    fm_tab_page_chdir(page, target);
    fm_path_unref(target);
    return TRUE;
}

static void on_folder_unmount(FmFolder* folder, FmTabPage* page)
{
    if (side_unmount_land(folder, page))
        return;
    if (app_config->close_on_unmount)
    {
        gtk_widget_destroy(GTK_WIDGET(page));
        return;
    }
    {
        FmPath* alt = unmount_alt_path(fm_folder_get_path(folder));

        if (alt)
        {
            fm_tab_page_chdir(page, alt);
            fm_path_unref(alt);
            return;
        }
    }
#if FM_CHECK_VERSION(1, 2, 0)
    if (app_config->home_path && app_config->home_path[0])
    {
        FmPath *path = fm_path_new_for_str(app_config->home_path);

        fm_tab_page_chdir(page, path);
        fm_path_unref(path);
        return;
    }
#endif
    fm_tab_page_chdir(page, fm_path_get_home());
}

static void on_folder_removed(FmFolder* folder, FmTabPage* page)
{
    /* The folder was deleted or moved away. This used to follow
     * close_on_unmount and destroy the page, which closed the whole window
     * when it was the only tab. Go to the nearest folder above it that is
     * still there instead; unmounting keeps its own setting, except
     * when asked for in the side pane, see above. */
    if (side_unmount_land(folder, page))
        return;
    FmPath* path = fm_folder_get_path(folder);
    FmPath* parent = path ? fm_path_get_parent(path) : NULL;

    while (parent && fm_path_is_native(parent))
    {
        char* str = fm_path_to_str(parent);
        gboolean is_dir = g_file_test(str, G_FILE_TEST_IS_DIR);

        g_free(str);
        if (is_dir)
            break;
        parent = fm_path_get_parent(parent);
    }
    if (parent)
        fm_tab_page_chdir(page, parent);
    else
        fm_tab_page_chdir(page, fm_path_get_home());
}

static void on_folder_fs_info(FmFolder* folder, FmTabPage* page)
{
    guint64 free, total;
    char* msg;
    /* g_debug("%p, fs-info: %d", folder, (int)folder->has_fs_info); */
    if(fm_folder_get_filesystem_info(folder, &total, &free))
    {
        char total_str[ 64 ];
        char free_str[ 64 ];
        fm_file_size_to_str(free_str, sizeof(free_str), free, fm_config->si_unit);
        fm_file_size_to_str(total_str, sizeof(total_str), total, fm_config->si_unit);
        msg = g_strdup_printf(_("Free space: %s (Total: %s)"), free_str, total_str );
    }
    else
        msg = NULL;
    g_object_set_data_full(G_OBJECT(page), STATUS_FREE_KEY, msg, g_free); /* the table owns it now */
    status_right_update(page); /* shows it unless the size of a selection is shown */
}

static char* format_status_text(FmTabPage* page)
{
    FmFolderModel* model = fm_folder_view_get_model(page->folder_view);
    FmFolder* folder = fm_folder_view_get_folder(page->folder_view);
    if(model && folder)
    {
        FmFileInfoList* files = fm_folder_get_files(folder);
        GString* msg = g_string_sized_new(128);
        int total_files = fm_file_info_list_get_length(files);
        int shown_files = gtk_tree_model_iter_n_children(GTK_TREE_MODEL(model), NULL);
        int hidden_files = total_files - shown_files;
        const char* visible_fmt = ngettext("%d item", "%d items", shown_files);
        const char* hidden_fmt = ngettext(" (%d hidden)", " (%d hidden)", hidden_files);

        g_string_append_printf(msg, visible_fmt, shown_files);
        if(hidden_files > 0)
            g_string_append_printf(msg, hidden_fmt, hidden_files);
        return g_string_free(msg, FALSE);
    }
    return NULL;
}

static void on_open_in_new_tab(GtkAction* act, FmMainWin* win)
{
    GObject* act_grp;
    FmFileInfoList* sels;
    GList* l;

    g_object_get(act, "action-group", &act_grp, NULL);
    sels = g_object_get_qdata(act_grp, popup_qdata);
    g_object_unref(act_grp);
    for( l = fm_file_info_list_peek_head_link(sels); l; l=l->next )
    {
        FmFileInfo* fi = (FmFileInfo*)l->data;
        fm_main_win_add_tab(win, fm_file_info_get_path(fi));
    }
}

static void on_open_in_new_win(GtkAction* act, FmMainWin* win)
{
    GObject* act_grp;
    FmFileInfoList* sels;
    GList* l;

    g_object_get(act, "action-group", &act_grp, NULL);
    sels = g_object_get_qdata(act_grp, popup_qdata);
    g_object_unref(act_grp);
    for( l = fm_file_info_list_peek_head_link(sels); l; l=l->next )
    {
        FmFileInfo* fi = (FmFileInfo*)l->data;
        fm_main_win_add_win(win, fm_file_info_get_path(fi));
    }
}

static void on_open_folder_in_terminal(GtkAction* act, FmMainWin* win)
{
    GObject* act_grp;
    FmFileInfoList* files;
    GList* l;

    g_object_get(act, "action-group", &act_grp, NULL);
    files = g_object_get_qdata(act_grp, popup_qdata);
    g_object_unref(act_grp);
    for(l=fm_file_info_list_peek_head_link(files);l;l=l->next)
    {
        FmFileInfo* fi = (FmFileInfo*)l->data;
        pcmanfm_open_folder_in_terminal(GTK_WINDOW(win), fm_file_info_get_path(fi));
    }
}

/* folder view popups */
static void on_popup_rename_activate(GtkAction* act, gpointer data)
{
    FmPath* path = g_object_get_data(G_OBJECT(act), "fm-undo-rename-path");
    GtkWindow* win = g_object_get_data(G_OBJECT(act), "fm-undo-rename-win");

    if (path)
        fm_undo_rename(win, path);
}

static void update_files_popup(FmFolderView* fv, GtkWindow* win,
                               GtkUIManager* ui, GtkActionGroup* act_grp,
                               FmFileInfoList* files)
{
    /* The "Rename" of the right-click menu is libfm's own; replace what it does
       by the rename dialog that is remembered for undo (single files only). */
    {
        GtkAction* ra = gtk_action_group_get_action(act_grp, "Rename");
        GList* first = files ? fm_file_info_list_peek_head_link(files) : NULL;

        if (ra && first && !first->next)
        {
            g_signal_handlers_disconnect_matched(ra, G_SIGNAL_MATCH_ID,
                                                 g_signal_lookup("activate", GTK_TYPE_ACTION),
                                                 0, NULL, NULL, NULL);
            g_object_set_data_full(G_OBJECT(ra), "fm-undo-rename-path",
                                   fm_path_ref(fm_file_info_get_path(first->data)),
                                   (GDestroyNotify)fm_path_unref);
            g_object_set_data(G_OBJECT(ra), "fm-undo-rename-win", win);
            g_signal_connect(ra, "activate", G_CALLBACK(on_popup_rename_activate), NULL);
        }
    }
    GList* l;
    gboolean all_native = TRUE;

    for(l = fm_file_info_list_peek_head_link(files); l; l = l->next)
        if(!fm_file_info_is_dir(l->data))
            return; /* actions are valid only if all selected are directories */
        else if (!pcmanfm_can_open_path_in_terminal(fm_file_info_get_path(l->data)))
            all_native = FALSE;
    g_object_set_qdata_full(G_OBJECT(act_grp), popup_qdata,
                            fm_file_info_list_ref(files),
                            (GDestroyNotify)fm_file_info_list_unref);
    gtk_action_group_set_translation_domain(act_grp, NULL);
    gtk_action_group_add_actions(act_grp, folder_menu_actions,
                                 G_N_ELEMENTS(folder_menu_actions), win);
    gtk_ui_manager_add_ui_from_string(ui, folder_menu_xml, -1, NULL);
    if (!all_native)
        gtk_action_set_visible(gtk_action_group_get_action(act_grp, "Term"), FALSE);
}

static gboolean open_folder_func(GAppLaunchContext* ctx, GList* folder_infos, gpointer user_data, GError** err)
{
    FmMainWin* win = FM_MAIN_WIN(user_data);
    GList* l = folder_infos;
    FmFileInfo* fi = (FmFileInfo*)l->data;
    fm_main_win_chdir(win, fm_file_info_get_path(fi));
    l=l->next;
    for(; l; l=l->next)
    {
        FmFileInfo* fi = (FmFileInfo*)l->data;
        fm_main_win_add_tab(win, fm_file_info_get_path(fi));
    }
    return TRUE;
}

#if FM_CHECK_VERSION(1, 2, 0)
void _update_sidepane_popup(FmSidePane* sp, GtkUIManager* ui,
                            GtkActionGroup* act_grp,
                            FmFileInfo* file, gpointer user_data)
{
    FmMainWin *win = GET_MAIN_WIN(user_data); /* user_data is FmTabPage */
    FmFileInfoList* files;

    /* well, it should be FmMainWin but let safeguard it */
    if (G_UNLIKELY(!IS_FM_MAIN_WIN(win)))
        return;
    /* Unmount/Eject in this menu are libfm's own actions and libfm still
     * does the unmounting; this only notes that it was asked for here, for
     * on_folder_unmount() above. The mount path comes from the mount
     * itself, the file info of a volume can still be empty. */
    {
        FmPath* owned = side_unmount_pane_path(sp);
        FmPath* path = owned ? owned
                              : (file ? fm_file_info_get_path(file) : NULL);

        side_unmount_hook_actions(act_grp, path);
        if (owned)
            fm_path_unref(owned);
    }
    /* bookmark may contain not a directory */
    if (G_UNLIKELY(!file || !fm_file_info_is_dir(file)))
        return;
    files = fm_file_info_list_new();
    fm_file_info_list_push_tail(files, file);
    g_object_set_qdata_full(G_OBJECT(act_grp), popup_qdata, files,
                            (GDestroyNotify)fm_file_info_list_unref);
    gtk_action_group_set_translation_domain(act_grp, NULL);
    gtk_action_group_add_actions(act_grp, folder_menu_actions,
                                 G_N_ELEMENTS(folder_menu_actions), win);
    /* we use the same XML for simplicity */
    gtk_ui_manager_add_ui_from_string(ui, folder_menu_xml, -1, NULL);
    if (!pcmanfm_can_open_path_in_terminal(fm_file_info_get_path(file)))
        gtk_action_set_visible(gtk_action_group_get_action(act_grp, "Term"), FALSE);
}
#endif

static gboolean on_drag_motion(FmTabLabel *label, GdkDragContext *drag_context,
                               gint x, gint y, guint time, FmTabPage *page)
{
    GdkAtom target;
    GdkDragAction action = 0;
    FmFileInfo *file_info = NULL;

    /* if change_tab_on_drop is set then we should ignore it and drop file
       using classic behavior - drop after it unfolded, so not drop on label */
    if (!app_config->change_tab_on_drop && page->folder_view)
        file_info = fm_folder_view_get_cwd_info(page->folder_view);
    fm_dnd_dest_set_dest_file(page->dd, file_info);
    if (file_info == NULL)
        return FALSE; /* not in drop zone */
    target = fm_dnd_dest_find_target(page->dd, drag_context);
    if (target != GDK_NONE && fm_dnd_dest_is_target_supported(page->dd, target))
        action = fm_dnd_dest_get_default_action(page->dd, drag_context, target);
    if (action == 0)
        return FALSE; /* cannot drop on that destination */
    gdk_drag_status(drag_context, action, time);
    return TRUE;
}

#if GTK_CHECK_VERSION(3, 0, 0)
/* ---- cheap dragging of the divider between side pane and folder view ----
 *
 * A GtkPaned resizes both panes on every motion event while its divider is
 * dragged, and a big folder view is re-laid out and redrawn each time, which
 * makes the UI freeze. Instead a thin guide line follows the mouse while the
 * button is held and the panes are resized only once, on button release.
 */
typedef struct
{
    gboolean dragging;
    gint start_x_root;
    gint start_y_root;
    gboolean moved;   /* a drag, not a click */
    gint start_pos;
    gint pending_pos; /* wanted position of the divider */
} PanedDrag;

#define PANED_GUIDE_WIDTH 3

/* x of the guide line (left edge) in the widget's coordinates */
static gint _paned_guide_x(GtkWidget *w, gint pos)
{
    gint handle_size = 5;

    gtk_widget_style_get(w, "handle-size", &handle_size, NULL);
    return (gint)gtk_container_get_border_width(GTK_CONTAINER(w)) + pos
           + (handle_size - PANED_GUIDE_WIDTH) / 2;
}

/* Repaint the whole paned instead of just a strip around the guide: partial
 * invalidation left parts of the old line behind. Repainting is cheap compared
 * to the relayout of a resize and GTK coalesces it to one per frame. */
static void _paned_queue_guide(GtkWidget *w, gint pos)
{
    gtk_widget_queue_draw(w);
}

static gboolean on_paned_button_press(GtkWidget *w, GdkEventButton *evt, PanedDrag *pd)
{
    GtkPaned *paned = GTK_PANED(w);

    if (evt->button == 1 && evt->type == GDK_BUTTON_PRESS
        && evt->window == gtk_paned_get_handle_window(paned))
    {
        pd->dragging = TRUE;
        pd->start_x_root = (gint)evt->x_root;
        pd->start_y_root = (gint)evt->y_root;
        pd->moved = FALSE;
        pd->start_pos = pd->pending_pos = gtk_paned_get_position(paned);
    }
    return FALSE; /* let GtkPaned start its own drag (grab, cursor, ...) */
}

static gboolean on_paned_motion(GtkWidget *w, GdkEventMotion *evt, PanedDrag *pd)
{
    gint min_pos = 0, max_pos = G_MAXINT, pos, delta;

    if (!pd->dragging)
        return FALSE;
    if (!(evt->state & GDK_BUTTON1_MASK))
    {
        pd->dragging = FALSE;
        return FALSE;
    }
    if (!pd->moved && !gtk_drag_check_threshold(w, pd->start_x_root, pd->start_y_root,
                                                (gint)evt->x_root, (gint)evt->y_root))
        return TRUE; /* a shaky click moves nothing */
    pd->moved = TRUE;
    delta = (gint)evt->x_root - pd->start_x_root;
    if (gtk_widget_get_direction(w) == GTK_TEXT_DIR_RTL)
        delta = -delta;
    pos = pd->start_pos + delta;
    g_object_get(w, "min-position", &min_pos, "max-position", &max_pos, NULL);
    pos = CLAMP(pos, min_pos, max_pos);
    if (pos != pd->pending_pos)
    {
        _paned_queue_guide(w, pd->pending_pos); /* erase old line */
        pd->pending_pos = pos;
        _paned_queue_guide(w, pos);
    }
    return TRUE; /* swallow: don't resize the panes at every step */
}

static gboolean on_paned_button_release(GtkWidget *w, GdkEventButton *evt, PanedDrag *pd)
{
    if (pd->dragging && evt->button == 1)
    {
        pd->dragging = FALSE;
        _paned_queue_guide(w, pd->pending_pos);
        if (pd->pending_pos != pd->start_pos)
            gtk_paned_set_position(GTK_PANED(w), pd->pending_pos); /* the only resize */
        else if (!pd->moved && FM_TAB_PAGE(w)->folder_view) /* a click: deselect all */
            dnd_unselect_all(GTK_WIDGET(FM_TAB_PAGE(w)->folder_view));
    }
    return FALSE;
}

/* Draw the divider in the window's background color, as the toolbar is,
 * instead of the theme's darker separator color, and pin its width: the
 * theme allocates a wide separator (about 8 px with Nordic), and painting
 * all of it in @theme_bg_color against the @theme_base_color panes reads
 * as a thick light band. 3 px is the drag guide's width. */
static void paned_style_divider(GtkWidget* paned)
{
    static gboolean added;

    gtk_style_context_add_class(gtk_widget_get_style_context(paned), "fm-side-split");
    if (!added)
    {
        GtkCssProvider* css = gtk_css_provider_new();

        gtk_css_provider_load_from_data(css,
            "paned.fm-side-split > separator,"
            " paned.fm-side-split > separator.wide {"
            " min-width: 3px; min-height: 3px; margin: 0; padding: 0;"
            " border-width: 0; background-color: @theme_bg_color;"
            " background-image: none; border-color: @theme_bg_color; }",
            -1, NULL);
        /* above the user's gtk.css, too */
        gtk_style_context_add_provider_for_screen(gtk_widget_get_screen(paned),
            GTK_STYLE_PROVIDER(css), FM_CSS_PRIORITY_APP + 1);
        g_object_unref(css);
        added = TRUE;
    }
}

/* The release that ends a drag may never arrive: give the drag up, leaving the
 * divider where it was, and take the guide line down. */
static void paned_drag_cancel(GtkWidget *w, PanedDrag *pd)
{
    if (!pd->dragging)
        return;
    pd->dragging = FALSE;
    _paned_queue_guide(w, pd->pending_pos);
}

static gboolean on_paned_grab_broken(GtkWidget *w, GdkEvent *evt, PanedDrag *pd)
{
    paned_drag_cancel(w, pd);
    return FALSE;
}

/* a gtk_grab_add() elsewhere (dialog, menu, rubber band) took the input away */
static void on_paned_grab_notify(GtkWidget *w, gboolean was_grabbed, PanedDrag *pd)
{
    if (!was_grabbed)
        paned_drag_cancel(w, pd);
}

/* runs after GtkPaned has drawn itself and its children */
static gboolean on_paned_draw(GtkWidget *w, cairo_t *cr, PanedDrag *pd)
{
    GdkRGBA color;

    if (pd->dragging)
    {
        gtk_style_context_get_color(gtk_widget_get_style_context(w),
                                    GTK_STATE_FLAG_NORMAL, &color);
        cairo_set_source_rgba(cr, color.red, color.green, color.blue, 0.65);
        cairo_rectangle(cr, _paned_guide_x(w, pd->pending_pos), 0,
                        PANED_GUIDE_WIDTH, gtk_widget_get_allocated_height(w));
        cairo_fill(cr);
    }
    return FALSE;
}
#endif /* GTK >= 3 */

/* "changed::splitter_pos" of app_config (Preferences > Display): move the
 * divider. main-win.c follows the change through notify::position. */
static void on_side_width_changed(FmAppConfig* cfg, FmTabPage* page)
{
    if (cfg->splitter_pos > 0
        && gtk_paned_get_position(GTK_PANED(page)) != cfg->splitter_pos)
        gtk_paned_set_position(GTK_PANED(page), cfg->splitter_pos);
}

#if GTK_CHECK_VERSION(3, 16, 0)
/* libfm's side pane has an overlay scrollbar, which hardly shows and lies right
 * next to the resize handle: give it an ordinary one with its own space.
 * Trough matches the directory-tree background (@theme_base_color), same as
 * the file-view bars styled by fm_scrollbar_style(). */
static void side_scrollbar_no_border(GtkWidget* bar)
{
    static GtkCssProvider* css = NULL; /* constant CSS: made once, kept */

    if (!css)
    {
        css = gtk_css_provider_new();
        gtk_css_provider_load_from_data(css,
            "scrollbar, scrollbar contents, scrollbar trough {"
            " background-color: @theme_base_color; background-image: none;"
            " border: none; box-shadow: none; outline: none; }", -1, NULL);
    }
    /* above the user's gtk.css, too */
    gtk_style_context_add_provider(gtk_widget_get_style_context(bar), GTK_STYLE_PROVIDER(css),
                                   FM_CSS_PRIORITY_APP + 1);
}

static void side_solid_scrollbar(GtkWidget* w, gpointer data)
{
    if (GTK_IS_SCROLLED_WINDOW(w))
    {
        gtk_scrolled_window_set_overlay_scrolling(GTK_SCROLLED_WINDOW(w), FALSE);
        /* the content goes to the right, so the scrollbar is on the left edge */
        gtk_scrolled_window_set_placement(GTK_SCROLLED_WINDOW(w), GTK_CORNER_TOP_RIGHT);
        side_scrollbar_no_border(gtk_scrolled_window_get_vscrollbar(GTK_SCROLLED_WINDOW(w)));
    }
    else if (GTK_IS_CONTAINER(w))
        gtk_container_forall(GTK_CONTAINER(w), side_solid_scrollbar, data);
}
#endif

/* ---- the side pane, built after the file view has painted ----
 * Creating it (places model, bookmarks, volumes, icons) was the
 * biggest block in tab init under load, before the file view even
 * existed. Init leaves a placeholder of the splitter width in the
 * paned; the pane is built from the frame clock's after-paint once
 * the page is mapped, or on the spot by fm_tab_page_ensure_side_pane().
 * chdir and show-hidden skip a pane that is not built yet; the build
 * applies the current folder and show-hidden state. */
#define SIDE_PANE_PLACEHOLDER_KEY "fm-side-pane-placeholder"

static void side_pane_build(FmTabPage* page)
{
    GtkWidget* placeholder;
    GList* chain = NULL;
    gint pos;
    FmPath* cwd;

    if (page->side_pane || gtk_widget_in_destruction(GTK_WIDGET(page)))
        return;
    pcmanfm_timing("side pane build begins");
    page->side_pane = fm_side_pane_new();
    pcmanfm_timing("side pane new done");
    /* no Places / Directory Tree switch above the list, it is in the View
     * menu; no_show_all, so that the show_all calls on the pane keep it off */
    {
        GtkWidget* title = fm_side_pane_get_title_bar(page->side_pane);

        gtk_widget_set_no_show_all(title, TRUE);
        gtk_widget_hide(title);
    }
    fm_side_pane_set_mode(page->side_pane,
                          (app_config->side_pane_mode & FM_SP_MODE_MASK));
    pcmanfm_timing("side pane mode set");
    g_signal_connect(page->side_pane, "mode-changed",
                     G_CALLBACK(on_side_pane_mode_labels), page);
    side_pane_labels_update(page);
    pcmanfm_timing("side pane labels done");
#if GTK_CHECK_VERSION(3, 16, 0)
    side_solid_scrollbar(GTK_WIDGET(page->side_pane), NULL);
#endif
#if FM_CHECK_VERSION(1, 2, 0)
    fm_side_pane_set_popup_updater(page->side_pane, _update_sidepane_popup, page);
    if (app_config->home_path && app_config->home_path[0])
        fm_side_pane_set_home_dir(page->side_pane, app_config->home_path);
    g_signal_connect(app_config, "changed::home_path",
                     G_CALLBACK(on_home_path_changed), page->side_pane);
    fm_side_pane_set_show_hidden(page->side_pane, page->show_hidden);
#endif
    cwd = fm_tab_page_get_cwd(page);
    if (cwd)
        fm_side_pane_chdir(page->side_pane, cwd);
    pcmanfm_timing("side pane chdir done");

    placeholder = g_object_steal_data(G_OBJECT(page),
                                      SIDE_PANE_PLACEHOLDER_KEY);
    pos = gtk_paned_get_position(GTK_PANED(page));
    if (placeholder)
        gtk_container_remove(GTK_CONTAINER(page), placeholder);
    gtk_paned_add1(GTK_PANED(page), GTK_WIDGET(page->side_pane));
    if (pos > 0)
        gtk_paned_set_position(GTK_PANED(page), pos);
    if (app_config->side_pane_mode & FM_SP_HIDE)
        gtk_widget_hide(GTK_WIDGET(page->side_pane));
    else
        gtk_widget_show_all(GTK_WIDGET(page->side_pane));

    /* focus chain as init meant it: folder view first, then the pane */
    chain = g_list_prepend(chain, page->side_pane);
    if (page->views)
        chain = g_list_prepend(chain, page->views);
    gtk_container_set_focus_chain(GTK_CONTAINER(page), chain);
    g_list_free(chain);

    pcmanfm_timing("side pane created and labelled");
    g_signal_emit(page, signals[SIDE_PANE_BUILT], 0);
}

FmSidePane* fm_tab_page_ensure_side_pane(FmTabPage* page)
{
    side_pane_build(page);
    return page->side_pane;
}

static gboolean side_pane_build_idle(gpointer data)
{
    FmTabPage* page = FM_TAB_PAGE(data);

    side_pane_build(page);
    g_object_unref(page);
    return FALSE;
}

static void on_side_pane_defer_after_paint(GdkFrameClock* clock, gpointer data)
{
    g_signal_handlers_disconnect_by_func(clock,
        G_CALLBACK(on_side_pane_defer_after_paint), data);
    side_pane_build(FM_TAB_PAGE(data));
}

static void on_side_pane_defer_map(GtkWidget* widget, gpointer data)
{
    GdkFrameClock* clock = gtk_widget_get_frame_clock(widget);

    g_signal_handlers_disconnect_by_func(widget,
        G_CALLBACK(on_side_pane_defer_map), data);
    /* after the file view's first frame, not merely after mapping */
    if (clock)
        g_signal_connect(clock, "after-paint",
                         G_CALLBACK(on_side_pane_defer_after_paint), data);
    else
        g_idle_add(side_pane_build_idle, g_object_ref(data));
}

static void fm_tab_page_init(FmTabPage *page)
{
    GtkPaned* paned = GTK_PANED(page);
    FmTabLabel* tab_label;
    FmFolderView* folder_view;
    GList* focus_chain = NULL;
    AtkObject *atk_widget, *atk_label;
    AtkRelation *relation;
    FmSidePaneMode mode = app_config->side_pane_mode;

    pcmanfm_timing("tab page init begins");
    icon_square_install_hook();
    name_trunc_install_hooks(); /* once; must run before the first folder view is created */
    cut_watch_install(); /* once */
    g_signal_connect(app_config, "changed::view_font", G_CALLBACK(on_view_font_changed), page);
    g_signal_connect(app_config, "changed::search_strip_width", G_CALLBACK(on_search_strip_width_changed), page);
    g_signal_connect(app_config, "changed::view_gap", G_CALLBACK(on_view_gap_changed), page);
    g_signal_connect(app_config, "changed::folder_marks", G_CALLBACK(on_folder_marks_changed), page);
    g_signal_connect(app_config, "changed::cut_files", G_CALLBACK(on_folder_marks_changed), page); /* same redraw */
    g_signal_connect(app_config, "changed::side_pane_font", G_CALLBACK(on_side_font_changed), page);
    g_signal_connect(app_config, "changed::side_pane_padding", G_CALLBACK(on_side_padding_changed), page);
    g_signal_connect(app_config, "changed::splitter_pos", G_CALLBACK(on_side_width_changed), page);
    /* the side pane is built here, in init; deferring it only
     * moved its icon-theme cost behind the tab frame and made
     * the complete shell finish later. The placeholder exists
     * only so side_pane_build() swaps it out the same way. */
    {
        GtkWidget* placeholder = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

        g_object_set_data(G_OBJECT(page), SIDE_PANE_PLACEHOLDER_KEY,
                          placeholder);
        if (app_config->splitter_pos > 0)
            gtk_widget_set_size_request(placeholder,
                                        app_config->splitter_pos, -1);
        gtk_paned_add1(paned, placeholder);
        if (mode & FM_SP_HIDE)
            gtk_widget_hide(placeholder);
        else
            gtk_widget_show(placeholder);
    }
    side_pane_build(page);
    focus_chain = g_list_prepend(focus_chain, page->side_pane);

    /* setup initial view mode for the tab from configuration */
    page->view_mode = app_config->view_mode;

    /* handlers below will be used when FmMainWin detects new page added */
    {
        /* build the first view with the icon size it will be shown with, see zoom_set_mode() */
        FmStandardViewMode m = app_config->view_mode;
        guint want = zoom_desired(page, m), saved = zoom_global_get(m);
        gboolean prime = want != 0 && want != saved;

        if (prime)
            zoom_global_set(m, want);
        folder_view = (FmFolderView*)fm_standard_view_new(m, update_files_popup, open_folder_func);
        if (prime)
            zoom_global_set(m, saved);
        if (want != 0)
        {
            g_object_set_data(G_OBJECT(page), ZOOM_APPLIED_KEY, GUINT_TO_POINTER(want));
            g_object_set_data(G_OBJECT(page), ZOOM_MODE_KEY, GINT_TO_POINTER((gint)m + 1));
        }
    }
    /* FIXME: it is inefficient to set view mode to default one then change
       it per-folder but it will be default in most cases but might it be
       even more inefficient to add an object property for the mode and set
       it in fm_tab_page_init() from the property? let make it later */
    page->folder_view = g_object_ref_sink(folder_view);
    fm_folder_view_set_selection_mode(folder_view, GTK_SELECTION_MULTIPLE);
    page->nav_history = fm_nav_history_new();
    page->views = GTK_BOX(gtk_hbox_new(TRUE, 4));
    gtk_box_pack_start(page->views, view_pane_new(folder_view), TRUE, TRUE, 0);
    gtk_paned_add2(paned, GTK_WIDGET(page->views));
    pcmanfm_timing("folder view created");
    veil_apply(page);
    /* rebuild the view after a drag-and-drop ends; see schedule_drop_rebuild() */
    _attach_drag_end(GTK_WIDGET(page->views), page);    
    focus_chain = g_list_prepend(focus_chain, page->views);

    /* batch thumbnail updates also while scrolling, when thumbnails of newly
       visible rows are loaded, see thumb_batch_start() */
    g_signal_connect_object(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(folder_view)),
                            "value-changed", G_CALLBACK(on_view_scrolled), page, 0);

#if GTK_CHECK_VERSION(3, 0, 0)
    {
        /* cheap divider dragging, see above; freed together with the page */
        PanedDrag *pd = g_new0(PanedDrag, 1);

        g_object_set_data_full(G_OBJECT(page), "fm-paned-drag", pd, g_free);
        paned_style_divider(GTK_WIDGET(page));
        g_signal_connect(page, "button-press-event", G_CALLBACK(on_paned_button_press), pd);
        g_signal_connect(page, "motion-notify-event", G_CALLBACK(on_paned_motion), pd);
        g_signal_connect(page, "button-release-event", G_CALLBACK(on_paned_button_release), pd);
        g_signal_connect(page, "grab-broken-event", G_CALLBACK(on_paned_grab_broken), pd);
        g_signal_connect(page, "grab-notify", G_CALLBACK(on_paned_grab_notify), pd);
        g_signal_connect(page, "unmap", G_CALLBACK(paned_drag_cancel), pd);
        g_signal_connect_after(page, "draw", G_CALLBACK(on_paned_draw), pd);
    }
#endif

    /* We need this to change tab order to focus folder view before left pane. */
    gtk_container_set_focus_chain(GTK_CONTAINER(page), focus_chain);
    g_list_free(focus_chain);

//    gtk_widget_show_all(GTK_WIDGET(page));
//    if(mode & FM_SP_HIDE)
//        gtk_widget_hide(GTK_WIDGET(page->side_pane));

    /* create tab label */
    tab_label = (FmTabLabel*)fm_tab_label_new("");
    gtk_label_set_max_width_chars(tab_label->label, app_config->max_tab_chars);
#if ! GTK_CHECK_VERSION(3, 0, 0)
    gtk_label_set_ellipsize(tab_label->label, PANGO_ELLIPSIZE_END);
#endif
    page->tab_label = tab_label;

    atk_widget = gtk_widget_get_accessible(GTK_WIDGET(folder_view));
    atk_label = gtk_widget_get_accessible(GTK_WIDGET(tab_label));
    relation = atk_relation_new(&atk_widget, 1, ATK_RELATION_LABEL_FOR);
    atk_relation_set_add(atk_object_ref_relation_set(atk_label), relation);
    g_object_unref(relation);

    g_signal_connect(folder_view, "sel-changed",
                     G_CALLBACK(on_folder_view_sel_changed), page);
#if FM_CHECK_VERSION(1, 2, 0)
    g_signal_connect(folder_view, "columns-changed",
                     G_CALLBACK(on_folder_view_columns_changed), page);
#endif
    _connect_focus_in(folder_view, page);
    /*
    g_signal_connect(page->folder_view, "chdir",
                     G_CALLBACK(on_folder_view_chdir), page);
    g_signal_connect(page->folder_view, "loaded",
                     G_CALLBACK(on_folder_view_loaded), page);
    g_signal_connect(page->folder_view, "error",
                     G_CALLBACK(on_folder_view_error), page);
    */

    /* setup D&D on the tab label */
    page->dd = fm_dnd_dest_new_with_handlers(GTK_WIDGET(tab_label));
    g_signal_connect(tab_label, "drag-motion", G_CALLBACK(on_drag_motion), page);

    /* the folder view is already loded, call the "loaded" callback ourself. */
    //if(fm_folder_view_is_loaded(folder_view))
    //    on_folder_view_loaded(folder_view, fm_folder_view_get_cwd(folder_view), page);
    page->busy = FALSE;
    pcmanfm_timing("tab page init done");
}

FmTabPage *fm_tab_page_new(FmPath* path)
{
    FmTabPage* page = (FmTabPage*)g_object_new(FM_TYPE_TAB_PAGE, NULL);

    fm_tab_page_chdir(page, path);
    return page;
}

/* The text for a tab showing @path: the user's own home folder
 * says Home, not the username. The full path is compared, so
 * another user's home folder keeps their name. Freed by the
 * caller. */
static char* tab_label_disp_name(FmPath* path)
{
    FmPath* home;
    gboolean is_home;

    if (!path)
        return g_strdup("");
    home = fm_path_new_for_path(fm_get_home_dir());
    is_home = home && fm_path_equal(path, home);
    if (home)
        fm_path_unref(home);
    return is_home ? g_strdup(_("Home Folder"))
                   : fm_path_display_basename(path);
}

static void fm_tab_page_chdir_without_history(FmTabPage* page, FmPath* path)
{
    char* disp_name = tab_label_disp_name(path);
    char *disp_path;
    FmStandardViewMode view_mode;
    gboolean show_hidden;
    char **columns; /* unused with libfm < 1.0.2 */
#if FM_CHECK_VERSION(1, 2, 0)
    FmPath *prev_path = NULL;
#endif

#if FM_CHECK_VERSION(1, 0, 2)
    if (page->filter_pattern && page->filter_pattern[0])
    {
        /* include pattern into page title */
        char *text = g_strdup_printf("%s [%s]", disp_name, page->filter_pattern);
        g_free(disp_name);
        disp_name = text;
    }
#endif
    fm_tab_label_set_text(page->tab_label, disp_name);
    g_free(disp_name);

#if FM_CHECK_VERSION(1, 2, 0)
    if (app_config->focus_previous && page->folder)
    {
        prev_path = fm_folder_get_path(page->folder);
        if (fm_path_equal(fm_path_get_parent(prev_path), path))
            fm_path_ref(prev_path);
        else
            prev_path = NULL;
    }
#endif

    disp_path = fm_path_display_name(path, FALSE);
    fm_tab_label_set_tooltip_text(FM_TAB_LABEL(page->tab_label), disp_path);
    g_free(disp_path);

    free_folder(page);

    page->folder = fm_folder_from_path(path);
    if (!gtk_widget_get_parent(GTK_WIDGET(page)))
        pcmanfm_timing("chdir: folder created");
    g_signal_connect(page->folder, "start-loading", G_CALLBACK(on_folder_start_loading), page);
    g_signal_connect(page->folder, "finish-loading", G_CALLBACK(on_folder_finish_loading), page);
    g_signal_connect(page->folder, "error", G_CALLBACK(on_folder_error), page);
    g_signal_connect(page->folder, "fs-info", G_CALLBACK(on_folder_fs_info), page);
    /* deleted: go to the folder above it; unmounted: close or go home,
     * as set in Preferences, unless asked for in the side pane, which
     * goes to the fixed new tab location instead of closing */
    g_signal_connect(page->folder, "removed", G_CALLBACK(on_folder_removed), page);
    g_signal_connect(page->folder, "unmount", G_CALLBACK(on_folder_unmount), page);
    g_signal_connect(page->folder, "content-changed", G_CALLBACK(on_folder_content_changed), page);

#if FM_CHECK_VERSION(1, 2, 0)
    page->want_focus = prev_path;
#endif

    /* get sort and view modes for new path */
    page->own_config = fm_app_config_get_config_for_path(path, &page->sort_type,
                                                         &page->sort_by,
                                                         &view_mode,
                                                         &show_hidden, &columns);
    if (!page->own_config)
        /* bug #3615242: view mode is reset to default when changing directory */
        view_mode = page->view_mode;
    page->show_hidden = show_hidden;
    /* SF bug #898: settings from next folder are saved on previous if
       show_hidden is different: we have to apply folder to the view first */
    g_signal_handlers_block_matched(page->folder_view, G_SIGNAL_MATCH_DETAIL, 0,
                                    g_quark_try_string("filter-changed"), NULL, NULL, NULL);
    on_folder_start_loading(page->folder, page);
    if (!gtk_widget_get_parent(GTK_WIDGET(page)))
        pcmanfm_timing("chdir: start-loading done");
    fm_folder_view_set_show_hidden(page->folder_view, show_hidden);
#if FM_CHECK_VERSION(1, 2, 0)
    if (page->side_pane)
        fm_side_pane_set_show_hidden(page->side_pane, show_hidden);
#endif
    g_signal_handlers_unblock_matched(page->folder_view, G_SIGNAL_MATCH_DETAIL, 0,
                                      g_quark_try_string("filter-changed"), NULL, NULL, NULL);

    if(fm_folder_is_loaded(page->folder))
    {
        on_folder_finish_loading(page->folder, page);
        on_folder_fs_info(page->folder, page);
    }

    /* change view and sort modes according to new path */
    zoom_set_mode(page, view_mode);
    /* correct the icon size now, in this main loop iteration, not 50 ms later in
       update_scroll(): no frame with the wrong size is painted in between */
    fm_tab_page_zoom_refresh(page);
    if (!gtk_widget_get_parent(GTK_WIDGET(page)))
        pcmanfm_timing("chdir: zoom done");
#if FM_CHECK_VERSION(1, 0, 2)
    /* update columns from config */
    if (columns)
    {
        guint i, n = g_strv_length(columns);
        FmFolderViewColumnInfo *infos = g_new(FmFolderViewColumnInfo, n);
        GSList *infos_list = NULL;

        for (i = 0; i < n; i++)
        {
            char *name = g_strdup(columns[i]), *delim;

#if FM_CHECK_VERSION(1, 2, 0)
            infos[i].width = 0;
#endif
            delim = strchr(name, ':');
            if (delim)
            {
                *delim++ = '\0';
#if FM_CHECK_VERSION(1, 2, 0)
                infos[i].width = atoi(delim);
#endif
            }
            infos[i].col_id = fm_folder_model_get_col_by_name(name);
            g_free(name);
            infos_list = g_slist_append(infos_list, &infos[i]);
        }
#if FM_CHECK_VERSION(1, 2, 0)
        g_signal_handlers_block_by_func(page->folder_view,
                                        on_folder_view_columns_changed, page);
#endif
        fm_folder_view_set_columns(page->folder_view, infos_list);
#if FM_CHECK_VERSION(1, 2, 0)
        g_signal_handlers_unblock_by_func(page->folder_view,
                                          on_folder_view_columns_changed, page);
#endif
        g_slist_free(infos_list);
        g_free(infos);
        if (page->own_config)
            page->columns = g_strdupv(columns);
    }
#else
    /* since 1.0.2 sorting should be applied on model instead */
    fm_folder_view_sort(page->folder_view, page->sort_type, page->sort_by);
#endif

    if (page->side_pane) /* else side_pane_build() applies the cwd */
        fm_side_pane_chdir(page->side_pane, path);

    /* tell the world that our current working directory is changed */
    g_signal_emit(page, signals[CHDIR], 0, path);
}

void fm_tab_page_chdir(FmTabPage* page, FmPath* path)
{
    FmPath* cwd = fm_tab_page_get_cwd(page);
    int scroll_pos;
    if(cwd && path && fm_path_equal(cwd, path))
        return;
    scroll_pos = gtk_adjustment_get_value(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(page->folder_view)));
    fm_nav_history_chdir(page->nav_history, path, scroll_pos);
    fm_tab_page_chdir_without_history(page, path);
}

void fm_tab_page_set_show_hidden(FmTabPage* page, gboolean show_hidden)
{
    fm_folder_view_set_show_hidden(page->folder_view, show_hidden);
#if FM_CHECK_VERSION(1, 2, 0)
    if (page->side_pane)
        fm_side_pane_set_show_hidden(page->side_pane, show_hidden);
#endif
    /* update status text */
    g_free(page->status_text[FM_STATUS_TEXT_NORMAL]);
    page->status_text[FM_STATUS_TEXT_NORMAL] = format_status_text(page);
    g_signal_emit(page, signals[STATUS], 0,
                  (guint)FM_STATUS_TEXT_NORMAL,
                  page->status_text[FM_STATUS_TEXT_NORMAL]);
}

FmPath* fm_tab_page_get_cwd(FmTabPage* page)
{
    return page->folder ? fm_folder_get_path(page->folder) : NULL;
}

FmSidePane* fm_tab_page_get_side_pane(FmTabPage* page)
{
    return page->side_pane;
}

FmFolderView* fm_tab_page_get_folder_view(FmTabPage* page)
{
    return page->folder_view;
}

FmFolder* fm_tab_page_get_folder(FmTabPage* page)
{
    return fm_folder_view_get_folder(page->folder_view);
}

FmNavHistory* fm_tab_page_get_history(FmTabPage* page)
{
    return page->nav_history;
}

void fm_tab_page_forward(FmTabPage* page)
{
#if FM_CHECK_VERSION(1, 0, 2)
    guint index = fm_nav_history_get_cur_index(page->nav_history);

    if (index > 0)
#else
    if(fm_nav_history_can_forward(page->nav_history))
#endif
    {
#if !FM_CHECK_VERSION(1, 0, 2)
        const FmNavHistoryItem* item;
#endif
        GtkAdjustment* vadjustment = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(page->folder_view));
        int scroll_pos = gtk_adjustment_get_value(vadjustment);
#if FM_CHECK_VERSION(1, 0, 2)
        FmPath *path = fm_nav_history_go_to(page->nav_history, index - 1, scroll_pos);
        fm_tab_page_chdir_without_history(page, path);
#else
        fm_nav_history_forward(page->nav_history, scroll_pos);
        item = fm_nav_history_get_cur(page->nav_history);
        fm_tab_page_chdir_without_history(page, item->path);
#endif
    }
}

void fm_tab_page_back(FmTabPage* page)
{
    if(fm_nav_history_can_back(page->nav_history))
    {
#if !FM_CHECK_VERSION(1, 0, 2)
        const FmNavHistoryItem* item;
#endif
        GtkAdjustment* vadjustment = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(page->folder_view));
        int scroll_pos = gtk_adjustment_get_value(vadjustment);
#if FM_CHECK_VERSION(1, 0, 2)
        guint index = fm_nav_history_get_cur_index(page->nav_history);
        FmPath *path = fm_nav_history_go_to(page->nav_history, index + 1, scroll_pos);
        fm_tab_page_chdir_without_history(page, path);
#else
        fm_nav_history_back(page->nav_history, scroll_pos);
        item = fm_nav_history_get_cur(page->nav_history);
        fm_tab_page_chdir_without_history(page, item->path);
#endif
    }
}

#if FM_CHECK_VERSION(1, 0, 2)
void fm_tab_page_history(FmTabPage* page, guint history_item)
{
    GtkAdjustment* vadjustment = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(page->folder_view));
    int scroll_pos = gtk_adjustment_get_value(vadjustment);
    FmPath *path = fm_nav_history_go_to(page->nav_history, history_item, scroll_pos);
    fm_tab_page_chdir_without_history(page, path);
}
#else
void fm_tab_page_history(FmTabPage* page, GList* history_item_link)
{
    const FmNavHistoryItem* item = (FmNavHistoryItem*)history_item_link->data;
    GtkAdjustment* vadjustment = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(page->folder_view));
    int scroll_pos = gtk_adjustment_get_value(vadjustment);
    fm_nav_history_jump(page->nav_history, history_item_link, scroll_pos);
    item = fm_nav_history_get_cur(page->nav_history);
    fm_tab_page_chdir_without_history(page, item->path);
}
#endif

const char* fm_tab_page_get_title(FmTabPage* page)
{
    FmTabLabel* label = page->tab_label;
    return gtk_label_get_text(label->label);
}

const char* fm_tab_page_get_status_text(FmTabPage* page, FmStatusTextType type)
{
    return (type < FM_STATUS_TEXT_NUM) ? page->status_text[type] : NULL;
}

void fm_tab_page_reload(FmTabPage* page)
{
    FmFolder* folder = fm_folder_view_get_folder(page->folder_view);

    if(folder)
    {
        GtkAdjustment* vadjustment = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(page->folder_view));
        int scroll_pos = gtk_adjustment_get_value(vadjustment);
        /* save the scroll position before reload */
#if FM_CHECK_VERSION(1, 0, 2)
        int idx = fm_nav_history_get_cur_index(page->nav_history);
        fm_nav_history_go_to(page->nav_history, idx, scroll_pos);
#else
        FmNavHistoryItem* item = (FmNavHistoryItem*)fm_nav_history_get_cur(page->nav_history);
        /* NOTE: ignoring const modifier due to invalid pre-1.0.2 design */
        item->scroll_pos = scroll_pos;
#endif
        fm_folder_reload(folder);
    }
}

/**
 * fm_tab_page_take_view_back
 * @page: the page instance
 *
 * If folder view that is bound to page isn't present in the container,
 * then moves it from the container where it is currently, to the @page.
 * This API should be called only in single-pane mode, for two-pane use
 * fm_tab_page_set_passive_view() instead.
 *
 * Returns: %TRUE if folder was not in @page and moved successfully.
 */
gboolean fm_tab_page_take_view_back(FmTabPage *page)
{
    GList *panes, *l;
    GtkWidget *folder_view = GTK_WIDGET(page->folder_view);
    GtkWidget *unit = view_unit(folder_view); /* the view with its scrollbar */

    gtk_widget_set_state(folder_view, GTK_STATE_NORMAL);
    panes = gtk_container_get_children(GTK_CONTAINER(page->views));
    for (l = panes; l; l = l->next)
        if ((GtkWidget*)l->data == unit)
            break;
    g_list_free(panes);
    if (l)
        return FALSE;
    /* the view is kept alive by us, the pane around it is not */
    g_object_ref(unit);
    gtk_container_remove(GTK_CONTAINER(gtk_widget_get_parent(unit)), unit);
    gtk_box_pack_start(page->views, unit, TRUE, TRUE, 0);
    g_object_unref(unit);
    return TRUE;
}

/**
 * fm_tab_page_set_passive_view
 * @page: the page instance
 * @view: the folder view to add
 * @on_right: %TRUE if @view should be moved to right pane
 *
 * If folder @view isn't already in designed place then moves it from the
 * container where it is currently, to the @page. If @on_right is %TRUE
 * then attempts to move into right pane. If @on_right is %FALSE then
 * attempts to move into left pane.
 *
 * Also if folder view that is bound to @page isn't presented in the
 * container, then moves it from the container where it is currently, to
 * the @page on the side opposite to @view.
 *
 * See also: fm_tab_page_take_view_back().
 *
 * Returns: %TRUE if @view was moved successfully.
 */
gboolean fm_tab_page_set_passive_view(FmTabPage *page, FmFolderView *view,
                                      gboolean on_right)
{
    GtkWidget *pane, *unit;

    g_return_val_if_fail(page != NULL && view != NULL, FALSE);
    if (!fm_tab_page_take_view_back(page))
    {
#if !FM_CHECK_VERSION(1, 2, 0)
        /* workaround on ExoIconView bug - it doesn't follow state change
           so we re-add the folder view into our container to force change */
        GtkWidget *fv = view_unit(GTK_WIDGET(page->folder_view));

        g_object_ref(fv);
        gtk_container_remove(GTK_CONTAINER(gtk_widget_get_parent(fv)), fv);
        gtk_box_pack_start(page->views, fv, TRUE, TRUE, 0);
        g_object_unref(fv);
#endif
    }
    pane = GTK_WIDGET(view);
    unit = view_unit(pane); /* the view together with its scrollbar */
    gtk_widget_set_state(pane, GTK_STATE_ACTIVE);
    g_object_ref(unit);
    /* gtk_widget_reparent() is buggy so we do it manually */
    if (gtk_widget_get_parent(unit))
        gtk_container_remove(GTK_CONTAINER(gtk_widget_get_parent(unit)), unit);
    gtk_box_pack_start(page->views, unit, TRUE, TRUE, 0);
    g_object_unref(unit);
    if (!on_right)
        gtk_box_reorder_child(page->views, unit, 0);
    return TRUE;
}

/**
 * fm_tab_page_get_passive_view
 * @page: the page instance
 *
 * Checks if the @page contains some folder view that was added via call
 * to fm_tab_page_set_passive_view() and was not moved out yet.
 *
 * Returns: (transfer none): the folder view or %NULL.
 */
FmFolderView *fm_tab_page_get_passive_view(FmTabPage *page)
{
    GList *panes, *l;
    FmFolderView *view;

    panes = gtk_container_get_children(GTK_CONTAINER(page->views));
    for (l = panes; l; l = l->next)
        if ((FmFolderView*)view_of_unit(l->data) != page->folder_view)
            break;
    view = l ? (FmFolderView*)view_of_unit(l->data) : NULL;
    g_list_free(panes);
    return view;
}

#if FM_CHECK_VERSION(1, 0, 2)
/**
 * fm_tab_page_set_filter_pattern
 * @page: the page instance
 * @pattern: (allow-none): new pattern
 *
 * Changes filter for the folder view in the @page. If @pattern is %NULL
 * then folder contents will be not filtered anymore.
 */
void fm_tab_page_set_filter_pattern(FmTabPage *page, const char *pattern)
{
    FmFolderModel *model = NULL;
    char *disp_name;

    /* validate pattern */
    if (pattern && pattern[0] == '\0')
        pattern = NULL;
    if (page->folder_view != NULL)
        model = fm_folder_view_get_model(page->folder_view);
    if (page->filter_pattern == NULL && pattern == NULL)
        return; /* nothing to change */
    /* if we have model then update filter chain in it */
    if (model)
    {
        if (page->filter_pattern == NULL && pattern)
            fm_folder_model_add_filter(model, fm_tab_page_path_filter, page);
        else if (page->filter_pattern && pattern == NULL)
            fm_folder_model_remove_filter(model, fm_tab_page_path_filter, page);
    }
    /* update page own data */
    g_free(page->filter_pattern);
    if (pattern)
    {
        char *casefold = g_utf8_casefold(pattern, -1);
        page->filter_pattern = g_utf8_normalize(casefold, -1, G_NORMALIZE_ALL);
        g_free(casefold);
    }
    else
        page->filter_pattern = NULL;
    /* apply changes if needed */
    if (model)
        fm_folder_model_apply_filters(model);
    /* update tab page title */
    disp_name = tab_label_disp_name(fm_folder_view_get_cwd(page->folder_view));
    if (page->filter_pattern)
    {
        /* include pattern into page title */
        char *text = g_strdup_printf("%s [%s]", disp_name, page->filter_pattern);
        g_free(disp_name);
        disp_name = text;
    }
    fm_tab_label_set_text(page->tab_label, disp_name);
    g_free(disp_name);
}
#endif
