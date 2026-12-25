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

/* ---- bundled theme (Preferences > Themes) ----
 *
 * "nordic-darker" (the default) and "nordic" (Nordic Bluish) load
 * themes/<name>/gtk-3.0/gtk.css, or the flattened
 * themes/<name>/gtk.css, as a screen-wide CSS provider at
 * application priority: above the system GTK theme, below the user's
 * ~/.config/gtk-3.0/gtk.css and this program's own providers, which
 * are at user priority. "system" removes the provider again, so the
 * system theme, including later changes to it, shows through. Only
 * widget styling comes from the bundled theme; the icon theme, font
 * and cursor stay the system's.
 *
 * The stylesheet is looked for next to the executable and in the
 * folders above it (src/pcmanfm in a checkout finds ../themes), then
 * in the installed data folder. That bundled master is seeded into
 * the dotfile folder, ~/.config/pcmanfm_a/themes/<name>, on first
 * run and loaded from there, so the copy is the user's to edit; a
 * hash marker in the copy tells an edited copy (kept) from an
 * untouched one (refreshed when the bundled theme changes).
 * PCMANFM_NORDIC_CSS names the file directly and bypasses the
 * seeding. Its
 * url(...) references are relative to the stylesheet, so the assets
 * folder of the theme has to sit where the CSS expects it:
 * themes/<name>/assets next to themes/<name>/gtk-3.0. */
extern char* fm_theme_name; /* app-config.c, key theme in [ui] */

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

#define THEME_SEED_MARKER ".pcmanfm-seed"

/* Recursive delete, for seed temp folders and the replaced copy. */
static void theme_remove_tree(const char* path)
{
    GDir* dir;
    const char* name;

    if (g_file_test(path, G_FILE_TEST_IS_SYMLINK)
        || !g_file_test(path, G_FILE_TEST_IS_DIR))
    {
        remove(path);
        return;
    }
    dir = g_dir_open(path, 0, NULL);
    if (dir)
    {
        while ((name = g_dir_read_name(dir)) != NULL)
        {
            char* child = g_build_filename(path, name, NULL);
            theme_remove_tree(child);
            g_free(child);
        }
        g_dir_close(dir);
    }
    rmdir(path);
}

/* Collect the regular files below root as paths relative to root,
 * skipping the seed marker. FALSE on symlinks and anything odd, so
 * a folder containing those counts as user-owned, never refreshed. */
static gboolean theme_collect_files(const char* root, const char* rel_dir,
                                    GPtrArray* files)
{
    char* dir_path = rel_dir ? g_build_filename(root, rel_dir, NULL)
                             : g_strdup(root);
    GDir* dir = g_dir_open(dir_path, 0, NULL);
    const char* name;
    gboolean ok = TRUE;

    g_free(dir_path);
    if (!dir)
        return FALSE;
    while (ok && (name = g_dir_read_name(dir)) != NULL)
    {
        char* rel = rel_dir ? g_build_filename(rel_dir, name, NULL)
                            : g_strdup(name);
        char* path = g_build_filename(root, rel, NULL);

        if (!rel_dir && strcmp(name, THEME_SEED_MARKER) == 0)
        {
            /* the marker is not part of the payload */
        }
        else if (g_file_test(path, G_FILE_TEST_IS_SYMLINK))
            ok = FALSE;
        else if (g_file_test(path, G_FILE_TEST_IS_DIR))
            ok = theme_collect_files(root, rel, files);
        else if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
        {
            g_ptr_array_add(files, rel);
            rel = NULL;
        }
        else
            ok = FALSE;
        g_free(rel);
        g_free(path);
    }
    g_dir_close(dir);
    return ok;
}

static gint theme_compare_strings(gconstpointer a, gconstpointer b)
{
    return strcmp(*(char* const*)a, *(char* const*)b);
}

/* The files that make up the theme as installed: LICENSE, the
 * stylesheet, and assets/. In a checkout the SCSS sources and the
 * rest of gtk-3.0/ are left behind, matching make install. */
