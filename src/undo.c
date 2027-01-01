/*
 *      undo.c - a short history of moves, trashings and renames for Ctrl+Z
 *
 *      Only the simple cases are undone: items that were moved, trashed or
 *      renamed completely and cleanly, and are still where the operation put
 *      them. Everything else (the original folder is gone, something with the
 *      old name exists again, the operation was cancelled halfway, a name
 *      conflict came up, ...) is reported with an error message and nothing is
 *      changed. Copying is not handled, and the history is kept for the
 *      current run of the program only.
 *
 *      This program is free software; you can redistribute it and/or modify
 *      it under the terms of the GNU General Public License as published by
 *      the Free Software Foundation; either version 2 of the License, or
 *      (at your option) any later version.
 */

#ifdef HAVE_CONFIG_H
# include <config.h>
#endif

#include "undo.h"
#include "main-win.h" /* splicing search results on rename/delete */

#include <glib/gi18n.h>
#include <glib/gstdio.h>
#include <string.h>
#include <sys/stat.h>
#include <stdlib.h>  /* realpath */

#define UNDO_MAX        10 /* how many operations are remembered */
#define UNDO_BAD_KEY    "fm-undo-bad"

typedef enum
{
    UNDO_MOVE,
    UNDO_TRASH,
    UNDO_RENAME
} UndoType;

typedef struct
{
    UndoType type;
    GPtrArray* from; /* GFile*: where the items were (a rename: the old name) */
    GPtrArray* to;   /* GFile*: where they are now (trash: the file in the trash can) */
    GPtrArray* info; /* char*: the .trashinfo files (trashed items only) */
    char* problem;   /* if set, this can't be undone, and that is why */
    gint64 time;     /* when it was done (monotonic, microseconds) */
    struct LookupJob* job; /* trash: the lookup of "to" that is still running in the background */
} UndoEntry;

static void lookup_job_orphan(struct LookupJob* job); /* the entry is gone: nobody waits for it */

/* Resolve symlinks in the parent directory: the item itself is gone
 * (it's in the trash), so only the parent can be canonicalized. */
static char* trash_resolve_path(const char* path)
{
    char* parent = g_path_get_dirname(path);
    char* base = g_path_get_basename(path);
    char* real_parent = realpath(parent, NULL);
    char* result = NULL;

    if (real_parent)
    {
        result = g_build_filename(real_parent, base, NULL);
        free(real_parent);
    }
    g_free(parent);
    g_free(base);
    return result;
}


static GQueue history = G_QUEUE_INIT; /* newest first */

static UndoEntry* entry_new(UndoType type)
{
    UndoEntry* e = g_new0(UndoEntry, 1);

    e->type = type;
    e->time = g_get_monotonic_time();
    e->from = g_ptr_array_new_with_free_func(g_object_unref);
    e->to = g_ptr_array_new_with_free_func(g_object_unref);
    e->info = g_ptr_array_new_with_free_func(g_free);
    return e;
}

static void entry_free(UndoEntry* e)
{
    if (e->job)
        lookup_job_orphan(e->job);
    g_ptr_array_free(e->from, TRUE);
    g_ptr_array_free(e->to, TRUE);
    g_ptr_array_free(e->info, TRUE);
    g_free(e->problem);
    g_free(e);
}

static void history_push(UndoEntry* e)
{
    g_queue_push_head(&history, e);
    while (g_queue_get_length(&history) > UNDO_MAX)
        entry_free(g_queue_pop_tail(&history));
}

/* ---- helpers ---- */

static gboolean file_present(GFile* f)
{
    GFileInfo* info = g_file_query_info(f, G_FILE_ATTRIBUTE_STANDARD_NAME,
                                        G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);

    if (info)
        g_object_unref(info);
    return info != NULL;
}

static gboolean dir_present(GFile* f)
{
    GFileInfo* info = g_file_query_info(f, G_FILE_ATTRIBUTE_STANDARD_TYPE,
                                        G_FILE_QUERY_INFO_NONE, NULL, NULL);
    gboolean ok = info && g_file_info_get_file_type(info) == G_FILE_TYPE_DIRECTORY;

    if (info)
        g_object_unref(info);
    return ok;
}

static void show_info(GtkWindow* parent, const char* text)
{
    GtkWidget* dlg = gtk_message_dialog_new(parent, GTK_DIALOG_DESTROY_WITH_PARENT,
                                            GTK_MESSAGE_INFO, GTK_BUTTONS_OK, "%s", text);

    gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
}


typedef struct
{
    GFile* file; /* the item in the trash: a trash:/// URI */
    char* date;  /* trash::deletion-date, for picking the newest duplicate */
} TrashItem;

static void trash_item_free(gpointer p)
{
    TrashItem* t = p;

    if (t->file)
        g_object_unref(t->file);
    g_free(t->date);
    g_free(t);
}

static void trash_remember_newest(GHashTable* newest, const char* orig_path,
                                  GFile* file, const char* date)
{
    TrashItem* old = g_hash_table_lookup(newest, orig_path);

    if (!old || strcmp(date ? date : "", old->date ? old->date : "") > 0)
    {
        TrashItem* t = g_new0(TrashItem, 1);

        t->file = g_object_ref(file);
        t->date = g_strdup(date);
        g_hash_table_replace(newest, g_strdup(orig_path), t);
    }
}

/* For every GFile* in @gfiles, finds the newest item in the trash whose
 * trash::orig-path equals that file's path (after resolving symlinks), and
 * appends the trashed GFile* (a trash:/// URI) to @to.  Returns FALSE if any
 * was not found.
 *
 * Enumerating trash:/// instead of ~/.local/share/Trash covers every trash
 * location GVfs knows about, including per-mount ones like an external
 * drive's .Trash-<uid>.  @info is not filled in: the GVfs trash backend
 * removes the .trashinfo itself when the item is moved out. */
static gboolean trash_find_all(GList* gfiles, GPtrArray* to, GPtrArray* info)
{
    GFile* trash_root = g_file_new_for_uri("trash:///");
    GFileEnumerator* e;
    GFileInfo* ginfo;
    GHashTable* newest = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, trash_item_free);
    GHashTable* wanted = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    gboolean all = TRUE;
    GList* l;

    for (l = gfiles; l; l = l->next)
    {
        char* op = g_file_get_path(G_FILE(l->data));
        char* rp = op ? trash_resolve_path(op) : NULL;

        if (rp)
            g_hash_table_add(wanted, rp);
        else if (op)
            g_hash_table_add(wanted, op);
        g_free(op);
    }

    e = g_file_enumerate_children(trash_root,
                                  G_FILE_ATTRIBUTE_STANDARD_NAME ","
                                  G_FILE_ATTRIBUTE_TRASH_ORIG_PATH ","
                                  G_FILE_ATTRIBUTE_TRASH_DELETION_DATE,
                                  G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
    while (e && (ginfo = g_file_enumerator_next_file(e, NULL, NULL)))
    {
        const char* op = g_file_info_get_attribute_byte_string(ginfo, G_FILE_ATTRIBUTE_TRASH_ORIG_PATH);

        if (op && g_hash_table_contains(wanted, op))
        {
            GFile* file = g_file_enumerator_get_child(e, ginfo);

            if (file)
            {
                trash_remember_newest(newest, op, file,
                    g_file_info_get_attribute_string(ginfo, G_FILE_ATTRIBUTE_TRASH_DELETION_DATE));
                g_object_unref(file);
            }
        }
        g_object_unref(ginfo);
    }
    if (e)
    {
        g_file_enumerator_close(e, NULL, NULL);
        g_object_unref(e);
    }

    for (l = gfiles; l; l = l->next)
    {
    char* op = g_file_get_path(G_FILE(l->data));
    char* rp = op ? trash_resolve_path(op) : NULL;
    TrashItem* item = (rp || op) ? g_hash_table_lookup(newest, rp ? rp : op) : NULL;

    if (item)
        g_ptr_array_add(to, g_object_ref(item->file));
    else
        all = FALSE;
    g_free(rp);
    g_free(op);
    }
    g_hash_table_destroy(newest);
    g_hash_table_destroy(wanted);
    g_object_unref(trash_root);
    return all;
}


/* ---- gvfsd-trash going stale ----
 *
 * Now and then gvfsd-trash, the GVfs daemon behind trash:///, falls out of step with the trash can
 * after items were put back and trashed again: an item that really is in the trash can is not listed
 * in trash:///, so it can neither be found for undo nor shown in the trash view. Restarting the daemon
 * cures it: it is killed, and GVfs starts a new one on the next use. Killing only gvfsd-trash is tried
 * first; if the item still is not listed, the main gvfsd goes too (that one drops the other GVfs
 * mounts, sftp:// and the like, which are then mounted again as needed). */
