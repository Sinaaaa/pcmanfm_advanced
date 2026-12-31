/*
 *      pcmanfm.c
 *
 *      Copyright 2009 - 2010 Hong Jen Yee (PCMan) <pcman.tw@gmail.com>
 *      Copyright 2012-2015 Andriy Grytsenko (LStranger) <andrej@rep.kiev.ua>
 *      Copyright 2020 Mamoru TASAKA <mtasaka@fedoraproject.org>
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

#include <gtk/gtk.h>
#include <gdk/gdkx.h>
#include <fontconfig/fontconfig.h>
#include <stdio.h>
#include <glib/gi18n.h>

#include <stdlib.h>
#include <string.h>
/* socket is used to keep single instance */
#include <sys/types.h>
#include <signal.h>
#include <unistd.h> /* for getcwd */

#include <libfm/fm-gtk.h>
#include "app-config.h"
#include "main-win.h"
#include "desktop.h"
#include "volume-manager.h"
#include "pref.h"
#include "pcmanfm.h"
#include "single-inst.h"

void pcmanfm_timing(const char* stage); /* below: PCMANFM_DEBUG_TIMING=1 */

static int signal_pipe[2] = {-1, -1};
static gboolean daemon_mode = FALSE;
static gboolean first_run = TRUE;
static guint save_config_idle = 0;

static char** files_to_open = NULL;
static int n_files_to_open = 0;
static char* profile = NULL;
static gboolean no_desktop = FALSE;
static gboolean show_desktop = FALSE;
static gboolean desktop_off = FALSE;
static gboolean desktop_running = FALSE;
static gboolean one_screen = FALSE;
/* static gboolean new_tab = FALSE; */
static gint show_pref = -1;
static gboolean desktop_pref = FALSE;
static char* set_wallpaper = NULL;
static char* wallpaper_mode = NULL;
static gboolean new_win = FALSE;
#if FM_CHECK_VERSION(1, 0, 2)
static gboolean find_files = FALSE;
#endif
static char* ipc_cwd = NULL;
static char* window_role = NULL;

static int n_pcmanfm_ref = 0;

static GOptionEntry opt_entries[] =
{
    /* options only acceptable by first pcmanfm instance. These options are not passed through IPC */
    { "profile", 'p', 0, G_OPTION_ARG_STRING, &profile, N_("Name of configuration profile"), N_("PROFILE") },
    { "daemon-mode", 'd', 0, G_OPTION_ARG_NONE, &daemon_mode, N_("Run PCManFM as a daemon"), NULL },
    { "no-desktop", '\0', 0, G_OPTION_ARG_NONE, &no_desktop, N_("No function. Just to be compatible with nautilus"), NULL },

    /* options that are acceptable for every instance of pcmanfm and will be passed through IPC. */
    { "desktop", '\0', 0, G_OPTION_ARG_NONE, &show_desktop, N_("Launch desktop manager"), NULL },
    { "desktop-off", '\0', 0, G_OPTION_ARG_NONE, &desktop_off, N_("Turn off desktop manager if it's running"), NULL },
    { "desktop-pref", '\0', 0, G_OPTION_ARG_NONE, &desktop_pref, N_("Open desktop preference dialog"), NULL },
    { "one-screen", '\0', 0, G_OPTION_ARG_NONE, &one_screen, N_("Use --desktop option only for one screen"), NULL },
    { "set-wallpaper", 'w', 0, G_OPTION_ARG_FILENAME, &set_wallpaper, N_("Set desktop wallpaper from image FILE"), N_("FILE") },
                    /* don't translate list of modes in description, please */
    { "wallpaper-mode", '\0', 0, G_OPTION_ARG_STRING, &wallpaper_mode, N_("Set mode of desktop wallpaper. MODE=(color|stretch|fit|crop|center|tile|screen)"), N_("MODE") },
    { "show-pref", '\0', 0, G_OPTION_ARG_INT, &show_pref, N_("Open Preferences dialog on the page N"), N_("N") },
    { "new-win", 'n', 0, G_OPTION_ARG_NONE, &new_win, N_("Open new window"), NULL },
#if FM_CHECK_VERSION(1, 0, 2)
    { "find-files", 'f', 0, G_OPTION_ARG_NONE, &find_files, N_("Open a Find Files window"), NULL },
#endif
    { "role", '\0', 0, G_OPTION_ARG_STRING, &window_role, N_("Window role for usage by window manager"), N_("ROLE") },
    {G_OPTION_REMAINING, 0, 0, G_OPTION_ARG_FILENAME_ARRAY, &files_to_open, NULL, N_("[FILE1, FILE2,...]")},
    { NULL }
};

static gboolean pcmanfm_run(gint screen_num);

/* ---- leaving without delay ----
 *
 * When the last window is closed the main loop ends. What follows (finalizing
 * libfm) can hang for a long time, typically on a worker thread of the
 * thumbnailer or a folder loader, so that the process stays after its windows
 * are gone. Therefore:
 *  - the single instance socket is closed as soon as the loop ends, so that
 *    starting pcmanfm again meanwhile starts a new one instead of talking to
 *    a process that is leaving,
 *  - a watchdog thread ends the process if the rest of the shutdown has not
 *    finished within SHUTDOWN_GRACE_MS. The configuration is saved by then.
 *  - the exception: while a file operation (copy, move, delete, ...) is running,
 *    closing the last window does not end the loop. It ends when the last
 *    operation is done, or at once on SIGTERM. */
#define SHUTDOWN_GRACE_MS 400

static GHashTable* file_ops = NULL;   /* running FmFileOpsJob (not referenced) */
static gboolean quit_when_idle = FALSE; /* the last window is closed, waiting for file operations */

static void file_ops_changed(void)
{
    if (quit_when_idle && (!file_ops || g_hash_table_size(file_ops) == 0))
    {
        g_message("pcmanfm: the last file operation is done, quitting");
        quit_when_idle = FALSE;
        gtk_main_quit();
    }
}

static void file_op_gone(gpointer data, GObject* job) /* finalized without "finished" being seen */
{
    g_hash_table_remove(file_ops, job);
    file_ops_changed();
}

static gboolean hook_file_op_prepared(GSignalInvocationHint* ihint, guint n,
                                      const GValue* pv, gpointer data)
{
    GObject* job = n > 0 ? g_value_get_object(&pv[0]) : NULL;

    if (job && !g_hash_table_contains(file_ops, job))
    {
        g_hash_table_add(file_ops, job);
        g_object_weak_ref(job, file_op_gone, NULL);
    }
    return TRUE;
}

static gboolean hook_file_op_finished(GSignalInvocationHint* ihint, guint n,
                                      const GValue* pv, gpointer data)
{
    GObject* job = n > 0 ? g_value_get_object(&pv[0]) : NULL;

    if (job && g_hash_table_contains(file_ops, job)) /* any other kind of job is not of interest */
    {
        g_object_weak_unref(job, file_op_gone, NULL);
        g_hash_table_remove(file_ops, job);
        file_ops_changed();
    }
    return TRUE;
}

static void install_file_ops_watch(void)
{
    guint id;

    file_ops = g_hash_table_new(g_direct_hash, g_direct_equal);
    g_type_class_ref(fm_file_ops_job_get_type());
    g_type_class_ref(FM_TYPE_JOB);
    id = g_signal_lookup("prepared", fm_file_ops_job_get_type());
    if (id)
        g_signal_add_emission_hook(id, 0, hook_file_op_prepared, NULL, NULL);
    id = g_signal_lookup("finished", FM_TYPE_JOB);
    if (id)
        g_signal_add_emission_hook(id, 0, hook_file_op_finished, NULL, NULL);
}

static gpointer exit_watchdog(gpointer data)
{
    g_usleep(SHUTDOWN_GRACE_MS * 1000);
    g_printerr("pcmanfm: shutting down took too long, exiting now\n");
    _exit(0);
    return NULL;
}

static void start_exit_watchdog(void)
{
    GThread* t = g_thread_new("pcmanfm-exit", exit_watchdog, NULL);

    g_thread_unref(t);
}


/* it's not safe to call gtk+ functions in unix signal handler
 * since the process is interrupted here and the state of gtk+ is unpredictable. */
static void unix_signal_handler(int sig_num)
{
    /* postpond the signal handling by using a pipe */
    if (write(signal_pipe[1], &sig_num, sizeof(sig_num)) != sizeof(sig_num)) {
        g_critical("cannot bounce the signal, stop");
        exit(2);
    }
}

static gboolean on_unix_signal(GIOChannel* ch, GIOCondition cond, gpointer user_data)
{
    int sig_num;
    GIOStatus status;
    gsize got;

    while(1)
    {
        status = g_io_channel_read_chars(ch, (gchar*)&sig_num, sizeof(sig_num),
                                         &got, NULL);
        if(status == G_IO_STATUS_AGAIN) /* we read all the pipe */
        {
            g_debug("got G_IO_STATUS_AGAIN");
            return TRUE;
        }
        if(status != G_IO_STATUS_NORMAL || got != sizeof(sig_num)) /* broken pipe */
        {
            g_debug("signal pipe is broken");
            gtk_main_quit();
            return FALSE;
        }
        g_debug("got signal %d from pipe", sig_num);
        switch(sig_num)
        {
        case SIGTERM:
        default:
            gtk_main_quit();
            return FALSE;
        }
    }
    return TRUE;
}

static void single_inst_cb(const char* cwd, int screen_num)
{
    g_free(ipc_cwd);
    ipc_cwd = g_strdup(cwd);

    if(files_to_open)
    {
        int i;
        n_files_to_open = g_strv_length(files_to_open);
        /* canonicalize filename if needed. */
        for(i = 0; i < n_files_to_open; ++i)
        {
            char* file = files_to_open[i];
            char* scheme = g_uri_parse_scheme(file);
            g_debug("file: %s", file);
            if(scheme) /* a valid URI */
            {
                g_free(scheme);
            }
            else /* a file path */
            {
                files_to_open[i] = fm_canonicalize_filename(file, cwd);
                g_free(file);
            }
        }
    }
    pcmanfm_run(screen_num);
}

#if FM_CHECK_VERSION(1, 2, 0)
/* ---- statusbar plugins support ---- */
FM_MODULE_DEFINE_TYPE(tab_page_status, FmTabPageStatusInit, 1)

GList *_tab_page_modules = NULL;

static gboolean fm_module_callback_tab_page_status(const char *name, gpointer init, int ver)
{
    /* add module callbacks into own data list */
    if (((FmTabPageStatusInit*)init)->sel_message == NULL)
        return FALSE;
    if (((FmTabPageStatusInit*)init)->init && !((FmTabPageStatusInit*)init)->init())
        return FALSE;
    _tab_page_modules = g_list_append(_tab_page_modules, init);
    return TRUE;
}
#endif

/* ---- theme (Preferences > Themes) ----
 *
 * "nordic-darker" (the default), "nordic" (Nordic Bluish),
 * "breeze" and "breeze-dark" load the bundled
 * themes/<name>/gtk-3.0/gtk.css, and "gtk:<name>"
 * loads an installed GTK3 theme of that name from the usual theme
 * folders, as a screen-wide CSS provider. An installed theme
 * overlays the desktop theme, below this program's own providers. A
 * bundled one does not depend on the desktop theme at all, see
 * "making the bundled themes self-contained" below. "system" removes the
 * provider again, so the system theme, including later changes
 * to it, shows through. Only widget styling comes from the
 * chosen theme; the icons come from the separate Icon theme
 * setting below. The font comes from GtkSettings, which the
 * memory backend leaves at the default, and the cursor theme
 * and size are restored from dconf after startup.
 *
 * The bundled stylesheet is loaded directly from the installed
 * data folder, PACKAGE_DATA_DIR/themes/<name>/gtk-3.0/gtk.css;
 * nothing is copied into the user's config folder. An installed
 * theme is resolved by name only, with no folder scan at
 * startup; listing the installed themes scans, and happens only
 * when the Themes tab is first shown. Its url(...) references
 * are relative to the stylesheet, so the assets folder of a
 * theme has to sit where the CSS expects it: themes/<name>/assets
 * next to themes/<name>/gtk-3.0. */