static GPtrArray* theme_payload_files(const char* root, const char* css_rel)
{
    GPtrArray* all = g_ptr_array_new_with_free_func(g_free);
    GPtrArray* payload = g_ptr_array_new_with_free_func(g_free);
    guint i;

    if (!theme_collect_files(root, NULL, all))
    {
        g_ptr_array_unref(all);
        g_ptr_array_unref(payload);
        return NULL;
    }
    for (i = 0; i < all->len; i++)
    {
        char* rel = g_ptr_array_index(all, i);
        if (strcmp(rel, "LICENSE") == 0
            || strcmp(rel, css_rel) == 0
            || g_str_has_prefix(rel, "assets/"))
            g_ptr_array_add(payload, g_strdup(rel));
    }
    g_ptr_array_unref(all);
    g_ptr_array_sort(payload, theme_compare_strings);
    return payload;
}

static GPtrArray* theme_dest_files(const char* root)
{
    GPtrArray* files = g_ptr_array_new_with_free_func(g_free);

    if (!theme_collect_files(root, NULL, files))
    {
        g_ptr_array_unref(files);
        return NULL;
    }
    g_ptr_array_sort(files, theme_compare_strings);
    return files;
}

static char* theme_hash_files(const char* root, GPtrArray* files)
{
    GChecksum* sum = g_checksum_new(G_CHECKSUM_SHA256);
    char* hash = NULL;
    guint i;

    for (i = 0; i < files->len; i++)
    {
        char* rel = g_ptr_array_index(files, i);
        char* path = g_build_filename(root, rel, NULL);
        char* contents = NULL;
        gsize length = 0;
        gboolean ok = g_file_get_contents(path, &contents, &length, NULL);

        g_free(path);
        if (!ok)
        {
            g_free(contents);
            goto out;
        }
        g_checksum_update(sum, (const guchar*)rel, strlen(rel));
        g_checksum_update(sum, (const guchar*)"\0", 1);
        g_checksum_update(sum, (const guchar*)contents, length);
        g_free(contents);
    }
    hash = g_strdup(g_checksum_get_string(sum));
out:
    g_checksum_free(sum);
    return hash;
}

static gboolean theme_copy_files(const char* src_root, const char* dst_root,
                                 GPtrArray* files)
{
    guint i;

    for (i = 0; i < files->len; i++)
    {
        char* rel = g_ptr_array_index(files, i);
        char* src = g_build_filename(src_root, rel, NULL);
        char* dst = g_build_filename(dst_root, rel, NULL);
        char* parent = g_path_get_dirname(dst);
        char* contents = NULL;
        gsize length = 0;
        gboolean ok = g_mkdir_with_parents(parent, 0755) == 0
            && g_file_get_contents(src, &contents, &length, NULL)
            && g_file_set_contents(dst, contents, length, NULL);

        g_free(src);
        g_free(dst);
        g_free(parent);
        g_free(contents);
        if (!ok)
            return FALSE;
    }
    return TRUE;
}

static char* theme_user_css_if_present(const char* theme_dir)
{
    char* path = g_build_filename(g_get_user_config_dir(),
                                  PCMANFM_CONFIG_SUBDIR, "themes",
                                  theme_dir, "gtk-3.0/gtk.css", NULL);

    if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
        return path;
    g_free(path);
    path = g_build_filename(g_get_user_config_dir(),
                            PCMANFM_CONFIG_SUBDIR, "themes",
                            theme_dir, "gtk.css", NULL);
    if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
        return path;
    g_free(path);
    return NULL;
}

/* Seed or refresh ~/.config/pcmanfm_a/themes/<theme_dir> from the
 * bundled master and return its stylesheet, or NULL to load the
 * master itself: seeding failed, the copy is unusable, or this is
 * a root run, which must not leave root-owned files in a user's
 * config. */