static void kill_matching(const char* pattern)
{
    char* argv[] = { "pkill", "-f", (char*)pattern, NULL };

    g_spawn_sync(NULL, argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL
                 | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, NULL, NULL, NULL, NULL);
}

void fm_undo_kick_gvfsd_trash(gboolean main_daemon_too)
{
    g_warning("undo: trash:/// is out of date, restarting gvfsd-trash%s",
              main_daemon_too ? " and gvfsd" : "");
    kill_matching("gvfsd-trash");
    if (main_daemon_too)
        kill_matching("^/usr/lib(exec)?/gvfsd ");
    g_usleep(300 * 1000); /* let them go; the next use starts new ones */
}

/* trash_find_all(), and if something is not found, restart gvfsd-trash (then the main gvfsd too)
 * and look again */
static gboolean trash_find_all_retry(GList* gfiles, GPtrArray* to, GPtrArray* info)
{
    int i;

    for (i = 0; i < 3; i++)
    {
        if (i > 0)
        {
            fm_undo_kick_gvfsd_trash(i == 2);
            g_ptr_array_set_size(to, 0);
        }
        if (trash_find_all(gfiles, to, info))
            return TRUE;
    }
    return FALSE;
}

/* The lookup of the trashed items in trash:/// runs in a thread of its own. When trash:/// is out
 * of date it kills and restarts gvfsd-trash, which takes a while and makes calls into GVfs wait,
 * and the window must not freeze meanwhile. An undo that comes before it is done waits for it
 * (wait_lookup()) while the window keeps being served. */
struct LookupJob
{
    UndoEntry* e;       /* NULL once the entry was freed */
    GList* gfiles;      /* GFile*: own references */
    GPtrArray *to, *info;
    gboolean ok;
};

static void lookup_job_free(struct LookupJob* j)
{
    g_list_free_full(j->gfiles, g_object_unref);
    if (j->to)
        g_ptr_array_free(j->to, TRUE);
    if (j->info)
        g_ptr_array_free(j->info, TRUE);
    g_free(j);
}

static void lookup_job_orphan(struct LookupJob* job)
{
    job->e = NULL; /* the thread finishes, lookup_done() throws the result away */
}

/* back in the main thread */
static gboolean lookup_done(gpointer data)
{
    struct LookupJob* j = data;
    UndoEntry* e = j->e;

    if (e)
    {
        g_ptr_array_free(e->to, TRUE);
        g_ptr_array_free(e->info, TRUE);
        e->to = j->to;
        e->info = j->info;
        j->to = j->info = NULL;
        if (!j->ok && !e->problem)
            e->problem = g_strdup(_("some of the trashed items can't be found in your trash can any more"));
        e->job = NULL;
    }
    lookup_job_free(j);
    return G_SOURCE_REMOVE;
}

static gpointer lookup_thread(gpointer data)
{
    struct LookupJob* j = data;

    j->to = g_ptr_array_new_with_free_func(g_object_unref);
    j->info = g_ptr_array_new_with_free_func(g_free);
    j->ok = trash_find_all_retry(j->gfiles, j->to, j->info);
    g_main_context_invoke(NULL, lookup_done, j);
    return NULL;
}

/* look for the items of @e (what is in e->from) in the trash can; sets e->to, or e->problem */
static void lookup_start(UndoEntry* e)
{
    struct LookupJob* j = g_new0(struct LookupJob, 1);
    guint i;

    for (i = 0; i < e->from->len; i++)
        j->gfiles = g_list_prepend(j->gfiles, g_object_ref(g_ptr_array_index(e->from, i)));
    j->gfiles = g_list_reverse(j->gfiles);
    j->e = e;
    e->job = j;
    g_thread_unref(g_thread_new("undo-trash-lookup", lookup_thread, j));
}

static void wait_lookup(UndoEntry* e)
{
    while (e->job)
        g_main_context_iteration(NULL, TRUE);
}

static void record_trash_files(GList* gfiles, const char* problem)
{
    UndoEntry* e;
    GList* l;

    if (!gfiles)
        return;
    e = entry_new(UNDO_TRASH);
    for (l = gfiles; l; l = l->next)
        g_ptr_array_add(e->from, g_object_ref(l->data));
    if (problem)
        e->problem = g_strdup_printf(_("the operation can't be undone because %s"), problem);
    else
        lookup_start(e); /* in the background: see below */
    history_push(e);
}

void fm_undo_record_trash(GList* gfiles)
{
    record_trash_files(gfiles, NULL);
}

/* A drop of our own files while none of our drags is open, or of other files
 * than the open drag has, comes from a drag that is long over: libfm's drop
 * target kept its list and acts on it late. Such a drop must do nothing. The
 * files-dropped hook can't stop it, so it only notes the time, and the job
 * that follows at once is cancelled (or, if it got to run, moved back). */
gboolean fm_tab_page_drag_active(void); /* tab-page.c */
int fm_tab_page_drag_state(void);     /* tab-page.c: 0 none, 1 open, 2 too old */
int fm_tab_page_drag_max_age(void);   /* tab-page.c, seconds */
void fm_dnd_log(const char* fmt, ...) G_GNUC_PRINTF(1, 2); /* tab-page.c, stderr */

/* ---- which jobs come from a drop ----
 *
 * The guards below are for drag and drop only; a paste (or anything else) must
 * never be judged by what was dragged earlier. libfm's job holds the very
 * FmPathList that the drop handed over (job->srcs is a reference to it), while
 * a paste always makes a new list. So the lists of the recent drops are kept,
 * and only a job working on one of them is checked. The reference held here
 * also makes sure that no later list can get the same address. */
#define DROP_LISTS_MAX 16
#define UNDO_DROP_KEY  "fm-undo-drop" /* set on a job: it is a drop of our own files */

typedef struct
{
    FmPathList* files;
    gboolean own;     /* our files: may be compared with what was dragged */
    gboolean stale;   /* does not belong to an open drag: must do nothing */
    gboolean too_old; /* why it is stale */
} DropList;

static GQueue drop_lists = G_QUEUE_INIT; /* newest first */

static DropList* drop_list_find(FmPathList* files)
{
    GList* l;

    for (l = drop_lists.head; l; l = l->next)
        if (((DropList*)l->data)->files == files)
            return l->data;
    return NULL;
}

/* libfm may hand over the same list again: then the newest drop counts */
static DropList* drop_list_note(FmPathList* files, gboolean own)
{
    DropList* d = drop_list_find(files);

    if (d)
        g_queue_remove(&drop_lists, d);
    else
    {
        d = g_new0(DropList, 1);
        d->files = fm_path_list_ref(files);
    }
    d->own = own;
    d->stale = d->too_old = FALSE;
    g_queue_push_head(&drop_lists, d);
    while (g_queue_get_length(&drop_lists) > DROP_LISTS_MAX)
    {
        DropList* old = g_queue_pop_tail(&drop_lists);

        fm_path_list_unref(old->files);
        g_free(old);
    }
    return d;
}

gboolean fm_undo_is_drop_list(FmPathList* files)
{
    return drop_list_find(files) != NULL;
}

/* for a drop that tab-page.c completes itself, without "files-dropped" */
void fm_undo_note_drop_list(FmPathList* files)
{
    drop_list_note(files, TRUE);
}

/* ---- a move that took the wrong file ----
 *
 * When a drag starts, tab-page.c tells us which files are dragged and their
 * identity (device:inode). If another file got the same name while the drag
 * was open (renamed or moved from outside, then a new file created), the drop
 * would move that one. A move within one filesystem keeps the inode, so when
 * a finished move left a different inode at the destination, the wrong file
 * was moved and it is moved back. Moves between filesystems are not judged,
 * their inodes change legitimately. Folders are judged by their own inode,
 * not by what is inside. */
static GHashTable* drag_srcs = NULL; /* uri -> id::file */
static gint64 drag_srcs_time = 0;

void fm_undo_forget_drag_sources(void)
{
    if (drag_srcs)
    {
        g_hash_table_destroy(drag_srcs);
        drag_srcs = NULL;
    }
}

void fm_undo_note_drag_source(GFile* file, const char* id)
{
    char* uri;

    if (!drag_srcs)
        drag_srcs = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    uri = g_file_get_uri(file);
    g_hash_table_replace(drag_srcs, uri, g_strdup(id ? id : "")); /* "": no identity known */
    drag_srcs_time = g_get_monotonic_time();
}

static gboolean revert_stale = FALSE; /* the move that just finished was a stale drop */
static gboolean judge_drop = FALSE;   /* it was a drop of our own files */