extern char* fm_theme_name; /* app-config.c, key theme in [ui] */
extern char* fm_icon_theme_name; /* app-config.c, key icon_theme */

#if GTK_CHECK_VERSION(3, 0, 0)
static GtkCssProvider* theme_provider = NULL;
static char* theme_css_path = NULL; /* the stylesheet in use, or NULL */

static char* theme_try_path(const char* dir, const char* rel)
{
    char* path = g_build_filename(dir, rel, NULL);

    if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
        return path;
    g_free(path);
    return NULL;
}

/* theme_try_path with a %s for the theme directory name. */
static char* theme_try_template(const char* dir, const char* rel_template,
                                const char* theme_dir)
{
    char* rel = g_strdup_printf(rel_template, theme_dir);
    char* path = theme_try_path(dir, rel);

    g_free(rel);
    return path;
}

static gboolean theme_is_bundled_name(const char* name)
{
    return name
        && (strcmp(name, "nordic") == 0
            || strcmp(name, "nordic-darker") == 0
            || strcmp(name, "breeze") == 0
            || strcmp(name, "breeze-dark") == 0);
}

/* The installed stylesheet for a bundled theme, or NULL when it
 * is not there (not installed, or installed under another
 * prefix than the one compiled in). */
static char* theme_find_bundled_css(const char* theme_dir)
{
    return theme_try_template(PACKAGE_DATA_DIR,
                              "themes/%s/gtk-3.0/gtk.css", theme_dir);
}

/* An installed theme name from the config: a folder name, never
 * a path. */
static gboolean theme_system_name_is_safe(const char* name)
{
    return name && *name && name[0] != '.' && !strchr(name, '/');
}

/* The stylesheet inside one theme folder: the newest gtk-3.x
 * folder not newer than the running GTK, down to gtk-3.0, with
 * gtk-dark.css preferred when a dark variant is wanted and
 * used as a last resort when it is all the theme has. */
static char* theme_css_in_root(const char* root, gboolean prefer_dark)
{
    int start = gtk_get_minor_version();
    int pass;

    if (!g_file_test(root, G_FILE_TEST_IS_DIR))
        return NULL;
    if (start % 2)
        start--;
    for (pass = 0; pass < 2; pass++)
    {
        gboolean dark = prefer_dark ? pass == 0 : pass == 1;
        const char* file = dark ? "gtk-dark.css" : "gtk.css";
        int minor;

        for (minor = start; minor >= 0; minor -= 2)
        {
            char* rel = g_strdup_printf("gtk-3.%d/%s", minor, file);
            char* path = theme_try_path(root, rel);

            g_free(rel);
            if (path)
                return path;
        }
    }
    return NULL;
}

static void theme_add_root(GPtrArray* roots, char* root)
{
    guint i;

    for (i = 0; i < roots->len; i++)
        if (strcmp(g_ptr_array_index(roots, i), root) == 0)
        {
            g_free(root);
            return;
        }
    g_ptr_array_add(roots, root);
}

/* The folders GTK looks for themes in, in its order, plus the
 * themes folder next to this program's data folder, which is
 * the datadir GTK itself was built with in the usual install. */
static GPtrArray* theme_system_roots(void)
{
    GPtrArray* roots = g_ptr_array_new_with_free_func(g_free);
    const gchar* const* data_dirs = g_get_system_data_dirs();
    int i;

    theme_add_root(roots, g_build_filename(g_get_user_data_dir(),
                                           "themes", NULL));
    theme_add_root(roots, g_build_filename(g_get_home_dir(),
                                           ".themes", NULL));
    for (i = 0; data_dirs[i]; i++)
        theme_add_root(roots, g_build_filename(data_dirs[i],
                                               "themes", NULL));
    theme_add_root(roots, g_build_filename(PACKAGE_DATA_DIR, "..",
                                           "themes", NULL));
    return roots;
}

/* Resolve one installed theme by name. No directory listing:
 * this is the startup path. */
static char* theme_find_system_css(const char* name)
{
    GPtrArray* roots;
    char* path = NULL;
    gboolean prefer_dark = FALSE;
    GtkSettings* settings = gtk_settings_get_default();
    guint i;

    if (!theme_system_name_is_safe(name))
        return NULL;
    if (settings)
        g_object_get(settings, "gtk-application-prefer-dark-theme",
                     &prefer_dark, NULL);
    roots = theme_system_roots();
    for (i = 0; i < roots->len && !path; i++)
    {
        char* root = g_build_filename(g_ptr_array_index(roots, i),
                                      name, NULL);

        path = theme_css_in_root(root, prefer_dark);
        g_free(root);
    }
    g_ptr_array_unref(roots);
    return path;
}

static gint theme_compare_names(gconstpointer a, gconstpointer b)
{
    const char* const* name_a = a;
    const char* const* name_b = b;
    char* folded_a = g_utf8_casefold(*name_a, -1);
    char* folded_b = g_utf8_casefold(*name_b, -1);
    gint result = strcmp(folded_a, folded_b);

    g_free(folded_a);
    g_free(folded_b);
    return result;
}

/* Every installed GTK3 theme name, sorted, first folder winning
 * for a name that exists in several. This scans the theme
 * folders, so it is called only when the Themes tab is shown,
 * never at startup. Caller unrefs the array. */
GPtrArray* pcmanfm_list_system_themes(void)
{
    GPtrArray* names = g_ptr_array_new_with_free_func(g_free);
    GHashTable* seen = g_hash_table_new_full(g_str_hash, g_str_equal,
                                             g_free, NULL);
    GPtrArray* roots = theme_system_roots();
    guint i;

    for (i = 0; i < roots->len; i++)
    {
        GDir* dir = g_dir_open(g_ptr_array_index(roots, i), 0, NULL);
        const char* name;

        if (!dir)
            continue;
        while ((name = g_dir_read_name(dir)) != NULL)
        {
            char* root;
            char* css;

            if (name[0] == '.' || g_hash_table_contains(seen, name))
                continue;
            root = g_build_filename(g_ptr_array_index(roots, i),
                                    name, NULL);
            css = theme_css_in_root(root, FALSE);
            g_free(root);
            if (!css)
                continue; /* no GTK3 stylesheet: not listed */
            g_free(css);
            g_hash_table_add(seen, g_strdup(name));
            g_ptr_array_add(names, g_strdup(name));
        }
        g_dir_close(dir);
    }
    g_ptr_array_unref(roots);
    g_hash_table_unref(seen);
    g_ptr_array_sort(names, theme_compare_names);
    return names;
}

static void on_theme_parsing_error(GtkCssProvider* provider,
                                   GtkCssSection* section, GError* error,
                                   gpointer unused)
{
    static int shown = 0;

    if (shown++ < 5) /* a theme for another GTK version can warn a lot */
        g_warning("theme: %s", error ? error->message : "CSS parsing error");
}

/* ---- making the bundled themes self-contained ----
 *
 * A bundled stylesheet styles only part of GTK. Whatever it leaves
 * out used to come from the desktop theme, so the same theme looked
 * different on every computer. While a bundled theme is chosen the
 * layers are now, bottom to top:
 *   1. Adwaita, built into GTK, in place of the desktop theme: the
 *      same sizes, borders and check marks everywhere;
 *   2. theme_base_css: repaints Adwaita's fixed colors with colors
 *      derived from the named colors of the bundled theme;
 *   3. the bundled stylesheet.
 * "system" and "gtk:<name>" keep the desktop theme underneath. */

#define BG      "@theme_bg_color"
#define FG      "@theme_fg_color"
#define BASE    "@theme_base_color"
#define TEXT    "@theme_text_color"
#define SEL     "@theme_selected_bg_color"
#define SEL_FG  "@theme_selected_fg_color"
#define SHADE(a)     "mix(" BG ", " FG ", " a ")"
#define LINE         "alpha(" FG ", 0.2)"
#define FLAT_PAINT   "background-image: none; box-shadow: none; text-shadow: none; -gtk-icon-shadow: none;"

/* Colors only, no sizes. Within this sheet the usual CSS order
 * applies, so a state comes after the rule it changes. */