static char* theme_seed_user_copy(const char* bundled_css,
                                  const char* theme_dir)
{
    static gboolean warned = FALSE;
    const char* css_rel;
    char *src_root = NULL, *themes_dir = NULL, *dest_root = NULL;
    char *dest_css = NULL, *tmp_dir = NULL, *old_dir = NULL;
    char *marker = NULL, *src_hash = NULL, *dest_hash = NULL;
    char* result = NULL;
    GPtrArray* payload = NULL;
    gboolean refresh = FALSE;

    if (getuid() == 0)
        return NULL;
    if (g_str_has_suffix(bundled_css, "/gtk-3.0/gtk.css"))
        css_rel = "gtk-3.0/gtk.css";
    else if (g_str_has_suffix(bundled_css, "/gtk.css"))
        css_rel = "gtk.css";
    else
        return NULL;
    src_root = g_strndup(bundled_css,
                         strlen(bundled_css) - strlen(css_rel) - 1);
    if (!*src_root)
        goto out;

    themes_dir = g_build_filename(g_get_user_config_dir(),
                                  PCMANFM_CONFIG_SUBDIR, "themes", NULL);
    dest_root = g_build_filename(themes_dir, theme_dir, NULL);
    dest_css = g_build_filename(dest_root, css_rel, NULL);

    payload = theme_payload_files(src_root, css_rel);
    if (!payload || payload->len == 0)
        goto out;
    src_hash = theme_hash_files(src_root, payload);
    if (!src_hash)
        goto out;

    if (g_file_test(dest_root, G_FILE_TEST_EXISTS))
    {
        GPtrArray* dest_files;
        char* marker_path;
        char* marker_text = NULL;

        if (g_file_test(dest_root, G_FILE_TEST_IS_SYMLINK)
            || !g_file_test(dest_root, G_FILE_TEST_IS_DIR))
            goto out;
        dest_files = theme_dest_files(dest_root);
        if (!dest_files)
        {
            /* symlinks or worse in there: user-owned, load as is */
            if (g_file_test(dest_css, G_FILE_TEST_IS_REGULAR))
                result = g_strdup(dest_css);
            goto out;
        }
        if (dest_files->len == 0)
        {
            /* an empty folder, or only a marker: seed into it */
            g_ptr_array_unref(dest_files);
            theme_remove_tree(dest_root);
        }
        else
        {
            marker_path = g_build_filename(dest_root,
                                           THEME_SEED_MARKER, NULL);
            if (g_file_get_contents(marker_path, &marker_text,
                                    NULL, NULL))
                marker = g_strdup(g_strstrip(marker_text));
            g_free(marker_path);
            g_free(marker_text);
            if (!marker)
            {
                /* no marker: put there by hand, or pinned by
                 * deleting the marker; never overwrite */
                if (g_file_test(dest_css, G_FILE_TEST_IS_REGULAR))
                    result = g_strdup(dest_css);
                g_ptr_array_unref(dest_files);
                goto out;
            }
            dest_hash = theme_hash_files(dest_root, dest_files);
            g_ptr_array_unref(dest_files);
            if (!dest_hash || strcmp(dest_hash, marker) != 0)
            {
                /* edited since seeding: the user's version wins */
                if (g_file_test(dest_css, G_FILE_TEST_IS_REGULAR))
                    result = g_strdup(dest_css);
                goto out;
            }
            if (strcmp(src_hash, marker) == 0)
            {
                result = g_strdup(dest_css); /* up to date */
                goto out;
            }
            refresh = TRUE; /* untouched, but the master changed */
        }
    }

    if (g_mkdir_with_parents(themes_dir, 0700) != 0)
        goto out;
    tmp_dir = g_strdup_printf("%s/.%s-seed-XXXXXX", themes_dir,
                              theme_dir);
    if (!g_mkdtemp(tmp_dir))
        goto out;
    {
        char* marker_path = g_build_filename(tmp_dir,
                                             THEME_SEED_MARKER, NULL);
        char* marker_text = g_strdup_printf("%s\n", src_hash);
        gboolean ok = theme_copy_files(src_root, tmp_dir, payload)
            && g_file_set_contents(marker_path, marker_text, -1, NULL);

        g_free(marker_path);
        g_free(marker_text);
        if (!ok)
            goto out;
    }
    if (refresh)
    {
        do
        {
            g_free(old_dir);
            old_dir = g_strdup_printf("%s/.%s-old-%ld-%u", themes_dir,
                                      theme_dir, (long)getpid(),
                                      g_random_int());
        } while (g_file_test(old_dir, G_FILE_TEST_EXISTS));
        if (rename(dest_root, old_dir) != 0)
            goto out;
        if (rename(tmp_dir, dest_root) != 0)
        {
            rename(old_dir, dest_root); /* put the old copy back */
            goto out;
        }
        g_free(tmp_dir);
        tmp_dir = NULL;
        theme_remove_tree(old_dir);
    }
    else if (rename(tmp_dir, dest_root) != 0)
    {
        /* another instance seeded first, or the folder appeared */
        if (g_file_test(dest_css, G_FILE_TEST_IS_REGULAR))
            result = g_strdup(dest_css);
        goto out;
    }
    else
    {
        g_free(tmp_dir);
        tmp_dir = NULL;
    }
    result = g_strdup(dest_css);

out:
    if (!result && !warned)
    {
        warned = TRUE;
        g_warning("theme: user copy in %s not usable, "
                  "using the bundled copy",
                  dest_root ? dest_root : "the config folder");
    }
    if (tmp_dir)
        theme_remove_tree(tmp_dir);
    g_free(src_root);
    g_free(themes_dir);
    g_free(dest_root);
    g_free(dest_css);
    g_free(tmp_dir);
    g_free(old_dir);
    g_free(marker);
    g_free(src_hash);
    g_free(dest_hash);
    if (payload)
        g_ptr_array_unref(payload);
    return result;
}