static gboolean wrong_file_moved(GFile* from, GFile* to)
{
    char* key;
    const char *noted, *c1, *c2, *now_id;
    GFileInfo* gi;
    gboolean wrong = FALSE;

    if (!drag_srcs || g_get_monotonic_time() - drag_srcs_time > 300 * G_USEC_PER_SEC)
        return FALSE;
    key = g_file_get_uri(from);
    noted = g_hash_table_lookup(drag_srcs, key);
    g_free(key);
    if (!noted || !noted[0])
        return FALSE;
    gi = g_file_query_info(to, "id::file", G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
    if (!gi)
        return FALSE;
    now_id = g_file_info_get_attribute_string(gi, "id::file");
    if (now_id && (c1 = strchr(noted, ':')) && (c2 = strchr(now_id, ':'))
        && (c1 - noted) == (c2 - now_id) && strncmp(noted, now_id, c1 - noted) == 0
        && strcmp(noted, now_id) != 0) /* same device, other inode */
        wrong = TRUE;
    g_object_unref(gi);
    return wrong;
}

static gboolean show_wrong_move_idle(gpointer msg)
{
    fm_show_error(NULL, NULL, msg);
    g_free(msg);
    return FALSE;
}

static void record_move_job(FmFileOpsJob* job, const char* problem)
{
    GFile* dest;
    UndoEntry* e;
    GList* l;

    if (!job->dest)
        return;
    dest = fm_path_to_gfile(job->dest);
    e = entry_new(UNDO_MOVE);
    for (l = fm_path_list_peek_head_link(job->srcs); l; l = l->next)
    {
        FmPath* src = FM_PATH(l->data);
        GFile* from = fm_path_to_gfile(src);
        GFile* to = g_file_get_child(dest, fm_path_get_basename(src));

        if (g_file_equal(from, to)) /* moved onto itself: nothing happened */
        {
            g_object_unref(from);
            g_object_unref(to);
            continue;
        }
        if (!problem && (revert_stale || (judge_drop && wrong_file_moved(from, to))) && !file_present(from)
            && g_file_move(to, from, G_FILE_COPY_NOFOLLOW_SYMLINKS, NULL, NULL, NULL, NULL))
        {
            char* name = g_file_get_basename(from);

            g_idle_add(show_wrong_move_idle, g_strdup_printf(
                _("While it was being dragged, \"%s\" was replaced by a different file "
                  "with the same name. The move took the wrong file, so it was moved back."), name));
            g_free(name);
            g_object_unref(from);
            g_object_unref(to);
            continue;
        }
        g_ptr_array_add(e->from, from);
        g_ptr_array_add(e->to, to);
    }
    g_object_unref(dest);
    if (e->from->len == 0)
    {
        entry_free(e);
        return;
    }
    if (problem)
        e->problem = g_strdup_printf(_("the operation can't be undone because %s"), problem);
    history_push(e);
}

static void record_trash_job(FmFileOpsJob* job, const char* problem)
{
    GList *gfiles = NULL, *l;

    for (l = fm_path_list_peek_head_link(job->srcs); l; l = l->next)
        gfiles = g_list_prepend(gfiles, fm_path_to_gfile(FM_PATH(l->data)));
    gfiles = g_list_reverse(gfiles);
    record_trash_files(gfiles, problem);
    g_list_free_full(gfiles, g_object_unref);
}

/* ---- watching libfm's jobs ---- */

/* errors, questions and name conflicts during a job: it is not undone later */
static gboolean hook_job_flag(GSignalInvocationHint* ihint, guint n, const GValue* pv, gpointer data)
{
    GObject* obj = n > 0 ? g_value_get_object(&pv[0]) : NULL;

    if (obj && FM_IS_FILE_OPS_JOB(obj))
        g_object_set_data(obj, UNDO_BAD_KEY, GINT_TO_POINTER(1));
    return TRUE;
}

/* A move or copy is about to start: is every source still the file that was
 * dragged? libfm takes the list of files when the drag starts and keeps it,
 * so a file swapped in under a dragged name during the drag would be taken
 * instead. If one was, the job is cancelled before it touches anything. */
#define UNDO_VETO_KEY "fm-undo-vetoed"

static gboolean hook_job_prepared(GSignalInvocationHint* ihint, guint n, const GValue* pv, gpointer data)
{
    GObject* obj = n > 0 ? g_value_get_object(&pv[0]) : NULL;
    FmFileOpsJob* job;
    DropList* drop;
    GList* l;

    if (!obj || !FM_IS_FILE_OPS_JOB(obj))
        return TRUE;
    job = FM_FILE_OPS_JOB(obj);
    drop = job->srcs ? drop_list_find(job->srcs) : NULL;
    fm_dnd_log("undo: 'prepared' seen, job type %d, from a drop: %s",
            (int)job->type, drop ? "yes" : "no");
    if (!drop || (job->type != FM_FILE_OP_MOVE && job->type != FM_FILE_OP_COPY))
        return TRUE; /* paste and the like: none of our business */
    if (drop->stale)
    {
        g_object_set_data(obj, UNDO_VETO_KEY, GINT_TO_POINTER(1));
        fm_job_cancel(FM_JOB(job));
        g_idle_add(show_wrong_move_idle, drop->too_old
            ? g_strdup_printf(_("Drops later than %d seconds after the drag began are rejected to avoid wrong moves from stale drag & drop states. Nothing was moved."),
                              fm_tab_page_drag_max_age())
            : g_strdup(_("This drop does not belong to a drag that is open (stale drag & drop state), so it was rejected to avoid a wrong move. Nothing was moved.")));
        return TRUE;
    }
    if (!drop->own)
        return TRUE;
    g_object_set_data(obj, UNDO_DROP_KEY, GINT_TO_POINTER(1));
    if (!drag_srcs || g_get_monotonic_time() - drag_srcs_time > 300 * G_USEC_PER_SEC)
        return TRUE;
    fm_dnd_log("undo: job prepared, checking its sources against the dragged files");
    for (l = fm_path_list_peek_head_link(job->srcs); l; l = l->next)
    {
        GFile* from = fm_path_to_gfile(FM_PATH(l->data));
        char* key = g_file_get_uri(from);
        const char* noted = g_hash_table_lookup(drag_srcs, key);
        GError* err = NULL;
        GFileInfo* gi = (noted && noted[0]) ? g_file_query_info(from, "id::file",
                                    G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, &err) : NULL;
        const char* now_id = gi ? g_file_info_get_attribute_string(gi, "id::file") : NULL;
        /* another file there, or none at all */
        gboolean other = (now_id && strcmp(noted, now_id) != 0)
                         || (noted && noted[0] && !gi && g_error_matches(err, G_IO_ERROR, G_IO_ERROR_NOT_FOUND));

        g_clear_error(&err);

        if (other)
        {
            char* name = g_file_get_basename(from);

            fm_dnd_log("undo: source %s is not the file that was dragged, cancelling the job", key);
            g_object_set_data(obj, UNDO_VETO_KEY, GINT_TO_POINTER(1));
            fm_job_cancel(FM_JOB(job));
            g_idle_add(show_wrong_move_idle, g_strdup_printf(
                _("While it was being dragged, \"%s\" was replaced by a different file "
                  "with the same name, or it is gone. Nothing was moved."), name));
            g_free(name);
        }
        if (gi)
            g_object_unref(gi);
        g_free(key);
        g_object_unref(from);
        if (other)
            break;
    }
    return TRUE;
}

/* ---- a dropped file that is not where the drag found it ----
 *
 * libfm's FmDndDest builds its own list of paths from the dragged files and
 * keeps it until the drop; "files-dropped" hands that very list to the move or
 * copy. This hook runs just before libfm's own handler of the signal and
 * fixes the list in place: if a path no longer leads to the file that was
 * dragged (it was renamed or moved from outside, maybe another file got its
 * name), the dragged file is looked up by its identity in the same folder and
 * its current path takes the place of the stale one. So the file that was
 * dragged is the file that moves, and nothing else. A file that cannot be
 * found is left alone, hook_job_prepared() then stops the job. */
static GFile* find_file_by_id(GFile* gone, const char* id)
{
    GFile* parent = g_file_get_parent(gone);
    GFile* found = NULL;
    GFileEnumerator* en;
    GFileInfo* gi;
    int n = 0;

    if (!parent)
        return NULL;
    en = g_file_enumerate_children(parent, "standard::name,id::file",
                                   G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
    while (en && !found && n++ < 100000 && (gi = g_file_enumerator_next_file(en, NULL, NULL)))
    {
        const char* c = g_file_info_get_attribute_string(gi, "id::file");

        if (c && strcmp(c, id) == 0)
            found = g_file_get_child(parent, g_file_info_get_name(gi));
        g_object_unref(gi);
    }
    if (en)
    {
        g_file_enumerator_close(en, NULL, NULL);
        g_object_unref(en);
    }
    g_object_unref(parent);
    return found;
}

/* log what libfm's list holds and what was really dragged (first few of each) */
static void log_drop_lists(FmPathList* files, guint action)
{
    GList* l;
    GHashTableIter it;
    gpointer key;
    int i = 0;

    fm_dnd_log("undo:   libfm's list: %u file(s), action %u; the open drag has %u file(s)",
               fm_path_list_get_length(files), action,
               drag_srcs ? g_hash_table_size(drag_srcs) : 0);
    for (l = fm_path_list_peek_head_link(files); l && i < 4; l = l->next, i++)
    {
        char* uri = fm_path_to_uri(FM_PATH(l->data));

        fm_dnd_log("undo:   libfm's list [%d]: %s", i, uri);
        g_free(uri);
    }
    i = 0;
    if (drag_srcs)
    {
        g_hash_table_iter_init(&it, drag_srcs);
        while (i < 4 && g_hash_table_iter_next(&it, &key, NULL))
            fm_dnd_log("undo:   dragged [%d]: %s", i++, (const char*)key);
    }
}

/* libfm's drop target handed us a list that is not what was dragged (it kept
 * the one of an earlier drag, see the notes above). The drag is open and we
 * know exactly what the user picked up, so put those files into the list: the
 * hook runs before libfm acts on it, and libfm uses this very list. */
static void rebuild_drop_list(FmPathList* files)
{
    GHashTableIter it;
    gpointer key;

    fm_list_clear((FmList*)files);
    g_hash_table_iter_init(&it, drag_srcs);
    while (g_hash_table_iter_next(&it, &key, NULL))
    {
        FmPath* p = fm_path_new_for_uri((const char*)key);

        fm_list_push_tail((FmList*)files, p); /* takes its own reference */
        fm_path_unref(p);
    }
}

/* The action (copy or move) was chosen while the pointer hovered over the
 * target, from the same stale list, e.g. "copy" because the stale file was on
 * another filesystem than the target. Once the list has been replaced the
 * "automatic" choice has to be made again for the real files, the way libfm
 * does it: same filesystem as the target = move, else copy. Anything that was
 * not decided by "automatic" (a modifier key, the configured default, trash,
 * "ask") is left alone. */
static void fix_drop_action(const GValue* pv, guint n, FmPathList* files)
{
    FmDndDest* dd = n > 0 ? g_value_get_object(&pv[0]) : NULL;
    guint action = n > 3 ? g_value_get_uint(&pv[3]) : 0;
    FmFileInfo* dest;
    FmPath *dpath, *src;
    GdkKeymap* keymap;
    GFile* gf;
    GFileInfo* gi;
    guint32 src_dev, dest_dev;
    guint want;

    if (!dd || !FM_IS_DND_DEST(dd) || (action != GDK_ACTION_COPY && action != GDK_ACTION_MOVE))
        return;
    if (fm_config->drop_default_action != FM_DND_DEST_DROP_AUTO)
    {
        fm_dnd_log("undo:   action %u kept: the default action is configured", action);
        return;
    }
    dest = fm_dnd_dest_get_dest_file(dd);
    src = fm_path_list_peek_head(files);
    dpath = dest ? fm_file_info_get_path(dest) : NULL;
    if (!dpath || !src || !fm_path_is_native(dpath) || !fm_path_is_native(src)
        || fm_path_is_trash(dpath) || fm_path_is_trash(src)
        || (fm_config->smart_desktop_autodrop && fm_path_equal(dpath, fm_path_get_desktop())))
    {
        fm_dnd_log("undo:   action %u kept: special target or non-local files", action);
        return;
    }
    keymap = gdk_keymap_get_for_display(gdk_display_get_default());
    if (keymap && (gdk_keymap_get_modifier_state(keymap) & gtk_accelerator_get_default_mod_mask()))
    {
        fm_dnd_log("undo:   action %u kept: a modifier key is held", action);
        return;
    }
    gf = fm_path_to_gfile(src);
    gi = g_file_query_info(gf, G_FILE_ATTRIBUTE_UNIX_DEVICE,
                           G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
    g_object_unref(gf);
    if (!gi)
        return;
    src_dev = g_file_info_get_attribute_uint32(gi, G_FILE_ATTRIBUTE_UNIX_DEVICE);
    g_object_unref(gi);
    dest_dev = (guint32)fm_file_info_get_dev(dest);
    if (!dest_dev) /* libfm's info of the target has no device: ask the file system */
    {
        GFile* dgf = fm_path_to_gfile(dpath);
        GFileInfo* dgi = g_file_query_info(dgf, G_FILE_ATTRIBUTE_UNIX_DEVICE, 0, NULL, NULL);

        if (dgi)
        {
            dest_dev = g_file_info_get_attribute_uint32(dgi, G_FILE_ATTRIBUTE_UNIX_DEVICE);
            g_object_unref(dgi);
        }
        g_object_unref(dgf);
    }
    want = (src_dev && src_dev == dest_dev) ? GDK_ACTION_MOVE : GDK_ACTION_COPY;
    fm_dnd_log("undo:   action was %u (libfm's choice); the dragged files are on device %u, "
               "the target on %u: action is now %u", action, (unsigned)src_dev,
               (unsigned)dest_dev, want);
    if (want != action)
        g_value_set_uint((GValue*)&pv[3], want); /* libfm's handler reads this very value */
}

static gboolean hook_files_dropped(GSignalInvocationHint* ihint, guint n, const GValue* pv, gpointer data)
{
    FmPathList* files = n > 5 ? g_value_get_pointer(&pv[5]) : NULL;
    GList* l;

    guint info_type = n > 4 ? g_value_get_uint(&pv[4]) : 0;
    gboolean fresh = drag_srcs && g_get_monotonic_time() - drag_srcs_time <= 300 * G_USEC_PER_SEC;

    fm_dnd_log("undo: files-dropped seen (%u values), info type %u, dragged sources known: %s, drag open: %s",
            n, info_type, fresh ? "yes" : "no", fm_tab_page_drag_active() ? "yes" : "no");
    DropList* drop;
    gboolean own;

    if (!files)
        return TRUE;
    /* files from another program are not compared with what we dragged before */
    own = info_type == FM_DND_DEST_TARGET_FM_LIST || fm_tab_page_drag_active();
    drop = drop_list_note(files, own);
    if (info_type == FM_DND_DEST_TARGET_FM_LIST) /* files of ours */
    {
        gboolean open = fm_tab_page_drag_active();
        gboolean stale = !open;
        gboolean mismatch = FALSE;

        log_drop_lists(files, n > 3 ? g_value_get_uint(&pv[3]) : 0);
        if (fresh && open)
        {
            mismatch = fm_path_list_get_length(files) != g_hash_table_size(drag_srcs);
            for (l = fm_path_list_peek_head_link(files); l && !mismatch; l = l->next)
            {
                GFile* gf = fm_path_to_gfile(l->data);
                char* uri = g_file_get_uri(gf);

                mismatch = !g_hash_table_contains(drag_srcs, uri); /* not what was dragged */
                g_free(uri);
                g_object_unref(gf);
            }
            if (mismatch && g_hash_table_size(drag_srcs) > 0)
            {
                fm_dnd_log("undo: libfm's list is NOT what is being dragged (stale cache in its "
                           "drop target): replacing it with the dragged files");
                rebuild_drop_list(files);
                mismatch = FALSE;
            }
            else if (mismatch)
                stale = TRUE; /* nothing known to put in its place */
            if (!stale)
                /* The default action (move on the same filesystem, else copy) was worked out
                 * by libfm's drop target while the pointer hovered, from what it remembered of
                 * an earlier drag; so it can be a copy although the files are on the same
                 * filesystem as the target. Decide it again from the files that really are
                 * dragged, whether libfm's list was right or not. */
                fix_drop_action(pv, n, files);
        }
        if (stale)
        {
            drop->stale = TRUE;
            drop->too_old = fm_tab_page_drag_state() == 2;
            fm_dnd_log("undo: this drop will be stopped (%s)",
                       drop->too_old ? "the drag took too long" : "it does not belong to an open drag");
            return TRUE;
        }
    }
    if (!fresh || !own)
        return TRUE;
    for (l = fm_path_list_peek_head_link(files); l; l = l->next)
    {
        FmPath* p = l->data;
        GFile* from = fm_path_to_gfile(p);
        char* key = g_file_get_uri(from);
        const char* noted = g_hash_table_lookup(drag_srcs, key);

        if (noted && noted[0] && g_file_is_native(from))
        {
            GFileInfo* gi = g_file_query_info(from, "id::file",
                                              G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
            const char* now_id = gi ? g_file_info_get_attribute_string(gi, "id::file") : NULL;

            if (!gi || (now_id && strcmp(noted, now_id) != 0))
            {
                GFile* found = find_file_by_id(from, noted);

                if (found)
                {
                    char* uri = g_file_get_uri(found);

                    fm_dnd_log("undo: dropped %s is not the dragged file, using %s instead", key, uri);
                    g_free(uri);
                    l->data = fm_path_new_for_gfile(found);
                    fm_path_unref(p);
                    g_object_unref(found);
                }
                else
                    fm_dnd_log("undo: dropped %s is not the dragged file and that is not in its folder", key);
            }
            if (gi)
                g_object_unref(gi);
        }
        g_free(key);
        g_object_unref(from);
    }
    return TRUE;
}

static gboolean hook_job_finished(GSignalInvocationHint* ihint, guint n, const GValue* pv, gpointer data)
{
    GObject* obj = n > 0 ? g_value_get_object(&pv[0]) : NULL;
    FmFileOpsJob* job;
    const char* problem = NULL;

    if (!obj || !FM_IS_FILE_OPS_JOB(obj) || g_object_get_data(obj, UNDO_VETO_KEY))
        return TRUE;
    job = FM_FILE_OPS_JOB(obj);
    fm_dnd_log("undo: job finished, type %d", (int)job->type);
    if ((job->type != FM_FILE_OP_MOVE && job->type != FM_FILE_OP_TRASH
         && job->type != FM_FILE_OP_DELETE)
        || !job->srcs || fm_path_list_is_empty(job->srcs))
        return TRUE;
    if (fm_job_is_cancelled(FM_JOB(job)))
        problem = _("it was cancelled before it was finished");
    else if (g_object_get_data(obj, UNDO_BAD_KEY))
        problem = _("an error or a name conflict came up while it ran");

    /* a stale drop whose job was never "prepared" is moved back afterwards */
    judge_drop = g_object_get_data(obj, UNDO_DROP_KEY) != NULL;
    if (!judge_drop)
    {
        DropList* drop = drop_list_find(job->srcs);

        judge_drop = drop && drop->own;
        revert_stale = drop && drop->stale && job->type == FM_FILE_OP_MOVE;
    }
    if (job->type == FM_FILE_OP_MOVE)
        record_move_job(job, problem);
    else if (job->type == FM_FILE_OP_TRASH)
        record_trash_job(job, problem);
    if (job->type == FM_FILE_OP_TRASH || job->type == FM_FILE_OP_DELETE)
    {
        /* search results: drop what is really gone, even if the job
         * was cancelled halfway */
        GList *gone = NULL, *l;

        for (l = fm_path_list_peek_head_link(job->srcs); l; l = l->next)
        {
            GFile* gf = fm_path_to_gfile(FM_PATH(l->data));

            if (!g_file_query_exists(gf, NULL))
                gone = g_list_prepend(gone, gf);
            else
                g_object_unref(gf);
        }
        fm_main_win_search_results_deleted(gone, job->type == FM_FILE_OP_TRASH);
        g_list_free_full(gone, g_object_unref);
    }
    revert_stale = judge_drop = FALSE;
    return TRUE;
}


/* ---- paste with auto rename ----
 *
 * "Paste with Auto Rename" (main-win.c) arms this just before it lets libfm paste. The next
 * copy or move job that comes up is then taken over when it is prepared: the handlers libfm's
 * progress window has on its "ask-rename" signal (the "file exists" dialog) are blocked and
 * ours is connected instead, which answers every name conflict at once with "rename" and the
 * next free name. */
static gint64 auto_rename_armed = 0; /* monotonic time of arming, 0 = not armed */

void fm_auto_rename_arm(void)
{
    auto_rename_armed = g_get_monotonic_time();
}

void fm_auto_rename_disarm(void)
{
    auto_rename_armed = 0;
}

/* The name @dest would get with a number in brackets before its extension, the first
 * one that is free: "1.mp3" -> "1(1).mp3"; a number already there is counted up:
 * "1(11).mp3" -> "1(12).mp3". ".tar.gz" and the like are kept together, folders
 * have no extension. A new string, NULL if @dest has no parent folder. */
static char* auto_free_name(FmFileInfo* src, FmFileInfo* dest)
{
    FmPath* dpath = fm_file_info_get_path(dest);
    FmPath* parent = fm_path_get_parent(dpath);
    const char* base = fm_path_get_basename(dpath);
    const char* dot = fm_file_info_is_dir(src) ? NULL : strrchr(base, '.');
    char *stem, *ext, *result = NULL;
    guint n = 1, tries;
    gsize len;

    if (!parent)
        return NULL;
    if (dot && dot != base)
    {
        stem = g_strndup(base, dot - base);
        ext = g_strdup(dot);
        if (g_str_has_suffix(stem, ".tar") && strlen(stem) > 4)
        {
            char* joined = g_strconcat(".tar", ext, NULL);

            g_free(ext);
            ext = joined;
            stem[strlen(stem) - 4] = '\0';
        }
    }
    else
    {
        stem = g_strdup(base);
        ext = g_strdup("");
    }
    /* "(N)" at the end of the name: count that one up */
    len = strlen(stem);
    if (len > 3 && stem[len - 1] == ')')
    {
        char* open = strrchr(stem, '(');

        if (open && open != stem && (stem + len - 1) - open > 1 && (stem + len - 1) - open <= 9)
        {
            char* p;
            gboolean digits = TRUE;

            for (p = open + 1; p < stem + len - 1; p++)
                if (!g_ascii_isdigit(*p))
                    digits = FALSE;
            if (digits)
            {
                n = (guint)atoi(open + 1) + 1;
                *open = '\0';
            }
        }
    }
    for (tries = 0; tries < 100000 && !result; tries++, n++)
    {
        char* name = g_strdup_printf("%s(%u)%s", stem, n, ext);
        FmPath* child = fm_path_new_child(parent, name);
        GFile* gf = fm_path_to_gfile(child);
        gboolean taken = g_file_query_exists(gf, NULL);

        g_object_unref(gf);
        fm_path_unref(child);
        if (taken)
            g_free(name);
        else
            result = name;
    }
    g_free(stem);
    g_free(ext);
    return result;
}

static FmFileOpOption on_auto_ask_rename(FmFileOpsJob* job, FmFileInfo* src, FmFileInfo* dest,
                                         char** new_name, gpointer user_data)
{
    char* name = auto_free_name(src, dest);

    if (!name)
        return FM_FILE_OP_SKIP;
    g_free(*new_name);
    *new_name = name; /* libfm frees it */
    return FM_FILE_OP_RENAME;
}

/* ---- a copy onto itself is renamed without asking ----
 *
 * Pasting a file into the folder it was copied from can only end in "exists", and libfm
 * then asks (the dialog's Rename stays grey until the name is edited, Overwrite cannot
 * work on the very same file). The only sensible answer is always the same, so for every
 * copy job the "ask-rename" handlers of libfm's progress window are silenced and ours
 * answers instead:
 *  - if the file is being copied into the folder it came from (the source and
 *    the file in the way sit in the same folder, under the same name), it takes
 *    the next free name like "Paste with Auto Rename" does, without a question.
 *    The same folder reached through a symlink or bind mount does not count,
 *    and neither does a hardlink in another folder: those ask, like any other
 *    conflict;
 *  - any other conflict goes back to libfm's own dialog: libfm's handlers are switched on
 *    for the moment and the signal is emitted again, ours switched off meanwhile.
 * Moves are left alone: libfm refuses to move a file onto itself by itself. */
#define SMART_KEY "fm-smart-rename"

typedef struct
{
    guint sig;       /* the signal id of "ask-rename" */
    gulong ours;     /* our handler */
    GArray* ids;     /* gulong: libfm's handlers, blocked */
} SmartRename;

static void smart_free(gpointer p)
{
    SmartRename* sr = p;

    g_array_free(sr->ids, TRUE);
    g_free(sr);
}

static gboolean is_same_folder_conflict(FmFileInfo* src, FmFileInfo* dest)
{
    FmPath *a = fm_file_info_get_path(src), *b = fm_file_info_get_path(dest);
    FmPath *pa, *pb;
    const char *ba, *bb;

    if (!a || !b)
        return FALSE;
    /* dest is the file already in the target folder, so its parent is that
       folder; for a conflict inside a copied folder, both parents are the
       subfolders the two files sit in */
    pa = fm_path_get_parent(a);
    pb = fm_path_get_parent(b);
    ba = fm_path_get_basename(a);
    bb = fm_path_get_basename(b);
    return pa && pb && ba && bb
           && fm_path_equal(pa, pb)
           && strcmp(ba, bb) == 0;
}

static FmFileOpOption on_smart_ask_rename(FmFileOpsJob* job, FmFileInfo* src, FmFileInfo* dest,
                                          char** new_name, gpointer user_data)
{
    SmartRename* sr = user_data;
    gint ret = 0;
    guint i;

    if (is_same_folder_conflict(src, dest))
    {
        char* name = auto_free_name(src, dest);

        if (name)
        {
            g_free(*new_name);
            *new_name = name; /* libfm frees it */
            return FM_FILE_OP_RENAME;
        }
    }
    /* a real conflict: libfm's dialog decides. Its handlers are first in line again while
       the signal is emitted a second time; ours is off so that it does not answer itself */
    g_signal_handler_block(job, sr->ours);
    for (i = 0; i < sr->ids->len; i++)
        g_signal_handler_unblock(job, g_array_index(sr->ids, gulong, i));
    g_signal_emit(job, sr->sig, 0, src, dest, new_name, &ret);
    for (i = 0; i < sr->ids->len; i++)
        g_signal_handler_block(job, g_array_index(sr->ids, gulong, i));
    g_signal_handler_unblock(job, sr->ours);
    return ret;
}

static void install_smart_rename(FmFileOpsJob* job)
{
    guint sig = g_signal_lookup("ask-rename", fm_file_ops_job_get_type());
    SmartRename* sr;
    gulong hid;

    if (!sig || g_object_get_data(G_OBJECT(job), SMART_KEY))
        return;
    sr = g_new0(SmartRename, 1);
    sr->sig = sig;
    sr->ids = g_array_new(FALSE, FALSE, sizeof(gulong));
    while ((hid = g_signal_handler_find(job, G_SIGNAL_MATCH_ID | G_SIGNAL_MATCH_UNBLOCKED,
                                        sig, 0, NULL, NULL, NULL)) != 0)
    {
        g_signal_handler_block(job, hid);
        g_array_append_val(sr->ids, hid);
    }
    if (sr->ids->len == 0) /* nobody asks, nothing to take over or to hand back to */
    {
        smart_free(sr);
        return;
    }
    sr->ours = g_signal_connect(job, "ask-rename", G_CALLBACK(on_smart_ask_rename), sr);
    g_object_set_data_full(G_OBJECT(job), SMART_KEY, sr, smart_free);
}

static gboolean hook_auto_prepared(GSignalInvocationHint* ihint, guint n, const GValue* pv, gpointer data)
{
    GObject* obj = n > 0 ? g_value_get_object(&pv[0]) : NULL;
    FmFileOpsJob* job;
    guint id;

    if (!obj || !FM_IS_FILE_OPS_JOB(obj))
        return TRUE;
    job = FM_FILE_OPS_JOB(obj);
    if (job->type != FM_FILE_OP_MOVE && job->type != FM_FILE_OP_COPY)
        return TRUE;
    if (auto_rename_armed && g_get_monotonic_time() - auto_rename_armed > 5 * G_USEC_PER_SEC)
        auto_rename_armed = 0; /* too old: it was meant for another job, if any */
    if (!auto_rename_armed)
    {
        if (job->type == FM_FILE_OP_COPY)
            install_smart_rename(job);
        return TRUE;
    }
    auto_rename_armed = 0;
    id = g_signal_lookup("ask-rename", fm_file_ops_job_get_type());
    if (id)
    {
        /* the handlers connected so far (the progress window's) are silenced, ours comes after */
        g_signal_handlers_block_matched(job, G_SIGNAL_MATCH_ID, id, 0, NULL, NULL, NULL);
        g_signal_connect(job, "ask-rename", G_CALLBACK(on_auto_ask_rename), NULL);
    }
    return TRUE;
}

/* A signal is only known once the class of its type has been set up, which
 * libfm does when the first instance is made - too late for us here. */
static guint lookup_signal(const char* name, GType type)
{
    g_type_class_ref(type); /* kept for good */
    return g_signal_lookup(name, type);
}

void fm_undo_init(void)
{
    static gboolean done = FALSE;
    guint id;

    if (done)
        return;
    done = TRUE;
    id = g_signal_lookup("finished", FM_TYPE_JOB);
    if (id)
        g_signal_add_emission_hook(id, 0, hook_job_finished, NULL, NULL);
    id = g_signal_lookup("error", FM_TYPE_JOB);
    if (id)
        g_signal_add_emission_hook(id, 0, hook_job_flag, NULL, NULL);
    id = g_signal_lookup("ask", FM_TYPE_JOB);
    if (id)
        g_signal_add_emission_hook(id, 0, hook_job_flag, NULL, NULL);
    id = lookup_signal("files-dropped", fm_dnd_dest_get_type());
    fm_dnd_log("undo: files-dropped signal id %u", id);
    if (id)
        g_signal_add_emission_hook(id, 0, hook_files_dropped, NULL, NULL);
    id = lookup_signal("prepared", fm_file_ops_job_get_type());
    fm_dnd_log("undo: prepared signal id %u", id);
    if (id)
        g_signal_add_emission_hook(id, 0, hook_job_prepared, NULL, NULL);
    id = lookup_signal("ask-rename", fm_file_ops_job_get_type());
    if (id)
        g_signal_add_emission_hook(id, 0, hook_job_flag, NULL, NULL);
    id = g_signal_lookup("prepared", fm_file_ops_job_get_type());
    if (id)
        g_signal_add_emission_hook(id, 0, hook_auto_prepared, NULL, NULL);
}

/* ---- renaming ---- */

/* How the name @file figures in the renames of the last @seconds seconds:
 *   0  not at all
 *   1  once or more as the old name or as the new name (never both)
 *   2  as the old name of one rename and the new name of another: the name
 *      was vacated and taken again, e.g. two files swapped their names, so
 *      what is at that name now may be a different file than a moment ago. */
int fm_undo_name_state(GFile* file, guint seconds)
{
    gint64 now = g_get_monotonic_time();
    gboolean as_from = FALSE, as_to = FALSE;
    GList* l;

    for (l = g_queue_peek_head_link(&history); l; l = l->next) /* newest first */
    {
        UndoEntry* e = l->data;
        guint i;

        if (now - e->time > (gint64)seconds * G_USEC_PER_SEC)
            break;
        if (e->type != UNDO_RENAME)
            continue;
        for (i = 0; i < e->from->len; i++)
            if (g_file_equal(g_ptr_array_index(e->from, i), file))
                as_from = TRUE;
        for (i = 0; i < e->to->len; i++)
            if (g_file_equal(g_ptr_array_index(e->to, i), file))
                as_to = TRUE;
    }
    return (as_from && as_to) ? 2 : (as_from || as_to) ? 1 : 0;
}

/* ---- select the file after it was renamed ----
 *
 * The view learns about the new name a moment later. So after a short wait
 * (SELECT_AFTER_DELAY_MS) the file is selected if the view has it. If not,
 * the folder is reloaded once, and when that is done it is tried one last
 * time; if the file is still not there, there is nothing more to do (e.g. the
 * name is hidden by a filter). */
#define SELECT_AFTER_DELAY_MS 100
#define SELECT_AFTER_GUARD_S  10  /* only so that nothing can be left behind */

typedef struct
{
    FmFolder* folder;
    GtkWidget* view;   /* weak pointer, NULL when gone */
    FmPath* path;
    gulong loaded_handler;
    guint timeout;
    guint idle;
} SelectAfter;

static void select_after_free(SelectAfter* d)
{
    if (d->loaded_handler)
        g_signal_handler_disconnect(d->folder, d->loaded_handler);
    if (d->timeout)
        g_source_remove(d->timeout);
    if (d->idle)
        g_source_remove(d->idle);
    if (d->view)
        g_object_remove_weak_pointer(G_OBJECT(d->view), (gpointer*)&d->view);
    g_object_unref(d->folder);
    fm_path_unref(d->path);
    g_free(d);
}

/* select the file, and say whether it is selected now */
static gboolean select_after_try(SelectAfter* d)
{
    FmPathList* sel;
    GList* l;
    gboolean found = FALSE;

    if (!d->view)
        return TRUE; /* nothing to do any more */
    fm_folder_view_select_file_path(FM_FOLDER_VIEW(d->view), d->path);
    sel = fm_folder_view_dup_selected_file_paths(FM_FOLDER_VIEW(d->view));
    if (sel)
    {
        for (l = fm_path_list_peek_head_link(sel); l && !found; l = l->next)
            found = fm_path_equal(l->data, d->path);
        fm_path_list_unref(sel);
    }
    return found;
}

static gboolean select_after_last_try(gpointer user_data) /* after the reload */
{
    SelectAfter* d = user_data;

    d->idle = 0;
    fm_dnd_log("undo: after the reload, renamed file %s", select_after_try(d) ? "selected" : "not found, giving up");
    select_after_free(d);
    return FALSE;
}

static void on_select_after_loaded(FmFolder* folder, gpointer user_data)
{
    SelectAfter* d = user_data;

    if (!d->idle) /* after the view has taken the new list, too */
        d->idle = g_idle_add(select_after_last_try, d);
}

static gboolean select_after_guard(gpointer user_data)
{
    SelectAfter* d = user_data;

    d->timeout = 0;
    select_after_free(d);
    return FALSE;
}

static gboolean select_after_first_try(gpointer user_data)
{
    SelectAfter* d = user_data;

    d->timeout = 0;
    if (select_after_try(d))
    {
        select_after_free(d);
        return FALSE;
    }
    /* the view does not know the file: refresh the folder, once */
    fm_dnd_log("undo: renamed file not in the view yet, reloading the folder");
    d->loaded_handler = g_signal_connect(d->folder, "loaded",
                                         G_CALLBACK(on_select_after_loaded), d);
    d->timeout = g_timeout_add_seconds(SELECT_AFTER_GUARD_S, select_after_guard, d);
    fm_folder_reload(d->folder);
    return FALSE;
}

static void select_after_rename(GtkWindow* parent, GFile* renamed)
{
    GtkWidget* focus = parent ? gtk_window_get_focus(parent) : NULL;
    GtkWidget* sv = focus ? gtk_widget_get_ancestor(focus, fm_standard_view_get_type()) : NULL;
    FmFolder* folder = sv ? fm_folder_view_get_folder(FM_FOLDER_VIEW(sv)) : NULL;
    SelectAfter* d;

    if (!folder)
        return;
    d = g_new0(SelectAfter, 1);
    d->folder = g_object_ref(folder);
    d->view = sv;
    g_object_add_weak_pointer(G_OBJECT(sv), (gpointer*)&d->view);
    d->path = fm_path_new_for_gfile(renamed);
    d->timeout = g_timeout_add(SELECT_AFTER_DELAY_MS, select_after_first_try, d);
}

/* ---- undo/redo in the rename entry ----
 * GTK 3's GtkEntry has no undo of its own (that came with GtkText
 * in GTK 4), so Ctrl+Z in the rename dialog did nothing: one
 * accidental Backspace over the selected name meant Cancel and
 * F2 again. Keep snapshots of the text and the selection instead:
 * a change pushes the state before it, except a run of
 * single-character typing or deleting within a second, which is
 * one step. Ctrl+Z undoes, Ctrl+Shift+Z and Ctrl+Y redo, and
 * undoing back to the start brings the original name back with
 * its selection, as F2 left it. */
#define RENAME_ENTRY_UNDO_MAX 100 /* snapshots kept each way */
#define RENAME_ENTRY_COALESCE_US G_USEC_PER_SEC /* typing run = one step */

typedef struct
{
    char* text;
    int cursor;
    int sel_start;
    int sel_end;
    gboolean has_sel;
} RenameEntryState;

typedef struct
{
    GPtrArray* undo; /* RenameEntryState*, newest last; no free func,
                        so popping does not free the state popped */
    GPtrArray* redo;
    RenameEntryState* last; /* as the entry was after the last change */
    gint64 last_time;
    int last_kind; /* 1: typed one character, 2: deleted one, 0: other */
    gboolean applying; /* an undo/redo is setting the text */
} RenameEntryUndo;

static void rename_entry_state_free(RenameEntryState* state)
{
    g_free(state->text);
    g_free(state);
}

static RenameEntryState* rename_entry_state_new(GtkWidget* entry)
{
    RenameEntryState* state = g_new(RenameEntryState, 1);

    state->text = g_strdup(gtk_entry_get_text(GTK_ENTRY(entry)));
    state->cursor = gtk_editable_get_position(GTK_EDITABLE(entry));
    state->has_sel = gtk_editable_get_selection_bounds(
            GTK_EDITABLE(entry), &state->sel_start, &state->sel_end);
    return state;
}

static void rename_entry_state_apply(RenameEntryState* state, GtkWidget* entry)
{
    gtk_entry_set_text(GTK_ENTRY(entry), state->text);
    if (state->has_sel)
        gtk_editable_select_region(GTK_EDITABLE(entry),
                                   state->sel_start, state->sel_end);
    else
        gtk_editable_set_position(GTK_EDITABLE(entry), state->cursor);
}

static void rename_entry_stack_clear(GPtrArray* stack)
{
    guint i;

    for (i = 0; i < stack->len; i++)
        rename_entry_state_free(g_ptr_array_index(stack, i));
    g_ptr_array_set_size(stack, 0);
}

static void rename_entry_stack_push(GPtrArray* stack, RenameEntryState* state)
{
    g_ptr_array_add(stack, state);
    if (stack->len > RENAME_ENTRY_UNDO_MAX)
    {
        rename_entry_state_free(g_ptr_array_index(stack, 0));
        g_ptr_array_remove_index(stack, 0);
    }
}

static RenameEntryState* rename_entry_stack_pop(GPtrArray* stack)
{
    RenameEntryState* state;

    if (!stack->len)
        return NULL;
    state = g_ptr_array_index(stack, stack->len - 1);
    g_ptr_array_set_size(stack, stack->len - 1);
    return state;
}

static void on_rename_entry_changed(GtkEntry* entry, RenameEntryUndo* eu)
{
    RenameEntryState* cur;
    gint64 now;
    int kind = 0;
    int old_len, new_len;

    if (eu->applying)
        return;
    cur = rename_entry_state_new(GTK_WIDGET(entry));
    now = g_get_monotonic_time();
    old_len = (int)g_utf8_strlen(eu->last->text, -1);
    new_len = (int)g_utf8_strlen(cur->text, -1);
    if (!eu->last->has_sel && !cur->has_sel)
    {
        if (new_len == old_len + 1 && cur->cursor == eu->last->cursor + 1)
            kind = 1; /* typed one character */
        else if (new_len == old_len - 1
                 && (cur->cursor == eu->last->cursor - 1
                     || cur->cursor == eu->last->cursor))
            kind = 2; /* Backspace or Delete, one character */
    }
    /* a run of the same kind: the snapshot before it already stands */
    if (kind && kind == eu->last_kind
        && now - eu->last_time < RENAME_ENTRY_COALESCE_US)
        rename_entry_state_free(eu->last);
    else
        rename_entry_stack_push(eu->undo, eu->last);
    rename_entry_stack_clear(eu->redo);
    eu->last = cur;
    eu->last_kind = kind;
    eu->last_time = now;
}

static void rename_entry_undo_step(GtkWidget* entry, RenameEntryUndo* eu,
                                   gboolean redo)
{
    RenameEntryState* state = rename_entry_stack_pop(redo ? eu->redo : eu->undo);

    if (!state)
        return;
    rename_entry_stack_push(redo ? eu->undo : eu->redo, eu->last);
    eu->last = state;
    eu->applying = TRUE;
    rename_entry_state_apply(state, entry);
    eu->applying = FALSE;
    eu->last_kind = 0; /* the next change is its own step */
    eu->last_time = 0;
}

static gboolean on_rename_entry_key_press(GtkWidget* entry, GdkEventKey* evt,
                                          RenameEntryUndo* eu)
{
    int modifier = evt->state & gtk_accelerator_get_default_mod_mask();
    guint key = gdk_keyval_to_lower(evt->keyval);

    if (key == GDK_KEY_z && modifier == GDK_CONTROL_MASK)
        rename_entry_undo_step(entry, eu, FALSE);
    else if ((key == GDK_KEY_z
              && modifier == (GDK_CONTROL_MASK | GDK_SHIFT_MASK))
             || (key == GDK_KEY_y && modifier == GDK_CONTROL_MASK))
        rename_entry_undo_step(entry, eu, TRUE);
    else
        return FALSE;
    return TRUE; /* ours, even with nothing to undo: not the files' Ctrl+Z */
}

static RenameEntryUndo* rename_entry_undo_new(GtkWidget* entry)
{
    RenameEntryUndo* eu = g_new0(RenameEntryUndo, 1);

    eu->undo = g_ptr_array_new();
    eu->redo = g_ptr_array_new();
    eu->last = rename_entry_state_new(entry);
    g_signal_connect(entry, "changed",
                     G_CALLBACK(on_rename_entry_changed), eu);
    g_signal_connect(entry, "key-press-event",
                     G_CALLBACK(on_rename_entry_key_press), eu);
    return eu;
}

static void rename_entry_undo_free(RenameEntryUndo* eu)
{
    rename_entry_stack_clear(eu->undo);
    rename_entry_stack_clear(eu->redo);
    g_ptr_array_free(eu->undo, TRUE);
    g_ptr_array_free(eu->redo, TRUE);
    rename_entry_state_free(eu->last);
    g_free(eu);
}

void fm_undo_rename(GtkWindow* parent, FmPath* path)
{
    GFile* gf = fm_path_to_gfile(path);
    char* old_name = g_file_get_basename(gf);
    char* shown = g_filename_display_name(old_name);
    GtkWidget *dlg, *box, *label, *entry;
    RenameEntryUndo* entry_undo;
    GFile* renamed;
    GError* err = NULL;
    const char* new_name;
    const char* dot;

    dlg = gtk_dialog_new_with_buttons(_("Rename"), parent, GTK_DIALOG_DESTROY_WITH_PARENT,
                                      GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                      GTK_STOCK_OK, GTK_RESPONSE_OK, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_OK);
    box = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    gtk_container_set_border_width(GTK_CONTAINER(box), 8);
    label = gtk_label_new(_("Enter a new name:"));
    gtk_misc_set_alignment(GTK_MISC(label), 0.0, 0.5);
    gtk_box_pack_start(GTK_BOX(box), label, FALSE, FALSE, 4);
    entry = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(entry), 40);
    gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
    gtk_entry_set_text(GTK_ENTRY(entry), shown);
    gtk_box_pack_start(GTK_BOX(box), entry, FALSE, FALSE, 4);
    gtk_widget_show_all(dlg);
    /* select the name without its extension */
    dot = strrchr(shown, '.');
    if (dot && dot != shown)
        gtk_editable_select_region(GTK_EDITABLE(entry), 0, g_utf8_pointer_to_offset(shown, dot));
    else
        gtk_editable_select_region(GTK_EDITABLE(entry), 0, -1);
    /* after the selection, so undoing to the start restores it too */
    entry_undo = rename_entry_undo_new(entry);

    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_OK)
    {
        new_name = gtk_entry_get_text(GTK_ENTRY(entry));
        if (new_name[0] && strcmp(new_name, shown) != 0)
        {
            renamed = g_file_set_display_name(gf, new_name, NULL, &err);
            if (renamed)
            {
                UndoEntry* e = entry_new(UNDO_RENAME);

                g_ptr_array_add(e->from, g_object_ref(gf));
                g_ptr_array_add(e->to, renamed);
                history_push(e);
                fm_main_win_search_results_renamed(gf, renamed);
                select_after_rename(parent, renamed);
            }
            else
            {
                gtk_widget_hide(dlg);
                fm_show_error(parent, _("Cannot rename"), err->message);
                g_error_free(err);
            }
        }
    }
    gtk_widget_destroy(dlg);
    rename_entry_undo_free(entry_undo); /* after the entry is gone */
    g_free(shown);
    g_free(old_name);
    g_object_unref(gf);
}

/* ---- undoing ---- */

/* returns NULL if the entry can be undone, else what is wrong (g_free it) */
static char* check_entry(UndoEntry* e)
{
    guint i;

    for (i = 0; i < e->from->len; i++)
    {
        GFile* from = g_ptr_array_index(e->from, i);
        GFile* to = i < e->to->len ? g_ptr_array_index(e->to, i) : NULL;
        GFile* parent = g_file_get_parent(from);
        char* name = NULL;
        char* problem = NULL;

        if (!to)
            problem = g_strdup(_("the item was not found"));
        else if (!file_present(to))
        {
            name = g_file_get_parse_name(to);
            if (e->type == UNDO_TRASH)
                problem = g_strdup_printf(_("%s is not in the trash can any more"), name);
            else
                problem = g_strdup_printf(_("%s is not where it was put any more"), name);
        }
        else if (file_present(from))
        {
            name = g_file_get_parse_name(from);
            problem = g_strdup_printf(_("%s exists again (undoing would overwrite it)"), name);
        }
        else if (!parent || !dir_present(parent))
        {
            name = parent ? g_file_get_parse_name(parent) : g_strdup("?");
            problem = g_strdup_printf(_("the folder %s does not exist any more"), name);
        }
        g_free(name);
        if (parent)
            g_object_unref(parent);
        if (problem)
            return problem;
    }
    return NULL;
}

/* returns NULL on success, else what went wrong (g_free it) */
static char* run_entry(UndoEntry* e)
{
    guint i;

    for (i = 0; i < e->from->len; i++)
    {
        GFile* from = g_ptr_array_index(e->from, i);
        GFile* to = g_ptr_array_index(e->to, i);
        GFileCopyFlags flags = G_FILE_COPY_NOFOLLOW_SYMLINKS;
        GError* err = NULL;

        /* Restoring from trash needs the copy+delete fallback: GIO treats the
         * trash as a separate "mount", so a plain rename isn't possible and
         * G_FILE_COPY_NO_FALLBACK_FOR_MOVE would make every restore fail. */
        if (e->type != UNDO_TRASH)
            flags |= G_FILE_COPY_NO_FALLBACK_FOR_MOVE;

        if (!g_file_move(to, from, flags, NULL, NULL, NULL, &err))
        {
            char* problem = g_strdup_printf(_("%u of %u items were put back, then: %s"),
                                            i, e->from->len, err->message);

            g_error_free(err);
            return problem;
        }
        if (e->type == UNDO_TRASH && i < e->info->len)
            g_unlink(g_ptr_array_index(e->info, i));
    }
    return NULL;
}

/* A short desktop notification through notify-send (no shell involved); if it is not
 * installed, there is none. A new one replaces the previous one instead of stacking. */
static void undo_notify(const char* text)
{
    char* argv[] = { "notify-send", "-a", "pcmanfm", "-t", "3000",
                     "-h", "boolean:transient:true",
                     "-h", "string:x-canonical-private-synchronous:pcmanfm-undo",
                     "pcmanfm", (char*)text, NULL };

    g_spawn_async(NULL, argv, NULL,
                  G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
                  NULL, NULL, NULL, NULL);
}

void fm_undo_last(GtkWindow* parent)
{
    UndoEntry* e = g_queue_pop_head(&history);
    char* problem;

    if (!e)
    {
        show_info(parent, _("Nothing to undo."));
        return;
    }
    wait_lookup(e); /* a trash that was only just done */
    if (e->problem)
        problem = g_strdup(e->problem);
    else
    {
        problem = check_entry(e);
        if (problem && e->type == UNDO_TRASH)
        {
            /* maybe only gvfsd-trash is out of date: restart it and look the items up again */
            g_free(problem);
            g_ptr_array_set_size(e->to, 0);
            lookup_start(e);
            wait_lookup(e);
            problem = e->problem ? g_strdup(e->problem) : check_entry(e);
        }
        if (!problem)
        {
            guint i;

            problem = run_entry(e);
            if (e->type == UNDO_RENAME)
            {
                for (i = 0; i < e->from->len && i < e->to->len; i++)
                {
                    GFile* from = g_ptr_array_index(e->from, i);
                    GFile* to = g_ptr_array_index(e->to, i);

                    if (file_present(from) && !file_present(to))
                        fm_main_win_search_results_renamed(to, from);
                }
            }
            else if (e->type == UNDO_TRASH)
            {
                GList* back = NULL;

                for (i = 0; i < e->from->len; i++)
                {
                    GFile* from = g_ptr_array_index(e->from, i);

                    if (file_present(from))
                        back = g_list_prepend(back, g_object_ref(from));
                }
                fm_main_win_search_results_restored(back);
                g_list_free_full(back, g_object_unref);
            }
        }
    }
    if (problem)
    {
        char* msg = g_strdup_printf(_("Undo rejected: %s."), problem);

        fm_show_error(parent, _("Undo failed"), msg);
        g_free(msg);
        g_free(problem);
    }
    else
    {
        char* text;

        if (e->type == UNDO_RENAME && e->from->len == 1 && e->to->len == 1)
        {
            char* was = g_file_get_basename(g_ptr_array_index(e->to, 0));
            char* now = g_file_get_basename(g_ptr_array_index(e->from, 0));
            char* was_shown = g_filename_display_name(was);
            char* now_shown = g_filename_display_name(now);

            text = g_strdup_printf(_("Rename undone: %s -> %s"), was_shown, now_shown);
            g_free(was);
            g_free(now);
            g_free(was_shown);
            g_free(now_shown);
        }
        else if (e->type == UNDO_TRASH)
            text = g_strdup(_("Restored from trash"));
        else
            text = g_strdup(_("Moved back"));
        undo_notify(text);
        g_free(text);
    }
    entry_free(e); /* done with it, one way or the other */
}