static const char theme_base_css[] =
    /* surfaces */
    "window.background, dialog.background, popover.background, .dialog-action-area,"
    "toolbar, .toolbar, menubar, .menubar, statusbar, actionbar > revealer > box, placessidebar"
    " { background-color: " BG "; color: " FG "; " FLAT_PAINT " border-color: " LINE "; }"
    "headerbar, .titlebar"
    " { background-color: " BG "; color: " FG "; " FLAT_PAINT " border-color: " LINE "; }"
    ".view, iconview, textview text, treeview.view, list"
    " { background-color: " BASE "; color: " TEXT "; }"
    ".view:selected, iconview:selected, treeview.view:selected, list row:selected,"
    "placessidebar row:selected, textview text selection, entry selection, label selection"
    " { background-color: " SEL "; color: " SEL_FG "; }"
    /* menus and tooltips */
    "menu, .menu, .context-menu"
    " { background-color: " BG "; color: " FG "; border-color: " LINE "; }"
    "menu menuitem, menubar > menuitem { color: " FG "; text-shadow: none; }"
    "menu menuitem:hover, menubar > menuitem:hover"
    " { background-color: " SEL "; background-image: none; color: " SEL_FG "; }"
    "menu menuitem:disabled, menubar > menuitem:disabled { color: alpha(" FG ", 0.45); }"
    "tooltip.background { background-color: " BASE "; color: " TEXT "; border: 1px solid " LINE "; }"
    "tooltip.background label { color: inherit; }"
    /* buttons */
    "button { background-color: " SHADE("0.06") "; color: " FG "; border-color: alpha(" FG ", 0.25); " FLAT_PAINT " }"
    "button:hover { background-color: " SHADE("0.12") "; }"
    "button:active, button:checked { background-color: mix(" BG ", " SEL ", 0.45); }"
    "button:disabled { background-color: " SHADE("0.03") "; color: alpha(" FG ", 0.45); border-color: alpha(" FG ", 0.15); }"
    "button.flat, button.link, toolbar button, notebook > header button, scrollbar button, placessidebar button"
    " { background-color: transparent; border-color: transparent; }"
    "button.flat:hover, toolbar button:hover { background-color: " SHADE("0.12") "; }"
    "toolbar button:active, toolbar button:checked { background-color: mix(" BG ", " SEL ", 0.45); }"
    "button.suggested-action { background-color: " SEL "; color: " SEL_FG "; border-color: " SEL "; }"
    "button.destructive-action { background-color: mix(@error_color, " BG ", 0.15); color: " SEL_FG "; border-color: @error_color; }"
    "button label, button image, button arrow { color: inherit; }"
    "treeview.view header button { background-color: " BG "; color: " FG "; border-color: " LINE "; }"
    "*:link, button.link label { color: mix(" SEL ", " FG ", 0.25); }"
    /* entries */
    "entry, spinbutton { background-color: " BASE "; color: " TEXT "; border-color: alpha(" FG ", 0.25); caret-color: " TEXT "; " FLAT_PAINT " }"
    "entry:focus, spinbutton:focus { border-color: " SEL "; }"
    "entry:disabled, spinbutton:disabled { background-color: mix(" BASE ", " BG ", 0.5); color: alpha(" TEXT ", 0.45); }"
    "entry image { color: alpha(" TEXT ", 0.6); }"
    "spinbutton entry, spinbutton text { background-color: transparent; color: inherit; }"
    "spinbutton button { background-color: transparent; color: " FG "; }"
    "spinbutton button:hover { background-color: mix(" BASE ", " FG ", 0.1); }"
    /* check boxes, switches, ranges */
    "check, radio { background-color: " BASE "; color: " TEXT "; border-color: alpha(" FG ", 0.35); " FLAT_PAINT " }"
    "check:checked, radio:checked, check:indeterminate, radio:indeterminate"
    " { background-color: " SEL "; background-image: none; color: " SEL_FG "; border-color: " SEL "; }"
    "check:disabled, radio:disabled { background-color: mix(" BASE ", " BG ", 0.5); color: alpha(" TEXT ", 0.45); }"
    "switch { background-color: " SHADE("0.15") "; color: " FG "; border-color: alpha(" FG ", 0.25); " FLAT_PAINT " }"
    "switch:checked { background-color: " SEL "; color: " SEL_FG "; }"
    "switch slider, scale slider { background-color: " SHADE("0.1") "; border-color: alpha(" FG ", 0.3); " FLAT_PAINT " }"
    "scale slider:hover { background-color: " SHADE("0.18") "; }"
    "progressbar trough, scale trough, scale fill, levelbar trough"
    " { background-color: " SHADE("0.15") "; background-image: none; border-color: " LINE "; }"
    "progressbar progress, scale highlight, levelbar block.filled"
    " { background-color: " SEL "; background-image: none; border-color: " SEL "; }"
    /* scroll bars */
    "scrollbar { background-color: " BASE "; background-image: none; border-color: " LINE "; }"
    "scrollbar slider { background-color: alpha(" FG ", 0.35); }"
    "scrollbar slider:hover { background-color: alpha(" FG ", 0.5); }"
    "scrollbar slider:active { background-color: alpha(" FG ", 0.65); }"
    /* tabs */
    "notebook { background-color: " BASE "; }"
    "notebook.frame { border-color: " LINE "; }"
    "notebook > header { background-color: " BG "; border-color: " LINE "; }"
    "notebook > header tab { color: alpha(" FG ", 0.7); background-color: " SHADE("0.04") "; border-color: " LINE "; }"
    "notebook > header tab:checked { color: " FG "; background-color: " BASE "; }"
    "notebook > header tab label { color: inherit; }"
    /* lines and the rest */
    "separator, paned > separator { background-color: " LINE "; background-image: none; }"
    "frame > border, scrolledwindow.frame, viewport.frame { border-color: " LINE "; }"
    "rubberband, .rubberband { background-color: alpha(" SEL ", 0.25); border-color: " SEL "; }"
    "infobar > revealer > box { background-color: " SHADE("0.08") "; color: " FG "; border-color: " LINE "; }";

#undef BG
#undef FG
#undef BASE
#undef TEXT
#undef SEL
#undef SEL_FG
#undef SHADE
#undef LINE
#undef FLAT_PAINT

static GtkCssProvider* base_provider = NULL;
static char* system_theme_name = NULL;
static gboolean theme_settings_pinned = FALSE;

/* Make GtkSettings reload its theme while GTK_THEME, which would
 * override the setting, is out of the way. It is put back at once,
 * so programs started from here still inherit it. */
static void theme_reload_without_env(GtkSettings* settings)
{
    char* env = g_strdup(g_getenv("GTK_THEME"));

    if (env)
        g_unsetenv("GTK_THEME");
    g_object_notify(G_OBJECT(settings), "gtk-theme-name");
    if (env)
        g_setenv("GTK_THEME", env, TRUE);
    g_free(env);
}

/* Undo theme_pin(): back to what the desktop says, and following its
 * later changes again. */
static void theme_unpin(void)
{
    GtkSettings* settings = gtk_settings_get_default();
    GdkScreen* screen = gdk_screen_get_default();

    if (base_provider)
    {
        if (screen)
            gtk_style_context_remove_provider_for_screen(
                screen, GTK_STYLE_PROVIDER(base_provider));
        g_clear_object(&base_provider);
    }
    if (!theme_settings_pinned || !settings)
        return;
    theme_settings_pinned = FALSE;
    /* a reset alone would not bring back a value from settings.ini,
     * so write the old one first; XSETTINGS still wins after the reset */
    g_object_set(settings, "gtk-theme-name", system_theme_name, NULL);
    gtk_settings_reset_property(settings, "gtk-theme-name");
    gtk_settings_reset_property(settings, "gtk-application-prefer-dark-theme");
    g_object_notify(G_OBJECT(settings), "gtk-theme-name");
}

/* Put Adwaita and the derived colors under the bundled theme @name. */
static void theme_pin(GdkScreen* screen, const char* name)
{
    GtkSettings* settings = gtk_settings_get_default();
    GError* err = NULL;

    g_free(system_theme_name);
    g_object_get(settings, "gtk-theme-name", &system_theme_name, NULL);
    theme_settings_pinned = TRUE;
    g_object_set(settings,
                 "gtk-theme-name", "Adwaita",
                 "gtk-application-prefer-dark-theme",
                 (gboolean)(strcmp(name, "breeze") != 0),
                 NULL);
    theme_reload_without_env(settings);

    base_provider = gtk_css_provider_new();
    if (!gtk_css_provider_load_from_data(base_provider, theme_base_css, -1, &err))
        g_warning("theme base CSS: %s", err ? err->message : "?");
    g_clear_error(&err);
    gtk_style_context_add_provider_for_screen(
        screen, GTK_STYLE_PROVIDER(base_provider), FM_CSS_PRIORITY_BASE);
}

const char* pcmanfm_system_theme_name(void)
{
    static char* current = NULL;
    const char* env = g_getenv("GTK_THEME");

    if (env && *env)
        return env;
    if (theme_settings_pinned)
        return system_theme_name;
    g_free(current);
    g_object_get(gtk_settings_get_default(), "gtk-theme-name", &current, NULL);
    return current;
}