static char* theme_find_bundled_css(const char* theme_dir)
{
    static const char* const rel_paths[] = {
        "themes/%s/gtk-3.0/gtk.css",
        "themes/%s/gtk.css",
        "share/pcmanfm/themes/%s/gtk-3.0/gtk.css",
        "share/pcmanfm/themes/%s/gtk.css",
        NULL
    };
    const char* env = g_getenv("PCMANFM_NORDIC_CSS");
    char *exe, *dir, *path = NULL;
    const gchar* const* data_dirs;
    int i, up;

    if (env && *env)
        return g_strdup(env);

    exe = g_file_read_link("/proc/self/exe", NULL);
    dir = exe ? g_path_get_dirname(exe) : NULL;
    g_free(exe);
    for (up = 0; dir && up < 4 && !path; up++)
    {
        char* parent;

        for (i = 0; rel_paths[i] && !path; i++)
            path = theme_try_template(dir, rel_paths[i], theme_dir);
        parent = g_path_get_dirname(dir);
        if (g_strcmp0(parent, dir) == 0)
        {
            g_free(parent);
            parent = NULL;
        }
        g_free(dir);
        dir = parent;
    }
    g_free(dir);
    if (path)
        return path;

#ifdef PACKAGE_DATA_DIR
    path = theme_try_template(PACKAGE_DATA_DIR,
                              "themes/%s/gtk-3.0/gtk.css", theme_dir);
    if (!path)
        path = theme_try_template(PACKAGE_DATA_DIR, "themes/%s/gtk.css",
                                  theme_dir);
    if (path)
        return path;
#endif
#ifdef PACKAGE_UI_DIR
    path = theme_try_template(PACKAGE_UI_DIR,
                              "../themes/%s/gtk-3.0/gtk.css", theme_dir);
    if (!path)
        path = theme_try_template(PACKAGE_UI_DIR, "../themes/%s/gtk.css",
                                  theme_dir);
    if (path)
        return path;
#endif
    path = theme_try_template(g_get_user_data_dir(),
                              "pcmanfm/themes/%s/gtk-3.0/gtk.css",
                              theme_dir);
    if (!path)
        path = theme_try_template(g_get_user_data_dir(),
                                  "pcmanfm/themes/%s/gtk.css", theme_dir);
    data_dirs = g_get_system_data_dirs();
    for (i = 0; !path && data_dirs[i]; i++)
    {
        path = theme_try_template(data_dirs[i],
                                  "pcmanfm/themes/%s/gtk-3.0/gtk.css",
                                  theme_dir);
        if (!path)
            path = theme_try_template(data_dirs[i],
                                      "pcmanfm/themes/%s/gtk.css",
                                      theme_dir);
    }
    return path;
}

/* The stylesheet to load: the dotfile copy, seeded or refreshed
 * from the bundled master, or the master itself when seeding is
 * not possible. PCMANFM_NORDIC_CSS bypasses all of it. */
static char* theme_find_theme_css(const char* theme_dir)
{
    const char* env = g_getenv("PCMANFM_NORDIC_CSS");
    char* bundled;
    char* seeded;

    if (env && *env)
        return g_strdup(env);
    bundled = theme_find_bundled_css(theme_dir);
    if (!bundled)
        return theme_user_css_if_present(theme_dir);
    seeded = theme_seed_user_copy(bundled, theme_dir);
    if (seeded)
    {
        g_free(bundled);
        return seeded;
    }
    return bundled;
}

static void on_theme_parsing_error(GtkCssProvider* provider,
                                   GtkCssSection* section, GError* error,
                                   gpointer unused)
{
    static int shown = 0;

    if (shown++ < 5) /* a theme for another GTK version can warn a lot */
        g_warning("theme: %s", error ? error->message : "CSS parsing error");
}
#endif

gboolean pcmanfm_apply_theme(void)
{
#if GTK_CHECK_VERSION(3, 0, 0)
    GdkScreen* screen = gdk_screen_get_default();
    const char* theme_dir = !fm_theme_name
                            || g_strcmp0(fm_theme_name, "nordic-darker") == 0
                            ? "nordic-darker"
                            : g_strcmp0(fm_theme_name, "nordic") == 0
                            ? "nordic" : NULL;
    char* path;
    GFile* file;
    GError* err = NULL;

    if (theme_provider)
    {
        if (screen)
            gtk_style_context_remove_provider_for_screen(
                screen, GTK_STYLE_PROVIDER(theme_provider));
        g_clear_object(&theme_provider);
    }
    g_clear_pointer(&theme_css_path, g_free);

    if (!theme_dir)
    {
        if (fm_theme_name && g_strcmp0(fm_theme_name, "system") != 0)
            g_warning("theme: unknown theme \"%s\", using the system theme",
                      fm_theme_name);
        return TRUE;
    }
    if (!screen)
        return FALSE;

    path = theme_find_theme_css(theme_dir);
    if (!path)
    {
        g_warning("theme: themes/%s/gtk-3.0/gtk.css not found, "
                  "using the system theme", theme_dir);
        return FALSE;
    }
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
    gtk_style_context_add_provider_for_screen(
        screen, GTK_STYLE_PROVIDER(theme_provider),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    theme_css_path = path;
    return TRUE;
#else
    return TRUE;
#endif
}

const char* pcmanfm_theme_css_path(void)
{
#if GTK_CHECK_VERSION(3, 0, 0)
    return theme_css_path;
#else
    return NULL;
#endif
}

static void on_config_changed(FmAppConfig *cfg, gpointer _unused)
{
    pcmanfm_save_config(FALSE);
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

    /* initialize GTK+ and parse the command line arguments */
    if(G_UNLIKELY(!gtk_init_with_args(&argc, &argv, " ", opt_entries, GETTEXT_PACKAGE, &err)))
    {
        g_printf("%s\n", err->message);
        g_error_free(err);
        return 1;
    }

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

    fm_gtk_init(config);
    install_file_ops_watch();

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
    pcmanfm_apply_theme(); /* Preferences > Themes, before any window is made */
    g_signal_connect(config, "changed::saved_search", G_CALLBACK(on_config_changed), NULL);

    /* the main part */
    if(pcmanfm_run(gdk_screen_get_number(gdk_screen_get_default())))
    {
        first_run = FALSE;
        fm_volume_manager_init();
#if !GTK_CHECK_VERSION(3, 6, 0)
        GDK_THREADS_ENTER();
#endif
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
             * instance send signal to us, open cwd by default. */
            FmPath* path;
            char* cwd = ipc_cwd ? ipc_cwd : g_get_current_dir();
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
        fm_config_save(fm_config, NULL);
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