gboolean pcmanfm_apply_theme(void)
{
    GdkScreen* screen = gdk_screen_get_default();
    const char* bundled_dir = NULL;
    const char* system_name = NULL;
    char* path;
    GFile* file;
    GError* err = NULL;

    if (!fm_theme_name)
        bundled_dir = "nordic-darker";
    else if (theme_is_bundled_name(fm_theme_name))
        bundled_dir = fm_theme_name;
    else if (g_str_has_prefix(fm_theme_name, "gtk:"))
        system_name = fm_theme_name + 4;

    if (theme_provider)
    {
        if (screen)
            gtk_style_context_remove_provider_for_screen(
                screen, GTK_STYLE_PROVIDER(theme_provider));
        g_clear_object(&theme_provider);
    }
    g_clear_pointer(&theme_css_path, g_free);
    /* before anything reads prefer-dark to pick a "gtk:" variant */
    theme_unpin();

    if (fm_theme_name && g_strcmp0(fm_theme_name, "system") == 0)
        return TRUE;
    if (!bundled_dir && !system_name)
    {
        g_warning("theme: unknown theme \"%s\", using the system theme",
                  fm_theme_name);
        return TRUE;
    }
    if (!screen)
        return FALSE;

    path = bundled_dir ? theme_find_bundled_css(bundled_dir)
                       : theme_find_system_css(system_name);
    if (!path)
    {
        g_warning("theme: \"%s\" stylesheet not found, "
                  "using the system theme",
                  bundled_dir ? bundled_dir : system_name);
        return FALSE;
    }
    pcmanfm_timing("theme stylesheet found");
    theme_provider = gtk_css_provider_new();
    g_signal_connect(theme_provider, "parsing-error",
                     G_CALLBACK(on_theme_parsing_error), NULL);
    file = g_file_new_for_path(path);
    if (!gtk_css_provider_load_from_file(theme_provider, file, &err)
        && err && err->domain != GTK_CSS_PROVIDER_ERROR)
    {
        /* the file itself could not be read; parsing errors are
         * reported above and the rest of the theme still applies */
        g_warning("theme: could not load %s: %s", path, err->message);
        g_clear_error(&err);
        g_object_unref(file);
        g_clear_object(&theme_provider);
        g_free(path);
        return FALSE;
    }
    g_clear_error(&err);
    g_object_unref(file);
    pcmanfm_timing("theme stylesheet parsed");
    gtk_style_context_add_provider_for_screen(
        screen, GTK_STYLE_PROVIDER(theme_provider),
        bundled_dir ? FM_CSS_PRIORITY_THEME
                    : GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    if (bundled_dir)
        theme_pin(screen, bundled_dir);
    theme_css_path = path;
    return TRUE;
}

const char* pcmanfm_theme_css_path(void)
{
    return theme_css_path;
}

/* ---- White-ish foreground color (Preferences > Themes) ----
 *
 * One color for the text and symbolic icons: file labels and side pane rows
 * (selected ones too), menu bar, menus, tool bar (the current icon size too),
 * current tab, status bar and dialog text. Tool bar buttons that are disabled
 * get the theme's gray. It is above the user's gtk.css and the chosen theme,
 * so their own colors do not show. Priority wins over selector specificity
 * between providers, hence the :not() parts: hovered drop-down
 * entries, disabled entries and inactive tabs stay out of these rules to
 * keep the theme's colors. The hovered menu bar title is the exception
 * at the end: neither bundled theme colors it, so without a rule of its
 * own the desktop theme underneath shows through. Labels inherit from
 * the widget that holds them. Folder marks and
 * cut files are painted over the label afterwards and are not affected. */
extern gint fm_fg_mode; /* app-config.c: 0 theme, 1 white, 2 custom */
extern guint fm_fg_rgb; /* app-config.c, 0xRRGGBB */

#define FG_ON  ":not(:selected):not(:disabled)"
#define FG_ITEM  ":not(:hover):not(:disabled)"

/* Rough relative luminance, gamma 2 instead of the sRGB curve:
 * plenty to tell white-on-white from readable. */
static double fg_luminance(const GdkRGBA* c)
{
    return 0.2126 * c->red * c->red + 0.7152 * c->green * c->green
         + 0.0722 * c->blue * c->blue;
}

static double fg_contrast(const GdkRGBA* a, const GdkRGBA* b)
{
    double la = fg_luminance(a), lb = fg_luminance(b);

    if (la < lb)
    {
        double t = la;
        la = lb;
        lb = t;
    }
    return (la + 0.05) / (lb + 0.05);
}

/* A named color of the theme in use, as the CSS below sees it. */
static gboolean fg_theme_color(const char* name, GdkRGBA* c)
{
    GtkStyleContext* ctx = gtk_style_context_new();
    gboolean ok;

    gtk_style_context_set_screen(ctx, gdk_screen_get_default());
    ok = gtk_style_context_lookup_color(ctx, name, c);
    g_object_unref(ctx);
    return ok;
}

void pcmanfm_apply_fg_color(void)
{
    static GtkCssProvider* provider = NULL;
    GdkScreen* screen = gdk_screen_get_default();
    char custom[8];
    const char* color = "@theme_fg_color"; /* follows a change of the theme */
    char* css;
    GError* err = NULL;

    if (!screen)
        return;
    if (fm_fg_mode == 1)
        color = "#FFFFFF";
    else if (fm_fg_mode == 2)
    {
        g_snprintf(custom, sizeof(custom), "#%06X", fm_fg_rgb & 0xffffff);
        color = custom;
    }
    /* A white-ish foreground on a light theme (Breeze) is white on
     * white, and these rules outrank the theme, so check the pair
     * and fall back to the theme's own foreground when they are
     * too close to read. The setting is left alone: back on a
     * dark theme the chosen color returns. */
    {
        GdkRGBA fg, bg, theme_fg;
        gboolean have_fg = TRUE, have_bg;

        if (fm_fg_mode == 1)
            gdk_rgba_parse(&fg, "#FFFFFF");
        else if (fm_fg_mode == 2)
        {
            fg.red = ((fm_fg_rgb >> 16) & 0xff) / 255.0;
            fg.green = ((fm_fg_rgb >> 8) & 0xff) / 255.0;
            fg.blue = (fm_fg_rgb & 0xff) / 255.0;
            fg.alpha = 1.0;
        }
        else
            have_fg = fg_theme_color("theme_fg_color", &fg);
        have_bg = fg_theme_color("theme_bg_color", &bg);
        if (!have_bg && fm_theme_name
            && strcmp(fm_theme_name, "breeze") == 0)
        {
            gdk_rgba_parse(&bg, "#FFFFFF"); /* the bundled light theme */
            have_bg = TRUE;
        }
        if (have_fg && have_bg && fg_contrast(&fg, &bg) < 2.0)
        {
            if (fg_theme_color("theme_fg_color", &theme_fg)
                && fg_contrast(&theme_fg, &bg) >= 2.0)
                color = "@theme_fg_color";
            else
                color = fg_luminance(&bg) > 0.18 ? "#000000" : "#FFFFFF";
        }
    }
    if (!provider)
    {
        provider = gtk_css_provider_new();
        gtk_style_context_add_provider_for_screen(screen,
                GTK_STYLE_PROVIDER(provider),
                FM_CSS_PRIORITY_APP + 2);
    }
    css = g_strdup_printf(
        /* inherited by whatever has no color of its own */
        "window.background, dialog.background,"
        /* file view (all modes) and side pane */
        ".view" FG_ON ", iconview" FG_ON ","
        /* menu bar, menus and right click menu */
        "menubar > menuitem" FG_ITEM ", menu menuitem" FG_ITEM ","
        /* tool bar and location bar */
        "toolbar, toolbar button:not(:disabled):not(:checked),"
        "toolbar entry:not(:disabled),"
        ".fm-location:not(:disabled), .fm-location button:not(:disabled),"
        /* side pane title, current tab, status bar */
        ".fm-side-split button:not(:disabled), notebook tab:checked,"
        ".compact-statusbar label:not(:disabled),"
        ".compact-statusbar entry:not(:disabled), .fm-find-popup entry,"
        /* text of the Preferences and message dialogs */
        ".fm-pref-compact stack label" FG_ON ", messagedialog label" FG_ON
        " { color: %s; }"
        /* the parts inside them, the boxes in between included: "inherit"
         * takes the color of the direct parent. Not "*" for menus, which
         * would undo the theme's dimming of the accelerators. */
        "menubar > menuitem" FG_ITEM " label, menubar > menuitem" FG_ITEM " box,"
        "menu menuitem" FG_ITEM " label, menu menuitem" FG_ITEM " accellabel,"
        "menu menuitem" FG_ITEM " box,"
        "toolbar button:not(:disabled):not(:checked) *,"
        ".fm-location button:not(:disabled) *,"
        ".fm-side-split button:not(:disabled) *, notebook tab:checked box,"
        "notebook tab:checked label"
        " { color: inherit; }"
        /* also when selected: file labels, side pane rows, the current icon size */
        ".view:selected, iconview:selected, .fm-zoom-button button:checked,"
        ".fm-zoom-button button:checked * { color: %s; }"
        /* tool bar buttons that cannot be used now: the theme's gray */
        "toolbar button:disabled, toolbar button:disabled *"
        " { color: @insensitive_fg_color; }"
        /* the line between the groups of Places: the color of the side pane's
         * divider (paned_style_divider() in tab-page.c) */
        ".fm-side-split treeview.view.separator:not(:selected)"
        " { color: @theme_bg_color; }"
        /* the hovered/open menu bar title, left out above: halfway
         * between the foreground and the theme's selection color, so
         * it is tinted like Nordic's underline under it and still
         * readable, in whichever theme is chosen. Child combinators
         * only: for CSS the drop-down menu hangs below its title,
         * so a descendant selector would color the whole menu */
        "menubar > menuitem:hover:not(:disabled),"
        "menubar > menuitem:hover:not(:disabled) > label,"
        "menubar > menuitem:hover:not(:disabled) > box,"
        "menubar > menuitem:hover:not(:disabled) > box > label"
        " { color: mix(%s, @theme_selected_bg_color, 0.5); }",
        color, color, color);
    if (!gtk_css_provider_load_from_data(provider, css, -1, &err))
        g_warning("foreground color CSS: %s", err ? err->message : "?");
    g_clear_error(&err);
    g_free(css);
}

/* ---- dialog colors from the chosen theme ----
 *
 * Preferences takes its widget colors from the chosen theme, and
 * every other dialog was left on the Adwaita light underlay the
 * memory backend leaves behind: libfm's progress window and its
 * ask-rename, error and properties dialogs, and this program's
 * Rename, Find Files, message and file chooser dialogs. They are
 * plain GtkDialogs in this process, libfm's included, so one
 * screen-wide provider scoped to dialog and messagedialog themes
 * them all. Same rules as Preferences, only the six named colors
 * every theme defines, so a bundled or external theme decides
 * these colors and a theme change restyles open dialogs live.
 * Preferences keeps its own rules on top: its class selectors are
 * more specific than these. The foreground color provider is one
 * priority above this, so dialog text still follows it, while
 * button and progress bar colors come from here. */
static void apply_dialog_colors(void)
{
    static GtkCssProvider* provider = NULL;
    GdkScreen* screen = gdk_screen_get_default();
    GError* err = NULL;
    const char* css =
        "dialog.background, messagedialog.background { background-color: @theme_bg_color; color: @theme_fg_color; }"
        "dialog .dialog-action-area, messagedialog .dialog-action-area { background-color: @theme_bg_color; border-top-style: none; border-top-width: 0; box-shadow: none; }"
        "dialog headerbar, messagedialog headerbar { background-color: @theme_bg_color; color: @theme_fg_color; border-color: alpha(@theme_fg_color, 0.2); }"
        "dialog button, messagedialog button { background-color: mix(@theme_bg_color, @theme_fg_color, 0.06); background-image: none; color: @theme_fg_color; box-shadow: none; text-shadow: none; border-color: alpha(@theme_fg_color, 0.25); }"
        "dialog button:hover, messagedialog button:hover { background-color: mix(@theme_bg_color, @theme_fg_color, 0.12); }"
        "dialog button:active, messagedialog button:active, dialog button:checked, messagedialog button:checked { background-color: mix(@theme_bg_color, @theme_selected_bg_color, 0.45); }"
        "dialog button:disabled, messagedialog button:disabled { background-color: mix(@theme_bg_color, @theme_fg_color, 0.03); color: alpha(@theme_fg_color, 0.45); border-color: alpha(@theme_fg_color, 0.15); }"
        "dialog button.flat, messagedialog button.flat, dialog button.link, messagedialog button.link, dialog notebook > header > button, messagedialog notebook > header > button, dialog scrollbar button, messagedialog scrollbar button { background-color: transparent; background-image: none; border-color: transparent; box-shadow: none; }"
        "dialog button.suggested-action, messagedialog button.suggested-action { background-color: @theme_selected_bg_color; background-image: none; color: @theme_selected_fg_color; border-color: @theme_selected_bg_color; }"
        "dialog button.suggested-action:hover, messagedialog button.suggested-action:hover { background-color: mix(@theme_selected_bg_color, @theme_fg_color, 0.15); }"
        "dialog button.destructive-action, messagedialog button.destructive-action { background-color: mix(#e01b24, @theme_bg_color, 0.15); background-image: none; color: #ffffff; border-color: #e01b24; }"
        "dialog button label, messagedialog button label, dialog button image, messagedialog button image { color: inherit; }"
        "dialog entry, messagedialog entry, dialog spinbutton, messagedialog spinbutton { background-color: @theme_base_color; background-image: none; color: @theme_text_color; box-shadow: none; text-shadow: none; border-color: alpha(@theme_fg_color, 0.25); }"
        "dialog entry:focus, messagedialog entry:focus, dialog spinbutton:focus, messagedialog spinbutton:focus { border-color: @theme_selected_bg_color; }"
        "dialog entry:disabled, messagedialog entry:disabled, dialog spinbutton:disabled, messagedialog spinbutton:disabled { background-color: mix(@theme_base_color, @theme_bg_color, 0.5); color: alpha(@theme_text_color, 0.45); }"
        "dialog entry selection, messagedialog entry selection { background-color: @theme_selected_bg_color; color: @theme_selected_fg_color; }"
        "dialog entry image, messagedialog entry image { color: alpha(@theme_text_color, 0.6); }"
        "dialog spinbutton text, messagedialog spinbutton text { background-color: transparent; color: inherit; }"
        "dialog spinbutton button, messagedialog spinbutton button { background-color: transparent; background-image: none; color: @theme_fg_color; box-shadow: none; border-color: alpha(@theme_fg_color, 0.25); }"
        "dialog spinbutton button:hover, messagedialog spinbutton button:hover { background-color: mix(@theme_base_color, @theme_fg_color, 0.1); }"
        "dialog spinbutton button:disabled, messagedialog spinbutton button:disabled { color: alpha(@theme_fg_color, 0.4); }"
        "dialog combobox arrow, messagedialog combobox arrow, dialog expander arrow, messagedialog expander arrow { color: @theme_fg_color; }"
        "dialog check, messagedialog check, dialog radio, messagedialog radio { background-color: @theme_base_color; background-image: none; color: @theme_text_color; box-shadow: none; border-color: alpha(@theme_fg_color, 0.35); }"
        "dialog check:checked, messagedialog check:checked, dialog radio:checked, messagedialog radio:checked, dialog check:indeterminate, messagedialog check:indeterminate, dialog radio:indeterminate, messagedialog radio:indeterminate { background-color: @theme_selected_bg_color; color: @theme_selected_fg_color; border-color: @theme_selected_bg_color; }"
        "dialog check:disabled, messagedialog check:disabled, dialog radio:disabled, messagedialog radio:disabled { background-color: mix(@theme_base_color, @theme_bg_color, 0.5); color: alpha(@theme_text_color, 0.45); }"
        "dialog progressbar, messagedialog progressbar { color: @theme_fg_color; }"
        "dialog progressbar trough, messagedialog progressbar trough, dialog scale trough, messagedialog scale trough, dialog scale fill, messagedialog scale fill { background-color: mix(@theme_bg_color, @theme_fg_color, 0.15); background-image: none; border-color: alpha(@theme_fg_color, 0.2); }"
        "dialog progressbar progress, messagedialog progressbar progress, dialog scale highlight, messagedialog scale highlight { background-color: @theme_selected_bg_color; background-image: none; border-color: @theme_selected_bg_color; }"
        "dialog progressbar trough:disabled, messagedialog progressbar trough:disabled, dialog progressbar progress:disabled, messagedialog progressbar progress:disabled { background-color: mix(@theme_bg_color, @theme_fg_color, 0.08); color: alpha(@theme_fg_color, 0.45); }"
        "dialog scale slider, messagedialog scale slider { background-color: mix(@theme_bg_color, @theme_fg_color, 0.1); background-image: none; box-shadow: none; border-color: alpha(@theme_fg_color, 0.3); }"
        "dialog scale slider:hover, messagedialog scale slider:hover { background-color: mix(@theme_bg_color, @theme_fg_color, 0.18); }"
        "dialog switch, messagedialog switch { background-color: mix(@theme_bg_color, @theme_fg_color, 0.15); background-image: none; color: @theme_fg_color; border-color: alpha(@theme_fg_color, 0.25); }"
        "dialog switch:checked, messagedialog switch:checked { background-color: @theme_selected_bg_color; color: @theme_selected_fg_color; }"
        "dialog switch slider, messagedialog switch slider { background-color: mix(@theme_bg_color, @theme_fg_color, 0.08); background-image: none; box-shadow: none; border-color: alpha(@theme_fg_color, 0.3); }"
        "dialog scrollbar, messagedialog scrollbar { background-color: transparent; background-image: none; border-color: transparent; }"
        "dialog scrollbar slider, messagedialog scrollbar slider { background-color: alpha(@theme_fg_color, 0.35); background-image: none; border-color: transparent; }"
        "dialog scrollbar slider:hover, messagedialog scrollbar slider:hover { background-color: alpha(@theme_fg_color, 0.5); }"
        "dialog scrollbar slider:active, messagedialog scrollbar slider:active { background-color: alpha(@theme_fg_color, 0.65); }"
        "dialog separator, messagedialog separator { background-color: alpha(@theme_fg_color, 0.2); }"
        "dialog frame > border, messagedialog frame > border { border-color: alpha(@theme_fg_color, 0.2); }"
        "dialog treeview.view, messagedialog treeview.view, dialog list, messagedialog list, dialog textview text, messagedialog textview text, dialog iconview, messagedialog iconview { background-color: @theme_base_color; color: @theme_text_color; }"
        "dialog treeview.view:selected, messagedialog treeview.view:selected, dialog list row:selected, messagedialog list row:selected, dialog iconview:selected, messagedialog iconview:selected { background-color: @theme_selected_bg_color; color: @theme_selected_fg_color; }"
        "dialog treeview.view header button, messagedialog treeview.view header button { background-color: @theme_bg_color; color: @theme_fg_color; }"
        "dialog notebook > header, messagedialog notebook > header { background-color: @theme_bg_color; border-color: alpha(@theme_fg_color, 0.2); }"
        "dialog notebook tab, messagedialog notebook tab { color: alpha(@theme_fg_color, 0.7); background-color: mix(@theme_bg_color, @theme_fg_color, 0.04); border-color: alpha(@theme_fg_color, 0.2); }"
        "dialog notebook tab:checked, messagedialog notebook tab:checked { color: @theme_fg_color; background-color: @theme_base_color; }"
        "tooltip.background { background-color: @theme_base_color; color: @theme_text_color; border: 1px solid alpha(@theme_fg_color, 0.25); }"
        "popover.background { background-color: @theme_bg_color; color: @theme_fg_color; border-color: alpha(@theme_fg_color, 0.25); }"
        "popover list, popover treeview.view { background-color: @theme_base_color; color: @theme_text_color; }"
        "popover list row:selected, popover treeview.view:selected { background-color: @theme_selected_bg_color; color: @theme_selected_fg_color; }"
        "popover button { background-color: transparent; background-image: none; color: @theme_fg_color; border-color: transparent; box-shadow: none; text-shadow: none; }"
        "popover button:hover { background-color: mix(@theme_bg_color, @theme_fg_color, 0.12); }";

    if (!screen || provider)
        return;
    provider = gtk_css_provider_new();
    if (!gtk_css_provider_load_from_data(provider, css, -1, &err))
        g_warning("dialog colors CSS: %s", err ? err->message : "?");
    g_clear_error(&err);
    gtk_style_context_add_provider_for_screen(
        screen, GTK_STYLE_PROVIDER(provider),
        FM_CSS_PRIORITY_APP + 1);
}

/* ---- hover popup (Preferences > Display > Hover Popup) ----
 *
 * The hover popup is the tooltip: its font and the room around its
 * text, in one screen-wide provider above the dialog colors and the
 * foreground color, so neither a theme nor the user's gtk.css
 * repaints it. The padding is set on the tooltip label with the
 * tooltip window's own padding zeroed. GTK puts that label in a
 * box with hard-coded 6 px widget margins on every side, on top
 * of any CSS, so the box gets a CSS margin of -6 px to cancel
 * them and the chosen padding is the room around the text, not
 * the room on top of GTK's. Below zero, where CSS padding cannot
 * go, the value becomes a negative label margin instead, pulling
 * the edges in past whatever room is left. Called at startup and
 * again from Preferences on every change. */
extern char* fm_hover_popup_font; /* app-config.c */
extern gint fm_hover_popup_pad_vertical, fm_hover_popup_pad_horizontal;

void pcmanfm_apply_hover_popup(void)
{
    static GtkCssProvider* provider = NULL;
    static char* loaded = NULL; /* the CSS the provider already carries */
    GdkScreen* screen = gdk_screen_get_default();
    char *font, *css;
    GError* err = NULL;

    if (!screen)
        return;
    font = font_to_css(fm_hover_popup_font, 0, TRUE); /* no font set: the theme's */
    css = g_strdup_printf("tooltip.background { padding: 0; %s }"
                          "tooltip.background box"
                          " { margin: -6px; padding: 0; }"
                          "tooltip.background label"
                          " { padding: %dpx %dpx; margin: %dpx %dpx; %s }",
                          font,
                          MAX(fm_hover_popup_pad_vertical, 0),
                          MAX(fm_hover_popup_pad_horizontal, 0),
                          MIN(fm_hover_popup_pad_vertical, 0),
                          MIN(fm_hover_popup_pad_horizontal, 0),
                          font);
    g_free(font);
    if (g_strcmp0(css, loaded) == 0)
    {
        g_free(css);
        return;
    }
    if (!provider)
    {
        provider = gtk_css_provider_new();
        gtk_style_context_add_provider_for_screen(
            screen, GTK_STYLE_PROVIDER(provider),
            FM_CSS_PRIORITY_APP + 3);
    }
    g_free(loaded);
    loaded = css;
    if (!gtk_css_provider_load_from_data(provider, css, -1, &err))
        g_warning("hover popup CSS: %s", err ? err->message : "?");
    g_clear_error(&err);
}

/* ---- icon theme (Preferences > Themes > Icon theme) ----
 *
 * "pcmanfm_a_dark_theme" (the default) and
 * "pcmanfm_a_somewhat_lighter_theme" are the bundled icon
 * themes in PACKAGE_DATA_DIR/icons/<name>: their parent
 * folder goes on the icon theme search path and
 * gtk-icon-theme-name is set to the chosen one in this
 * process only. Icons they do not have inherit Adwaita,
 * per their index.theme. "system" puts back the desktop's
 * icon theme name, which is captured before a bundled theme
 * overrides it and tracked while System is selected, so
 * later desktop changes show through. Nothing is copied
 * into the user's folders. */
#define BUNDLED_ICON_THEME_DARK "pcmanfm_a_dark_theme"
#define BUNDLED_ICON_THEME_LIGHTER "pcmanfm_a_somewhat_lighter_theme"
static char* system_icon_theme_name = NULL; /* the desktop's, captured */
static char* bundled_icon_theme_dir = NULL; /* non-NULL when in use */
static gboolean icon_theme_applying = FALSE;

static gboolean icon_theme_is_bundled_name(const char* name)
{
    return g_strcmp0(name, BUNDLED_ICON_THEME_DARK) == 0
           || g_strcmp0(name, BUNDLED_ICON_THEME_LIGHTER) == 0;
}

/* The bundled theme chosen, or NULL for System / an unknown
 * value. No value configured means the dark theme. */
static const char* icon_theme_bundled_name(void)
{
    if (!fm_icon_theme_name)
        return BUNDLED_ICON_THEME_DARK;
    return icon_theme_is_bundled_name(fm_icon_theme_name)
           ? fm_icon_theme_name : NULL;
}

static void icon_theme_capture_system_name(GtkSettings* settings)
{
    char* name = NULL;

    g_object_get(settings, "gtk-icon-theme-name", &name, NULL);
    if (name && !icon_theme_is_bundled_name(name))
    {
        g_free(system_icon_theme_name);
        system_icon_theme_name = name;
    }
    else
        g_free(name);
}

static void icon_theme_set_name(GtkSettings* settings, const char* name)
{
    if (!name)
        return;
    icon_theme_applying = TRUE;
    g_object_set(settings, "gtk-icon-theme-name", name, NULL);
    icon_theme_applying = FALSE;
}

static void on_icon_theme_name_changed(GtkSettings* settings,
                                       GParamSpec* pspec, gpointer unused)
{
    char* name = NULL;
    const char* bundled = icon_theme_bundled_name();

    if (icon_theme_applying)
        return;
    g_object_get(settings, "gtk-icon-theme-name", &name, NULL);
    if (name && !icon_theme_is_bundled_name(name))
    {
        g_free(system_icon_theme_name);
        system_icon_theme_name = g_strdup(name);
    }
    if (bundled && bundled_icon_theme_dir
        && g_strcmp0(name, bundled) != 0)
        icon_theme_set_name(settings, bundled);
    g_free(name);
}

gboolean pcmanfm_apply_icon_theme(void)
{
    GtkSettings* settings = gtk_settings_get_default();
    static gboolean watching = FALSE;
    char* dir;
    char* index;
    char* parent;
    const char* bundled;
    GtkIconTheme* icon_theme;
    gchar** search_path = NULL;
    gint n = 0, i;
    gboolean found = FALSE;

    if (!settings)
        return FALSE;
    icon_theme_capture_system_name(settings);
    if (!watching)
    {
        g_signal_connect(settings, "notify::gtk-icon-theme-name",
                         G_CALLBACK(on_icon_theme_name_changed), NULL);
        watching = TRUE;
    }

    if (fm_icon_theme_name && g_strcmp0(fm_icon_theme_name, "system") == 0)
    {
        g_clear_pointer(&bundled_icon_theme_dir, g_free);
        icon_theme_set_name(settings, system_icon_theme_name);
        return TRUE;
    }
    bundled = icon_theme_bundled_name();
    if (!bundled)
    {
        g_warning("icon theme: unknown icon theme \"%s\", "
                  "using the system icon theme", fm_icon_theme_name);
        g_clear_pointer(&bundled_icon_theme_dir, g_free);
        icon_theme_set_name(settings, system_icon_theme_name);
        return TRUE;
    }

    dir = g_build_filename(PACKAGE_DATA_DIR, "icons",
                           bundled, NULL);
    index = g_build_filename(dir, "index.theme", NULL);
    if (!g_file_test(index, G_FILE_TEST_IS_REGULAR))
    {
        g_warning("icon theme: %s not found, "
                  "using the system icon theme", index);
        g_free(index);
        g_free(dir);
        g_clear_pointer(&bundled_icon_theme_dir, g_free);
        icon_theme_set_name(settings, system_icon_theme_name);
        return FALSE;
    }
    g_free(index);

    parent = g_build_filename(PACKAGE_DATA_DIR, "icons", NULL);
    icon_theme = gtk_icon_theme_get_default();
    gtk_icon_theme_get_search_path(icon_theme, &search_path, &n);
    for (i = 0; i < n; i++)
        if (g_strcmp0(search_path[i], parent) == 0)
            found = TRUE;
    g_strfreev(search_path);
    if (!found)
        gtk_icon_theme_prepend_search_path(icon_theme, parent);
    g_free(parent);

    g_free(bundled_icon_theme_dir);
    bundled_icon_theme_dir = dir;
    icon_theme_set_name(settings, bundled);
    return TRUE;
}

const char* pcmanfm_icon_theme_dir(void)
{
    return bundled_icon_theme_dir;
}

const char* pcmanfm_system_icon_theme_name(void)
{
    GtkSettings* settings = gtk_settings_get_default();

    if (!system_icon_theme_name && settings)
        icon_theme_capture_system_name(settings);
    return system_icon_theme_name;
}
#else
gboolean pcmanfm_apply_theme(void)
{
    return TRUE;
}

const char* pcmanfm_system_theme_name(void)
{
    return NULL;
}

const char* pcmanfm_theme_css_path(void)
{
    return NULL;
}

GPtrArray* pcmanfm_list_system_themes(void)
{
    return g_ptr_array_new_with_free_func(g_free);
}

void pcmanfm_apply_fg_color(void)
{
}

static void apply_dialog_colors(void)
{
}

void pcmanfm_apply_hover_popup(void)
{
}

gboolean pcmanfm_apply_icon_theme(void)
{
    return TRUE;
}

const char* pcmanfm_icon_theme_dir(void)
{
    return NULL;
}

const char* pcmanfm_system_icon_theme_name(void)
{
    return NULL;
}
#endif

static void on_config_changed(FmAppConfig *cfg, gpointer _unused)
{
    pcmanfm_save_config(FALSE);
}

/* The fonts the default conf names, bundled below
 * PACKAGE_DATA_DIR/fonts with their licence files. They are
 * registered as application fonts, so they resolve by family
 * name ("SauceCodePro Nerd Font", "FiraCode Nerd Font
 * Propo", ...) without being installed system-wide or copied
 * anywhere. A missing file is simply skipped by fontconfig,
 * and the family then falls back like any uninstalled font.
 * Registered before GTK starts, while fontconfig has not built its
 * font set yet: added then, the files are just noted, added after
 * gtk_init each one makes fontconfig rebuild the set. */
static void register_bundled_fonts(void)
{
    static const char* const fonts[] = {
        "SauceCodeProNerdFont-Regular.ttf",
        "SauceCodeProNerdFont-Bold.ttf",
        "FiraCodeNerdFont-Bold.ttf",
        "FiraCodeNerdFontPropo-Bold.ttf",
        NULL
    };
    FcConfig* config = FcConfigGetCurrent();
    int i;

    if(!config)
        return;
    for(i = 0; fonts[i]; i++)
    {
        char* path = g_build_filename(PACKAGE_DATA_DIR, "fonts",
                                      fonts[i], NULL);
        FcConfigAppFontAddFile(config, (const FcChar8*)path);
        pcmanfm_timing(fonts[i]);
        g_free(path);
    }
}

/* ---- startup timing: PCMANFM_DEBUG_TIMING=1 pcmanfm ----
 * One line per stage on stderr: the time since the first stage and since
 * the stage before it, so a slow opening can be blamed on a stage instead
 * of on the whole program. Off (and free, one cached getenv) unless the
 * variable is set. */
void pcmanfm_timing(const char* stage)
{
    static int enabled = -1;
    static gint64 t0 = 0, last = 0;
    gint64 now;

    if (enabled < 0)
    {
        const char* e = g_getenv("PCMANFM_DEBUG_TIMING");

        enabled = e && e[0] && e[0] != '0';
    }
    if (!enabled)
        return;
    now = g_get_monotonic_time();
    if (!t0)
        t0 = last = now;
    g_printerr("[timing %7.1f ms, +%6.1f] %s\n",
               (now - t0) / 1000.0, (now - last) / 1000.0, stage);
    last = now;
}

/* The memory GSettings backend skips the dconf round trip in
 * gtk_init, and dialogs no longer need the desktop theme under
 * them, but the cursor theme and size lived in dconf too, so the
 * loading cursor came out at the default size. Read just those
 * two back asynchronously, from an idle, and set them on
 * GtkSettings directly. The child must not inherit the memory
 * backend, or it reads the defaults back instead of dconf.
 *
 * The read starts early so it runs in parallel with startup,
 * but the result is held: applying it as soon as gsettings
 * answers lands in the middle of the first tab and the toolbar
 * draw. The apply waits for a timeout started with the spawn,
 * by which time the shell has settled; a slower read applies
 * on arrival instead. */
static char* cursor_theme_pending = NULL;
static int cursor_size_pending = 0;
static gboolean cursor_read_done = FALSE;
static gboolean cursor_apply_due = FALSE;

static void maybe_apply_cursor_settings(void)
{
    char* theme;
    int size;

    if (!cursor_read_done || !cursor_apply_due)
        return;
    cursor_read_done = FALSE; /* apply once */
    theme = cursor_theme_pending;
    size = cursor_size_pending;
    cursor_theme_pending = NULL;
    cursor_size_pending = 0;
    if (theme && *theme)
        g_object_set(gtk_settings_get_default(),
                     "gtk-cursor-theme-name", theme, NULL);
    if (size > 0)
        g_object_set(gtk_settings_get_default(),
                     "gtk-cursor-theme-size", size, NULL);
    if (theme || size > 0)
    {
        char* stage = g_strdup_printf("cursor settings restored: %s %d",
                                      theme ? theme : "?", size);

        pcmanfm_timing(stage);
        g_free(stage);
    }
    g_free(theme);
}

static gboolean cursor_apply_timeout(gpointer data)
{
    (void)data;
    cursor_apply_due = TRUE;
    maybe_apply_cursor_settings();
    return FALSE;
}

static void on_cursor_settings_read(GObject* source, GAsyncResult* res,
                                    gpointer data)
{
    GSubprocess* proc = G_SUBPROCESS(source);
    char* out = NULL;
    char** lines;
    int i;

    (void)data;
    if (!g_subprocess_communicate_utf8_finish(proc, res, &out, NULL, NULL)
        || !out)
    {
        g_free(out);
        g_object_unref(proc);
        cursor_read_done = TRUE;
        maybe_apply_cursor_settings();
        return;
    }
    lines = g_strsplit(out, "\n", -1);
    for (i = 0; lines[i]; i++)
    {
        char* p = strstr(lines[i], " cursor-size ");

        if (p)
            cursor_size_pending = atoi(p + strlen(" cursor-size "));
        else if (strstr(lines[i], " cursor-theme "))
        {
            char* first = strchr(lines[i], '\'');
            char* last = strrchr(lines[i], '\'');

            if (first && first != last)
            {
                g_free(cursor_theme_pending);
                cursor_theme_pending =
                    g_strndup(first + 1, last - first - 1);
            }
        }
    }
    g_strfreev(lines);
    g_free(out);
    g_object_unref(proc);
    cursor_read_done = TRUE;
    maybe_apply_cursor_settings();
}

static gboolean restore_cursor_settings(gpointer data)
{
    GSubprocessLauncher* launcher;
    GSubprocess* proc;

    (void)data;
    launcher = g_subprocess_launcher_new(
        G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE);
    g_subprocess_launcher_unsetenv(launcher, "GSETTINGS_BACKEND");
    proc = g_subprocess_launcher_spawn(launcher, NULL,
                                       "gsettings", "list-recursively",
                                       "org.gnome.desktop.interface",
                                       NULL);
    g_object_unref(launcher);
    if (proc)
    {
        g_subprocess_communicate_utf8_async(proc, NULL, NULL,
                                            on_cursor_settings_read, NULL);
        /* hold the apply until startup has settled: after the
         * first tab and the toolbar draw, around the deferred
         * window icon */
        g_timeout_add(450, cursor_apply_timeout, NULL);
    }
    else
        g_warning("cursor settings: could not run gsettings");
    return FALSE;
}


/* gdk-pixbuf decodes png and svg through sandboxed glycin loader
 * processes, spawned on first use per format and cached after.
 * First use used to be side pane mode set, paying both spawns
 * serially on the main thread under load. Decoding a 1x1 png and
 * a tiny svg here, in a thread at main entry, spawns both loaders
 * in parallel with the rest of startup. */
static void warm_one_loader(const char* type, const guchar* data, gsize len)
{
    GdkPixbufLoader* loader = gdk_pixbuf_loader_new_with_type(type, NULL);
    if (!loader)
        return;
    gdk_pixbuf_loader_write(loader, data, len, NULL);
    gdk_pixbuf_loader_close(loader, NULL);
    g_object_unref(loader);
}

static gpointer warm_glycin_loaders(gpointer unused)
{
    static const guchar png_1x1[] = {
        0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00,
        0x00, 0x0d, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x01,
        0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0x1f,
        0x15, 0xc4, 0x89, 0x00, 0x00, 0x00, 0x0a, 0x49, 0x44, 0x41,
        0x54, 0x78, 0x9c, 0x63, 0x00, 0x01, 0x00, 0x00, 0x05, 0x00,
        0x01, 0x0d, 0x0a, 0x2d, 0xb4, 0x00, 0x00, 0x00, 0x00, 0x49,
        0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82
    };
    static const char svg_1x1[] =
        "<svg xmlns='http://www.w3.org/2000/svg' width='1' height='1'>"
        "<rect width='1' height='1'/></svg>";
    (void)unused;
    warm_one_loader("png", png_1x1, sizeof(png_1x1));
    warm_one_loader("svg", (const guchar*)svg_1x1, sizeof(svg_1x1) - 1);
    pcmanfm_timing("glycin loaders warmed");
    return NULL;
}

int main(int argc, char** argv)
{
    FmConfig* config;
    GError* err = NULL;
    SingleInstData inst;
#if FM_CHECK_VERSION(1, 2, 0)
    GList *l;
#endif

#ifdef ENABLE_NLS
    bindtextdomain ( GETTEXT_PACKAGE, PACKAGE_LOCALE_DIR );
    bind_textdomain_codeset ( GETTEXT_PACKAGE, "UTF-8" );
    textdomain ( GETTEXT_PACKAGE );
#endif

    pcmanfm_timing("main entered");
    g_thread_unref(g_thread_new("glycin-warm", warm_glycin_loaders, NULL));

    /* an exported but blank GIO_USE_VFS makes GIO try to load a
     * module named "" during gtk_init; empty is never a valid
     * module list, so drop it. A real value is left alone. */
    if (g_getenv("GIO_USE_VFS") && !*g_getenv("GIO_USE_VFS"))
        g_unsetenv("GIO_USE_VFS");

    /* GTK reads its settings through GSettings during gtk_init,
     * and the dconf round trip costs about 106 ms here. The app
     * applies its own theme, icon theme and fonts from its own
     * config, Preferences and the other dialogs take their
     * widget colors from the chosen theme, and the cursor theme
     * and size are restored from dconf in an idle, so schema
     * defaults are fine for the rest. An explicitly set backend
     * is left alone. */
    if (!g_getenv("GSETTINGS_BACKEND"))
        g_setenv("GSETTINGS_BACKEND", "memory", TRUE);

    register_bundled_fonts();
    pcmanfm_timing("bundled fonts registered");

    /* initialize GTK+ and parse the command line arguments */
    if(G_UNLIKELY(!gtk_init_with_args(&argc, &argv, " ", opt_entries, GETTEXT_PACKAGE, &err)))
    {
        g_printf("%s\n", err->message);
        g_error_free(err);
        return 1;
    }

    pcmanfm_timing("gtk_init done");

    /* with the memory backend, read the cursor theme and size
     * from dconf in an idle, off the startup path; the apply is
     * held until startup has settled */
    if (g_strcmp0(g_getenv("GSETTINGS_BACKEND"), "memory") == 0)
        g_idle_add(restore_cursor_settings, NULL);

    /* ensure that there is only one instance of pcmanfm. */
    inst.prog_name = "pcmanfm";
    inst.cb = single_inst_cb;
    inst.opt_entries = opt_entries + 3;
    inst.screen_num = gdk_x11_get_default_screen();
    switch(single_inst_init(&inst))
    {
    case SINGLE_INST_CLIENT: /* we're not the first instance. */
        single_inst_finalize(&inst);
        gdk_notify_startup_complete();
        return 0;
    case SINGLE_INST_ERROR: /* error happened. */
        single_inst_finalize(&inst);
        return 1;
    case SINGLE_INST_SERVER: ; /* FIXME */
    }

    pcmanfm_timing("single instance check done");

    if(pipe(signal_pipe) == 0)
    {
        GIOChannel* ch = g_io_channel_unix_new(signal_pipe[0]);
        g_io_add_watch(ch, G_IO_IN|G_IO_PRI, (GIOFunc)on_unix_signal, NULL);
        g_io_channel_set_encoding(ch, NULL, NULL);
        g_io_channel_unref(ch);

        /* intercept signals */
        // signal( SIGPIPE, SIG_IGN );
        signal( SIGHUP, unix_signal_handler );
        signal( SIGTERM, unix_signal_handler );
        signal( SIGINT, unix_signal_handler );
    }

    config = fm_app_config_new(); /* this automatically load libfm config file. */
    pcmanfm_timing("libfm config created");

    fm_gtk_init(config);
    pcmanfm_timing("fm_gtk_init done");
    install_file_ops_watch();
    pcmanfm_timing("file ops watch installed");

#if FM_CHECK_VERSION(1, 2, 0)
    /* register our modules */
    fm_modules_add_directory(PACKAGE_MODULES_DIR);
    fm_module_register_tab_page_status();
#endif

#if FM_CHECK_VERSION(1, 0, 2)
#  if !FM_CHECK_VERSION(1, 2, 0)
    /* the sort_by value isn't loaded with LibFM 1.1.x so we need a workaround */
    /* a little trick to initialize FmFolderModel class */
    gpointer null_model = fm_folder_model_new(NULL, FALSE);
    g_object_unref(null_model);
#  endif
#endif

    /* load pcmanfm-specific config file */
    fm_app_config_load_from_profile(FM_APP_CONFIG(config), profile);
    pcmanfm_timing("profile config loaded");
    pcmanfm_apply_theme(); /* Preferences > Themes, before any window is made */
    pcmanfm_timing("theme applied");
    pcmanfm_apply_fg_color();
    pcmanfm_timing("foreground color applied");
    apply_dialog_colors();
    pcmanfm_timing("dialog colors applied");
    pcmanfm_apply_hover_popup();
    pcmanfm_timing("hover popup applied");
    pcmanfm_apply_icon_theme();
    pcmanfm_timing("icon theme applied");
    g_signal_connect(config, "changed::saved_search", G_CALLBACK(on_config_changed), NULL);

    /* the main part */
    pcmanfm_timing("entering pcmanfm_run");
    if(pcmanfm_run(gdk_screen_get_number(gdk_screen_get_default())))
    {
        first_run = FALSE;
        fm_volume_manager_init();
#if !GTK_CHECK_VERSION(3, 6, 0)
        GDK_THREADS_ENTER();
#endif
        pcmanfm_timing("entering gtk_main (the window should be up)");
        gtk_main();
        /* g_debug("main loop ended"); */
#if !GTK_CHECK_VERSION(3, 6, 0)
        GDK_THREADS_LEAVE();
#endif

        single_inst_finalize(&inst); /* a new pcmanfm must not talk to a process that is leaving */
        if(save_config_idle)
        {
            pcmanfm_save_config(TRUE);
            g_source_remove(save_config_idle);
            save_config_idle = 0;
        }
        start_exit_watchdog(); /* from here on, hanging is not allowed */
        fm_volume_manager_finalize();
    }

#if FM_CHECK_VERSION(1, 2, 0)
    for (l = _tab_page_modules; l; l = l->next)
        if (((FmTabPageStatusInit*)l->data)->finalize)
            ((FmTabPageStatusInit*)l->data)->finalize();
    fm_module_unregister_type("tab_page_status");
    g_list_free(_tab_page_modules);
    _tab_page_modules = NULL;
#endif

    single_inst_finalize(&inst);
    fm_gtk_finalize();

    g_object_unref(config);
    return 0;
}

static gboolean reset_options(void)
{
    show_desktop = FALSE;
    desktop_off = FALSE;
    desktop_pref = FALSE;
    one_screen = FALSE;
    g_free(set_wallpaper);
    set_wallpaper = NULL;
    g_free(wallpaper_mode);
    wallpaper_mode = NULL;
    show_pref = -1;
    new_win = FALSE;
#if FM_CHECK_VERSION(1, 0, 2)
    find_files = FALSE;
#endif
    g_free(window_role);
    window_role = NULL;
    g_strfreev(files_to_open);
    files_to_open = NULL;
    return TRUE;
}

/* Preferences > General: alternative location at app opening */
extern gboolean fm_alternative_opening_location; /* app-config.c */
extern char* fm_opening_location;

/* The alternative opening location as a path (new reference), resolved
 * the way the fixed new tab location is: ~/ expanded, URIs taken as
 * they are. NULL when the option is off, or when an absolute folder
 * is gone, so the caller falls back to the home folder. It only ever
 * replaces the home folder: at app opening (see opening_cwd_is_home()
 * below) and when a view leaves unmounted media (tab-page.c). */
FmPath* pcmanfm_alternative_opening_path(void)
{
    const char* loc = fm_opening_location && fm_opening_location[0]
        ? fm_opening_location : "~/Downloads";
    char* expanded;
    FmPath* path = NULL;

    if (!fm_alternative_opening_location)
        return NULL;
    if (strcmp(loc, "~") == 0)
        return fm_path_ref(fm_path_get_home());
    expanded = g_str_has_prefix(loc, "~/")
        ? g_build_filename(fm_get_home_dir(), loc + 2, NULL)
        : g_strdup(loc);
    if (expanded[0] != '/' || g_file_test(expanded, G_FILE_TEST_IS_DIR))
        path = fm_path_new_for_str(expanded);
    g_free(expanded);
    return path;
}

/* Is @cwd the home folder? Compared resolved, so the home folder
 * reached through a symlink counts, and a folder elsewhere does not
 * become home by name. This is what a launcher (rofi drun and the
 * like) produces: no folder argument, current directory home, which
 * is a default rather than a choice, so the alternative location
 * replaces it. From a terminal in another folder the current
 * directory is a choice and is opened as it is. */
static gboolean opening_cwd_is_home(const char* cwd)
{
    char* real_cwd = realpath(cwd, NULL);
    char* real_home = realpath(fm_get_home_dir(), NULL);
    gboolean is_home = (real_cwd && real_home)
        ? strcmp(real_cwd, real_home) == 0
        : strcmp(cwd, fm_get_home_dir()) == 0;

    free(real_cwd);
    free(real_home);
    return is_home;
}

gboolean pcmanfm_run(gint screen_num)
{
    FmMainWin *win = NULL;
    gboolean ret = TRUE;

    if(!files_to_open)
    {
        /* FIXME: use screen number from client and pointer position */
        FmDesktop *desktop = fm_desktop_get(screen_num, 0);

        /* Launch desktop manager */
        if(show_desktop)
        {
            if(!desktop_running)
            {
                fm_desktop_manager_init(one_screen ? screen_num : -1);
                desktop_running = TRUE;
            }
            return reset_options();
        }
        else if(desktop_off)
        {
            if(desktop_running)
            {
                desktop_running = FALSE;
                fm_desktop_manager_finalize();
            }
            reset_options();
            return FALSE;
        }
        else if(show_pref > 0)
        {
            fm_edit_preference(GTK_WINDOW(desktop), show_pref - 1);
            return reset_options();
        }
        else if(desktop == NULL)
        {
            /* ignore desktop-oriented commands if no desktop support */
            if (desktop_pref || wallpaper_mode || set_wallpaper)
            {
                /* FIXME: add "on this X screen/monitor" into diagnostics */
                fm_show_error(NULL, NULL, _("Desktop manager is not active."));
                reset_options();
                return FALSE;
            }
        }
        else if(desktop_pref)
        {
            fm_desktop_preference(NULL, desktop);
            return reset_options();
        }
        else if(wallpaper_mode || set_wallpaper)
        {
            gboolean wallpaper_changed = FALSE;
            if(set_wallpaper) /* a new wallpaper is assigned */
            {
                /* g_debug("\'%s\'", set_wallpaper); */
                /* Make sure this is a support image file. */
                if(gdk_pixbuf_get_file_info(set_wallpaper, NULL, NULL))
                {
                    if(desktop->conf.wallpaper)
                        g_free(desktop->conf.wallpaper);
                    desktop->conf.wallpaper = set_wallpaper;
                    if(! wallpaper_mode) /* if wallpaper mode is not specified */
                    {
                        /* do not use solid color mode; otherwise wallpaper won't be shown. */
                        if(desktop->conf.wallpaper_mode == FM_WP_COLOR)
                            desktop->conf.wallpaper_mode = FM_WP_FIT;
                    }
                    wallpaper_changed = TRUE;
                    set_wallpaper = NULL;
                }
            }

            if(wallpaper_mode)
            {
                FmWallpaperMode mode = fm_app_wallpaper_get_mode_by_name(wallpaper_mode);

                if (mode != (FmWallpaperMode)-1
                    && mode != desktop->conf.wallpaper_mode)
                {
                    desktop->conf.wallpaper_mode = mode;
                    wallpaper_changed = TRUE;
                }
            }

            if(wallpaper_changed)
                fm_desktop_wallpaper_changed(desktop);

            reset_options();
            return FALSE;
        }
    }

    if(files_to_open)
    {
        char** filename;
        FmPath* cwd = NULL;
        GList* paths = NULL;
        for(filename=files_to_open; *filename; ++filename)
        {
            FmPath* path;
            if( **filename == '/') /* absolute path */
                path = fm_path_new_for_path(*filename);
            else if(strstr(*filename, ":/") ) /* URI */
                path = fm_path_new_for_uri(*filename);
            else if( strcmp(*filename, "~") == 0 ) /* special case for home dir */
            {
                path = fm_path_get_home();
                win = fm_main_win_add_win(NULL, path);
                if(new_win && window_role)
                    gtk_window_set_role(GTK_WINDOW(win), window_role);
                continue;
            }
            else /* basename */
            {
                if(G_UNLIKELY(!cwd))
                {
                    char* cwd_str = ipc_cwd ? ipc_cwd : g_get_current_dir();
                    cwd = fm_path_new_for_str(cwd_str);
                    g_free(cwd_str);
                }
                path = fm_path_new_relative(cwd, *filename);
            }
            paths = g_list_append(paths, path);
        }
        if(cwd)
            fm_path_unref(cwd);
        fm_launch_paths_simple(NULL, NULL, paths, pcmanfm_open_folder, NULL);
        g_list_foreach(paths, (GFunc)fm_path_unref, NULL);
        g_list_free(paths);
        ret = (n_pcmanfm_ref >= 1); /* if there is opened window, return true to run the main loop. */
    }
    else
    {
        if(first_run && daemon_mode)
        {
            /* If the function is called the first time and we're in daemon mode,
           * don't open any folder.
           * Checking if pcmanfm_run() is called the first time is needed to fix
           * #3397444 - pcmanfm dont show window in daemon mode if i call 'pcmanfm' */
            pcmanfm_ref();
        }
#if FM_CHECK_VERSION(1, 0, 2)
        else if (G_LIKELY(!find_files || n_pcmanfm_ref < 1))
#else
        else
#endif
        {
            /* If we're not in daemon mode, or pcmanfm_run() is called because another
             * instance send signal to us, open cwd by default. The alternative
             * opening location, when enabled, replaces only the home folder:
             * no folder argument and cwd home, as a launcher starts it, opens
             * that folder instead, while a terminal in another folder opens
             * that folder. ipc_cwd is the cwd of the instance that forwarded
             * to us, so this holds for a running daemon too. */
            char* cwd = ipc_cwd ? ipc_cwd : g_get_current_dir();
            FmPath* path = opening_cwd_is_home(cwd)
                ? pcmanfm_alternative_opening_path() : NULL;
            if (!path)
                path = fm_path_new_for_path(cwd);
            win = fm_main_win_add_win(NULL, path);
            if(new_win && window_role)
                gtk_window_set_role(GTK_WINDOW(win), window_role);
            fm_path_unref(path);
            g_free(cwd);
            ipc_cwd = NULL;
        }
    }

#if FM_CHECK_VERSION(1, 0, 2)
    /* we got a reference at this point so we can open a search dialog */
    if (ret && find_files)
        fm_launch_search_simple(GTK_WINDOW(win), NULL, NULL,
                                pcmanfm_open_folder, NULL);
#endif
    reset_options();
    return ret;
}

/* After opening any window/dialog/tool, this should be called. */
void pcmanfm_ref()
{
    ++n_pcmanfm_ref;
    quit_when_idle = FALSE; /* a window was opened while we waited to quit */
    /* g_debug("ref: %d", n_pcmanfm_ref); */
}

/* After closing any window/dialog/tool, this should be called.
 * If the last window is closed and we are not a deamon, pcmanfm will quit.
 */
void pcmanfm_unref()
{
    --n_pcmanfm_ref;
    /* g_debug("unref: %d, daemon_mode=%d, desktop_running=%d", n_pcmanfm_ref, daemon_mode, desktop_running); */
    if( 0 == n_pcmanfm_ref )
    {
        if (file_ops && g_hash_table_size(file_ops) > 0)
        {
            quit_when_idle = TRUE; /* file_ops_changed() quits when the last one is done */
            g_message("pcmanfm: all windows are closed, waiting for %u file operation(s) to finish",
                      g_hash_table_size(file_ops));
        }
        else
            gtk_main_quit();
    }
}

static void move_window_to_desktop(FmMainWin* win, FmDesktop* desktop)
{
    GdkScreen* screen = gtk_widget_get_screen(GTK_WIDGET(desktop));
    Atom atom;
    char* atom_name = "_NET_WM_DESKTOP";
    XClientMessageEvent xev;

    gtk_window_set_screen(GTK_WINDOW(win), screen);
    if(!XInternAtoms(gdk_x11_get_default_xdisplay(), &atom_name, 1, False, &atom))
    {
        /* g_debug("cannot get Atom for _NET_WM_DESKTOP"); */
        return;
    }
    xev.type = ClientMessage;
    xev.window = GDK_WINDOW_XID(gtk_widget_get_window(GTK_WIDGET(win)));
    xev.message_type = atom;
    xev.format = 32;
    xev.data.l[0] = desktop->cur_desktop;
    xev.data.l[1] = 0;
    xev.data.l[2] = 0;
    xev.data.l[3] = 0;
    xev.data.l[4] = 0;
    /* g_debug("moving window to current desktop"); */
    XSendEvent(gdk_x11_get_default_xdisplay(), GDK_ROOT_WINDOW(), False,
               (SubstructureNotifyMask | SubstructureRedirectMask),
               (XEvent *) &xev);
}

gboolean pcmanfm_open_folder(GAppLaunchContext* ctx, GList* folder_infos, gpointer user_data, GError** err)
{
    GList* l = folder_infos;
    gboolean use_new_win = new_win;

    /* for desktop folder open it in new win if set in config */
    if (!use_new_win && user_data && FM_IS_DESKTOP(user_data))
        use_new_win = app_config->desktop_folder_new_win;
    if(use_new_win)
    {
        FmMainWin *win = fm_main_win_add_win(NULL,
                                fm_file_info_get_path((FmFileInfo*)l->data));
        if(window_role)
            gtk_window_set_role(GTK_WINDOW(win), window_role);
        new_win = FALSE;
        l = l->next;
    }
    for(; l; l=l->next)
    {
        FmFileInfo* fi = (FmFileInfo*)l->data;
        fm_main_win_open_in_last_active(fm_file_info_get_path(fi));
    }
    if(user_data && FM_IS_DESKTOP(user_data))
        move_window_to_desktop(fm_main_win_get_last_active(), user_data);
    return TRUE;
}

static gboolean on_save_config_idle(gpointer user_data)
{
    pcmanfm_save_config(TRUE);
    save_config_idle = 0;
    return FALSE;
}

void pcmanfm_save_config(gboolean immediate)
{
    if(immediate)
    {
        /* the side pane icon size is stored in pcmanfm.conf; libfm only
         * holds the runtime value, so do not write it to libfm.conf */
        gint pane_icon_size = fm_config->pane_icon_size;
        fm_config->pane_icon_size = 24; /* the libfm default */
        fm_config_save(fm_config, NULL);
        fm_config->pane_icon_size = pane_icon_size;
        fm_app_config_save_profile(app_config, profile);
    }
    else
    {
        /* install an idle handler to save the config file. */
        if( 0 == save_config_idle)
            save_config_idle = gdk_threads_add_idle_full(G_PRIORITY_LOW, (GSourceFunc)on_save_config_idle, NULL, NULL);
    }
}

gboolean pcmanfm_can_open_path_in_terminal(FmPath* dir)
{
    GFile *gf;
    char *wd;

    if (fm_path_is_native(dir))
        return TRUE;
    gf = fm_path_to_gfile(dir);
    wd = g_file_get_path(gf);
    g_object_unref(gf);
    g_free(wd);
    return (wd != NULL);
}

/* fm_launch_files_simple(), except, if the option "open .desktop files with their default application"
 * is on (fm_edit_desktop_files, off by default), for .desktop files on a local disk. libfm does not
 * open those, it runs them as the launchers they are (and, for an editor's own launcher, that starts
 * the editor with an empty file). Then they are opened with the default application for
 * application/x-desktop, like any other file, with the file as its argument; if there is no
 * such application, libfm does as it always did. "Open With" is not touched by this. */
extern gboolean fm_edit_desktop_files; /* app-config.c, Preferences > General */

void pcmanfm_launch_files(GtkWindow* parent, GList* files, FmLaunchFolderFunc func, gpointer user_data)
{
    GList *rest = NULL, *desk = NULL, *l;
    GAppInfo* app = NULL;

    if (!fm_edit_desktop_files)
    {
        fm_launch_files_simple(parent, NULL, files, func, user_data); /* as libfm does it */
        return;
    }
    for (l = files; l; l = l->next)
    {
        FmFileInfo* fi = FM_FILE_INFO(l->data);

        if (fm_file_info_is_desktop_entry(fi) && fm_path_is_native(fm_file_info_get_path(fi)))
            desk = g_list_prepend(desk, fi);
        else
            rest = g_list_prepend(rest, fi);
    }
    desk = g_list_reverse(desk);
    rest = g_list_reverse(rest);
    if (desk)
        app = g_app_info_get_default_for_type("application/x-desktop", FALSE);
    if (app)
    {
        GdkAppLaunchContext* ctx = gdk_display_get_app_launch_context(
            parent ? gtk_widget_get_display(GTK_WIDGET(parent)) : gdk_display_get_default());
        GList* gfiles = NULL;
        GError* err = NULL;

        for (l = desk; l; l = l->next)
            gfiles = g_list_prepend(gfiles, fm_path_to_gfile(fm_file_info_get_path(FM_FILE_INFO(l->data))));
        gfiles = g_list_reverse(gfiles);
        if (!g_app_info_launch(app, gfiles, G_APP_LAUNCH_CONTEXT(ctx), &err))
        {
            fm_show_error(parent, NULL, err->message);
            g_error_free(err);
        }
        g_list_free_full(gfiles, g_object_unref);
        g_object_unref(ctx);
        g_object_unref(app);
        g_list_free(desk);
    }
    else
        rest = g_list_concat(desk, rest); /* no application for them: libfm decides */
    if (rest)
    {
        fm_launch_files_simple(parent, NULL, rest, func, user_data);
        g_list_free(rest);
    }
}

void pcmanfm_open_folder_in_terminal(GtkWindow* parent, FmPath* dir)
{
#if !FM_CHECK_VERSION(1, 2, 0)
    GAppInfo* app;
    char** argv;
    int argc;
#endif

    if(!fm_config->terminal)
    {
        fm_show_error(parent, NULL, _("Terminal emulator is not set."));
        fm_edit_preference(parent, PREF_ADVANCED);
        return;
    }
#if FM_CHECK_VERSION(1, 2, 0)
    else
    {
#else
    if(!g_shell_parse_argv(fm_config->terminal, &argc, &argv, NULL))
        return;
    app = g_app_info_create_from_commandline(argv[0], NULL, 0, NULL);
    g_strfreev(argv);
    if(app)
    {
        GdkAppLaunchContext* ctx = gdk_app_launch_context_new();
        char* old_cwd = g_get_current_dir();
        const char *old_pwd = g_getenv("PWD");
#endif
        GError* err = NULL;
        char* cwd_str;

        if(fm_path_is_native(dir))
            cwd_str = fm_path_to_str(dir);
        else
        {
            GFile* gf = fm_path_to_gfile(dir);
            cwd_str = g_file_get_path(gf);
            g_object_unref(gf);
        }
#if FM_CHECK_VERSION(1, 2, 0)
        if (!fm_terminal_launch(cwd_str, &err))
#else
        /* this is a bit dirty to manipulate environment but what else to do? */
        g_setenv("PWD", cwd_str, TRUE);
        gdk_app_launch_context_set_screen(ctx, parent ? gtk_widget_get_screen(GTK_WIDGET(parent)) : gdk_screen_get_default());
        gdk_app_launch_context_set_timestamp(ctx, gtk_get_current_event_time());
        g_chdir(cwd_str); /* FIXME: currently we don't have better way for this. maybe a wrapper script? */
        g_free(cwd_str);

        if(!g_app_info_launch(app, NULL, G_APP_LAUNCH_CONTEXT(ctx), &err))
#endif
        {
            fm_show_error(parent, NULL, err->message);
            g_error_free(err);
        }
#if FM_CHECK_VERSION(1, 2, 0)
        g_free(cwd_str);
#else
        g_object_unref(ctx);
        g_object_unref(app);

        /* switch back to old cwd and fix #3114626 - PCManFM 0.9.9 Umount partitions problem */
        g_chdir(old_cwd); /* This is really dirty, but we don't have better solution now. */
        g_free(old_cwd);
        if (old_pwd)
            g_setenv("PWD", old_pwd, TRUE);
        else
            g_unsetenv("PWD");
#endif
    }
}

char* pcmanfm_get_profile_dir(gboolean create)
{
    char* dir = g_build_filename(g_get_user_config_dir(), PCMANFM_CONFIG_SUBDIR, profile ? profile : "default", NULL);
    if(create)
        g_mkdir_with_parents(dir, 0700);
    return dir;
}
