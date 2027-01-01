/*
 *      pref.c
 *
 *      Copyright 2009 PCMan <pcman.tw@gmail.com>
 *      Copyright 2012-2014 Andriy Grytsenko (LStranger) <andrej@rep.kiev.ua>
 *      Copyright 2024 Ingo Brückl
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
#  include <config.h>
#endif

#include <libfm/fm.h>

#include "pcmanfm.h"

#include "pref.h"
#include "app-config.h"
#include "desktop.h"
#include "main-win.h"
#include "tab-page.h"

#include <glib/gi18n.h>
#include <string.h>

#define INIT_BOOL(b, st, name, changed_notify)  init_bool(b, #name, G_STRUCT_OFFSET(st, name), changed_notify, FALSE)
#define INIT_BOOL_SHOW(b, st, name, changed_notify)  init_bool(b, #name, G_STRUCT_OFFSET(st, name), changed_notify, TRUE)
#define INIT_COMBO(b, st, name, changed_notify) init_combo(b, #name, G_STRUCT_OFFSET(st, name), changed_notify)
#define INIT_SPIN(b, st, name, changed_notify)  init_spin(b, #name, G_STRUCT_OFFSET(st, name), changed_notify)
#define INIT_ENTRY(b, st, name, changed_notify)  init_entry(b, #name, G_STRUCT_OFFSET(st, name), changed_notify)

static GtkWindow* pref_dlg = NULL;
static GtkNotebook* notebook = NULL;
static GObject *b_objects[2];
/*
static GtkWidget* icon_size_combo[3] = {0};
static GtkWidget* bookmark_combo = NULL
static GtkWidget* use_trash;
*/

static void on_response(GtkDialog* dlg, int res, GtkWindow** pdlg)
{
    *pdlg = NULL;
    pcmanfm_save_config(TRUE);
    gtk_widget_destroy(GTK_WIDGET(dlg));
}

/* Side pane icon size: stored in pcmanfm.conf (side_pane_icon_size),
 * not libfm.conf. libfm's side pane reads fm_config->pane_icon_size,
 * so the value is mirrored there and the change emitted as before. */
extern gint fm_side_pane_icon_size; /* app-config.c */

static void on_side_pane_icon_size_changed(GtkComboBox* combo, gpointer unused)
{
    GtkTreeIter it;
    if(gtk_combo_box_get_active_iter(combo, &it))
    {
        int size;
        GtkTreeModel* model = gtk_combo_box_get_model(combo);
        gtk_tree_model_get(model, &it, 1, &size, -1);
        if(size != fm_side_pane_icon_size)
        {
            fm_side_pane_icon_size = size;
            fm_config->pane_icon_size = size;
            fm_config_emit_changed(fm_config, "pane_icon_size");
        }
    }
}

static void init_side_pane_icon_size(GtkBuilder* builder)
{
    GtkComboBox* combo = (GtkComboBox*)gtk_builder_get_object(builder, "pane_icon_size");
    GtkTreeModel* model = gtk_combo_box_get_model(combo);
    GtkTreeIter it;

    /* the model in pref.glade offers 16x16, 20x20 and 24x24;
     * the side pane also gets 18x18, inserted in size order,
     * in whichever direction the model runs */
    if (GTK_IS_LIST_STORE(model)
        && gtk_tree_model_get_iter_first(model, &it))
    {
        gboolean have = FALSE, descending = FALSE;
        int pos = 0, prev = 0;

        do {
            int size;
            gtk_tree_model_get(model, &it, 1, &size, -1);
            if (size == 18)
                have = TRUE;
            if (prev && size < prev)
                descending = TRUE;
            prev = size;
        } while (gtk_tree_model_iter_next(model, &it));
        if (!have && gtk_tree_model_get_iter_first(model, &it))
        {
            do {
                int size;
                gtk_tree_model_get(model, &it, 1, &size, -1);
                if (descending ? size > 18 : size < 18)
                    pos++;
                else
                    break;
            } while (gtk_tree_model_iter_next(model, &it));
            gtk_list_store_insert_with_values(GTK_LIST_STORE(model),
                                              NULL, pos,
                                              0, "18x18", 1, 18, -1);
        }
    }
    gtk_tree_model_get_iter_first(model, &it);
    gtk_combo_box_set_active_iter(combo, &it);
    do{
        int size;
        gtk_tree_model_get(model, &it, 1, &size, -1);
        if(size == fm_side_pane_icon_size)
        {
            gtk_combo_box_set_active_iter(combo, &it);
            break;
        }
    }while(gtk_tree_model_iter_next(model, &it));
    g_signal_connect(combo, "changed", G_CALLBACK(on_side_pane_icon_size_changed), NULL);
}

/* hide the label that belongs to a widget of the preferences dialog */
static void hide_pref_label(GtkWidget* w)
{
    GtkWidget* parent = gtk_widget_get_parent(w);
    GtkWidget* before = NULL;
    gboolean found = FALSE;
    GList *kids, *l;

    if (!parent || !GTK_IS_CONTAINER(parent))
        return;
    kids = gtk_container_get_children(GTK_CONTAINER(parent));
    for (l = kids; l; l = l->next)
    {
        if (l->data == w)
            break;
        before = l->data;
    }
    for (l = kids; l; l = l->next)
        if (GTK_IS_LABEL(l->data) && gtk_label_get_mnemonic_widget(GTK_LABEL(l->data)) == w)
        {
            gtk_widget_set_no_show_all(l->data, TRUE);
            gtk_widget_hide(l->data);
            found = TRUE;
        }
    if (!found && before && GTK_IS_LABEL(before)) /* no mnemonic set: the label in front of it */
    {
        gtk_widget_set_no_show_all(before, TRUE);
        gtk_widget_hide(before);
    }
    g_list_free(kids);
}



static void on_combo_changed(GtkComboBox* combo, gpointer _off)
{
    gsize off = GPOINTER_TO_SIZE(_off);
    int* val = (int*)G_STRUCT_MEMBER_P(fm_config, off);
    int sel = gtk_combo_box_get_active(combo);
    if(sel != *val)
    {
        const char* name = g_object_get_data((GObject*)combo, "changed");
        if(!name)
            name = gtk_buildable_get_name((GtkBuildable*)combo);
        *val = sel;
        fm_config_emit_changed(fm_config, name);
    }
}

static void init_combo(GtkBuilder* builder, const char* name, gsize off, const char* changed_notify)
{
    GtkComboBox* combo = (GtkComboBox*)gtk_builder_get_object(builder, name);
    int* val = (int*)G_STRUCT_MEMBER_P(fm_config, off);
    if(changed_notify)
        g_object_set_data_full(G_OBJECT(combo), "changed", g_strdup(changed_notify), g_free);
    gtk_combo_box_set_active(combo, *val);
    g_signal_connect(combo, "changed", G_CALLBACK(on_combo_changed), GSIZE_TO_POINTER(off));
}

static void on_archiver_combo_changed(GtkComboBox* combo, gpointer user_data)
{
    GtkTreeModel* model = gtk_combo_box_get_model(combo);
    GtkTreeIter it;
    if(gtk_combo_box_get_active_iter(combo, &it))
    {
        FmArchiver* archiver;
        gtk_tree_model_get(model, &it, 1, &archiver, -1);
        if(archiver)
        {
            g_free(fm_config->archiver);
            fm_config->archiver = g_strdup(archiver->program);
            fm_archiver_set_default(archiver);
            fm_config_emit_changed(fm_config, "archiver");
        }
    }
}

/* archiver integration */
static void init_archiver_combo(GtkBuilder* builder)
{
    GtkListStore* model = gtk_list_store_new(2, G_TYPE_STRING, G_TYPE_POINTER);
    GtkComboBox* combo = (GtkComboBox*)gtk_builder_get_object(builder, "archiver");
    GtkTreeIter it;
    const GList* archivers = fm_archiver_get_all();
    FmArchiver* default_archiver = fm_archiver_get_default();
    const GList* l;

    gtk_combo_box_set_model(combo, GTK_TREE_MODEL(model));

    for(l = archivers; l; l=l->next)
    {
        FmArchiver* archiver = (FmArchiver*)l->data;
        gtk_list_store_insert_with_values(model, &it, -1,
                        0, archiver->program,
                        1, archiver, -1);
        if(archiver == default_archiver)
            gtk_combo_box_set_active_iter(combo, &it);
    }
    g_object_unref(model);
    g_signal_connect(combo, "changed", G_CALLBACK(on_archiver_combo_changed), NULL);
}

#if FM_CHECK_VERSION(1, 2, 0)
static void on_auto_sel_changed(GtkRange *scale, gpointer unused)
{
    gint new_val = gtk_range_get_value(scale) * 1000;

    if (new_val != fm_config->auto_selection_delay)
    {
        fm_config->auto_selection_delay = new_val;
        fm_config_emit_changed(fm_config, "auto_selection_delay");
    }
}

static void init_auto_selection_delay_scale(GtkBuilder* builder)
{
    GtkScale *scale;
    gdouble val = fm_config->auto_selection_delay * 0.001;

    scale = GTK_SCALE(gtk_builder_get_object(builder, "auto_selection_delay"));
    gtk_range_set_value(GTK_RANGE(scale), val);
    g_signal_connect(scale, "value-changed", G_CALLBACK(on_auto_sel_changed), NULL);
    gtk_widget_show(GTK_WIDGET(gtk_builder_get_object(builder, "auto_sel_box")));
}

static void on_drop_default_action_changed(GtkComboBox* combo, gpointer smart_desktop_autodrop)
{
    int sel = gtk_combo_box_get_active(combo);

    /* translate FmDndDestDropAction <- GtkListStore index */
    switch (sel)
    {
    case 0:
        sel = FM_DND_DEST_DROP_AUTO;
        break;
    case 1:
        sel = FM_DND_DEST_DROP_COPY;
        break;
    case 2:
        sel = FM_DND_DEST_DROP_MOVE;
        break;
    default:
        sel = FM_DND_DEST_DROP_ASK;
    }
    if (sel != fm_config->drop_default_action)
    {
        fm_config->drop_default_action = sel;
        fm_config_emit_changed(fm_config, "drop_default_action");
        gtk_widget_set_sensitive(smart_desktop_autodrop, sel == FM_DND_DEST_DROP_AUTO);
    }
}

static void init_drop_default_action_combo(GtkBuilder* builder)
{
    GObject *combo = gtk_builder_get_object(builder, "drop_default_action");
    GObject *smart_desktop_autodrop = gtk_builder_get_object(builder, "smart_desktop_autodrop");
    gint var;

    /* translate FmDndDestDropAction -> GtkListStore index */
    switch (fm_config->drop_default_action)
    {
    case FM_DND_DEST_DROP_COPY:
        var = 1;
        break;
    case FM_DND_DEST_DROP_MOVE:
        var = 2;
        break;
    case FM_DND_DEST_DROP_ASK:
        var = 3;
        break;
    default:
        var = 0;
    }
    gtk_combo_box_set_active((GtkComboBox*)combo, var);
    gtk_widget_set_sensitive(GTK_WIDGET(smart_desktop_autodrop),
                             fm_config->drop_default_action == FM_DND_DEST_DROP_AUTO);
    g_signal_connect(combo, "changed", G_CALLBACK(on_drop_default_action_changed),
                     smart_desktop_autodrop);
}
#endif

static void on_toggled(GtkToggleButton* btn, gpointer _off)
{
    gsize off = GPOINTER_TO_SIZE(_off);
    gboolean* val = (gboolean*)G_STRUCT_MEMBER_P(fm_config, off);
    gboolean new_val = gtk_toggle_button_get_active(btn);
    if(*val != new_val)
    {
        const char* name = g_object_get_data((GObject*)btn, "changed");
        if(!name)
            name = gtk_buildable_get_name((GtkBuildable*)btn);
        *val = new_val;
        fm_config_emit_changed(fm_config, name);
    }
}

static void init_bool(GtkBuilder* b, const char* name, gsize off,
                      const char* changed_notify, gboolean force_show)
{
    GtkToggleButton* btn = GTK_TOGGLE_BUTTON(gtk_builder_get_object(b, name));
    gboolean* val = (gboolean*)G_STRUCT_MEMBER_P(fm_config, off);
    if(changed_notify)
        g_object_set_data_full(G_OBJECT(btn), "changed", g_strdup(changed_notify), g_free);
    if(force_show)
        gtk_widget_show(GTK_WIDGET(btn));
    gtk_toggle_button_set_active(btn, *val);
    g_signal_connect(btn, "toggled", G_CALLBACK(on_toggled), GSIZE_TO_POINTER(off));
}

static void on_single_click_toggled(GtkToggleButton* btn, GObject **object)
{
    gboolean new_val = gtk_toggle_button_get_active(btn);

    if (new_val != fm_config->single_click)
    {
        fm_config->single_click = new_val;
        fm_config_emit_changed(fm_config, "single_click");
    }
    if (object[0])
        gtk_widget_set_sensitive(GTK_WIDGET(object[0]), new_val);
    if (new_val && object[1])
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(object[1]), FALSE);
}

#if FM_CHECK_VERSION(1, 4, 0)
static void on_middle_click_toggled(GtkToggleButton* btn, gpointer single_click)
{
    gboolean new_val = gtk_toggle_button_get_active(btn);

    if (new_val != fm_config->middle_click)
    {
        fm_config->middle_click = new_val;
        fm_config_emit_changed(fm_config, "middle_click");
    }
    if (new_val)
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(single_click), FALSE);
}
#endif

static void on_use_trash_toggled(GtkToggleButton* btn, gpointer vbox_trash)
{
    gboolean new_val = gtk_toggle_button_get_active(btn);

    if (new_val != fm_config->use_trash)
    {
        fm_config->use_trash = new_val;
        fm_config_emit_changed(fm_config, "use_trash");
    }
    if (vbox_trash)
        gtk_widget_set_sensitive(vbox_trash, new_val);
}

static void on_close_on_unmount_toggled(GtkToggleButton *btn, FmAppConfig *cfg)
{
    gboolean new_val = gtk_toggle_button_get_active(btn);

    if (new_val != cfg->close_on_unmount)
    {
        cfg->close_on_unmount = new_val;
        fm_config_emit_changed(fm_config, "close_on_unmount");
    }
}

static void on_spin_changed(GtkSpinButton* btn, gpointer _off)
{
    gsize off = GPOINTER_TO_SIZE(_off);
    guint* val = (guint*)G_STRUCT_MEMBER_P(fm_config, off);
    guint new_val = gtk_spin_button_get_value(btn);
    if(*val != new_val)
    {
        const char* name = g_object_get_data((GObject*)btn, "changed");
        if(!name)
            name = gtk_buildable_get_name((GtkBuildable*)btn);
        *val = new_val;
        fm_config_emit_changed(fm_config, name);
    }
}

static void init_spin(GtkBuilder* b, const char* name, gsize off, const char* changed_notify)
{
    GtkSpinButton* btn = GTK_SPIN_BUTTON(gtk_builder_get_object(b, name));
    guint* val = (guint*)G_STRUCT_MEMBER_P(fm_config, off);
    if(changed_notify)
        g_object_set_data_full(G_OBJECT(btn), "changed", g_strdup(changed_notify), g_free);
    gtk_spin_button_set_value(btn, *val);
    g_signal_connect(btn, "value-changed", G_CALLBACK(on_spin_changed), GSIZE_TO_POINTER(off));
}

static void on_entry_changed(GtkEntry* entry, gpointer _off)
{
    gsize off = GPOINTER_TO_SIZE(_off);
    gchar** val = (gchar**)G_STRUCT_MEMBER_P(fm_config, off);
    const char* new_val = gtk_entry_get_text(entry);
    if(g_strcmp0(*val, new_val))
    {
        const char* name = g_object_get_data((GObject*)entry, "changed");
        if(!name)
            name = gtk_buildable_get_name((GtkBuildable*)entry);
        g_free(*val);
        *val = *new_val ? g_strdup(new_val) : NULL;
        fm_config_emit_changed(fm_config, name);
    }
}

static void init_entry(GtkBuilder* b, const char* name, gsize off, const char* changed_notify)
{
    GtkEntry* btn = GTK_ENTRY(gtk_builder_get_object(b, name));
    gchar** val = (gchar**)G_STRUCT_MEMBER_P(fm_config, off);
    if(changed_notify)
        g_object_set_data_full(G_OBJECT(btn), "changed", g_strdup(changed_notify), g_free);
    if(*val)
        gtk_entry_set_text(btn, *val);
    g_signal_connect(btn, "changed", G_CALLBACK(on_entry_changed), GSIZE_TO_POINTER(off));
}

static void on_tab_label_list_sel_changed(GtkTreeSelection* tree_sel, gpointer user_data)
{
    GtkTreePath* tp;
    GtkTreeIter it;
    GtkTreeModel* model;
    int page;
    if (!gtk_tree_selection_get_selected(tree_sel, &model, &it))
    {
        g_warning("pref: on_tab_label_list_sel_changed() got no selection");
        return;
    }
    tp = gtk_tree_model_get_path(model, &it);
    page = gtk_tree_path_get_indices(tp)[0];
    if (gtk_notebook_get_current_page(notebook) != page)
        gtk_notebook_set_current_page(notebook, page);
    gtk_tree_path_free(tp);
}

static void on_notebook_page_changed(GtkNotebook *notebook, gpointer page,
                                     guint n, GtkTreeView *view)
{
    GtkTreePath *tp;

    /* g_debug("changed pref page: %u", n); */
    gtk_tree_view_get_cursor(view, &tp, NULL);
    if (tp == NULL || gtk_tree_path_get_indices(tp)[0] != (int)n)
    {
        if (tp)
            gtk_tree_path_free(tp);
        tp = gtk_tree_path_new_from_indices(n, -1);
        gtk_tree_view_set_cursor(view, tp, NULL, FALSE);
    }
    gtk_tree_path_free(tp);
}

static gboolean on_key_press(GtkWidget* w, GdkEventKey* evt, GtkNotebook *notebook)
{
    int modifier = (evt->state & gtk_accelerator_get_default_mod_mask());

    if (modifier == GDK_MOD1_MASK) /* Alt */
    {
        if(evt->keyval >= '1' && evt->keyval <= '9') /* Alt + 1 ~ 9, nth tab */
        {
            gtk_notebook_set_current_page(notebook, evt->keyval - '1');
            return TRUE;
        }
    }
    return FALSE;
}

static void on_autorun_toggled(GtkToggleButton* btn, GtkWidget *autorun_choices_area)
{
    gboolean new_val = gtk_toggle_button_get_active(btn);

    if (new_val != app_config->autorun)
    {
        app_config->autorun = new_val;
        fm_config_emit_changed(fm_config, "autorun");
    }
    if (autorun_choices_area)
        gtk_widget_set_sensitive(autorun_choices_area, new_val);
}

static void on_remove_autorun_choice_clicked(GtkButton *button, GtkTreeView *view)
{
    GtkTreeSelection *tree_sel = gtk_tree_view_get_selection(view);
    GtkTreeModel *model;
    GList *rows = gtk_tree_selection_get_selected_rows(tree_sel, &model), *l;
    GtkTreeIter it;

    /* convert paths to references */
    for (l = rows; l; l = l->next)
    {
        GtkTreePath *tp = l->data;
        l->data = gtk_tree_row_reference_new(model, tp);
        gtk_tree_path_free(tp);
    }
    /* remove rows from model */
    for (l = rows; l; l = l->next)
    {
        if (gtk_tree_model_get_iter(model, &it, gtk_tree_row_reference_get_path(l->data)))
        {
            char *type;

            gtk_tree_model_get(model, &it, 2, &type, -1);
            if (type)
                g_hash_table_remove(app_config->autorun_choices, type);
            g_free(type);
            gtk_list_store_remove(GTK_LIST_STORE(model), &it);
        }
        else
            g_critical("autorun_choice not found in model");
        gtk_tree_row_reference_free(l->data);
    }
    g_list_free(rows);
}

static void on_choices_sel_changed(GtkTreeSelection *selection, GtkWidget *btn)
{
    gtk_widget_set_sensitive(btn, gtk_tree_selection_count_selected_rows(selection) > 0);
}

#if FM_CHECK_VERSION(1, 2, 0)
static void on_use_home_path_toggled(GtkToggleButton *btn, GtkWidget *home_path_custom)
{
    gboolean active = gtk_toggle_button_get_active(btn);

    gtk_widget_set_sensitive(home_path_custom, active);
}

static void on_use_home_path_toggled2(GtkToggleButton *btn, GtkEntry *home_path)
{
    if (!gtk_toggle_button_get_active(btn))
        gtk_entry_set_text(home_path, fm_get_home_dir());
}

static void on_home_path_changed(GtkEntry *home_path, FmAppConfig *cfg)
{
    const char *path = gtk_entry_get_text(home_path);

    if (path[0] && strcmp(path, fm_get_home_dir()) != 0)
    {
        if (g_strcmp0(path, cfg->home_path) == 0) /* not changed */
            return;
        g_free(cfg->home_path);
        cfg->home_path = g_strdup(path);
    }
    else
    {
        g_free(cfg->home_path);
        cfg->home_path = NULL;
    }
    fm_config_emit_changed(FM_CONFIG(cfg), "home_path");
}

static void on_home_path_current_clicked(GtkButton *button, GtkEntry *home_path)
{
    FmMainWin *win = fm_main_win_get_last_active();
    FmPath *cwd;
    char *path;

    if (win == NULL || win->folder_view == NULL)
        return; /* FIXME: print warning? */
    cwd = fm_folder_view_get_cwd(win->folder_view);
    path = fm_path_to_str(cwd);
    gtk_entry_set_text(home_path, path);
    g_free(path);
}

static void on_add_to_blacklist_clicked(GtkButton *button, GtkListStore *model)
{
    char *item = fm_get_user_input(NULL, _("Add to Modules Blacklist"),
                                   _("Enter a blacklisted module mask:"), NULL);
    int i;
    GtkTreeIter it;

    if (item == NULL || item[0] == '\0') /* cancelled or empty */
        return;
    /* add a row to list */
    gtk_list_store_append(model, &it);
    gtk_list_store_set(model, &it, 0, item, 1, TRUE, -1);
    /* rebuild the blacklist */
    i = fm_config->modules_blacklist ? g_strv_length(fm_config->modules_blacklist) : 0;
    fm_config->modules_blacklist = g_renew(char *, fm_config->modules_blacklist, i + 2);
    fm_config->modules_blacklist[i+1] = NULL;
    fm_config->modules_blacklist[i] = item;
}

static void on_remove_from_blacklist_clicked(GtkButton *button, GtkTreeView *view)
{
    GtkTreeSelection *tree_sel = gtk_tree_view_get_selection(view);
    GtkTreeModel *model;
    GList *rows = gtk_tree_selection_get_selected_rows(tree_sel, &model), *l;
    char *item;
    char **bl;
    int i;
    GtkTreeIter it;

    /* convert paths to references */
    for (l = rows; l; l = l->next)
    {
        GtkTreePath *tp = l->data;
        l->data = gtk_tree_row_reference_new(model, tp);
        gtk_tree_path_free(tp);
    }
    /* remove rows from model */
    for (l = rows; l; l = l->next)
    {
        if (gtk_tree_model_get_iter(model, &it, gtk_tree_row_reference_get_path(l->data)))
            gtk_list_store_remove(GTK_LIST_STORE(model), &it);
        else
            g_critical("the item not found in model");
        gtk_tree_row_reference_free(l->data);
    }
    g_list_free(rows);
    /* rebuild the blacklist */
    if (gtk_tree_model_get_iter_first(model, &it))
    {
        bl = g_new(char *, gtk_tree_model_iter_n_children(model, NULL) + 1);
        i = 0;
        do
        {
            gtk_tree_model_get(model, &it, 0, &item, -1);
            bl[i++] = item;
        } while (gtk_tree_model_iter_next(model, &it));
        bl[i] = NULL;
    }
    else
        bl = NULL;
    g_strfreev(fm_config->modules_blacklist);
    fm_config->modules_blacklist = bl;
}

static void on_blacklist_sel_changed(GtkTreeSelection *selection, GtkWidget *btn)
{
    GList *rows, *l;
    GtkTreeModel *model;
    GtkTreePath *tp;
    GtkTreeIter it;
    gboolean can_del;

    if (gtk_tree_selection_count_selected_rows(selection) == 0)
    {
        gtk_widget_set_sensitive(btn, FALSE);
        return;
    }
    rows = gtk_tree_selection_get_selected_rows(selection, &model);
    can_del = TRUE;
    for (l = rows; l; l = l->next)
    {
        tp = l->data;
        if (can_del && gtk_tree_model_get_iter(model, &it, tp))
            gtk_tree_model_get(model, &it, 1, &can_del, -1);
        else
            can_del = FALSE;
        gtk_tree_path_free(tp);
    }
    g_list_free(rows);
    gtk_widget_set_sensitive(btn, can_del);
}

static void on_add_to_whitelist_clicked(GtkButton *button, GtkListStore *model)
{
    char *item = fm_get_user_input(NULL, _("Add to Modules Whitelist"),
                                   _("Enter a whitelisted module mask:"), NULL);
    int i;
    GtkTreeIter it;

    if (item == NULL || item[0] == '\0') /* cancelled or empty */
        return;
    /* add a row to list */
    gtk_list_store_append(model, &it);
    gtk_list_store_set(model, &it, 0, item, -1);
    /* rebuild the blacklist */
    i = fm_config->modules_whitelist ? g_strv_length(fm_config->modules_whitelist) : 0;
    fm_config->modules_whitelist = g_renew(char *, fm_config->modules_whitelist, i + 2);
    fm_config->modules_whitelist[i+1] = NULL;
    fm_config->modules_whitelist[i] = item;
}

static void on_remove_from_whitelist_clicked(GtkButton *button, GtkTreeView *view)
{
    GtkTreeSelection *tree_sel = gtk_tree_view_get_selection(view);
    GtkTreeModel *model;
    GList *rows = gtk_tree_selection_get_selected_rows(tree_sel, &model), *l;
    char *item;
    char **wl;
    int i;
    GtkTreeIter it;

    /* convert paths to references */
    for (l = rows; l; l = l->next)
    {
        GtkTreePath *tp = l->data;
        l->data = gtk_tree_row_reference_new(model, tp);
        gtk_tree_path_free(tp);
    }
    /* remove rows from model */
    for (l = rows; l; l = l->next)
    {
        if (gtk_tree_model_get_iter(model, &it, gtk_tree_row_reference_get_path(l->data)))
            gtk_list_store_remove(GTK_LIST_STORE(model), &it);
        else
            g_critical("the item not found in model");
        gtk_tree_row_reference_free(l->data);
    }
    g_list_free(rows);
    /* rebuild the blacklist */
    if (gtk_tree_model_get_iter_first(model, &it))
    {
        wl = g_new(char *, gtk_tree_model_iter_n_children(model, NULL) + 1);
        i = 0;
        do
        {
            gtk_tree_model_get(model, &it, 0, &item, -1);
            wl[i++] = item;
        } while (gtk_tree_model_iter_next(model, &it));
        wl[i] = NULL;
    }
    else
        wl = NULL;
    g_strfreev(fm_config->modules_whitelist);
    fm_config->modules_whitelist = wl;
}

static void on_whitelist_sel_changed(GtkTreeSelection *selection, GtkWidget *btn)
{
    gtk_widget_set_sensitive(btn, gtk_tree_selection_count_selected_rows(selection) > 0);
}
#endif

#if GTK_CHECK_VERSION(3, 2, 0)
/* the shipped fonts the Default buttons reset to (app-config.c) */
extern const char* const fm_default_view_font;
extern const char* const fm_default_side_pane_font;
extern const char* const fm_default_statusbar_font;
extern const char* const fm_default_tab_font;
extern const char* const fm_default_location_font;
extern const char* const fm_default_menubar_font;
extern const char* const fm_default_ctxmenu_font;
extern const char* const fm_default_pref_font;
extern const char* const fm_default_hover_popup_font;

/* Font of the file view labels (Display tab). The row is built here and put
 * into the vertical box that holds the other Display options, so pref.ui does
 * not have to change. GtkFontButton lists the fonts installed on the system. */
static void on_view_font_set(GtkFontButton* btn, GtkWidget* reset_btn)
{
    char* font = gtk_font_chooser_get_font(GTK_FONT_CHOOSER(btn));

    g_free(app_config->view_font);
    app_config->view_font = (font && *font) ? g_strdup(font) : NULL;
    g_free(font);
    gtk_widget_set_sensitive(reset_btn, g_strcmp0(app_config->view_font, fm_default_view_font) != 0);
    fm_config_emit_changed(fm_config, "view_font");
}

static void on_view_font_reset(GtkButton* reset_btn, GtkFontButton* btn)
{
    g_free(app_config->view_font);
    app_config->view_font = g_strdup(fm_default_view_font);
    /* show the shipped font in the button, without triggering "font-set" */
    g_signal_handlers_block_by_func(btn, on_view_font_set, reset_btn);
    gtk_font_chooser_set_font(GTK_FONT_CHOOSER(btn), fm_default_view_font);
    g_signal_handlers_unblock_by_func(btn, on_view_font_set, reset_btn);
    gtk_widget_set_sensitive(GTK_WIDGET(reset_btn), FALSE);
    fm_config_emit_changed(fm_config, "view_font");
}

/* ---- Display tab categories ----
 *
 * The rows built in this file are all packed into the box that pref.ui
 * calls User Interface. Each is tagged with its category as it is made,
 * and pref_categorize_display() then moves it under that heading. A row
 * with no tag stays where it is, under Miscellaneous. */
enum {
    PREF_CAT_MISC,
    PREF_CAT_ICONS, /* these two have their own places, see below */
    PREF_CAT_LABELS,
    PREF_CAT_MENUS,
    PREF_CAT_TOOLBAR,
    PREF_CAT_TABS,
    PREF_CAT_SIDE,
    PREF_CAT_STATUS,
    PREF_CAT_HOVER, /* last, so Miscellaneous stays the bottom-most header */
    PREF_N_CATS
};
#define PREF_CAT_KEY "fm-pref-category"
/* headings a little in from the edge of the page, the items
 * under them that much again, half the 6 px inset used
 * elsewhere in this file at each step */
#define PREF_CAT_HEADING_INSET 3
#define PREF_CAT_ITEM_INSET 3

/* the General tab categories that are made by moving rows out
 * of the old Behavior section, see pref_categorize_general() */
enum {
    PREF_GEN_FILE_OPENING,
    PREF_GEN_ALT_LOCATIONS,
    PREF_N_GEN_CATS
};
#define PREF_GEN_CAT_KEY "fm-pref-general-category"

/* tags every child of @box that has no category yet with @cat */
static void pref_group(GtkWidget* box, int cat)
{
    GList *kids = gtk_container_get_children(GTK_CONTAINER(box)), *l;

    for (l = kids; l; l = l->next)
        if (!g_object_get_data(G_OBJECT(l->data), PREF_CAT_KEY))
            g_object_set_data(G_OBJECT(l->data), PREF_CAT_KEY, GINT_TO_POINTER(cat + 1));
    g_list_free(kids);
}

static void pref_set_category(GtkBuilder* builder, const char* name, int cat)
{
    GObject* w = gtk_builder_get_object(builder, name);

    if (w)
        g_object_set_data(w, PREF_CAT_KEY, GINT_TO_POINTER(cat + 1));
}

/* Rough relative luminance and contrast, gamma 2 */
static double pref_luminance(double r, double g, double b)
{
    return 0.2126 * r * r + 0.7152 * g * g + 0.0722 * b * b;
}

static double pref_contrast(double a, double b)
{
    return (MAX(a, b) + 0.05) / (MIN(a, b) + 0.05);
}

/* The heading color: the hue of the theme's selection color, made
 * saturated, then lightened or darkened until it reads well on the
 * theme's background. A theme with a gray selection color has no hue
 * to work with, so its headings keep the foreground color. */
static void pref_update_heading_color(GtkWidget* dlg)
{
    static GtkCssProvider* provider = NULL;
    static char* loaded = NULL;
    GtkStyleContext* ctx = gtk_widget_get_style_context(dlg);
    GdkRGBA sel, bg;
    char* color = NULL;
    char* css;

    if (gtk_style_context_lookup_color(ctx, "theme_selected_bg_color", &sel)
        && gtk_style_context_lookup_color(ctx, "theme_bg_color", &bg))
    {
        double h, sat, v, r, g, b;
        double back = pref_luminance(bg.red, bg.green, bg.blue);
        gboolean dark = back < 0.18;
        int i;

        gtk_rgb_to_hsv(sel.red, sel.green, sel.blue, &h, &sat, &v);
        if (sat >= 0.15)
        {
            sat = MAX(sat, 0.8);
            v = dark ? 1.0 : MIN(v, 0.85);
            for (i = 0; i < 20; i++)
            {
                gtk_hsv_to_rgb(h, sat, v, &r, &g, &b);
                if (pref_contrast(pref_luminance(r, g, b), back) >= 4.5)
                    break;
                if (dark)
                    sat = MAX(sat - 0.05, 0.0);
                else
                    v = MAX(v - 0.05, 0.0);
            }
            color = g_strdup_printf("#%02X%02X%02X", (int)(r * 255 + 0.5),
                                    (int)(g * 255 + 0.5), (int)(b * 255 + 0.5));
        }
    }
    css = g_strdup_printf(".fm-pref-compact label.fm-pref-heading"
                          " { color: %s; font-weight: bold; }"
                          /* above the compact CSS, which zeroes the
                           * margin of a frame, so a section that is
                           * one keeps its inset */
                          ".fm-pref-compact .fm-pref-top"
                          " { margin-left: %dpx; }"
                          /* and an item that shares a box with its
                           * heading, whose margin the compact CSS
                           * would zero if it is a button */
                          ".fm-pref-compact .fm-pref-item-inset"
                          " { margin-left: %dpx; }"
                          /* and a Volume management mount item at
                           * the top level, under Auto-Mount */
                          ".fm-pref-compact .fm-pref-volume-item"
                          " { margin-left: %dpx; }",
                          color ? color : "@theme_fg_color",
                          PREF_CAT_HEADING_INSET,
                          PREF_CAT_ITEM_INSET,
                          PREF_CAT_HEADING_INSET
                          + PREF_CAT_ITEM_INSET);
    g_free(color);
    /* loading restyles the dialog and so comes back here: only on a change */
    if (g_strcmp0(css, loaded) == 0)
    {
        g_free(css);
        return;
    }
    if (!provider)
    {
        provider = gtk_css_provider_new();
        /* above the foreground color setting, which colors all labels */
        gtk_style_context_add_provider_for_screen(gtk_widget_get_screen(dlg),
                GTK_STYLE_PROVIDER(provider), FM_CSS_PRIORITY_APP + 3);
    }
    g_free(loaded);
    loaded = css;
    gtk_css_provider_load_from_data(provider, css, -1, NULL);
}

static void pref_style_heading(GtkWidget* label, const char* text)
{
    gtk_label_set_text(GTK_LABEL(label), text); /* drops the markup of pref.ui */
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    gtk_widget_set_margin_start(label, 0); /* the section has the inset */
    gtk_style_context_add_class(gtk_widget_get_style_context(label), "fm-pref-heading");
}

/* the header color on a label that is not a category heading:
 * the fm-pref-heading class only, so its text and mnemonic stay
 * as they are, and the heading inset the other tabs' headings
 * have, margin and fm-pref-top class alike (see
 * pref_update_heading_color()), so it does not depend on a
 * pref.ui margin or a page border width surviving the compact
 * pass. The inset goes on the section holding the heading when
 * the heading is a frame label, as on the other tabs, otherwise
 * on the label itself. */
static void pref_heading_color(GtkWidget* label)
{
    GtkWidget* target;
    GtkWidget* parent;

    if (!label || !GTK_IS_LABEL(label))
        return;
    gtk_style_context_add_class(gtk_widget_get_style_context(label),
                                "fm-pref-heading");
    parent = gtk_widget_get_parent(label);
    target = (parent && GTK_IS_FRAME(parent)
              && gtk_frame_get_label_widget(GTK_FRAME(parent)) == label)
                 ? parent : label;
    gtk_widget_set_margin_start(target, PREF_CAT_HEADING_INSET);
    gtk_style_context_add_class(gtk_widget_get_style_context(target),
                                "fm-pref-top");
}

/* the Modules tab headings, "Do not load..." and "Load these
 * modules...", from pref.ui: found by their text, frame labels
 * included, and given the header color and inset */
static void pref_modules_heading_label(GtkWidget* w)
{
    const char* text;

    if (!w || !GTK_IS_LABEL(w))
        return;
    text = gtk_label_get_text(GTK_LABEL(w));
    if (text && (g_str_has_prefix(text, "Do not load")
                 || g_str_has_prefix(text, "Load these modules")))
        pref_heading_color(w);
}

static void pref_modules_headings(GtkWidget* w)
{
    GList *kids, *l;

    if (!w)
        return;
    pref_modules_heading_label(w);
    if (GTK_IS_FRAME(w))
        pref_modules_heading_label(
                gtk_frame_get_label_widget(GTK_FRAME(w)));
    if (!GTK_IS_CONTAINER(w) || GTK_IS_BUTTON(w))
        return;
    kids = gtk_container_get_children(GTK_CONTAINER(w));
    for (l = kids; l; l = l->next)
        pref_modules_headings(GTK_WIDGET(l->data));
    g_list_free(kids);
}

/* the heading of a section: the label of its frame, or the first
 * label that is a direct child of it */
static GtkWidget* pref_find_heading(GtkWidget* box)
{
    GList *kids, *l;
    GtkWidget* found = NULL;

    if (GTK_IS_FRAME(box))
        return gtk_frame_get_label_widget(GTK_FRAME(box));
    kids = gtk_container_get_children(GTK_CONTAINER(box));

    for (l = kids; l && !found; l = l->next)
        if (GTK_IS_LABEL(l->data))
            found = l->data;
    g_list_free(kids);
    return found;
}

/* Make the items of an old section, Icons or Miscellaneous, sit
 * PREF_CAT_ITEM_INSET in from the section, like the items of a new
 * category, whatever indent pref.ui gave them. The section itself
 * gets PREF_CAT_HEADING_INSET with every other top level item of
 * the page, in pref_categorize_display(), so the headings line up
 * and the items line up under them. A margin, a container border
 * or a GtkAlignment left padding (the frame contents indent in
 * pref.ui, capped to 6 by pref_compact()) on any widget between
 * the section and its content @box would otherwise add to that,
 * so they are taken out again here. */
static void pref_indent_section(GtkWidget* section, GtkWidget* box,
                                GtkWidget* heading)
{
    GtkWidget* w;
    GList *kids, *l;

    if (section == box)
    {
        /* heading and items in the same box: the box gets the
         * heading inset as a top level item of the page, so the
         * items need the extra inset themselves, keeping any
         * bigger inset a sub-item already has */
        kids = gtk_container_get_children(GTK_CONTAINER(box));
        for (l = kids; l; l = l->next)
        {
            w = GTK_WIDGET(l->data);
            if (w != heading
                && gtk_widget_get_margin_start(w) < PREF_CAT_ITEM_INSET)
                gtk_widget_set_margin_start(w, PREF_CAT_ITEM_INSET);
        }
        g_list_free(kids);
        return;
    }
    for (w = box; w && w != section; w = gtk_widget_get_parent(w))
    {
        gtk_widget_set_margin_start(w, 0);
        if (GTK_IS_CONTAINER(w))
            gtk_container_set_border_width(GTK_CONTAINER(w), 0);
        if (g_object_class_find_property(G_OBJECT_GET_CLASS(w), "left-padding"))
            g_object_set(w, "left-padding", 0, NULL);
    }
    if (GTK_IS_CONTAINER(section))
        gtk_container_set_border_width(GTK_CONTAINER(section), 0);
    gtk_widget_set_margin_start(box, PREF_CAT_ITEM_INSET);
}

static void pref_categorize_display(GtkBuilder* builder)
{
    static const char* const titles[PREF_N_CATS] = {
        NULL, NULL, N_("Icon Labels"), N_("Menus"), N_("Toolbar and Location Bar"),
        N_("Tabs"), N_("Side Pane"), N_("Status Bar"), N_("Hover Popup")
    };
    GObject* si = gtk_builder_get_object(builder, "si_unit");
    GObject* thumbs = gtk_builder_get_object(builder, "show_thumbnail");
    GtkWidget *misc, *icons, *misc_section, *icon_section, *page, *w;
    GtkWidget* content[PREF_N_CATS] = { NULL };
    GList *kids, *l;
    int cat, pos = 0;

    if (!si || !thumbs)
        return;
    misc = gtk_widget_get_parent(GTK_WIDGET(si));
    icons = gtk_widget_get_parent(GTK_WIDGET(thumbs));
    /* the page is the first box that holds both sections */
    for (misc_section = misc; (page = gtk_widget_get_parent(misc_section)); misc_section = page)
        if (gtk_widget_is_ancestor(icons, page))
            break;
    for (icon_section = icons; icon_section && gtk_widget_get_parent(icon_section) != page; )
        icon_section = gtk_widget_get_parent(icon_section);
    if (!page || !GTK_IS_BOX(page) || !icon_section || !GTK_IS_BOX(misc) || !GTK_IS_BOX(icons))
    {
        g_warning("pref: unexpected layout, Display tab left as it is");
        return;
    }

    gtk_container_child_get(GTK_CONTAINER(page), misc_section, "position", &pos, NULL);
    for (cat = PREF_CAT_LABELS; cat < PREF_N_CATS; cat++)
    {
        GtkWidget* section = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        GtkWidget* heading = gtk_label_new(NULL);

        content[cat] = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_widget_set_margin_start(content[cat], PREF_CAT_ITEM_INSET);
        gtk_widget_set_margin_start(section, PREF_CAT_HEADING_INSET);
        gtk_widget_set_margin_top(section, 8);
        pref_style_heading(heading, _(titles[cat]));
        gtk_box_pack_start(GTK_BOX(section), heading, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(section), content[cat], FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(page), section, FALSE, FALSE, 0);
        gtk_box_reorder_child(GTK_BOX(page), section, pos++);
        gtk_widget_show_all(section);
    }
    content[PREF_CAT_ICONS] = icons;

    kids = gtk_container_get_children(GTK_CONTAINER(misc));
    for (l = kids; l; l = l->next)
    {
        w = l->data;
        cat = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), PREF_CAT_KEY)) - 1;
        if (cat <= PREF_CAT_MISC)
            continue;
        g_object_ref(w);
        gtk_container_remove(GTK_CONTAINER(misc), w);
        gtk_box_pack_start(GTK_BOX(content[cat]), w, FALSE, FALSE, 0);
        g_object_unref(w);
    }
    g_list_free(kids);
    /* the font first, then the rest of the labels' options */
    if ((w = GTK_WIDGET(gtk_builder_get_object(builder, "show_full_names")))
        && gtk_widget_get_parent(w) == content[PREF_CAT_LABELS])
        gtk_box_reorder_child(GTK_BOX(content[PREF_CAT_LABELS]), w, 1);

    w = pref_find_heading(icon_section);
    if (w)
        pref_style_heading(w, _("Icons"));
    pref_indent_section(icon_section, icons, w);
    w = pref_find_heading(misc_section);
    if (w)
        pref_style_heading(w, _("Miscellaneous User Interface"));
    pref_indent_section(misc_section, misc, w);
    gtk_widget_set_margin_top(misc_section, 8);

    /* every top level item of the page, the two old sections, the
     * new categories and anything else pref.ui put there, gets the
     * same inset, so all the headings line up */
    kids = gtk_container_get_children(GTK_CONTAINER(page));
    for (l = kids; l; l = l->next)
    {
        gtk_widget_set_margin_start(GTK_WIDGET(l->data),
                                    PREF_CAT_HEADING_INSET);
        /* and in CSS too, see pref_update_heading_color() */
        gtk_style_context_add_class(
                gtk_widget_get_style_context(GTK_WIDGET(l->data)),
                "fm-pref-top");
    }
    g_list_free(kids);

    w = gtk_widget_get_toplevel(page);
    g_signal_connect(w, "style-updated", G_CALLBACK(pref_update_heading_color), NULL);
    pref_update_heading_color(w);
}

/* ---- General tab categories, see categorize-general.py ---- */

static GtkWidget* pref_builder_widget(GtkBuilder* builder, const char* name)
{
    GObject* obj = gtk_builder_get_object(builder, name);

    return obj ? GTK_WIDGET(obj) : NULL;
}

/* move @w into @box, at the end, keeping it alive on the way */
static void pref_move_widget(GtkWidget* w, GtkWidget* box)
{
    GtkWidget* parent;

    if (!w || !(parent = gtk_widget_get_parent(w)))
        return;
    g_object_ref(w);
    gtk_container_remove(GTK_CONTAINER(parent), w);
    gtk_box_pack_start(GTK_BOX(box), w, FALSE, FALSE, 0);
    g_object_unref(w);
}

/* collect the widgets under @w tagged with General category @cat,
 * in tree order, without descending into a tagged widget */
static void pref_collect_tagged(GtkWidget* w, int cat, GList** list)
{
    GList *kids, *l;

    if (GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), PREF_GEN_CAT_KEY))
            == cat + 1)
    {
        *list = g_list_append(*list, w);
        return;
    }
    if (!GTK_IS_CONTAINER(w))
        return;
    kids = gtk_container_get_children(GTK_CONTAINER(w));
    for (l = kids; l; l = l->next)
        pref_collect_tagged(GTK_WIDGET(l->data), cat, list);
    g_list_free(kids);
}

/* a new category section: heading, then the box its items go in,
 * with the Display categories' inset */
static GtkWidget* pref_new_category_section(const char* title,
                                            GtkWidget** content_out)
{
    GtkWidget* section = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget* heading = gtk_label_new(NULL);
    GtkWidget* content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

    gtk_widget_set_margin_start(content, PREF_CAT_ITEM_INSET);
    gtk_widget_set_margin_start(section, PREF_CAT_HEADING_INSET);
    gtk_widget_set_margin_top(section, 8);
    pref_style_heading(heading, _(title));
    gtk_box_pack_start(GTK_BOX(section), heading, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(section), content, FALSE, FALSE, 0);
    gtk_widget_show_all(section);
    *content_out = content;
    return section;
}

/* the Bookmarks and Default drop action dropdowns, shrunk to a
 * third and to 65% of their current width: renderer width-chars
 * scaled from the 24 cap pref_compact() applies, so the natural
 * width does not hold the box wider, and the box pinned to that
 * fraction of its first allocated width, in an idle callback so
 * pref_compact() has already run and does not clear the size
 * request again. See fix-general-combo-widths.py. */
static gboolean pref_shrink_combo_idle(gpointer data)
{
    GtkWidget* w = GTK_WIDGET(data);
    GtkWidget* parent = gtk_widget_get_parent(w);
    int target = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w),
                                                   "fm-pref-combo-target"));

    if (target > 0)
    {
        if (parent && GTK_IS_BOX(parent))
            gtk_container_child_set(GTK_CONTAINER(parent), w,
                                    "expand", FALSE, "fill", FALSE, NULL);
        gtk_widget_set_hexpand(w, FALSE);
        gtk_widget_set_halign(w, GTK_ALIGN_START);
        gtk_widget_set_size_request(w, target, -1);
    }
    g_object_unref(w);
    return FALSE;
}

static void pref_shrink_combo_allocated(GtkWidget* w,
                                        GtkAllocation* alloc,
                                        gpointer data)
{
    int permille = GPOINTER_TO_INT(data);

    if (alloc->width <= 1)
        return;
    g_signal_handlers_disconnect_by_func(w,
                                         pref_shrink_combo_allocated,
                                         data);
    g_object_set_data(G_OBJECT(w), "fm-pref-combo-target",
                      GINT_TO_POINTER(alloc->width * permille / 1000));
    g_idle_add(pref_shrink_combo_idle, g_object_ref(w));
}

static void pref_shrink_general_combo(GtkBuilder* builder,
                                      const char* name,
                                      int chars, int permille)
{
    GtkWidget* w = pref_builder_widget(builder, name);
    GList *cells, *c;

    if (!w || !GTK_IS_COMBO_BOX(w))
        return;
    cells = gtk_cell_layout_get_cells(GTK_CELL_LAYOUT(w));
    for (c = cells; c; c = c->next)
    {
        if (g_object_class_find_property(G_OBJECT_GET_CLASS(c->data),
                                         "width-chars"))
            g_object_set(c->data, "width-chars", chars, NULL);
    }
    g_list_free(cells);
    g_signal_connect(w, "size-allocate",
                     G_CALLBACK(pref_shrink_combo_allocated),
                     GINT_TO_POINTER(permille));
}

static void pref_shrink_general_combos(GtkBuilder* builder)
{
    /* Bookmarks to a third less a further 15%, Default drop
     * action to 65%, of the 24 width-chars cap and of the
     * allocated width alike */
    pref_shrink_general_combo(builder, "bm_open_method", 7, 283);
    pref_shrink_general_combo(builder, "drop_default_action", 16, 650);
}

static void pref_categorize_general(GtkBuilder* builder)
{
    static const char* const titles[PREF_N_GEN_CATS] = {
        N_("File Opening"), N_("Alt Locations")
    };
    static const char* const file_opening[] = {
        "single_click", "middle_click", "auto_sel_box", "quick_exec", NULL
    };
    GtkWidget *confirm = pref_builder_widget(builder, "confirm_del");
    GtkWidget *focus = pref_builder_widget(builder, "focus_previous");
    GtkWidget *change_tab = pref_builder_widget(builder, "change_tab_on_drop");
    GtkWidget *box, *section, *page, *w;
    GtkWidget* content[PREF_N_GEN_CATS];
    GList *kids, *l, *tagged;
    int cat, pos = 0, i;

    if (!confirm || !focus || !change_tab)
        return;
    /* the Behavior items are all in one box: that box, its section
     * and the page are found from three of the items that stay */
    box = gtk_widget_get_parent(confirm);
    if (!box || !GTK_IS_BOX(box)
        || gtk_widget_get_parent(focus) != box
        || gtk_widget_get_parent(change_tab) != box)
    {
        g_warning("pref: unexpected layout, General tab left as it is");
        return;
    }
    for (page = box; (w = gtk_widget_get_parent(page))
            && !GTK_IS_NOTEBOOK(w); page = w)
        ;
    if (!w || page == box || !GTK_IS_BOX(page))
    {
        g_warning("pref: unexpected layout, General tab left as it is");
        return;
    }
    for (section = box; gtk_widget_get_parent(section) != page;
            section = gtk_widget_get_parent(section))
        ;

    /* File Opening before the old Behavior section, Alt Locations
     * after it, so the page keeps its old top to bottom flow */
    gtk_container_child_get(GTK_CONTAINER(page), section, "position",
                            &pos, NULL);
    for (cat = 0; cat < PREF_N_GEN_CATS; cat++)
    {
        GtkWidget* new_section = pref_new_category_section(titles[cat],
                                                           &content[cat]);

        gtk_box_pack_start(GTK_BOX(page), new_section, FALSE, FALSE, 0);
        gtk_box_reorder_child(GTK_BOX(page), new_section,
                              cat == PREF_GEN_FILE_OPENING ? pos : pos + 2);
    }

    for (i = 0; file_opening[i]; i++)
        pref_move_widget(pref_builder_widget(builder, file_opening[i]),
                         content[PREF_GEN_FILE_OPENING]);
    /* the rows built in this file that move, tagged as made: the
     * .desktop files check, then the location box */
    for (cat = 0; cat < PREF_N_GEN_CATS; cat++)
    {
        tagged = NULL;
        pref_collect_tagged(page, cat, &tagged);
        for (l = tagged; l; l = l->next)
            pref_move_widget(GTK_WIDGET(l->data), content[cat]);
        g_list_free(tagged);
    }
    pref_move_widget(pref_builder_widget(builder, "on_unmount_vbox"),
                     content[PREF_GEN_ALT_LOCATIONS]);

    w = pref_find_heading(section);
    if (w)
        pref_style_heading(w, _("General Behavior"));
    pref_indent_section(section, box, w);
    gtk_widget_set_margin_top(section, 8);

    /* every top level item of the page gets the same inset, as on
     * the Display tab, so all the headings line up */
    kids = gtk_container_get_children(GTK_CONTAINER(page));
    for (l = kids; l; l = l->next)
    {
        gtk_widget_set_margin_start(GTK_WIDGET(l->data),
                                    PREF_CAT_HEADING_INSET);
        gtk_style_context_add_class(
                gtk_widget_get_style_context(GTK_WIDGET(l->data)),
                "fm-pref-top");
    }
    g_list_free(kids);

    pref_shrink_general_combos(builder); /* Bookmarks and drop action widths */

    w = gtk_widget_get_toplevel(page);
    g_signal_connect(w, "style-updated",
                     G_CALLBACK(pref_update_heading_color), NULL);
    pref_update_heading_color(w);
}

/* ---- Layout tab categories, see restyle-layout.py ---- */

/* the only child of @w, or NULL if it has none or several */
static GtkWidget* pref_only_child(GtkWidget* w)
{
    GList* kids;
    GtkWidget* child = NULL;

    if (!GTK_IS_CONTAINER(w))
        return NULL;
    kids = gtk_container_get_children(GTK_CONTAINER(w));
    if (kids && !kids->next)
        child = GTK_WIDGET(kids->data);
    g_list_free(kids);
    return child;
}

/* down through alignment and other one-child wrappers, to the box,
 * grid or frame inside them */
static GtkWidget* pref_descend_wrappers(GtkWidget* w)
{
    GtkWidget* child;

    while (w && GTK_IS_CONTAINER(w) && !GTK_IS_BOX(w)
           && !GTK_IS_GRID(w) && !GTK_IS_FRAME(w)
           && (child = pref_only_child(w)))
        w = child;
    return w;
}

/* the heading of a category section: the label of its frame, or a
 * label before any of its items */
static GtkWidget* pref_section_heading(GtkWidget* section)
{
    GList *kids, *l;
    GtkWidget* heading = NULL;

    if (GTK_IS_FRAME(section))
        return gtk_frame_get_label_widget(GTK_FRAME(section));
    if (!GTK_IS_CONTAINER(section))
        return NULL;
    kids = gtk_container_get_children(GTK_CONTAINER(section));
    for (l = kids; l; l = l->next)
    {
        if (GTK_IS_LABEL(l->data))
        {
            heading = GTK_WIDGET(l->data);
            break;
        }
        if (!GTK_IS_SEPARATOR(l->data))
            break;
    }
    g_list_free(kids);
    return heading;
}

/* style a heading like the other tabs', keeping its pref.ui text:
 * the markup goes, and so does a mnemonic underscore */
static void pref_style_heading_keep_text(GtkWidget* heading)
{
    const char* text = gtk_label_get_text(GTK_LABEL(heading));
    char* clean;
    int i, j = 0;

    if (!text)
        return;
    clean = g_malloc(strlen(text) + 1);
    for (i = 0; text[i]; i++)
    {
        if (text[i] == '_')
        {
            if (text[i + 1] == '_')
                clean[j++] = text[i++];
            continue;
        }
        clean[j++] = text[i];
    }
    clean[j] = '\0';
    pref_style_heading(heading, clean);
    g_free(clean);
}

/* a check item's label sits right after its checkbox, as on the
 * other items: no label margin or alignment padding of its own,
 * and no spacing in any box inside the button, so the gap is the
 * compact CSS check margin and nothing else */
static void pref_tighten_check_label(GtkWidget* w)
{
    GList *kids, *l;

    if (!w)
        return;
    if (GTK_IS_LABEL(w))
    {
        gtk_widget_set_margin_start(w, 0);
        gtk_widget_set_halign(w, GTK_ALIGN_START);
        if (g_object_class_find_property(G_OBJECT_GET_CLASS(w), "xalign"))
            g_object_set(w, "xalign", 0.0, NULL);
    }
    if (GTK_IS_BOX(w))
        gtk_box_set_spacing(GTK_BOX(w), 0);
    if (g_object_class_find_property(G_OBJECT_GET_CLASS(w), "left-padding"))
        g_object_set(w, "left-padding", 0, NULL);
    if (!GTK_IS_CONTAINER(w))
        return;
    kids = gtk_container_get_children(GTK_CONTAINER(w));
    for (l = kids; l; l = l->next)
        pref_tighten_check_label(GTK_WIDGET(l->data));
    g_list_free(kids);
}

/* the items in @box sit @inset in from it, whatever smaller or
 * old section indent pref.ui gave them; a bigger inset is a
 * sub-item's offset from its parent and is kept */
static void pref_set_item_insets(GtkWidget* box, GtkWidget* heading,
                                 int inset)
{
    GList *kids, *l;

    kids = gtk_container_get_children(GTK_CONTAINER(box));
    for (l = kids; l; l = l->next)
    {
        GtkWidget* child = GTK_WIDGET(l->data);
        GtkWidget* item = pref_descend_wrappers(child);

        if (child == heading
            || gtk_widget_get_margin_start(child) > 6)
            continue;
        gtk_widget_set_margin_start(child, inset);
        /* in CSS too, see pref_update_heading_color(): the compact
         * CSS zeroes the margin of a button */
        if (inset > 0 && GTK_IS_BUTTON(child))
            gtk_style_context_add_class(
                    gtk_widget_get_style_context(child),
                    "fm-pref-item-inset");
        if (g_object_class_find_property(G_OBJECT_GET_CLASS(child),
                                         "left-padding"))
            g_object_set(child, "left-padding", 0, NULL);
        if (item && GTK_IS_CHECK_BUTTON(item))
            pref_tighten_check_label(item);
    }
    g_list_free(kids);
}

/* the box a section's items are in: inside its frame, or the one
 * container under its heading, or the section itself when the
 * heading and the items share a box */
static GtkWidget* pref_section_content(GtkWidget* section,
                                       GtkWidget* heading)
{
    GList *kids, *l;
    GtkWidget *only = NULL, *content;
    int count = 0;

    if (GTK_IS_FRAME(section))
    {
        content = pref_descend_wrappers(gtk_bin_get_child(GTK_BIN(section)));
        return GTK_IS_BOX(content) || GTK_IS_GRID(content)
                   ? content : section;
    }
    kids = gtk_container_get_children(GTK_CONTAINER(section));
    for (l = kids; l; l = l->next)
        if (GTK_WIDGET(l->data) != heading)
        {
            count++;
            only = GTK_WIDGET(l->data);
        }
    g_list_free(kids);
    if (count == 1 && GTK_IS_CONTAINER(only))
    {
        content = pref_descend_wrappers(only);
        if (GTK_IS_BOX(content) || GTK_IS_GRID(content))
            return content;
    }
    return section;
}

/* a category section is a frame with a heading, or a vertical box
 * whose heading comes before its items; a horizontal box is a row */
static gboolean pref_is_section(GtkWidget* w)
{
    w = pref_descend_wrappers(w);
    if (!w || !pref_section_heading(w))
        return FALSE;
    if (GTK_IS_FRAME(w))
        return TRUE;
    return GTK_IS_BOX(w)
        && gtk_orientable_get_orientation(GTK_ORIENTABLE(w))
               == GTK_ORIENTATION_VERTICAL;
}

/* one category section, in place: heading color if
 * @color_heading, items one inset in from the heading, and
 * the same again for any subcategory box among the items */
static void pref_restyle_layout_section(GtkWidget* section,
                                        gboolean color_heading)
{
    GtkWidget *heading, *content;
    GList *kids, *l;

    section = pref_descend_wrappers(section);
    heading = pref_section_heading(section);
    if (!heading)
        return;
    if (color_heading)
        pref_style_heading_keep_text(heading);
    content = pref_section_content(section, heading);
    if (!content)
        return;
    pref_indent_section(section, content, heading);
    pref_set_item_insets(content, content == section ? heading : NULL,
                         content == section ? PREF_CAT_ITEM_INSET : 0);
    kids = gtk_container_get_children(GTK_CONTAINER(content));
    for (l = kids; l; l = l->next)
    {
        GtkWidget* child = GTK_WIDGET(l->data);
        GtkWidget* sub = pref_descend_wrappers(child);

        if (sub && sub != content && pref_is_section(sub))
        {
            if (sub != child)
                gtk_widget_set_margin_start(sub, 0);
            pref_restyle_layout_section(sub, color_heading);
        }
    }
    g_list_free(kids);
}

/* the maximum width of tab label spin, replaced with a fresh spin
 * made like the Search results margin strip width spin on the
 * Display tab, which is correct: that one is made in code with
 * gtk_spin_button_new_with_range() and nothing else, so no entry
 * width in characters, no maximum width, no alignment, icons,
 * text attributes, style class or widget name of its own, and
 * GTK sizes it to the widest value it can show. This one came
 * from pref.ui, and tweaking its width and padding still left
 * its number cropped to a narrow strip in the middle of a
 * correctly sized box, so the pref.ui widget goes and a fresh
 * one takes its place, keeping the adjustment, digits, tooltip,
 * margins, mnemonic and value-changed handler. It still does
 * not expand to fill its row. See
 * fix-max-tab-chars-fresh-spin.py. */

/* point any label mnemonic that aimed at the old spin at the new
 * one, so the label still focuses it */
static void pref_retarget_mnemonic(GtkWidget* w, GtkWidget* old_spin,
                                   GtkWidget* new_spin)
{
    GList *kids, *l;

    if (GTK_IS_LABEL(w)
        && gtk_label_get_mnemonic_widget(GTK_LABEL(w)) == old_spin)
        gtk_label_set_mnemonic_widget(GTK_LABEL(w), new_spin);
    if (!GTK_IS_CONTAINER(w))
        return;
    kids = gtk_container_get_children(GTK_CONTAINER(w));
    for (l = kids; l; l = l->next)
        pref_retarget_mnemonic(GTK_WIDGET(l->data), old_spin, new_spin);
    g_list_free(kids);
}

static void pref_shrink_max_tab_chars(GtkBuilder* builder)
{
    GtkWidget* old_spin = pref_builder_widget(builder, "max_tab_chars");
    GtkWidget *parent, *spin, *top;
    GtkAdjustment* adj;
    char* tooltip;
    double lower, upper, step;
    guint attach_left = 0, attach_top = 0;
    guint attach_width = 1, attach_height = 1;

    if (!old_spin || !GTK_IS_SPIN_BUTTON(old_spin))
        return;
    parent = gtk_widget_get_parent(old_spin);
    adj = gtk_spin_button_get_adjustment(GTK_SPIN_BUTTON(old_spin));
    if (!parent || !GTK_IS_CONTAINER(parent) || !adj)
        return;

    /* a fresh spin, made the same way as the sample one; the
     * range here only has to be valid, the real adjustment,
     * with its value, goes on straight after */
    lower = gtk_adjustment_get_lower(adj);
    upper = gtk_adjustment_get_upper(adj);
    step = gtk_adjustment_get_step_increment(adj);
    if (upper <= lower)
        upper = lower + 1;
    if (step <= 0)
        step = 1;
    spin = gtk_spin_button_new_with_range(lower, upper, step);
    gtk_spin_button_set_adjustment(GTK_SPIN_BUTTON(spin), adj);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(spin),
                               gtk_spin_button_get_digits(
                                       GTK_SPIN_BUTTON(old_spin)));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin),
                              gtk_spin_button_get_value(
                                      GTK_SPIN_BUTTON(old_spin)));
    /* the same handler INIT_SPIN connected, with the same offset;
     * the "changed" name is what it falls back to the buildable
     * name for, and a fresh spin has none of its own */
    g_object_set_data_full(G_OBJECT(spin), "changed",
                           g_strdup("max_tab_chars"), g_free);
    g_signal_connect(spin, "value-changed",
                     G_CALLBACK(on_spin_changed),
                     GSIZE_TO_POINTER(G_STRUCT_OFFSET(FmAppConfig,
                                                      max_tab_chars)));

    tooltip = gtk_widget_get_tooltip_text(old_spin);
    if (tooltip)
    {
        gtk_widget_set_tooltip_text(spin, tooltip);
        g_free(tooltip);
    }
    gtk_widget_set_sensitive(spin, gtk_widget_get_sensitive(old_spin));
    gtk_widget_set_margin_start(spin,
                                gtk_widget_get_margin_start(old_spin));
    gtk_widget_set_margin_end(spin, gtk_widget_get_margin_end(old_spin));
    gtk_widget_set_margin_top(spin, gtk_widget_get_margin_top(old_spin));
    gtk_widget_set_margin_bottom(spin,
                                 gtk_widget_get_margin_bottom(old_spin));
    gtk_widget_set_hexpand(spin, FALSE);
    gtk_widget_set_vexpand(spin, FALSE);
    gtk_widget_set_halign(spin, GTK_ALIGN_START);
    gtk_widget_set_valign(spin, GTK_ALIGN_CENTER);

    top = gtk_widget_get_toplevel(old_spin);
    if (top)
        pref_retarget_mnemonic(top, old_spin, spin);

    /* swap it in where the old one was: same place in its box,
     * packed expand/fill FALSE like the sample, or the same
     * grid/table cell, or just the same parent */
    g_object_ref(old_spin);
    if (GTK_IS_BOX(parent))
    {
        GList* kids = gtk_container_get_children(GTK_CONTAINER(parent));
        int index = g_list_index(kids, old_spin);

        g_list_free(kids);
        gtk_container_remove(GTK_CONTAINER(parent), old_spin);
        gtk_box_pack_start(GTK_BOX(parent), spin, FALSE, FALSE, 0);
        if (index >= 0)
            gtk_box_reorder_child(GTK_BOX(parent), spin, index);
    }
    else if (gtk_container_class_find_child_property(
                     G_OBJECT_GET_CLASS(parent), "left-attach"))
    {
        gtk_container_child_get(GTK_CONTAINER(parent), old_spin,
                                "left-attach", &attach_left,
                                "top-attach", &attach_top,
                                "width", &attach_width,
                                "height", &attach_height, NULL);
        gtk_container_remove(GTK_CONTAINER(parent), old_spin);
        gtk_container_add(GTK_CONTAINER(parent), spin);
        gtk_container_child_set(GTK_CONTAINER(parent), spin,
                                "left-attach", attach_left,
                                "top-attach", attach_top,
                                "width", attach_width,
                                "height", attach_height, NULL);
    }
    else
    {
        gtk_container_remove(GTK_CONTAINER(parent), old_spin);
        gtk_container_add(GTK_CONTAINER(parent), spin);
    }
    gtk_widget_show(spin);
    gtk_widget_destroy(old_spin);
    g_object_unref(old_spin);
}

/* the thumbnail size spin on the Display tab, "Do not generate
 * thumbnails for files exceeding ...", given the same treatment
 * as max_tab_chars above: the pref.ui widget, which expands to
 * fill its row, is replaced with a fresh spin made in code with
 * gtk_spin_button_new_with_range() and nothing else, packed
 * expand/fill FALSE, so GTK sizes it to the widest value it can
 * show, about a third of its old width, number uncropped.
 * Adjustment, digits, tooltip, margins, mnemonic and the
 * value-changed handler are kept. See
 * fix-thumbnail-max-fresh-spin.py. */
static void pref_replace_thumbnail_max_spin(GtkBuilder* builder)
{
    GtkWidget* old_spin = pref_builder_widget(builder, "thumbnail_max");
    GtkWidget *parent, *spin, *top;
    GtkAdjustment* adj;
    char* tooltip;
    double lower, upper, step;
    guint attach_left = 0, attach_top = 0;
    guint attach_width = 1, attach_height = 1;

    if (!old_spin || !GTK_IS_SPIN_BUTTON(old_spin))
        return;
    parent = gtk_widget_get_parent(old_spin);
    adj = gtk_spin_button_get_adjustment(GTK_SPIN_BUTTON(old_spin));
    if (!parent || !GTK_IS_CONTAINER(parent) || !adj)
        return;

    /* a fresh spin, made the same way as the sample one; the
     * range here only has to be valid, the real adjustment,
     * with its value, goes on straight after */
    lower = gtk_adjustment_get_lower(adj);
    upper = gtk_adjustment_get_upper(adj);
    step = gtk_adjustment_get_step_increment(adj);
    if (upper <= lower)
        upper = lower + 1;
    if (step <= 0)
        step = 1;
    spin = gtk_spin_button_new_with_range(lower, upper, step);
    gtk_spin_button_set_adjustment(GTK_SPIN_BUTTON(spin), adj);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(spin),
                               gtk_spin_button_get_digits(
                                       GTK_SPIN_BUTTON(old_spin)));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin),
                              gtk_spin_button_get_value(
                                      GTK_SPIN_BUTTON(old_spin)));
    /* the same handler INIT_SPIN connected, with the same offset;
     * the "changed" name is what it falls back to the buildable
     * name for, and a fresh spin has none of its own */
    g_object_set_data_full(G_OBJECT(spin), "changed",
                           g_strdup("thumbnail_max"), g_free);
    g_signal_connect(spin, "value-changed",
                     G_CALLBACK(on_spin_changed),
                     GSIZE_TO_POINTER(G_STRUCT_OFFSET(FmConfig,
                                                      thumbnail_max)));

    tooltip = gtk_widget_get_tooltip_text(old_spin);
    if (tooltip)
    {
        gtk_widget_set_tooltip_text(spin, tooltip);
        g_free(tooltip);
    }
    gtk_widget_set_sensitive(spin, gtk_widget_get_sensitive(old_spin));
    gtk_widget_set_margin_start(spin,
                                gtk_widget_get_margin_start(old_spin));
    gtk_widget_set_margin_end(spin, gtk_widget_get_margin_end(old_spin));
    gtk_widget_set_margin_top(spin, gtk_widget_get_margin_top(old_spin));
    gtk_widget_set_margin_bottom(spin,
                                 gtk_widget_get_margin_bottom(old_spin));
    gtk_widget_set_hexpand(spin, FALSE);
    gtk_widget_set_vexpand(spin, FALSE);
    gtk_widget_set_halign(spin, GTK_ALIGN_START);
    gtk_widget_set_valign(spin, GTK_ALIGN_CENTER);

    top = gtk_widget_get_toplevel(old_spin);
    if (top)
        pref_retarget_mnemonic(top, old_spin, spin);

    /* swap it in where the old one was: same place in its box,
     * packed expand/fill FALSE like the sample, or the same
     * grid/table cell, or just the same parent */
    g_object_ref(old_spin);
    if (GTK_IS_BOX(parent))
    {
        GList* kids = gtk_container_get_children(GTK_CONTAINER(parent));
        int index = g_list_index(kids, old_spin);

        g_list_free(kids);
        gtk_container_remove(GTK_CONTAINER(parent), old_spin);
        gtk_box_pack_start(GTK_BOX(parent), spin, FALSE, FALSE, 0);
        if (index >= 0)
            gtk_box_reorder_child(GTK_BOX(parent), spin, index);
    }
    else if (gtk_container_class_find_child_property(
                     G_OBJECT_GET_CLASS(parent), "left-attach"))
    {
        gtk_container_child_get(GTK_CONTAINER(parent), old_spin,
                                "left-attach", &attach_left,
                                "top-attach", &attach_top,
                                "width", &attach_width,
                                "height", &attach_height, NULL);
        gtk_container_remove(GTK_CONTAINER(parent), old_spin);
        gtk_container_add(GTK_CONTAINER(parent), spin);
        gtk_container_child_set(GTK_CONTAINER(parent), spin,
                                "left-attach", attach_left,
                                "top-attach", attach_top,
                                "width", attach_width,
                                "height", attach_height, NULL);
    }
    else
    {
        gtk_container_remove(GTK_CONTAINER(parent), old_spin);
        gtk_container_add(GTK_CONTAINER(parent), spin);
    }
    gtk_widget_show(spin);
    gtk_widget_destroy(old_spin);
    g_object_unref(old_spin);
}

static void pref_ensure_dir_tree_item(GtkBuilder* builder, GtkWidget* page)
{
    GtkWidget* item = pref_builder_widget(builder, "no_child_non_expandable");
    GtkWidget* w;
    int total = 0;

    if (!item)
        return;
    for (w = item; w && w != page; w = gtk_widget_get_parent(w))
        total += gtk_widget_get_margin_start(w);
    if (total < PREF_CAT_HEADING_INSET + PREF_CAT_ITEM_INSET)
    {
        gtk_widget_set_margin_start(item, PREF_CAT_ITEM_INSET);
        gtk_style_context_add_class(gtk_widget_get_style_context(item),
                                    "fm-pref-item-inset");
    }
    pref_tighten_check_label(item);
}

static void pref_restyle_layout(GtkBuilder* builder)
{
    GtkWidget* anchor = pref_builder_widget(builder, "hide_close_btn");
    GtkWidget *page, *w;
    GList *kids, *l;

    if (!anchor)
        return;
    for (page = anchor; (w = gtk_widget_get_parent(page))
            && !GTK_IS_NOTEBOOK(w); page = w)
        ;
    if (!w || page == anchor || !GTK_IS_BOX(page))
    {
        g_warning("pref: unexpected layout, Layout tab left as it is");
        return;
    }
    /* every top level item of the page gets the same inset, as on
     * the other two tabs, and every section among them is restyled */
    kids = gtk_container_get_children(GTK_CONTAINER(page));
    for (l = kids; l; l = l->next)
    {
        GtkWidget* child = GTK_WIDGET(l->data);
        GtkWidget* section = pref_descend_wrappers(child);

        gtk_widget_set_margin_start(child, PREF_CAT_HEADING_INSET);
        gtk_widget_set_margin_top(child, 8);
        gtk_style_context_add_class(gtk_widget_get_style_context(child),
                                    "fm-pref-top");
        if (section && pref_is_section(section))
        {
            if (section != child)
                gtk_widget_set_margin_start(section, 0);
            pref_restyle_layout_section(section, TRUE);
        }
    }
    g_list_free(kids);

    pref_ensure_dir_tree_item(builder, page);
    pref_shrink_max_tab_chars(builder);
    pref_replace_thumbnail_max_spin(builder); /* same fresh spin, Display tab */

    w = gtk_widget_get_toplevel(page);
    g_signal_connect(w, "style-updated",
                     G_CALLBACK(pref_update_heading_color), NULL);
    pref_update_heading_color(w);
}

/* ---- Volume management tab, see restyle-volume.py ---- */

/* whether @target is @w or inside it */
static gboolean pref_widget_contains(GtkWidget* w, GtkWidget* target)
{
    GList *kids, *l;
    gboolean found = FALSE;

    if (!w || !target)
        return FALSE;
    if (w == target)
        return TRUE;
    if (!GTK_IS_CONTAINER(w) || GTK_IS_BUTTON(w))
        return FALSE;
    kids = gtk_container_get_children(GTK_CONTAINER(w));
    for (l = kids; l && !found; l = l->next)
        found = pref_widget_contains(GTK_WIDGET(l->data), target);
    g_list_free(kids);
    return found;
}

/* the Auto-Mount heading, wherever pref.ui put it, frame label
 * included: the header color treatment, keeping its text */
static void pref_color_auto_mount(GtkWidget* w)
{
    GList *kids, *l;
    const char* text;

    if (!w)
        return;
    if (GTK_IS_LABEL(w))
    {
        text = gtk_label_get_text(GTK_LABEL(w));
        if (text && g_ascii_strncasecmp(text, "auto-mount", 10) == 0)
            pref_style_heading_keep_text(w);
        return;
    }
    if (GTK_IS_FRAME(w))
        pref_color_auto_mount(gtk_frame_get_label_widget(GTK_FRAME(w)));
    if (!GTK_IS_CONTAINER(w) || GTK_IS_BUTTON(w))
        return;
    kids = gtk_container_get_children(GTK_CONTAINER(w));
    for (l = kids; l; l = l->next)
        pref_color_auto_mount(GTK_WIDGET(l->data));
    g_list_free(kids);
}

/* the Volume management page, restyled like Display and General:
 * top level items at the heading inset, sections with their
 * items one inset further in; only Auto-Mount is a header */
static void pref_restyle_volume(GtkBuilder* builder)
{
    GtkWidget* anchor = pref_builder_widget(builder, "mount_on_startup");
    GtkWidget* removable = pref_builder_widget(builder, "mount_removable");
    GtkWidget *page, *w;
    GList *kids, *l;

    if (!anchor)
        return;
    for (page = anchor; (w = gtk_widget_get_parent(page))
            && !GTK_IS_NOTEBOOK(w); page = w)
        ;
    if (!w || page == anchor || !GTK_IS_BOX(page))
    {
        g_warning("pref: unexpected layout, Volume management tab left as it is");
        return;
    }
    kids = gtk_container_get_children(GTK_CONTAINER(page));
    for (l = kids; l; l = l->next)
    {
        GtkWidget* child = GTK_WIDGET(l->data);
        GtkWidget* section = pref_descend_wrappers(child);
        /* the mount checks at the top level, not in a section, are
         * items under Auto-Mount: heading plus item inset */
        gboolean mount_item = !(section && pref_is_section(section))
            && (pref_widget_contains(child, anchor)
                || pref_widget_contains(child, removable));

        gtk_widget_set_margin_start(child, mount_item
                ? PREF_CAT_HEADING_INSET + PREF_CAT_ITEM_INSET
                : PREF_CAT_HEADING_INSET);
        gtk_widget_set_margin_top(child, 8);
        gtk_style_context_add_class(gtk_widget_get_style_context(child),
                                    mount_item ? "fm-pref-volume-item"
                                               : "fm-pref-top");
        if (section && pref_is_section(section))
        {
            if (section != child)
                gtk_widget_set_margin_start(section, 0);
            pref_restyle_layout_section(section, FALSE);
        }
    }
    g_list_free(kids);

    pref_color_auto_mount(page); /* the only header on this tab */

    w = gtk_widget_get_toplevel(page);
    g_signal_connect(w, "style-updated",
                     G_CALLBACK(pref_update_heading_color), NULL);
    pref_update_heading_color(w);
}

static GtkSizeGroup* font_label_group = NULL; /* aligns the two font rows; only used while the dialog is built */

static void init_view_font_row(GtkBuilder* builder)
{
    GObject* anchor = gtk_builder_get_object(builder, "si_unit"); /* a Display tab option */
    GtkWidget *box = NULL, *w, *row, *label, *btn, *reset;
    char* def = NULL;

    for (w = anchor ? gtk_widget_get_parent(GTK_WIDGET(anchor)) : NULL; w; w = gtk_widget_get_parent(w))
        if (GTK_IS_BOX(w) && gtk_orientable_get_orientation(GTK_ORIENTABLE(w)) == GTK_ORIENTATION_VERTICAL)
        {
            box = w;
            break;
        }
    if (!box)
    {
        g_warning("pref: no place found for the file view font option");
        return;
    }

    pref_set_category(builder, "shadow_hidden", PREF_CAT_ICONS);
    pref_set_category(builder, "show_full_names", PREF_CAT_LABELS);
    pref_group(box, PREF_CAT_MISC);

    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("File view _font:"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    btn = gtk_font_button_new();
    gtk_font_button_set_title(GTK_FONT_BUTTON(btn), _("Font of the file view labels"));
    gtk_font_button_set_use_font(GTK_FONT_BUTTON(btn), TRUE);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    font_label_group = gtk_size_group_new(GTK_SIZE_GROUP_HORIZONTAL);
    gtk_size_group_add_widget(font_label_group, label);
    reset = gtk_button_new_with_label(_("Default"));
    gtk_widget_set_tooltip_text(reset, _("Use the shipped default font"));

    if (app_config->view_font && app_config->view_font[0])
        gtk_font_chooser_set_font(GTK_FONT_CHOOSER(btn), app_config->view_font);
    else
    {
        g_object_get(gtk_settings_get_default(), "gtk-font-name", &def, NULL);
        if (def)
            gtk_font_chooser_set_font(GTK_FONT_CHOOSER(btn), def);
        g_free(def);
    }
    gtk_widget_set_sensitive(reset, g_strcmp0(app_config->view_font, fm_default_view_font) != 0);
    g_signal_connect(btn, "font-set", G_CALLBACK(on_view_font_set), reset);
    g_signal_connect(reset, "clicked", G_CALLBACK(on_view_font_reset), btn);

    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(row), reset, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);
    pref_group(box, PREF_CAT_LABELS);
}
/* Font of the side pane labels (places and directory tree), the row below the
 * file view font. Same as above, for app_config->side_pane_font. */
/* the font the button shows while no side pane font is set: the system font
 * at the default size of the side pane labels (7 pt, see tab-page.c) */
static char* side_font_default_name(void)
{
    char* def = NULL;
    PangoFontDescription* desc;

    g_object_get(gtk_settings_get_default(), "gtk-font-name", &def, NULL);
    if (!def)
        return NULL;
    desc = pango_font_description_from_string(def);
    g_free(def);
    pango_font_description_set_size(desc, 7 * PANGO_SCALE);
    def = pango_font_description_to_string(desc);
    pango_font_description_free(desc);
    return def;
}

static void on_side_font_set(GtkFontButton* btn, GtkWidget* reset_btn)
{
    char* font = gtk_font_chooser_get_font(GTK_FONT_CHOOSER(btn));

    g_free(app_config->side_pane_font);
    app_config->side_pane_font = (font && *font) ? g_strdup(font) : NULL;
    g_free(font);
    gtk_widget_set_sensitive(reset_btn, g_strcmp0(app_config->side_pane_font, fm_default_side_pane_font) != 0);
    fm_config_emit_changed(fm_config, "side_pane_font");
}

static void on_side_font_reset(GtkButton* reset_btn, GtkFontButton* btn)
{
    g_free(app_config->side_pane_font);
    app_config->side_pane_font = g_strdup(fm_default_side_pane_font);
    g_signal_handlers_block_by_func(btn, on_side_font_set, reset_btn);
    gtk_font_chooser_set_font(GTK_FONT_CHOOSER(btn), fm_default_side_pane_font);
    g_signal_handlers_unblock_by_func(btn, on_side_font_set, reset_btn);
    gtk_widget_set_sensitive(GTK_WIDGET(reset_btn), FALSE);
    fm_config_emit_changed(fm_config, "side_pane_font");
}

static void on_side_width_set(GtkSpinButton* spin, gpointer unused)
{
    int v = gtk_spin_button_get_value_as_int(spin);

    if (v == app_config->splitter_pos)
        return;
    app_config->splitter_pos = v;
    fm_config_emit_changed(fm_config, "splitter_pos"); /* tab pages move their divider */
}

extern gint fm_side_pane_padding; /* app-config.c, 0..50 */

static void on_side_padding_set(GtkSpinButton* spin, gpointer unused)
{
    int v = gtk_spin_button_get_value_as_int(spin);

    if (v == fm_side_pane_padding)
        return;
    fm_side_pane_padding = v;
    fm_config_emit_changed(fm_config, "side_pane_padding"); /* tab pages re-pad their rows */
}

extern gboolean fm_startup_veil; /* app-config.c */
extern gint fm_startup_veil_ms;   /* app-config.c */
extern gint fm_startup_veil_settle_ms; /* app-config.c */
extern gboolean fm_folder_veil;
extern gboolean fm_folder_veil_wait_settle;
extern gint fm_folder_veil_ms;
extern gint fm_folder_veil_settle_ms;
extern gint fm_zoom_sizes[4];
extern gint fm_view_column_gap, fm_view_row_gap;
extern gboolean fm_square_icons;
extern gboolean fm_video_labels;
extern gint fm_video_labels_max;
extern gboolean fm_icon_label_bg;
extern gboolean fm_square_bg_auto, fm_icon_label_bg_auto;
extern gint fm_square_bg_auto_delta; /* app-config.c, -50..50, 6 by default */
extern gint fm_icon_label_bg_auto_delta; /* -5 by default */
extern guint fm_square_bg_rgb; /* app-config.c, 0xRRGGBB */
extern const guint fm_square_bg_default_rgb; /* #333A47 */
extern guint fm_icon_label_bg_rgb; /* app-config.c, 0xRRGGBB */
extern const guint fm_icon_label_bg_default_rgb; /* #292F3A */
extern gint fm_icon_label_bg_ext_left; /* app-config.c, pixels past the hitbox, -10..50 */
extern gint fm_icon_label_bg_ext_right;
extern gint fm_icon_label_bg_ext_top;
extern gint fm_icon_label_bg_ext_bottom;
extern char* fm_statusbar_font;
extern char* fm_menubar_font;
extern char* fm_tabs_font;
extern char* fm_ctxmenu_font;
extern const int fm_ctxmenu_default_pt;
extern gint fm_tab_height;
extern gint fm_tab_pad_left;
extern gint fm_tab_pad_right;
extern gint fm_tab_pad_top;
extern gint fm_tab_pad_bottom;
extern gint fm_tab_close_pad_left;
extern gint fm_menu_item_gap;
extern gint fm_menubar_pad_top, fm_menubar_pad_bottom;
extern gint fm_menubar_pad_left, fm_menubar_pad_right;
extern gint fm_mark_strip_width;
extern char* fm_location_font;
extern gint fm_toolbar_icon_size;
extern gint fm_location_text_offset;
extern gint fm_zoom_text_offset;
extern gint fm_statusbar_height;
extern char* fm_hover_popup_font;
extern gint fm_hover_popup_pad_vertical, fm_hover_popup_pad_horizontal;

static GtkWidget* find_vbox(GtkWidget* w)
{
    GList *children, *l;
    GtkWidget* res = NULL;

    if (GTK_IS_BOX(w) && gtk_orientable_get_orientation(GTK_ORIENTABLE(w)) == GTK_ORIENTATION_VERTICAL)
        return w;
    if (!GTK_IS_CONTAINER(w))
        return NULL;
    children = gtk_container_get_children(GTK_CONTAINER(w));
    for (l = children; l && !res; l = l->next)
        res = find_vbox(GTK_WIDGET(l->data));
    g_list_free(children);
    return res;
}

static void on_veil_toggled(GtkToggleButton* btn, gpointer speed_widgets)
{
    gboolean on = gtk_toggle_button_get_active(btn);
    gboolean* flag = g_object_get_data(G_OBJECT(btn), "veil-flag");
    GtkWidget* wait_btn = g_object_get_data(G_OBJECT(btn), "veil-wait-btn");
    GtkWidget* settle_row = g_object_get_data(G_OBJECT(btn), "veil-settle-row");

    if (flag)
        *flag = on;
    gtk_widget_set_sensitive(GTK_WIDGET(speed_widgets), on);
    if (wait_btn)
        gtk_widget_set_sensitive(wait_btn, on);
    if (settle_row) /* only while the animation and "Wait for settle" are on */
        gtk_widget_set_sensitive(settle_row,
                                 on && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(wait_btn)));
}

/* "Wait for settle": the settle spin under it follows it */
static void on_veil_wait_toggled(GtkToggleButton* btn, gpointer settle_row)
{
    gboolean on = gtk_toggle_button_get_active(btn);
    gboolean* flag = g_object_get_data(G_OBJECT(btn), "veil-wait-flag");

    if (flag)
        *flag = on;
    gtk_widget_set_sensitive(GTK_WIDGET(settle_row), on);
}

static void on_veil_spin_set(GtkSpinButton* spin, gpointer var)
{
    *(gint*)var = gtk_spin_button_get_value_as_int(spin);
}

/* one animation setting: the check box, and under it, indented,
 * "Fade-in: [ ] ms  Settle: [ ] ms". On one line the check label plus
 * both spins is wider than the page. With @wait_flag (the folder
 * change animation) Settle gets a line of its own under a "Wait for
 * settle" check box, indented twice as far as Fade-in, and can only
 * be changed while that is checked:
 *     Folder change animation
 *         Fade-in: [ ] ms
 *         [x] Wait for settle
 *             Settle: [ ] ms
 * Unchecked, the fade-in starts as soon as the folder is loaded and
 * the settle time is kept but not used. */
static void add_veil_row(GtkWidget* box, const char* text, const char* tip,
                         gboolean* flag, gint* fade_ms, gint* settle_ms,
                         gboolean* wait_flag, int margin_top)
{
    GtkWidget *row, *btn, *speed, *label, *spin;
    GtkWidget *wait_btn = NULL, *settle_row = NULL;

    row = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    btn = gtk_check_button_new_with_mnemonic(text);
    gtk_widget_set_tooltip_text(btn, tip);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(btn), *flag);
    g_object_set_data(G_OBJECT(btn), "veil-flag", flag);
    gtk_box_pack_start(GTK_BOX(row), btn, FALSE, FALSE, 0);

    speed = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new(_("Fade-in:"));
    spin = gtk_spin_button_new_with_range(0, 2000, 10);
    gtk_entry_set_width_chars(GTK_ENTRY(spin), 5);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin), *fade_ms);
    gtk_widget_set_tooltip_text(spin, _("How long the fade-in takes, in milliseconds. 0 shows the view at once."));
    g_signal_connect(spin, "value-changed", G_CALLBACK(on_veil_spin_set), fade_ms);
    gtk_box_pack_start(GTK_BOX(speed), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(speed), spin, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(speed), gtk_label_new(_("ms")), FALSE, FALSE, 0);

    if (wait_flag)
    {
        wait_btn = gtk_check_button_new_with_mnemonic(_("Wait for settle"));
        gtk_widget_set_tooltip_text(wait_btn, _("Wait for the view to stay unchanged (no rebuild, no resize) "
                                                "before fading it in. Unchecked, the fade-in starts as soon "
                                                "as the folder has loaded, whatever Settle is set to."));
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(wait_btn), *wait_flag);
        g_object_set_data(G_OBJECT(wait_btn), "veil-wait-flag", wait_flag);
        gtk_widget_set_sensitive(wait_btn, *flag);
        gtk_widget_set_margin_start(wait_btn, 18); /* the same inset as Fade-in */
        settle_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    }
    else
        settle_row = speed; /* Settle stays on the Fade-in line */

    label = gtk_label_new(_("Settle:"));
    if (!wait_flag)
        gtk_widget_set_margin_left(label, 6);
    spin = gtk_spin_button_new_with_range(0, 2000, 10);
    gtk_entry_set_width_chars(GTK_ENTRY(spin), 5);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin), *settle_ms);
    gtk_widget_set_tooltip_text(spin, _("How long the view must stay unchanged (no rebuild, no resize) "
                                        "before the fade-in starts, in milliseconds. Longer is safer "
                                        "against flicker, shorter shows the view sooner."));
    g_signal_connect(spin, "value-changed", G_CALLBACK(on_veil_spin_set), settle_ms);
    gtk_box_pack_start(GTK_BOX(settle_row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(settle_row), spin, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(settle_row), gtk_label_new(_("ms")), FALSE, FALSE, 0);
    gtk_widget_set_sensitive(speed, *flag);
    gtk_widget_set_margin_start(speed, 18); /* under the check box label */
    gtk_box_pack_start(GTK_BOX(row), speed, FALSE, FALSE, 0);
    if (wait_flag)
    {
        gtk_box_pack_start(GTK_BOX(row), wait_btn, FALSE, FALSE, 0);
        gtk_widget_set_sensitive(settle_row, *flag && *wait_flag);
        gtk_widget_set_margin_start(settle_row, 36); /* twice the inset: under Wait for settle */
        gtk_box_pack_start(GTK_BOX(row), settle_row, FALSE, FALSE, 0);
        g_object_set_data(G_OBJECT(btn), "veil-wait-btn", wait_btn);
        g_object_set_data(G_OBJECT(btn), "veil-settle-row", settle_row);
        g_signal_connect(wait_btn, "toggled", G_CALLBACK(on_veil_wait_toggled), settle_row);
    }

    g_signal_connect(btn, "toggled", G_CALLBACK(on_veil_toggled), speed);
    gtk_widget_set_margin_start(row, 6); /* same inset as the frame items */
    gtk_widget_set_margin_top(row, margin_top);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);
}

/* the animation rows at the end of the Advanced tab */
static void init_startup_veil_row(GtkBuilder* builder)
{
    GtkNotebook* nb = GTK_NOTEBOOK(gtk_builder_get_object(builder, "notebook"));
    GtkWidget *box = NULL;
    int i, n = nb ? gtk_notebook_get_n_pages(nb) : 0;

    for (i = 0; i < n && !box; i++) /* the tab labelled Advanced, else the last one */
    {
        GtkWidget* page = gtk_notebook_get_nth_page(nb, i);
        const char* text = gtk_notebook_get_tab_label_text(nb, page);

        if (text && (g_strcmp0(text, _("Advanced")) == 0 || g_strcmp0(text, "Advanced") == 0))
            box = find_vbox(page);
    }
    if (!box && n > 0)
        box = find_vbox(gtk_notebook_get_nth_page(nb, n - 1));
    if (!box)
    {
        g_warning("pref: no place found for the flicker mitigation options");
        return;
    }
    add_veil_row(box, _("Startup _flicker mitigating animation"),
                 _("Keep the first file view of every new window hidden until it has settled, "
                   "then fade it in. Takes effect for windows opened afterwards."),
                 &fm_startup_veil, &fm_startup_veil_ms, &fm_startup_veil_settle_ms, NULL, 6);
    add_veil_row(box, _("Folder _change animation"),
                 _("Keep the file view hidden while a folder is loading or reloading, "
                   "and fade it in once it has settled. Not used for search results."),
                 &fm_folder_veil, &fm_folder_veil_ms, &fm_folder_veil_settle_ms,
                 &fm_folder_veil_wait_settle, 2);
}


/* ---- view refresh after drag and drop (Advanced tab) ---- */
extern gboolean fm_drop_rebuild;       /* app-config.c */
extern gboolean fm_drop_rebuild_full;  /* app-config.c */
extern gboolean fm_drop_complete_failed; /* app-config.c */

static void on_drop_rebuild_toggled(GtkToggleButton* btn, gpointer full_btn)
{
    fm_drop_rebuild = gtk_toggle_button_get_active(btn);
    gtk_widget_set_sensitive(GTK_WIDGET(full_btn), fm_drop_rebuild);
}

static void on_drop_complete_toggled(GtkToggleButton* btn, gpointer unused)
{
    fm_drop_complete_failed = gtk_toggle_button_get_active(btn);
}

static void on_drop_rebuild_full_toggled(GtkToggleButton* btn, gpointer unused)
{
    fm_drop_rebuild_full = gtk_toggle_button_get_active(btn);
}

/* "[x] Refresh the file view after a drag and drop" */
static void init_drop_rebuild_row(GtkBuilder* builder)
{
    GtkNotebook* nb = GTK_NOTEBOOK(gtk_builder_get_object(builder, "notebook"));
    GtkWidget *box = NULL, *btn, *full, *complete;
    int i, n = nb ? gtk_notebook_get_n_pages(nb) : 0;

    for (i = 0; i < n && !box; i++) /* the tab labelled Advanced, else the last one */
    {
        GtkWidget* page = gtk_notebook_get_nth_page(nb, i);
        const char* text = gtk_notebook_get_tab_label_text(nb, page);

        if (text && (g_strcmp0(text, _("Advanced")) == 0 || g_strcmp0(text, "Advanced") == 0))
            box = find_vbox(page);
    }
    if (!box && n > 0)
        box = find_vbox(gtk_notebook_get_nth_page(nb, n - 1));
    if (!box)
    {
        g_warning("pref: no place found for the drag and drop refresh option");
        return;
    }

    btn = gtk_check_button_new_with_mnemonic(_("Refresh the file view after a _drag and drop"));
    gtk_widget_set_tooltip_text(btn, _("After a drag and drop ends, the file view's stale mouse and "
                                       "drag state is cleared and the view is laid out and repainted "
                                       "again. Thumbnails are not reloaded. When this is off, nothing "
                                       "is done after a drag and drop."));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(btn), fm_drop_rebuild);
    gtk_widget_set_margin_start(btn, 6); /* same inset as the frame items */
    gtk_widget_set_margin_top(btn, 6);
    gtk_box_pack_start(GTK_BOX(box), btn, FALSE, FALSE, 0);

    full = gtk_check_button_new_with_mnemonic(_("Make a _new view instead of a light refresh (keeps thumbnails)"));
    gtk_widget_set_tooltip_text(full, _("After a drag and drop a new file view is created at the same icon "
                                        "size. Thumbnails are kept. When this is off, only a light refresh "
                                        "is done, which may not clear all glitches."));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(full), fm_drop_rebuild_full);
    gtk_widget_set_sensitive(full, fm_drop_rebuild);
    gtk_widget_set_margin_start(full, 24);
    g_signal_connect(full, "toggled", G_CALLBACK(on_drop_rebuild_full_toggled), NULL);
    gtk_box_pack_start(GTK_BOX(box), full, FALSE, FALSE, 0);

    g_signal_connect(btn, "toggled", G_CALLBACK(on_drop_rebuild_toggled), full);
    complete = gtk_check_button_new_with_mnemonic(_("Finish a drop that was not _accepted"));
    gtk_widget_set_tooltip_text(complete, _("Sometimes a drop onto another file manager window is not accepted "
                                            "and nothing happens. With this on, the dragged "
                                            "files are moved (same file system) or copied (else) into the "
                                            "folder shown in the window under the pointer. Never into a "
                                            "folder icon. Can be undone with Ctrl+Z."));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(complete), fm_drop_complete_failed);
    g_signal_connect(complete, "toggled", G_CALLBACK(on_drop_complete_toggled), NULL);
    gtk_widget_set_margin_start(complete, 6); /* same inset as the frame items */
    gtk_widget_set_margin_top(complete, 6);
    gtk_box_pack_start(GTK_BOX(box), complete, FALSE, FALSE, 0);

    gtk_widget_show_all(btn);
    gtk_widget_show_all(full);
    gtk_widget_show_all(complete);
}

/* ---- Ctrl+F / Ctrl+J: Find Files and Catfish (Advanced tab) ---- */
extern gboolean fm_catfish_on_ctrl_f;   /* app-config.c */
void fm_main_win_apply_search_keys(void); /* main-win.c */

static void on_catfish_ctrl_f_toggled(GtkToggleButton* btn, gpointer unused)
{
    fm_catfish_on_ctrl_f = gtk_toggle_button_get_active(btn);
    fm_main_win_apply_search_keys(); /* takes effect in the open windows at once */
}

/* the box of the Advanced tab (else of the last tab) that our own rows are added to */
static GtkWidget* find_advanced_box(GtkBuilder* builder)
{
    GtkNotebook* nb = GTK_NOTEBOOK(gtk_builder_get_object(builder, "notebook"));
    GtkWidget* box = NULL;
    int i, n = nb ? gtk_notebook_get_n_pages(nb) : 0;

    for (i = 0; i < n && !box; i++)
    {
        GtkWidget* page = gtk_notebook_get_nth_page(nb, i);
        const char* text = gtk_notebook_get_tab_label_text(nb, page);

        if (text && (g_strcmp0(text, _("Advanced")) == 0 || g_strcmp0(text, "Advanced") == 0))
            box = find_vbox(page);
    }
    if (!box && n > 0)
        box = find_vbox(gtk_notebook_get_nth_page(nb, n - 1));
    return box;
}

/* "[ ] Ctrl+F opens Catfish, Ctrl+J opens Find Files" */
static void init_search_keys_row(GtkBuilder* builder)
{
    GtkWidget *box = find_advanced_box(builder), *btn;

    if (!box)
    {
        g_warning("pref: no place found for the search shortcuts option");
        return;
    }
    btn = gtk_check_button_new_with_mnemonic(_("Ctrl+_F opens Catfish, Ctrl+J opens Find Files"));
    gtk_widget_set_tooltip_text(btn, _("Off: Ctrl+F opens Find Files (the built-in search) and Ctrl+J "
                                       "opens Catfish. On: the other way round."));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(btn), fm_catfish_on_ctrl_f);
    g_signal_connect(btn, "toggled", G_CALLBACK(on_catfish_ctrl_f_toggled), NULL);
    gtk_widget_set_margin_start(btn, 6); /* same inset as the frame items */
    gtk_widget_set_margin_top(btn, 6);
    gtk_box_pack_start(GTK_BOX(box), btn, FALSE, FALSE, 0);
    gtk_widget_show_all(btn);
}

/* "Search results margin strip width: [18] pixels (under 5: off)" (Display tab) */
extern int fm_search_strip_width; /* app-config.c */

static void on_search_strip_width_changed(GtkSpinButton* spin, gpointer unused)
{
    fm_search_strip_width = gtk_spin_button_get_value_as_int(spin);
    fm_config_emit_changed(fm_config, "search_strip_width"); /* open search tabs follow at once */
}

static void init_search_strip_width_row(GtkBuilder* builder)
{
    GObject* anchor = gtk_builder_get_object(builder, "si_unit"); /* a Display tab option */
    GtkWidget *box = NULL, *w, *row, *label, *spin;

    for (w = anchor ? gtk_widget_get_parent(GTK_WIDGET(anchor)) : NULL; w; w = gtk_widget_get_parent(w))
        if (GTK_IS_BOX(w) && gtk_orientable_get_orientation(GTK_ORIENTABLE(w)) == GTK_ORIENTATION_VERTICAL)
        {
            box = w;
            break;
        }
    if (!box)
    {
        g_warning("pref: no place found for the search strip width option");
        return;
    }
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("Search results _margin strip width (pixels, under 5: off):"));
    spin = gtk_spin_button_new_with_range(0, 100, 1);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), spin);
    gtk_widget_set_tooltip_text(spin, _("Width of the empty strip left of the search results, to start "
                                        "a rubber band in. Under 5 pixels there is no strip."));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin), fm_search_strip_width);
    g_signal_connect(spin, "value-changed", G_CALLBACK(on_search_strip_width_changed), NULL);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), spin, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 3);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);
    pref_group(box, PREF_CAT_MISC);
}

/* "Default app resolution if the WM does not set it: [1000] x [600]"
 * (Display > Miscellaneous User Interface; the row sits in the same
 * box as the other items of that section, so it gets their indent) */
static void on_default_resolution_changed(GtkSpinButton* spin, int* value)
{
    *value = gtk_spin_button_get_value_as_int(spin);
}

static void init_default_resolution_row(GtkBuilder* builder)
{
    GObject* anchor = gtk_builder_get_object(builder, "si_unit"); /* a Display tab option */
    GtkWidget *box = NULL, *w, *row, *label, *width, *height;
    const char* tooltip = _("Size requested for a new window, for a floating window "
                            "manager that does not set one itself. A tiling window "
                            "manager may ignore it. Existing windows are not resized.");

    for (w = anchor ? gtk_widget_get_parent(GTK_WIDGET(anchor)) : NULL; w; w = gtk_widget_get_parent(w))
        if (GTK_IS_BOX(w) && gtk_orientable_get_orientation(GTK_ORIENTABLE(w)) == GTK_ORIENTATION_VERTICAL)
        {
            box = w;
            break;
        }
    if (!box)
    {
        g_warning("pref: no place found for the default app resolution option");
        return;
    }

    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new(_("Default app resolution if the WM does not set it:"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    gtk_widget_set_valign(label, GTK_ALIGN_CENTER);
    gtk_widget_set_tooltip_text(label, tooltip);
    width = gtk_spin_button_new_with_range(200, 9999, 10);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(width), app_config->default_win_width);
    gtk_widget_set_tooltip_text(width, tooltip);
    g_signal_connect(width, "value-changed",
                     G_CALLBACK(on_default_resolution_changed),
                     &app_config->default_win_width);
    height = gtk_spin_button_new_with_range(200, 9999, 10);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(height), app_config->default_win_height);
    gtk_widget_set_tooltip_text(height, tooltip);
    g_signal_connect(height, "value-changed",
                     G_CALLBACK(on_default_resolution_changed),
                     &app_config->default_win_height);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), width, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), gtk_label_new("x"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), height, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);
    pref_group(box, PREF_CAT_MISC);
}

/* "Rubber band autoscroll speed: [30] pixels per second" (0: none) */
extern int fm_rubber_scroll_speed; /* app-config.c */

static void on_rubber_speed_changed(GtkSpinButton* spin, gpointer unused)
{
    fm_rubber_scroll_speed = gtk_spin_button_get_value_as_int(spin);
}

static void init_rubber_speed_row(GtkBuilder* builder)
{
    GtkWidget *box = find_advanced_box(builder), *row, *label, *spin;

    if (!box)
    {
        g_warning("pref: no place found for the rubber band speed option");
        return;
    }
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("Rubber band _autoscroll speed (pixels per second, 0: off):"));
    spin = gtk_spin_button_new_with_range(0, 1000, 5);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), spin);
    gtk_widget_set_tooltip_text(spin, _("How fast the view scrolls while you select with a rubber band "
                                        "and hold the pointer at the top or bottom edge of the view."));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin), fm_rubber_scroll_speed);
    g_signal_connect(spin, "value-changed", G_CALLBACK(on_rubber_speed_changed), NULL);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), spin, FALSE, FALSE, 0);
    gtk_widget_set_margin_start(row, 6); /* same inset as the frame items */
    gtk_widget_set_margin_top(row, 3);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);
}

/* "View refresh rate for rubber band autoscroll (per second): [200]" */
extern int fm_rubber_scroll_rate; /* app-config.c */

static void on_rubber_rate_changed(GtkSpinButton* spin, gpointer unused)
{
    fm_rubber_scroll_rate = gtk_spin_button_get_value_as_int(spin); /* used the next time an autoscroll starts */
}

extern gboolean fm_rubber_scroll_sync; /* app-config.c */

static void on_rubber_sync_toggled(GtkToggleButton* btn, GtkWidget* rate_row)
{
    fm_rubber_scroll_sync = gtk_toggle_button_get_active(btn); /* used the next time an autoscroll starts */
    gtk_widget_set_sensitive(rate_row, !fm_rubber_scroll_sync); /* the rate is only used when not synced */
}

static void init_rubber_rate_row(GtkBuilder* builder)
{
    GtkWidget *box = find_advanced_box(builder), *row, *label, *spin, *sync;

    if (!box)
    {
        g_warning("pref: no place found for the rubber band step rate option");
        return;
    }
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("View _refresh rate for rubber band autoscroll (per second):"));
    spin = gtk_spin_button_new_with_range(10, 500, 5);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), spin);
    gtk_widget_set_tooltip_text(spin, _("How many times per second the view is moved while the rubber band "
                                        "autoscrolls. The speed in pixels per second stays the same; a higher "
                                        "rate means smaller steps. Takes effect the next time an autoscroll starts."));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin), fm_rubber_scroll_rate);
    g_signal_connect(spin, "value-changed", G_CALLBACK(on_rubber_rate_changed), NULL);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), spin, FALSE, FALSE, 0);

    sync = gtk_check_button_new_with_mnemonic(_("S_ync rubber band autoscroll to the screen refresh"));
    gtk_widget_set_tooltip_text(sync, _("On: the view moves once per frame of the display (GDK's frame clock), "
                                        "and the refresh rate below is not used. Off: the view moves at the "
                                        "rate below, whatever the display does. Takes effect the next time an "
                                        "autoscroll starts."));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sync), fm_rubber_scroll_sync);
    gtk_widget_set_sensitive(row, !fm_rubber_scroll_sync);
    g_signal_connect(sync, "toggled", G_CALLBACK(on_rubber_sync_toggled), row);
    gtk_widget_set_margin_start(sync, 6); /* same inset as the frame items */
    gtk_widget_set_margin_top(sync, 6);
    gtk_box_pack_start(GTK_BOX(box), sync, FALSE, FALSE, 0);
    gtk_widget_show_all(sync);

    gtk_widget_set_margin_start(row, 6); /* same inset as the frame items */
    gtk_widget_set_margin_top(row, 3);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);
}

/* "[ ] Speed up the autoscroll: [3] times, after [5] seconds" */
extern gboolean fm_rubber_ramp;   /* app-config.c */
extern int fm_rubber_ramp_factor;
extern int fm_rubber_ramp_secs;

static void on_rubber_ramp_toggled(GtkToggleButton* btn, GtkWidget* spins)
{
    fm_rubber_ramp = gtk_toggle_button_get_active(btn);
    gtk_widget_set_sensitive(spins, fm_rubber_ramp);
}

static void on_rubber_ramp_factor_changed(GtkSpinButton* spin, gpointer unused)
{
    fm_rubber_ramp_factor = gtk_spin_button_get_value_as_int(spin);
}

static void on_rubber_ramp_secs_changed(GtkSpinButton* spin, gpointer unused)
{
    fm_rubber_ramp_secs = gtk_spin_button_get_value_as_int(spin);
}

static void init_rubber_ramp_row(GtkBuilder* builder)
{
    GtkWidget *box = find_advanced_box(builder), *row, *check, *spins, *spin;

    if (!box)
    {
        g_warning("pref: no place found for the rubber band speed-up option");
        return;
    }
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    check = gtk_check_button_new_with_mnemonic(_("Speed up the autoscroll:"));
    gtk_widget_set_tooltip_text(check, _("The longer the rubber band scrolls the view without a pause, the "
                                         "faster it gets: after the given time its speed is multiplied."));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(check), fm_rubber_ramp);
    gtk_box_pack_start(GTK_BOX(row), check, FALSE, FALSE, 0);

    spins = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    spin = gtk_spin_button_new_with_range(2, 10, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin), fm_rubber_ramp_factor);
    g_signal_connect(spin, "value-changed", G_CALLBACK(on_rubber_ramp_factor_changed), NULL);
    gtk_box_pack_start(GTK_BOX(spins), spin, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(spins), gtk_label_new(_("times, after")), FALSE, FALSE, 0);
    spin = gtk_spin_button_new_with_range(3, 20, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin), fm_rubber_ramp_secs);
    g_signal_connect(spin, "value-changed", G_CALLBACK(on_rubber_ramp_secs_changed), NULL);
    gtk_box_pack_start(GTK_BOX(spins), spin, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(spins), gtk_label_new(_("seconds")), FALSE, FALSE, 0);
    gtk_widget_set_sensitive(spins, fm_rubber_ramp);
    gtk_box_pack_start(GTK_BOX(row), spins, FALSE, FALSE, 0);

    g_signal_connect(check, "toggled", G_CALLBACK(on_rubber_ramp_toggled), spins);
    gtk_widget_set_margin_start(row, 6); /* same inset as the frame items */
    gtk_widget_set_margin_top(row, 3);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);
}

extern gboolean fm_tame_thumbnailers; /* app-config.c */

static void on_tame_thumbnailers_toggled(GtkToggleButton* btn, gpointer unused)
{
    fm_tame_thumbnailers = gtk_toggle_button_get_active(btn); /* takes effect at once */
}

static void init_tame_thumbnailers_row(GtkBuilder* builder)
{
    GtkWidget *box = find_advanced_box(builder), *check;

    if (!box)
    {
        g_warning("pref: no place found for the thumbnailer option");
        return;
    }
    check = gtk_check_button_new_with_mnemonic(_("Tame thumbnailers during scroll events"));
    gtk_widget_set_tooltip_text(check, _("Start no thumbnailers while the rubber band autoscrolls or a "
                                         "scrollbar is dragged, and do not retry files whose thumbnail "
                                         "failed before."));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(check), fm_tame_thumbnailers);
    g_signal_connect(check, "toggled", G_CALLBACK(on_tame_thumbnailers_toggled), NULL);
    gtk_widget_set_margin_start(check, 6); /* same inset as the frame items */
    gtk_widget_set_margin_top(check, 6);
    gtk_box_pack_start(GTK_BOX(box), check, FALSE, FALSE, 0);
    gtk_widget_show_all(check);
}

/* "Show the size of a selection of up to [1000] files (0: never)" */
extern int fm_sel_size_limit; /* app-config.c */

static void on_sel_size_limit_changed(GtkSpinButton* spin, gpointer unused)
{
    fm_sel_size_limit = gtk_spin_button_get_value_as_int(spin); /* used from the next selection change on */
}

static void init_sel_size_limit_row(GtkBuilder* builder)
{
    GtkWidget *box = find_advanced_box(builder), *row, *label, *spin;

    if (!box)
    {
        g_warning("pref: no place found for the selection size limit option");
        return;
    }
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("Show the size of a selection of up to _N files in the status bar (0: never):"));
    spin = gtk_spin_button_new_with_range(0, 1000000, 100);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), spin);
    gtk_widget_set_tooltip_text(spin, _("The size is added up every time the selection changes, which takes "
                                        "longer the more files are selected. Above this many files only the "
                                        "number of selected items is shown."));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin), fm_sel_size_limit);
    g_signal_connect(spin, "value-changed", G_CALLBACK(on_sel_size_limit_changed), NULL);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), spin, FALSE, FALSE, 0);
    gtk_widget_set_margin_start(row, 6); /* same inset as the frame items */
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);
}

/* "Ask before opening more than [10] selected files with Enter (0: never ask)" */
extern int fm_open_confirm_limit; /* app-config.c */

static void on_open_confirm_limit_changed(GtkSpinButton* spin, gpointer unused)
{
    fm_open_confirm_limit = gtk_spin_button_get_value_as_int(spin); /* used from the next Enter on */
}

static void init_open_confirm_row(GtkBuilder* builder)
{
    GtkWidget *box = find_advanced_box(builder), *row, *label, *spin;

    if (!box)
    {
        g_warning("pref: no place found for the open confirmation option");
        return;
    }
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("Ask before opening more than _N selected files with Enter (0: never ask):"));
    spin = gtk_spin_button_new_with_range(0, 1000000, 1);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), spin);
    gtk_widget_set_tooltip_text(spin, _("Enter opens all selected files, or nothing if the selection also contains "
                                        "a folder. Above this many files a confirmation is asked first, so that "
                                        "a large selection is not opened by accident. A double click opens only "
                                        "the file under the pointer, whatever is selected."));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin), fm_open_confirm_limit);
    g_signal_connect(spin, "value-changed", G_CALLBACK(on_open_confirm_limit_changed), NULL);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), spin, FALSE, FALSE, 0);
    gtk_widget_set_margin_start(row, 6); /* same inset as the frame items */
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);
}

/* "Open .desktop files in the editor instead of running them": right under "don't ask options on
 * launch of executable files" (quick_exec) of the General tab */
extern gboolean fm_edit_desktop_files; /* app-config.c */

static void on_edit_desktop_files_toggled(GtkToggleButton* btn, gpointer unused)
{
    fm_edit_desktop_files = gtk_toggle_button_get_active(btn); /* used from the next open on */
}

static void init_edit_desktop_row(GtkBuilder* builder)
{
    GtkWidget* quick = GTK_WIDGET(gtk_builder_get_object(builder, "quick_exec"));
    GtkWidget *parent = quick ? gtk_widget_get_parent(quick) : NULL, *check;

    if (!parent)
    {
        g_warning("pref: no place found for the .desktop files option");
        return;
    }
    check = gtk_check_button_new_with_mnemonic(_("Open .desktop files with their default application instead of running them"));
    g_object_set_data(G_OBJECT(check), PREF_GEN_CAT_KEY,
                      GINT_TO_POINTER(PREF_GEN_FILE_OPENING + 1));
    gtk_widget_set_tooltip_text(check, _("Off: opening a .desktop file runs the launcher, as libfm does. "
                                         "On: it is opened like any other file, by the application set for "
                                         "application/x-desktop, e.g. a text editor. \"Open With\" always works the latter way."));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(check), fm_edit_desktop_files);
    g_signal_connect(check, "toggled", G_CALLBACK(on_edit_desktop_files_toggled), NULL);
    if (GTK_IS_GRID(parent))
        gtk_grid_insert_next_to(GTK_GRID(parent), quick, GTK_POS_BOTTOM);
    if (GTK_IS_BOX(parent))
    {
        gint pos = 0;

        gtk_container_child_get(GTK_CONTAINER(parent), quick, "position", &pos, NULL);
        gtk_box_pack_start(GTK_BOX(parent), check, FALSE, FALSE, 0);
        gtk_box_reorder_child(GTK_BOX(parent), check, pos + 1);
    }
    else if (GTK_IS_GRID(parent))
        gtk_grid_attach_next_to(GTK_GRID(parent), check, quick, GTK_POS_BOTTOM, 1, 1);
    else
        gtk_container_add(GTK_CONTAINER(parent), check);
    gtk_widget_show(check);
}

/* "[x] Enable fixed new tab locations" and, indented under it,
 * "New tab location: [entry]", then "[ ] Enable alternative location
 * at app opening" and, indented under it, "New default location:
 * [entry]" (General tab, below the other tab options) */
extern gboolean fm_fixed_new_tab; /* app-config.c */
extern char* fm_new_tab_location;
extern gboolean fm_alternative_opening_location;
extern char* fm_opening_location;

static void on_fixed_new_tab_toggled(GtkToggleButton* btn, gpointer sub_row)
{
    fm_fixed_new_tab = gtk_toggle_button_get_active(btn);
    gtk_widget_set_sensitive(GTK_WIDGET(sub_row), fm_fixed_new_tab);
}

static void on_new_tab_location_changed(GtkEntry* entry, gpointer unused)
{
    const char* text = gtk_entry_get_text(entry);
    char* path;

    while (*text == ' ' || *text == '\t')
        text++;
    path = g_strchomp(g_strdup(text));
    g_free(fm_new_tab_location);
    /* empty, or the home folder itself, is stored as no location:
     * the home folder, without a user path in the config */
    fm_new_tab_location = (path[0] && strcmp(path, fm_get_home_dir()) != 0)
        ? path : NULL;
    if (!fm_new_tab_location)
        g_free(path);
}

static void on_alternative_opening_toggled(GtkToggleButton* btn, gpointer sub_row)
{
    fm_alternative_opening_location = gtk_toggle_button_get_active(btn);
    gtk_widget_set_sensitive(GTK_WIDGET(sub_row), fm_alternative_opening_location);
}

static void on_opening_location_changed(GtkEntry* entry, gpointer unused)
{
    const char* text = gtk_entry_get_text(entry);
    char* path;

    (void)unused;
    while (*text == ' ' || *text == '\t')
        text++;
    path = g_strchomp(g_strdup(text));
    g_free(fm_opening_location);
    /* empty, or ~/Downloads itself, is stored as no location:
     * ~/Downloads, without a user path in the config */
    fm_opening_location = (path[0] && strcmp(path, "~/Downloads") != 0)
        ? path : NULL;
    if (!fm_opening_location)
        g_free(path);
}

/* the radio button of pref.ui also covers the alternative location now */
static void init_go_home_on_unmount_label(GtkBuilder* builder)
{
    GtkWidget* radio = GTK_WIDGET(gtk_builder_get_object(builder, "go_home_on_unmount"));

    if (!radio)
        return;
    gtk_button_set_label(GTK_BUTTON(radio), _("Change folder in the tab to _Home Folder or the "
                                              "alt. location specified for app opening"));
    gtk_widget_set_tooltip_text(radio, _("With \"Enable alternative location at app opening\" "
                                         "on, the tab goes to the \"New default location\"; "
                                         "otherwise, or if that folder is not there, to the "
                                         "Home Folder."));
}

static void init_fixed_new_tab_row(GtkBuilder* builder)
{
    GtkWidget* anchor = GTK_WIDGET(gtk_builder_get_object(builder, "change_tab_on_drop"));
    GtkWidget *parent = anchor ? gtk_widget_get_parent(anchor) : NULL;
    GtkWidget *box, *check, *sub, *label, *entry;

    if (!parent)
    {
        g_warning("pref: no place found for the fixed new tab location option");
        return;
    }
    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    g_object_set_data(G_OBJECT(box), PREF_GEN_CAT_KEY,
                      GINT_TO_POINTER(PREF_GEN_ALT_LOCATIONS + 1));
    check = gtk_check_button_new_with_mnemonic(_("Enable _fixed new tab locations"));
    gtk_widget_set_tooltip_text(check, _("On: New Tab (Ctrl+T, the menu and the toolbar button) "
                                         "opens the folder below instead of the current folder. "
                                         "Unmounting or ejecting removable media in the side pane "
                                         "then also moves a view showing it to that folder "
                                         "instead of closing the window; with this off, such a "
                                         "view goes home instead of closing. The alternative "
                                         "location below, when enabled, replaces home here, and "
                                         "comes first if \"Change folder in the tab\" is "
                                         "selected for unmounted media."));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(check), fm_fixed_new_tab);
    gtk_box_pack_start(GTK_BOX(box), check, FALSE, FALSE, 0);

    sub = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new(_("New tab location:"));
    entry = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(entry), 36);
    gtk_entry_set_text(GTK_ENTRY(entry),
                       fm_new_tab_location && fm_new_tab_location[0]
                           ? fm_new_tab_location : fm_get_home_dir());
    gtk_widget_set_tooltip_text(entry, _("Folder a new tab opens in, and where a view showing "
                                         "removable media goes when it is unmounted or ejected "
                                         "in the side pane. Empty, or the home folder itself, "
                                         "means the home folder. A leading ~/ means the home "
                                         "folder too."));
    gtk_widget_set_hexpand(entry, TRUE);
    g_signal_connect(entry, "changed", G_CALLBACK(on_new_tab_location_changed), NULL);
    gtk_box_pack_start(GTK_BOX(sub), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(sub), entry, TRUE, TRUE, 0);
    gtk_widget_set_margin_start(sub, 18); /* under the check box label */
    gtk_widget_set_sensitive(sub, fm_fixed_new_tab);
    gtk_box_pack_start(GTK_BOX(box), sub, FALSE, FALSE, 0);

    g_signal_connect(check, "toggled", G_CALLBACK(on_fixed_new_tab_toggled), sub);

    check = gtk_check_button_new_with_mnemonic(_("Enable _alternative location at app opening"));
    gtk_widget_set_tooltip_text(check, _("On: opening the app with no folder argument from "
                                         "the home folder, as a launcher such as rofi does, opens "
                                         "the folder below instead of the home folder. Started "
                                         "from a terminal in another folder, that folder is "
                                         "opened, and folders given on the command line are "
                                         "still opened as given. The folder below also replaces "
                                         "home for a view leaving unmounted removable media."));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(check), fm_alternative_opening_location);
    gtk_box_pack_start(GTK_BOX(box), check, FALSE, FALSE, 0);

    sub = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new(_("New default location:"));
    entry = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(entry), 36);
    gtk_entry_set_text(GTK_ENTRY(entry),
                       fm_opening_location && fm_opening_location[0]
                           ? fm_opening_location : "~/Downloads");
    gtk_widget_set_tooltip_text(entry, _("Folder the app opens in instead of the home folder "
                                         "when no folder is given and it is started from the "
                                         "home folder. Empty, or ~/Downloads itself, means the "
                                         "Downloads folder in the home folder. A leading ~/ "
                                         "means the home folder too."));
    gtk_widget_set_hexpand(entry, TRUE);
    g_signal_connect(entry, "changed", G_CALLBACK(on_opening_location_changed), NULL);
    gtk_box_pack_start(GTK_BOX(sub), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(sub), entry, TRUE, TRUE, 0);
    gtk_widget_set_margin_start(sub, 18); /* under the check box label */
    gtk_widget_set_sensitive(sub, fm_alternative_opening_location);
    gtk_box_pack_start(GTK_BOX(box), sub, FALSE, FALSE, 0);

    g_signal_connect(check, "toggled", G_CALLBACK(on_alternative_opening_toggled), sub);
    if (GTK_IS_GRID(parent))
        gtk_grid_insert_next_to(GTK_GRID(parent), anchor, GTK_POS_BOTTOM);
    if (GTK_IS_BOX(parent))
    {
        gint pos = 0;

        gtk_container_child_get(GTK_CONTAINER(parent), anchor, "position", &pos, NULL);
        gtk_box_pack_start(GTK_BOX(parent), box, FALSE, FALSE, 0);
        gtk_box_reorder_child(GTK_BOX(parent), box, pos + 1);
    }
    else if (GTK_IS_GRID(parent))
        gtk_grid_attach_next_to(GTK_GRID(parent), box, anchor, GTK_POS_BOTTOM, 1, 1);
    else
        gtk_container_add(GTK_CONTAINER(parent), box);
    gtk_widget_show_all(box);
}

/* classic right-click menu option removed: the custom menu is the default */
extern gboolean fm_classic_context_menu; /* app-config.c — still loaded/saved, always off in the UI */

static void init_classic_context_menu_row(GtkBuilder* builder)
{
    /* no Preferences row any more */
    (void)builder;
}

/* "[ ] Enable staged size calculation beyond the file limit" */
extern gboolean fm_sel_size_staged; /* app-config.c */

static void on_sel_size_staged_toggled(GtkToggleButton* btn, gpointer unused)
{
    fm_sel_size_staged = gtk_toggle_button_get_active(btn); /* used from the next selection change on */
}

static void init_sel_size_staged_row(GtkBuilder* builder)
{
    GtkWidget *box = find_advanced_box(builder), *btn;

    if (!box)
    {
        g_warning("pref: no place found for the staged size calculation option");
        return;
    }
    btn = gtk_check_button_new_with_mnemonic(_("Enable _staged size calculation beyond the file limit"));
    gtk_widget_set_tooltip_text(btn, _("Above the limit the size of the selection is still added up, but "
                                       "only once nothing has happened for a moment (no mouse movement in "
                                       "any window of the program, no keys, no scrolling, no change of the "
                                       "selection). Collecting a big selection cannot be interrupted, so "
                                       "the program is unresponsive while it runs; the status bar says so."));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(btn), fm_sel_size_staged);
    g_signal_connect(btn, "toggled", G_CALLBACK(on_sel_size_staged_toggled), NULL);
    gtk_widget_set_margin_start(btn, 6); /* same inset as the frame items */
    gtk_widget_set_margin_top(btn, 3);
    gtk_box_pack_start(GTK_BOX(box), btn, FALSE, FALSE, 0);
    gtk_widget_show_all(btn);
}


/* ---- Advanced tab subcategories, see categorize-advanced.py ---- */

/* whether a label under @w, a button's label included, starts
 * with @prefix */
static gboolean pref_widget_has_label(GtkWidget* w, const char* prefix)
{
    GList *kids, *l;
    gboolean found = FALSE;
    const char* text;

    if (!w)
        return FALSE;
    if (GTK_IS_LABEL(w))
    {
        text = gtk_label_get_text(GTK_LABEL(w));
        return text && g_str_has_prefix(text, prefix);
    }
    if (GTK_IS_FRAME(w)
        && pref_widget_has_label(gtk_frame_get_label_widget(GTK_FRAME(w)),
                                 prefix))
        return TRUE;
    if (!GTK_IS_CONTAINER(w))
        return FALSE;
    kids = gtk_container_get_children(GTK_CONTAINER(w));
    for (l = kids; l && !found; l = l->next)
        found = pref_widget_has_label(GTK_WIDGET(l->data), prefix);
    g_list_free(kids);
    return found;
}

/* the row among the direct children of @box whose label starts
 * with @prefix; @skip and whole sections are not rows */
static GtkWidget* pref_find_advanced_row(GtkWidget* box, GtkWidget* skip,
                                         const char* prefix)
{
    GList *kids, *l;
    GtkWidget* found = NULL;

    if (!box || !GTK_IS_CONTAINER(box))
        return NULL;
    kids = gtk_container_get_children(GTK_CONTAINER(box));
    for (l = kids; l && !found; l = l->next)
    {
        GtkWidget* child = GTK_WIDGET(l->data);
        GtkWidget* section = pref_descend_wrappers(child);

        if (child != skip
            && !(section && pref_is_section(section))
            && pref_widget_has_label(child, prefix))
            found = child;
    }
    g_list_free(kids);
    return found;
}

/* Move the Advanced row labelled @prefix into @content, at
 * @inset in from the content box: 0 for an item, 18 for a child
 * row, so with the section and content insets an item sits 6 px
 * in from the edge of the page and a child row 18 px further,
 * as they did before. The rows built in this file are direct
 * children of the Advanced box, next to the sections; if one is
 * in the Other Options content instead, it is found there. */
static void pref_move_advanced_row(GtkWidget* box, GtkWidget* other_section,
                                   GtkWidget* other_content,
                                   const char* prefix, GtkWidget* content,
                                   int inset)
{
    GtkWidget* row = pref_find_advanced_row(box, other_section, prefix);

    if (!row && other_content && other_content != box)
        row = pref_find_advanced_row(other_content, NULL, prefix);
    if (!row)
    {
        g_warning("pref: Advanced row not found, left where it is: %s",
                  prefix);
        return;
    }
    gtk_widget_set_margin_start(row, inset);
    pref_move_widget(row, content);
}

/* one Advanced section in place, without recursing into the
 * boxes among its items: the Home Folder path box under Other
 * Options has a label first and is an item, not a subcategory,
 * so its label must not become a heading */
static void pref_restyle_advanced_section(GtkWidget* section)
{
    GtkWidget *heading, *content;

    section = pref_descend_wrappers(section);
    if (!section)
        return;
    heading = pref_section_heading(section);
    if (!heading)
        return;
    pref_style_heading_keep_text(heading);
    content = pref_section_content(section, heading);
    if (!content || !GTK_IS_CONTAINER(content))
        return;
    pref_indent_section(section, content, heading);
    pref_set_item_insets(content, content == section ? heading : NULL,
                         content == section ? PREF_CAT_ITEM_INSET : 0);
}

/* ---- User Commands, its own section at the very bottom of Advanced ---- */

static void on_user_cmd_toggled(GtkToggleButton* btn, GtkWidget** entries)
{
    int i = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(btn), "fm-user-cmd"));
    gboolean on = gtk_toggle_button_get_active(btn);

    fm_user_commands_get()[i].enabled = on;
    fm_user_commands_changed();
    fm_main_win_user_commands_changed();
    gtk_widget_set_sensitive(entries[0], on);
    gtk_widget_set_sensitive(entries[1], on);
}

static void on_user_cmd_text_changed(GtkEntry* entry, gpointer field)
{
    int i = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(entry), "fm-user-cmd"));
    FmUserCommand* cmd = &fm_user_commands_get()[i];
    char** dest = GPOINTER_TO_INT(field) ? &cmd->command : &cmd->name;

    g_free(*dest);
    *dest = g_strdup(gtk_entry_get_text(entry));
    fm_user_commands_changed();
    fm_main_win_user_commands_changed();
}

static void on_user_cmds_destroy(GtkWidget* w, gpointer unused)
{
    fm_user_commands_flush();
}

static void init_user_commands_section(GtkBuilder* builder)
{
    /* name and command, shown greyed in the empty fields */
    static const char* const examples[FM_USER_CMDS][2] = {
        { N_("Make file executable"), "chmod +x %f" },
        { N_("Open in GIMP"), "gimp %f" },
        { N_("Send with Localsend flatpak"), "flatpak run org.localsend.localsend_app %f" },
        { N_("Run my script on file(s)"), "~/scripts/test.sh %f" },
        { N_("Open in VSCode"), "code %folder" },
        { N_("Git pull"), "git -C %folder pull" },
        { N_("Save file list"), "ls -l %folder > \"%folder/list.txt\"" },
        { N_("Back up f."), "~/scripts/backup.sh %folder" }
    };
    GtkWidget* box = find_advanced_box(builder);
    GtkWidget* terminal = pref_builder_widget(builder, "terminal");
    GtkWidget *section, *content, *note, *grid;
    FmUserCommand* cmds;
    int i, j;

    if (!box || !GTK_IS_BOX(box) || !terminal || !pref_widget_contains(box, terminal))
    {
        g_warning("pref: no place found for the User Commands section");
        return;
    }

    section = pref_new_category_section(N_("User Commands"), &content);

    note = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(note),
        _("<span foreground=\"#F5A65B\">Checked entries with a command appear in the Tools "
          "menu, and by name in the right click menu: those for selected files when "
          "something is selected, those for the current folder when nothing is.\n"
          "%f: the selected files and folders, as full paths (several are passed one after "
          "the other: test.sh %f runs test.sh file1 file2 file3).\n"
          "%folder: the current folder.\n"
          "Names with spaces are handled for you. Commands run with /bin/sh in the current "
          "folder, without a terminal window. A script that is not in PATH needs its path, "
          "such as ~/scripts/test.sh or ./test.sh.</span>"));
    gtk_label_set_line_wrap(GTK_LABEL(note), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(note), 60);
#if GTK_CHECK_VERSION(3, 16, 0)
    gtk_label_set_xalign(GTK_LABEL(note), 0.0);
#endif
    gtk_box_pack_start(GTK_BOX(content), note, FALSE, FALSE, 3);

    /* three lines per command: the check box, then the name at
     * half width indented 18, then the command at full width
     * indented twice that, so the name is half as wide as the
     * command. Two homogeneous columns: the name takes one of
     * them, the check box and the command take both, and with
     * no column spacing the indents make the halves exact. */
    grid = gtk_grid_new();
    gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 3);
    cmds = fm_user_commands_get();
    for (i = 0; i < FM_USER_CMDS; i++)
    {
        const char* format = i < FM_USER_CMDS_PER_KIND
                ? _("Command for selected file %d:")
                : _("Command for active folder %d:");
        char* label = g_strdup_printf(format,
                                      i % FM_USER_CMDS_PER_KIND + 1);
        GtkWidget* check = gtk_check_button_new_with_label(label);
        GtkWidget** entries = g_new(GtkWidget*, 2);

        g_free(label);
        g_object_set_data(G_OBJECT(check), "fm-user-cmd", GINT_TO_POINTER(i));
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(check), cmds[i].enabled);
        gtk_widget_set_halign(check, GTK_ALIGN_START);
        gtk_grid_attach(GTK_GRID(grid), check, 0, 3 * i, 2, 1);
        for (j = 0; j < 2; j++) /* 0: name, 1: command */
        {
            const char* example = j ? examples[i][1] : _(examples[i][0]);

            entries[j] = gtk_entry_new();
            g_object_set_data(G_OBJECT(entries[j]), "fm-user-cmd", GINT_TO_POINTER(i));
            gtk_entry_set_placeholder_text(GTK_ENTRY(entries[j]), example);
            gtk_entry_set_width_chars(GTK_ENTRY(entries[j]), j ? 30 : 14);
            gtk_entry_set_text(GTK_ENTRY(entries[j]), j ? cmds[i].command : cmds[i].name);
            gtk_widget_set_tooltip_text(entries[j], j ? _("Command") : _("Name shown in the menus"));
            gtk_widget_set_hexpand(entries[j], TRUE);
            gtk_widget_set_margin_start(entries[j], j ? 36 : 18);
            if (j) /* twice the inset, else pref_compact() caps it at 18 */
                gtk_style_context_add_class(gtk_widget_get_style_context(entries[j]),
                                            "fm-pref-child-of-child");
            gtk_widget_set_sensitive(entries[j], cmds[i].enabled);
            g_signal_connect(entries[j], "changed", G_CALLBACK(on_user_cmd_text_changed),
                             GINT_TO_POINTER(j));
            gtk_grid_attach(GTK_GRID(grid), entries[j], 0, 3 * i + 1 + j, j ? 2 : 1, 1);
        }
        g_signal_connect_data(check, "toggled", G_CALLBACK(on_user_cmd_toggled), entries,
                              (GClosureNotify)g_free, 0);
    }
    gtk_box_pack_start(GTK_BOX(content), grid, FALSE, FALSE, 0);
    g_signal_connect(section, "destroy", G_CALLBACK(on_user_cmds_destroy), NULL);

    /* packed last, and this runs after every other Advanced row
     * is made, so the section is at the very bottom of the tab,
     * below Other Options: pref_categorize_advanced() only
     * inserts its sections higher up, where Other Options was */
    gtk_box_pack_start(GTK_BOX(box), section, FALSE, FALSE, 0);
    gtk_widget_show_all(section);
}

/* Other Options split into Animations, Flickering Mitigations,
 * Drag and Drop, Rubber Band Autoscroll and Selection Size,
 * with the rest staying in Other Options, in that order, and
 * User Commands below them all at the very bottom. Programs
 * and Templates above are restyled like
 * the other tabs, so every Advanced heading has the header
 * color and the same inset, and the items line up under them. */
static void pref_categorize_advanced(GtkBuilder* builder)
{
    static const char* const titles[] = {
        N_("Animations, Flickering Mitigations"), N_("Drag and Drop"),
        N_("Rubber Band Autoscroll"), N_("Selection Size")
    };
    GtkWidget* box = find_advanced_box(builder);
    GtkWidget* force = pref_builder_widget(builder, "force_startup_notify");
    GtkWidget* defer = pref_builder_widget(builder, "defer_content_test");
    GtkWidget* home = pref_builder_widget(builder, "home_path_vbox");
    GtkWidget *other_section, *other_heading, *other_content, *w;
    GtkWidget* content[4];
    GList *kids, *l;
    int pos = 0, i;

    if (!box || !force || !GTK_IS_BOX(box)
        || !pref_widget_contains(box, force))
    {
        g_warning("pref: unexpected layout, Advanced tab left as it is");
        return;
    }
    /* the Other Options section: the direct child of the
     * Advanced box that holds the startup notify check */
    other_section = force;
    while (gtk_widget_get_parent(other_section)
           && gtk_widget_get_parent(other_section) != box)
        other_section = gtk_widget_get_parent(other_section);
    w = gtk_widget_get_parent(other_section) == box
        ? pref_descend_wrappers(other_section) : NULL;
    other_heading = w ? pref_section_heading(w) : NULL;
    other_content = other_heading
        ? pref_section_content(w, other_heading) : NULL;
    if (!other_heading || !other_content || !GTK_IS_BOX(other_content))
    {
        g_warning("pref: unexpected layout, Advanced tab left as it is");
        return;
    }

    /* the new categories where Other Options was, pushing it
     * below them */
    gtk_container_child_get(GTK_CONTAINER(box), other_section,
                            "position", &pos, NULL);
    for (i = 0; i < 4; i++)
    {
        GtkWidget* section = pref_new_category_section(titles[i],
                                                       &content[i]);

        gtk_box_pack_start(GTK_BOX(box), section, FALSE, FALSE, 0);
        gtk_box_reorder_child(GTK_BOX(box), section, pos + i);
    }

    pref_move_advanced_row(box, other_section, other_content,
            "Startup flicker mitigating animation", content[0], 0);
    pref_move_advanced_row(box, other_section, other_content,
            "Folder change animation", content[0], 0);

    pref_move_advanced_row(box, other_section, other_content,
            "Refresh the file view after a drag and drop", content[1], 0);
    pref_move_advanced_row(box, other_section, other_content,
            "Make a new view instead of a light refresh", content[1], 18);
    pref_move_advanced_row(box, other_section, other_content,
            "Finish a drop that was not accepted", content[1], 0);

    pref_move_advanced_row(box, other_section, other_content,
            "Rubber band autoscroll speed", content[2], 0);
    pref_move_advanced_row(box, other_section, other_content,
            "Speed up the autoscroll", content[2], 0);
    pref_move_advanced_row(box, other_section, other_content,
            "Sync rubber band autoscroll to the screen refresh",
            content[2], 0);
    pref_move_advanced_row(box, other_section, other_content,
            "View refresh rate for rubber band autoscroll", content[2], 0);
    pref_move_advanced_row(box, other_section, other_content,
            "Tame thumbnailers during scroll events", content[2], 0);

    pref_move_advanced_row(box, other_section, other_content,
            "Show the size of a selection of up to", content[3], 0);
    pref_move_advanced_row(box, other_section, other_content,
            "Enable staged size calculation beyond the file limit",
            content[3], 0);

    /* Other Options keeps the rest, in list order; the Home
     * Folder path box was not in the list and stays after the
     * two original checks, as in the original */
    if (defer && gtk_widget_get_parent(defer) == other_content)
    {
        gtk_widget_set_margin_start(defer, 0);
        pref_move_widget(defer, other_content);
    }
    if (gtk_widget_get_parent(force) == other_content)
    {
        gtk_widget_set_margin_start(force, 0);
        pref_move_widget(force, other_content);
    }
    if (home && gtk_widget_get_parent(home) == other_content)
    {
        gtk_widget_set_margin_start(home, 0);
        pref_move_widget(home, other_content);
    }
    pref_move_advanced_row(box, other_section, other_content,
            "Ctrl+F opens Catfish", other_content, 0);
    pref_move_advanced_row(box, other_section, other_content,
            "Ask before opening more than", other_content, 0);

    /* every top level item of the page gets the same inset, as
     * on the other tabs, and every section among them the
     * header color and its items one inset further in */
    kids = gtk_container_get_children(GTK_CONTAINER(box));
    for (l = kids; l; l = l->next)
    {
        GtkWidget* child = GTK_WIDGET(l->data);
        GtkWidget* section = pref_descend_wrappers(child);

        gtk_widget_set_margin_start(child, PREF_CAT_HEADING_INSET);
        gtk_widget_set_margin_top(child, 8);
        gtk_style_context_add_class(
                gtk_widget_get_style_context(child), "fm-pref-top");
        if (section && pref_is_section(section))
        {
            if (section != child)
                gtk_widget_set_margin_start(section, 0);
            pref_restyle_advanced_section(section);
        }
    }
    g_list_free(kids);

    w = gtk_widget_get_toplevel(box);
    g_signal_connect(w, "style-updated",
                     G_CALLBACK(pref_update_heading_color), NULL);
    pref_update_heading_color(w);
}

/* ---- status bar font / height and the icon sizes of the S/M/L/H buttons ---- */

/* system font at 9 pt: what the status bar uses while no font is set */
static char* status_font_default_name(void)
{
    char* def = NULL;
    PangoFontDescription* desc;

    g_object_get(gtk_settings_get_default(), "gtk-font-name", &def, NULL);
    if (!def)
        return NULL;
    desc = pango_font_description_from_string(def);
    g_free(def);
    pango_font_description_set_size(desc, 9 * PANGO_SCALE);
    def = pango_font_description_to_string(desc);
    pango_font_description_free(desc);
    return def;
}

static void on_status_font_set(GtkFontButton* btn, GtkWidget* reset_btn)
{
    char* font = gtk_font_chooser_get_font(GTK_FONT_CHOOSER(btn));

    g_free(fm_statusbar_font);
    fm_statusbar_font = (font && *font) ? g_strdup(font) : NULL;
    g_free(font);
    gtk_widget_set_sensitive(reset_btn, g_strcmp0(fm_statusbar_font, fm_default_statusbar_font) != 0);
    fm_config_emit_changed(fm_config, "statusbar_style");
}

static void on_status_font_reset(GtkButton* reset_btn, GtkFontButton* btn)
{
    g_free(fm_statusbar_font);
    fm_statusbar_font = g_strdup(fm_default_statusbar_font);
    g_signal_handlers_block_by_func(btn, on_status_font_set, reset_btn);
    gtk_font_chooser_set_font(GTK_FONT_CHOOSER(btn), fm_default_statusbar_font);
    g_signal_handlers_unblock_by_func(btn, on_status_font_set, reset_btn);
    gtk_widget_set_sensitive(GTK_WIDGET(reset_btn), FALSE);
    fm_config_emit_changed(fm_config, "statusbar_style");
}

static void on_status_height_set(GtkSpinButton* spin, gpointer unused)
{
    fm_statusbar_height = gtk_spin_button_get_value_as_int(spin);
    fm_config_emit_changed(fm_config, "statusbar_style");
}

/* menu titles: the theme's font as long as none is chosen */
static char* menu_font_default_name(void)
{
    char* def = NULL;

    g_object_get(gtk_settings_get_default(), "gtk-font-name", &def, NULL);
    return def;
}

static void on_menu_font_set(GtkFontButton* btn, GtkWidget* reset_btn)
{
    char* font = gtk_font_chooser_get_font(GTK_FONT_CHOOSER(btn));

    g_free(fm_menubar_font);
    fm_menubar_font = (font && *font) ? g_strdup(font) : NULL;
    g_free(font);
    gtk_widget_set_sensitive(reset_btn, g_strcmp0(fm_menubar_font, fm_default_menubar_font) != 0);
    fm_config_emit_changed(fm_config, "menubar_style");
}

static void on_menu_font_reset(GtkButton* reset_btn, GtkFontButton* btn)
{
    g_free(fm_menubar_font);
    fm_menubar_font = g_strdup(fm_default_menubar_font);
    g_signal_handlers_block_by_func(btn, on_menu_font_set, reset_btn);
    gtk_font_chooser_set_font(GTK_FONT_CHOOSER(btn), fm_default_menubar_font);
    g_signal_handlers_unblock_by_func(btn, on_menu_font_set, reset_btn);
    gtk_widget_set_sensitive(GTK_WIDGET(reset_btn), FALSE);
    fm_config_emit_changed(fm_config, "menubar_style");
}

/* location bar font: the theme's while none is chosen */
static void on_location_font_set(GtkFontButton* btn, GtkWidget* reset_btn)
{
    char* font = gtk_font_chooser_get_font(GTK_FONT_CHOOSER(btn));

    g_free(fm_location_font);
    fm_location_font = (font && *font) ? g_strdup(font) : NULL;
    g_free(font);
    gtk_widget_set_sensitive(reset_btn, g_strcmp0(fm_location_font, fm_default_location_font) != 0);
    fm_config_emit_changed(fm_config, "toolbar_style");
}

static void on_location_font_reset(GtkButton* reset_btn, GtkFontButton* btn)
{
    g_free(fm_location_font);
    fm_location_font = g_strdup(fm_default_location_font);
    g_signal_handlers_block_by_func(btn, on_location_font_set, reset_btn);
    gtk_font_chooser_set_font(GTK_FONT_CHOOSER(btn), fm_default_location_font);
    g_signal_handlers_unblock_by_func(btn, on_location_font_set, reset_btn);
    gtk_widget_set_sensitive(GTK_WIDGET(reset_btn), FALSE);
    fm_config_emit_changed(fm_config, "toolbar_style");
}

/* tab labels: the theme's font while none is chosen */
static void on_tabs_font_set(GtkFontButton* btn, GtkWidget* reset_btn)
{
    char* font = gtk_font_chooser_get_font(GTK_FONT_CHOOSER(btn));

    g_free(fm_tabs_font);
    fm_tabs_font = (font && *font) ? g_strdup(font) : NULL;
    g_free(font);
    gtk_widget_set_sensitive(reset_btn, g_strcmp0(fm_tabs_font, fm_default_tab_font) != 0);
    fm_config_emit_changed(fm_config, "tabs_style");
}

static void on_tabs_font_reset(GtkButton* reset_btn, GtkFontButton* btn)
{
    g_free(fm_tabs_font);
    fm_tabs_font = g_strdup(fm_default_tab_font);
    g_signal_handlers_block_by_func(btn, on_tabs_font_set, reset_btn);
    gtk_font_chooser_set_font(GTK_FONT_CHOOSER(btn), fm_default_tab_font);
    g_signal_handlers_unblock_by_func(btn, on_tabs_font_set, reset_btn);
    gtk_widget_set_sensitive(GTK_WIDGET(reset_btn), FALSE);
    fm_config_emit_changed(fm_config, "tabs_style");
}

/* right click menu of the file view: the theme's font while none is chosen */
/* what the menu uses while no font is chosen: the system font, at the default size of this menu */
static char* ctxmenu_default_font_name(void)
{
    char* sys = menu_font_default_name();
    PangoFontDescription* d = sys ? pango_font_description_from_string(sys) : NULL;
    char* res = NULL;

    if (d)
    {
        pango_font_description_set_size(d, fm_ctxmenu_default_pt * PANGO_SCALE);
        res = pango_font_description_to_string(d);
        pango_font_description_free(d);
    }
    g_free(sys);
    return res;
}

static void on_ctxmenu_font_set(GtkFontButton* btn, GtkWidget* reset_btn)
{
    char* font = gtk_font_chooser_get_font(GTK_FONT_CHOOSER(btn));

    g_free(fm_ctxmenu_font);
    fm_ctxmenu_font = (font && *font) ? g_strdup(font) : NULL;
    g_free(font);
    gtk_widget_set_sensitive(reset_btn, g_strcmp0(fm_ctxmenu_font, fm_default_ctxmenu_font) != 0);
    fm_config_emit_changed(fm_config, "ctxmenu_style");
}

static void on_ctxmenu_font_reset(GtkButton* reset_btn, GtkFontButton* btn)
{
    g_free(fm_ctxmenu_font);
    fm_ctxmenu_font = g_strdup(fm_default_ctxmenu_font);
    g_signal_handlers_block_by_func(btn, on_ctxmenu_font_set, reset_btn);
    gtk_font_chooser_set_font(GTK_FONT_CHOOSER(btn), fm_default_ctxmenu_font);
    g_signal_handlers_unblock_by_func(btn, on_ctxmenu_font_set, reset_btn);
    gtk_widget_set_sensitive(GTK_WIDGET(reset_btn), FALSE);
    fm_config_emit_changed(fm_config, "ctxmenu_style");
}

/* the hover popup (the tooltip): its font and the room around its text */
static void on_hover_popup_font_set(GtkFontButton* btn, GtkWidget* reset_btn)
{
    char* font = gtk_font_chooser_get_font(GTK_FONT_CHOOSER(btn));

    g_free(fm_hover_popup_font);
    fm_hover_popup_font = (font && *font) ? g_strdup(font) : NULL;
    g_free(font);
    gtk_widget_set_sensitive(reset_btn, g_strcmp0(fm_hover_popup_font, fm_default_hover_popup_font) != 0);
    pcmanfm_apply_hover_popup();
}

static void on_hover_popup_font_reset(GtkButton* reset_btn, GtkFontButton* btn)
{
    g_free(fm_hover_popup_font);
    fm_hover_popup_font = g_strdup(fm_default_hover_popup_font);
    g_signal_handlers_block_by_func(btn, on_hover_popup_font_set, reset_btn);
    gtk_font_chooser_set_font(GTK_FONT_CHOOSER(btn), fm_default_hover_popup_font);
    g_signal_handlers_unblock_by_func(btn, on_hover_popup_font_set, reset_btn);
    gtk_widget_set_sensitive(GTK_WIDGET(reset_btn), FALSE);
    pcmanfm_apply_hover_popup();
}

/* room around the hover popup text: the spin button carries the variable */
static void on_hover_popup_pad_set(GtkSpinButton* spin, gint* pad)
{
    *pad = gtk_spin_button_get_value_as_int(spin);
    pcmanfm_apply_hover_popup();
}

/* the space between the entries of the popup menus: the menus of the menu bar and the right click menu */
static void on_menu_item_gap_set(GtkSpinButton* spin, gpointer unused)
{
    fm_menu_item_gap = gtk_spin_button_get_value_as_int(spin);
    fm_config_emit_changed(fm_config, "menubar_style");
    fm_config_emit_changed(fm_config, "ctxmenu_style");
}

/* room around the menu bar titles: the spin button carries the variable */
static void on_menubar_pad_set(GtkSpinButton* spin, gint* pad)
{
    *pad = gtk_spin_button_get_value_as_int(spin);
    fm_config_emit_changed(fm_config, "menubar_style");
}

/* width of the color strips in View > Marks */
static void on_mark_strip_width_set(GtkSpinButton* spin, gpointer unused)
{
    fm_mark_strip_width = gtk_spin_button_get_value_as_int(spin);
}

static void on_tab_height_set(GtkSpinButton* spin, gpointer unused)
{
    fm_tab_height = gtk_spin_button_get_value_as_int(spin);
    fm_config_emit_changed(fm_config, "tabs_style");
}

/* side padding of the tab handles: the spin button carries the variable */
static void on_tab_pad_set(GtkSpinButton* spin, gint* pad)
{
    *pad = gtk_spin_button_get_value_as_int(spin);
    fm_config_emit_changed(fm_config, "tabs_style");
}

static void on_toolbar_icon_size_set(GtkSpinButton* spin, gpointer unused)
{
    fm_toolbar_icon_size = gtk_spin_button_get_value_as_int(spin);
    fm_config_emit_changed(fm_config, "toolbar_style");
}

/* the text offsets of the location bar and of the S/M/L/H buttons: pixels
 * pushed down, negative up; the spin button carries the variable */
static void on_toolbar_text_offset_set(GtkSpinButton* spin, gint* offset)
{
    *offset = gtk_spin_button_get_value_as_int(spin);
    fm_config_emit_changed(fm_config, "toolbar_style");
}

extern void fm_main_win_set_zoom_level_size(int level, int new_size); /* main-win.c */

/* sets the size of the level and updates the views that show it, right away */
static void on_zoom_size_set(GtkSpinButton* spin, gpointer idx)
{
    fm_main_win_set_zoom_level_size(GPOINTER_TO_INT(idx), gtk_spin_button_get_value_as_int(spin));
}

static void on_view_gap_set(GtkSpinButton* btn, gint* gap)
{
    *gap = gtk_spin_button_get_value_as_int(btn);
    fm_config_emit_changed(fm_config, "view_gap"); /* tab pages re-space their views */
}

static void on_video_labels_toggled(GtkToggleButton* btn, GtkWidget* max_row)
{
    fm_video_labels = gtk_toggle_button_get_active(btn);
    gtk_widget_set_sensitive(max_row, fm_video_labels);
    fm_config_emit_changed(fm_config, "view_gap"); /* tab pages redraw their views */
}

static void on_video_labels_max_set(GtkSpinButton* btn, gpointer unused)
{
    fm_video_labels_max = gtk_spin_button_get_value_as_int(btn);
    fm_config_emit_changed(fm_config, "view_gap");
}

static void on_square_icons_toggled(GtkToggleButton* btn, GtkWidget* color_row)
{
    fm_square_icons = gtk_toggle_button_get_active(btn);
    gtk_widget_set_sensitive(color_row, fm_square_icons);
    fm_config_emit_changed(fm_config, "view_gap"); /* tab pages redraw their views */
}

static void on_icon_label_bg_toggled(GtkToggleButton* btn, GtkWidget* rows)
{
    fm_icon_label_bg = gtk_toggle_button_get_active(btn);
    gtk_widget_set_sensitive(rows, fm_icon_label_bg);
    fm_config_emit_changed(fm_config, "view_gap"); /* tab pages redraw their views */
}

static void on_icon_label_bg_ext_set(GtkSpinButton* btn, gint* ext)
{
    *ext = gtk_spin_button_get_value_as_int(btn);
    fm_config_emit_changed(fm_config, "view_gap"); /* tab pages redraw their views */
}

/* one side of the label background extension grid: label at (col, row),
 * its spin button next to it */
static void add_label_bg_ext_spin(GtkWidget* grid, int col, int row,
                                  const char* text, gint* ext)
{
    GtkWidget* label = gtk_label_new(text);
    GtkWidget* btn = gtk_spin_button_new_with_range(-10, 50, 1);

    gtk_entry_set_width_chars(GTK_ENTRY(btn), 3);
    gtk_widget_set_tooltip_text(btn, _("How far the label background extends past the "
                                        "label hitbox on this side; negative shrinks it"));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(btn), *ext);
    g_signal_connect(btn, "value-changed", G_CALLBACK(on_icon_label_bg_ext_set), ext);
    gtk_widget_set_halign(label, GTK_ALIGN_END);
    gtk_grid_attach(GTK_GRID(grid), label, col, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), btn, col + 1, row, 1, 1);
}

static void on_square_bg_color_set(GtkColorButton* btn, GtkWidget* reset_btn)
{
    GdkRGBA c;

    gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(btn), &c);
    fm_square_bg_rgb = (((guint)(c.red * 255.0 + 0.5) & 0xff) << 16)
                     | (((guint)(c.green * 255.0 + 0.5) & 0xff) << 8)
                     |  ((guint)(c.blue * 255.0 + 0.5) & 0xff);
    gtk_widget_set_sensitive(reset_btn, fm_square_bg_rgb != fm_square_bg_default_rgb);
    fm_config_emit_changed(fm_config, "view_gap"); /* tab pages redraw their views */
}

static void on_square_bg_color_reset(GtkButton* reset_btn, GtkColorButton* btn)
{
    GdkRGBA c;

    fm_square_bg_rgb = fm_square_bg_default_rgb;
    c.red = ((fm_square_bg_default_rgb >> 16) & 0xff) / 255.0;
    c.green = ((fm_square_bg_default_rgb >> 8) & 0xff) / 255.0;
    c.blue = (fm_square_bg_default_rgb & 0xff) / 255.0;
    c.alpha = 1.0;
    g_signal_handlers_block_by_func(btn, on_square_bg_color_set, reset_btn);
    gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(btn), &c);
    g_signal_handlers_unblock_by_func(btn, on_square_bg_color_set, reset_btn);
    gtk_widget_set_sensitive(GTK_WIDGET(reset_btn), FALSE);
    fm_config_emit_changed(fm_config, "view_gap"); /* tab pages redraw their views */
}

static void on_icon_label_bg_color_set(GtkColorButton* btn, GtkWidget* reset_btn)
{
    GdkRGBA c;

    gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(btn), &c);
    fm_icon_label_bg_rgb = (((guint)(c.red * 255.0 + 0.5) & 0xff) << 16)
                         | (((guint)(c.green * 255.0 + 0.5) & 0xff) << 8)
                         |  ((guint)(c.blue * 255.0 + 0.5) & 0xff);
    gtk_widget_set_sensitive(reset_btn, fm_icon_label_bg_rgb != fm_icon_label_bg_default_rgb);
    fm_config_emit_changed(fm_config, "view_gap"); /* tab pages redraw their views */
}

static void on_icon_label_bg_color_reset(GtkButton* reset_btn, GtkColorButton* btn)
{
    GdkRGBA c;

    fm_icon_label_bg_rgb = fm_icon_label_bg_default_rgb;
    c.red = ((fm_icon_label_bg_default_rgb >> 16) & 0xff) / 255.0;
    c.green = ((fm_icon_label_bg_default_rgb >> 8) & 0xff) / 255.0;
    c.blue = (fm_icon_label_bg_default_rgb & 0xff) / 255.0;
    c.alpha = 1.0;
    g_signal_handlers_block_by_func(btn, on_icon_label_bg_color_set, reset_btn);
    gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(btn), &c);
    g_signal_handlers_unblock_by_func(btn, on_icon_label_bg_color_set, reset_btn);
    gtk_widget_set_sensitive(GTK_WIDGET(reset_btn), FALSE);
    fm_config_emit_changed(fm_config, "view_gap"); /* tab pages redraw their views */
}

/* "Automatic background color": while it is on, the color row below it is
 * insensitive, its button shows the color taken from the theme, and the
 * delta row under the checkbox is sensitive. The color chosen by hand is
 * kept for when it is switched off again. */
static void auto_bg_show(GtkWidget* check)
{
    GtkColorButton* btn = g_object_get_data(G_OBJECT(check), "fm-button");
    gboolean label = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(check), "fm-label"));
    gboolean on = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(check));
    guint rgb = on ? fm_icon_auto_preview_rgb(label)
                   : label ? fm_icon_label_bg_rgb : fm_square_bg_rgb;
    GdkRGBA c;

    c.red = ((rgb >> 16) & 0xff) / 255.0;
    c.green = ((rgb >> 8) & 0xff) / 255.0;
    c.blue = (rgb & 0xff) / 255.0;
    c.alpha = 1.0;
    gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(btn), &c); /* no "color-set" */
    gtk_widget_set_sensitive(g_object_get_data(G_OBJECT(check), "fm-row"), !on);
    gtk_widget_set_sensitive(g_object_get_data(G_OBJECT(check), "fm-delta-row"), on);
}

static void on_auto_bg_toggled(GtkToggleButton* check, gboolean* flag)
{
    *flag = gtk_toggle_button_get_active(check);
    auto_bg_show(GTK_WIDGET(check));
    fm_config_emit_changed(fm_config, "view_gap"); /* tab pages redraw their views */
}

static void on_auto_bg_theme_changed(GtkWidget* btn, GtkWidget* check)
{
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(check)))
        auto_bg_show(check);
}

/* the delta spin button under the checkbox: @check carries the delta
 * variable, so the color button preview can be refreshed with it */
static void on_auto_bg_delta_set(GtkSpinButton* spin, GtkWidget* check)
{
    gint* delta = g_object_get_data(G_OBJECT(check), "fm-delta");

    *delta = gtk_spin_button_get_value_as_int(spin);
    auto_bg_show(check); /* the color button shows the new automatic color */
    fm_config_emit_changed(fm_config, "view_gap"); /* tab pages redraw their views */
}

/* packs the checkbox and its delta row into @box; @row holds the color
 * @btn it overrides, @delta is the shift from the theme background */
static void add_auto_bg_check(GtkWidget* box, GtkWidget* row, GtkWidget* btn,
                              gboolean* flag, gint* delta, gboolean label)
{
    GtkWidget* check = gtk_check_button_new_with_label(_("Automatic background color"));
    GtkWidget* delta_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget* delta_label = gtk_label_new(_("Background color delta:"));
    GtkWidget* spin = gtk_spin_button_new_with_range(-50, 50, 1);

    gtk_widget_set_tooltip_text(check, label
            ? _("Taken from the theme background, shifted by the delta below "
                "(the other way on black)")
            : _("Taken from the theme background, shifted by the delta below "
                "(the other way on white)"));
    gtk_entry_set_width_chars(GTK_ENTRY(spin), 3);
    gtk_widget_set_tooltip_text(spin, _("Levels added to the theme background color: "
                                        "positive is lighter, negative is darker"));
    g_object_set_data(G_OBJECT(check), "fm-row", row);
    g_object_set_data(G_OBJECT(check), "fm-button", btn);
    g_object_set_data(G_OBJECT(check), "fm-label", GINT_TO_POINTER(label));
    g_object_set_data(G_OBJECT(check), "fm-delta", delta);
    g_object_set_data(G_OBJECT(check), "fm-delta-row", delta_row);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(check), *flag);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin), *delta);
    auto_bg_show(check);
    g_signal_connect(check, "toggled", G_CALLBACK(on_auto_bg_toggled), flag);
    g_signal_connect(spin, "value-changed", G_CALLBACK(on_auto_bg_delta_set), check);
    g_signal_connect_object(btn, "style-updated", G_CALLBACK(on_auto_bg_theme_changed), check, 0);
    gtk_box_pack_start(GTK_BOX(delta_row), delta_label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(delta_row), spin, FALSE, FALSE, 0);
    gtk_widget_set_margin_start(delta_row, 18); /* a sub-setting of the checkbox */
    gtk_widget_set_margin_top(delta_row, 3);
    gtk_widget_set_margin_top(check, 6);
    gtk_box_pack_start(GTK_BOX(box), check, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), delta_row, FALSE, FALSE, 0);
    gtk_widget_show(check);
    gtk_widget_show_all(delta_row);
}

static void add_view_gap_row(GtkWidget* box, const char* text, gint* gap)
{
    GtkWidget* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget* label = gtk_label_new_with_mnemonic(text);
    GtkWidget* btn = gtk_spin_button_new_with_range(0, 100, 1);

    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    gtk_widget_set_tooltip_text(btn, _("Added to the normal spacing of the icon, thumbnail and compact views"));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(btn), *gap);
    g_signal_connect(btn, "value-changed", G_CALLBACK(on_view_gap_set), gap);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);
}

static void init_status_and_zoom_rows(GtkBuilder* builder)
{
    GtkWidget* square_rows;
    GObject* anchor = gtk_builder_get_object(builder, "si_unit"); /* a Display tab option */
    GtkWidget *box = NULL, *w, *row, *label, *btn, *reset, *check, *label_check, *label_rows;
    GdkRGBA c;
    static const char* const names[4] = { "S", "M", "L", "H" };
    char* def;
    int i;

    for (w = anchor ? gtk_widget_get_parent(GTK_WIDGET(anchor)) : NULL; w; w = gtk_widget_get_parent(w))
        if (GTK_IS_BOX(w) && gtk_orientable_get_orientation(GTK_ORIENTABLE(w)) == GTK_ORIENTATION_VERTICAL)
        {
            box = w;
            break;
        }
    if (!box)
    {
        g_warning("pref: no place found for the status bar and icon size options");
        return;
    }

    /* font of the menu titles */
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("_Menu bar font:"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    btn = gtk_font_button_new();
    gtk_font_button_set_title(GTK_FONT_BUTTON(btn), _("Font of the menu bar"));
    gtk_font_button_set_use_font(GTK_FONT_BUTTON(btn), TRUE);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    reset = gtk_button_new_with_label(_("Default"));
    gtk_widget_set_tooltip_text(reset, _("Use the shipped default font"));
    if (fm_menubar_font && fm_menubar_font[0])
        gtk_font_chooser_set_font(GTK_FONT_CHOOSER(btn), fm_menubar_font);
    else if ((def = menu_font_default_name()))
    {
        gtk_font_chooser_set_font(GTK_FONT_CHOOSER(btn), def);
        g_free(def);
    }
    gtk_widget_set_sensitive(reset, g_strcmp0(fm_menubar_font, fm_default_menubar_font) != 0);
    g_signal_connect(btn, "font-set", G_CALLBACK(on_menu_font_set), reset);
    g_signal_connect(reset, "clicked", G_CALLBACK(on_menu_font_reset), btn);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(row), reset, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);

    /* room around each title of the menu bar */
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new(_("Menu bar top padding (px):"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    btn = gtk_spin_button_new_with_range(-10, 30, 1);
    gtk_entry_set_width_chars(GTK_ENTRY(btn), 3);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(btn), fm_menubar_pad_top);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    gtk_widget_set_tooltip_text(btn, _("Room above the text of each title of the menu bar; negative pulls the edge in"));
    g_signal_connect(btn, "value-changed", G_CALLBACK(on_menubar_pad_set),
                     &fm_menubar_pad_top);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);

    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new(_("Menu bar bottom padding (px):"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    btn = gtk_spin_button_new_with_range(-10, 30, 1);
    gtk_entry_set_width_chars(GTK_ENTRY(btn), 3);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(btn), fm_menubar_pad_bottom);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    gtk_widget_set_tooltip_text(btn, _("Room below the text of each title of the menu bar; negative pulls the edge in"));
    g_signal_connect(btn, "value-changed", G_CALLBACK(on_menubar_pad_set),
                     &fm_menubar_pad_bottom);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);

    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new(_("Menu bar left padding (px):"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    btn = gtk_spin_button_new_with_range(0, 30, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(btn), fm_menubar_pad_left);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    gtk_widget_set_tooltip_text(btn, _("Room to the left of the text of each title of the menu bar"));
    g_signal_connect(btn, "value-changed", G_CALLBACK(on_menubar_pad_set),
                     &fm_menubar_pad_left);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);

    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new(_("Menu bar right padding (px):"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    btn = gtk_spin_button_new_with_range(0, 30, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(btn), fm_menubar_pad_right);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    gtk_widget_set_tooltip_text(btn, _("Room to the right of the text of each title of the menu bar"));
    g_signal_connect(btn, "value-changed", G_CALLBACK(on_menubar_pad_set),
                     &fm_menubar_pad_right);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);

    /* space between the entries of the popup menus */
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("Space between _menu entries (px):"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    btn = gtk_spin_button_new_with_range(0, 20, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(btn), fm_menu_item_gap);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    gtk_widget_set_tooltip_text(btn, _("The room above and below the text of each entry of the menus of the menu bar "
                                       "and of the right click menu, in total"));
    g_signal_connect(btn, "value-changed", G_CALLBACK(on_menu_item_gap_set), NULL);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);

    pref_group(box, PREF_CAT_MENUS);

    /* status bar font */
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("Status _bar font:"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    btn = gtk_font_button_new();
    gtk_font_button_set_title(GTK_FONT_BUTTON(btn), _("Font of the status bar"));
    gtk_font_button_set_use_font(GTK_FONT_BUTTON(btn), TRUE);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    reset = gtk_button_new_with_label(_("Default"));
    gtk_widget_set_tooltip_text(reset, _("Use the shipped default font"));
    if (fm_statusbar_font && fm_statusbar_font[0])
        gtk_font_chooser_set_font(GTK_FONT_CHOOSER(btn), fm_statusbar_font);
    else if ((def = status_font_default_name()))
    {
        gtk_font_chooser_set_font(GTK_FONT_CHOOSER(btn), def);
        g_free(def);
    }
    gtk_widget_set_sensitive(reset, g_strcmp0(fm_statusbar_font, fm_default_statusbar_font) != 0);
    g_signal_connect(btn, "font-set", G_CALLBACK(on_status_font_set), reset);
    g_signal_connect(reset, "clicked", G_CALLBACK(on_status_font_reset), btn);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(row), reset, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);

    /* status bar height */
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("Status bar _height (px):"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    btn = gtk_spin_button_new_with_range(0, 100, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(btn), fm_statusbar_height);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    gtk_widget_set_tooltip_text(btn, _("0: as small as the font allows"));
    g_signal_connect(btn, "value-changed", G_CALLBACK(on_status_height_set), NULL);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);

    pref_group(box, PREF_CAT_STATUS);

    /* font of the location bar */
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("_Location bar font:"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    btn = gtk_font_button_new();
    gtk_font_button_set_title(GTK_FONT_BUTTON(btn), _("Font of the location bar"));
    gtk_font_button_set_use_font(GTK_FONT_BUTTON(btn), TRUE);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    reset = gtk_button_new_with_label(_("Default"));
    gtk_widget_set_tooltip_text(reset, _("Use the shipped default font"));
    if (fm_location_font && fm_location_font[0])
        gtk_font_chooser_set_font(GTK_FONT_CHOOSER(btn), fm_location_font);
    else if ((def = menu_font_default_name()))
    {
        gtk_font_chooser_set_font(GTK_FONT_CHOOSER(btn), def);
        g_free(def);
    }
    gtk_widget_set_sensitive(reset, g_strcmp0(fm_location_font, fm_default_location_font) != 0);
    g_signal_connect(btn, "font-set", G_CALLBACK(on_location_font_set), reset);
    g_signal_connect(reset, "clicked", G_CALLBACK(on_location_font_reset), btn);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(row), reset, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);

    /* how far the location bar text is pushed down (negative: up) */
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("Location bar text _offset (px):"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    btn = gtk_spin_button_new_with_range(-10, 10, 1);
    gtk_entry_set_width_chars(GTK_ENTRY(btn), 3);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(btn), fm_location_text_offset);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    gtk_widget_set_tooltip_text(btn, _("Pixels the text of the location bar is pushed down; "
                                       "negative pushes it up, 0 is where the theme centers it"));
    g_signal_connect(btn, "value-changed", G_CALLBACK(on_toolbar_text_offset_set),
                     &fm_location_text_offset);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);

    /* same, for the text of the S/M/L/H buttons */
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("S/M/L/H text o_ffset (px):"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    btn = gtk_spin_button_new_with_range(-10, 10, 1);
    gtk_entry_set_width_chars(GTK_ENTRY(btn), 3);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(btn), fm_zoom_text_offset);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    gtk_widget_set_tooltip_text(btn, _("Pixels the text of the S/M/L/H buttons is pushed down; "
                                       "negative pushes it up, 0 is where the theme centers it"));
    g_signal_connect(btn, "value-changed", G_CALLBACK(on_toolbar_text_offset_set),
                     &fm_zoom_text_offset);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);

    pref_group(box, PREF_CAT_TOOLBAR);

    /* font of the tab labels */
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("_Tab label font:"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    btn = gtk_font_button_new();
    gtk_font_button_set_title(GTK_FONT_BUTTON(btn), _("Font of the tab labels"));
    gtk_font_button_set_use_font(GTK_FONT_BUTTON(btn), TRUE);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    reset = gtk_button_new_with_label(_("Default"));
    gtk_widget_set_tooltip_text(reset, _("Use the shipped default font"));
    if (fm_tabs_font && fm_tabs_font[0])
        gtk_font_chooser_set_font(GTK_FONT_CHOOSER(btn), fm_tabs_font);
    else if ((def = menu_font_default_name()))
    {
        gtk_font_chooser_set_font(GTK_FONT_CHOOSER(btn), def);
        g_free(def);
    }
    gtk_widget_set_sensitive(reset, g_strcmp0(fm_tabs_font, fm_default_tab_font) != 0);
    g_signal_connect(btn, "font-set", G_CALLBACK(on_tabs_font_set), reset);
    g_signal_connect(reset, "clicked", G_CALLBACK(on_tabs_font_reset), btn);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(row), reset, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);

    /* padding of the tab handles */
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("Tab _left padding (px):"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    btn = gtk_spin_button_new_with_range(-10, 30, 1);
    gtk_entry_set_width_chars(GTK_ENTRY(btn), 3);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(btn), fm_tab_pad_left);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    gtk_widget_set_tooltip_text(btn, _("Room between the left edge of a tab and its label; negative pulls the edge in"));
    g_signal_connect(btn, "value-changed", G_CALLBACK(on_tab_pad_set),
                     &fm_tab_pad_left);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);

    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("Tab _right padding (px):"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    btn = gtk_spin_button_new_with_range(-10, 30, 1);
    gtk_entry_set_width_chars(GTK_ENTRY(btn), 3);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(btn), fm_tab_pad_right);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    gtk_widget_set_tooltip_text(btn, _("Room between the close X of a tab and its right edge; negative pulls the edge in"));
    g_signal_connect(btn, "value-changed", G_CALLBACK(on_tab_pad_set),
                     &fm_tab_pad_right);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);

    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("Tab _close button left padding (px):"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    btn = gtk_spin_button_new_with_range(-10, 30, 1);
    gtk_entry_set_width_chars(GTK_ENTRY(btn), 3);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(btn), fm_tab_close_pad_left);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    gtk_widget_set_tooltip_text(btn, _("Room between the label of a tab and its close X; negative pulls the X in"));
    g_signal_connect(btn, "value-changed", G_CALLBACK(on_tab_pad_set),
                     &fm_tab_close_pad_left);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);

    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("Tab _top padding (px):"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    btn = gtk_spin_button_new_with_range(-10, 30, 1);
    gtk_entry_set_width_chars(GTK_ENTRY(btn), 3);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(btn), fm_tab_pad_top);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    gtk_widget_set_tooltip_text(btn, _("Room above the label of a tab; negative pulls the edge in"));
    g_signal_connect(btn, "value-changed", G_CALLBACK(on_tab_pad_set),
                     &fm_tab_pad_top);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);

    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("Tab _bottom padding (px):"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    btn = gtk_spin_button_new_with_range(-10, 30, 1);
    gtk_entry_set_width_chars(GTK_ENTRY(btn), 3);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(btn), fm_tab_pad_bottom);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    gtk_widget_set_tooltip_text(btn, _("Room below the label of a tab; negative pulls the edge in"));
    g_signal_connect(btn, "value-changed", G_CALLBACK(on_tab_pad_set),
                     &fm_tab_pad_bottom);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);

    /* height of the tabs */
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("Tab _height (px):"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    btn = gtk_spin_button_new_with_range(0, 100, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(btn), fm_tab_height);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    gtk_widget_set_tooltip_text(btn, _("0: the height of the theme"));
    g_signal_connect(btn, "value-changed", G_CALLBACK(on_tab_height_set), NULL);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);

    pref_group(box, PREF_CAT_TABS);

    /* font of the right click menu of the file view */
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("_Right click menu font:"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    btn = gtk_font_button_new();
    gtk_font_button_set_title(GTK_FONT_BUTTON(btn), _("Font of the right click menu"));
    gtk_font_button_set_use_font(GTK_FONT_BUTTON(btn), TRUE);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    reset = gtk_button_new_with_label(_("Default"));
    gtk_widget_set_tooltip_text(reset, _("Use the shipped default font"));
    if (fm_ctxmenu_font && fm_ctxmenu_font[0])
        gtk_font_chooser_set_font(GTK_FONT_CHOOSER(btn), fm_ctxmenu_font);
    else if ((def = ctxmenu_default_font_name()))
    {
        gtk_font_chooser_set_font(GTK_FONT_CHOOSER(btn), def);
        g_free(def);
    }
    gtk_widget_set_sensitive(reset, g_strcmp0(fm_ctxmenu_font, fm_default_ctxmenu_font) != 0);
    g_signal_connect(btn, "font-set", G_CALLBACK(on_ctxmenu_font_set), reset);
    g_signal_connect(reset, "clicked", G_CALLBACK(on_ctxmenu_font_reset), btn);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(row), reset, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);

    /* width of the color strips in View > Marks */
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("Marks color strip _width (px):"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    btn = gtk_spin_button_new_with_range(24, 400, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(btn), fm_mark_strip_width);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    gtk_widget_set_tooltip_text(btn, _("Width of the color strips in View > Marks and in the right-click menus"));
    g_signal_connect(btn, "value-changed", G_CALLBACK(on_mark_strip_width_set), NULL);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);

    pref_group(box, PREF_CAT_MENUS);

    /* size of the toolbar icons (new tab, back, up, go, ...) and of the S/M/L/H buttons */
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("_Toolbar icon size (px):"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    btn = gtk_spin_button_new_with_range(0, 64, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(btn), fm_toolbar_icon_size);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    gtk_widget_set_tooltip_text(btn, _("0: the size of the theme"));
    g_signal_connect(btn, "value-changed", G_CALLBACK(on_toolbar_icon_size_set), NULL);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);

    pref_group(box, PREF_CAT_TOOLBAR);

    /* icon sizes of the four size buttons in the toolbar */
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new(_("Icon sizes (px):"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    for (i = 0; i < 4; i++)
    {
        label = gtk_label_new(names[i]);
        btn = gtk_spin_button_new_with_range(16, 512, 1);
        gtk_entry_set_width_chars(GTK_ENTRY(btn), 4);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(btn), fm_zoom_sizes[i]);
        g_signal_connect(btn, "value-changed", G_CALLBACK(on_zoom_size_set), GINT_TO_POINTER(i));
        gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row), btn, FALSE, FALSE, 0);
    }
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);

    add_view_gap_row(box, _("Extra space between _columns (px):"), &fm_view_column_gap);
    add_view_gap_row(box, _("Extra space between ro_ws (px):"), &fm_view_row_gap);

    pref_group(box, PREF_CAT_ICONS);

    check = gtk_check_button_new_with_mnemonic(_("Extra _video information labels"));
    gtk_widget_set_tooltip_text(check, _("On wide video thumbnails, show the episode number "
                                          "and file size, or the file size and date "
                                          "modified if the name has no episode number"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(check), fm_video_labels);
    gtk_widget_set_margin_top(check, 6);
    gtk_box_pack_start(GTK_BOX(box), check, FALSE, FALSE, 0);
    gtk_widget_show(check);

    /* the folder size limit, below its checkbox */
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("Don't show abo_ve"));
    btn = gtk_spin_button_new_with_range(1, 100000, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(btn), fm_video_labels_max);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), gtk_label_new(_("files.")), FALSE, FALSE, 0);
    gtk_widget_set_tooltip_text(row, _("Warning: a high limit can cost noticeable "
                                        "performance, such as slower scrolling in large "
                                        "folders. Subfolders count towards the limit. "
                                        "Default: 100"));
    gtk_widget_set_margin_start(row, 24);
    gtk_widget_set_margin_top(row, 6);
    gtk_widget_set_sensitive(row, fm_video_labels);
    g_signal_connect(btn, "value-changed", G_CALLBACK(on_video_labels_max_set), NULL);
    g_signal_connect(check, "toggled", G_CALLBACK(on_video_labels_toggled), row);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);

    pref_group(box, PREF_CAT_LABELS);

    check = gtk_check_button_new_with_mnemonic(_("Make icons s_quare"));
    gtk_widget_set_tooltip_text(check, _("Every icon and thumbnail is drawn on a square "
                                          "background, so the boundary of the icon is "
                                          "visible: a rubber band can only be started "
                                          "outside it"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(check), fm_square_icons);
    gtk_widget_set_margin_top(check, 6);
    gtk_box_pack_start(GTK_BOX(box), check, FALSE, FALSE, 0);
    gtk_widget_show(check);

    /* the color of that square, below its checkbox */
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("Icon back_ground color:"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    c.red = ((fm_square_bg_rgb >> 16) & 0xff) / 255.0;
    c.green = ((fm_square_bg_rgb >> 8) & 0xff) / 255.0;
    c.blue = (fm_square_bg_rgb & 0xff) / 255.0;
    c.alpha = 1.0;
    btn = gtk_color_button_new_with_rgba(&c);
    gtk_color_button_set_title(GTK_COLOR_BUTTON(btn), _("Icon background color"));
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    gtk_widget_set_tooltip_text(btn, _("Background color of the square behind every icon "
                                        "and thumbnail"));
    reset = gtk_button_new_with_label(_("Default"));
    gtk_widget_set_tooltip_text(reset, _("Use #333A47"));
    gtk_widget_set_sensitive(reset, fm_square_bg_rgb != fm_square_bg_default_rgb);
    g_signal_connect(btn, "color-set", G_CALLBACK(on_square_bg_color_set), reset);
    g_signal_connect(reset, "clicked", G_CALLBACK(on_square_bg_color_reset), btn);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), reset, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    square_rows = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    add_auto_bg_check(square_rows, row, btn, &fm_square_bg_auto,
                      &fm_square_bg_auto_delta, FALSE);
    gtk_box_pack_start(GTK_BOX(square_rows), row, FALSE, FALSE, 0);
    gtk_widget_set_sensitive(square_rows, fm_square_icons);
    gtk_box_pack_start(GTK_BOX(box), square_rows, FALSE, FALSE, 0);
    gtk_widget_show(square_rows);
    gtk_widget_show_all(row);
    g_signal_connect(check, "toggled", G_CALLBACK(on_square_icons_toggled), square_rows);

    pref_group(box, PREF_CAT_ICONS);

    label_check = gtk_check_button_new_with_mnemonic(_("_Icon label background"));
    gtk_widget_set_tooltip_text(label_check, _("Show a background under the label of every icon, "
                                               "matching the area that can be clicked or "
                                               "rubber-banded"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(label_check), fm_icon_label_bg);
    gtk_widget_set_margin_top(label_check, 6);
    gtk_box_pack_start(GTK_BOX(box), label_check, FALSE, FALSE, 0);
    gtk_widget_show(label_check);

    /* the color of that label background, below its checkbox, and
     * how far it extends past the label hitbox on each side */
    label_rows = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("Icon label background colo_r:"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    c.red = ((fm_icon_label_bg_rgb >> 16) & 0xff) / 255.0;
    c.green = ((fm_icon_label_bg_rgb >> 8) & 0xff) / 255.0;
    c.blue = (fm_icon_label_bg_rgb & 0xff) / 255.0;
    c.alpha = 1.0;
    btn = gtk_color_button_new_with_rgba(&c);
    gtk_color_button_set_title(GTK_COLOR_BUTTON(btn), _("Icon label background color"));
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    gtk_widget_set_tooltip_text(btn, _("Background color under the label of every icon"));
    reset = gtk_button_new_with_label(_("Default"));
    gtk_widget_set_tooltip_text(reset, _("Use #292F3A"));
    gtk_widget_set_sensitive(reset, fm_icon_label_bg_rgb != fm_icon_label_bg_default_rgb);
    g_signal_connect(btn, "color-set", G_CALLBACK(on_icon_label_bg_color_set), reset);
    g_signal_connect(reset, "clicked", G_CALLBACK(on_icon_label_bg_color_reset), btn);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), reset, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    add_auto_bg_check(label_rows, row, btn, &fm_icon_label_bg_auto,
                      &fm_icon_label_bg_auto_delta, TRUE);
    gtk_box_pack_start(GTK_BOX(label_rows), row, FALSE, FALSE, 0);

    /* two rows of two sides: one row of four is wider than the page, and
     * the box then squeezes the labels into letter columns */
    row = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(row), 6);
    gtk_grid_set_row_spacing(GTK_GRID(row), 2);
    label = gtk_label_new(_("Label background extension (px):"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    gtk_widget_set_valign(label, GTK_ALIGN_CENTER);
    gtk_grid_attach(GTK_GRID(row), label, 0, 0, 1, 2);
    add_label_bg_ext_spin(row, 1, 0, _("Left:"), &fm_icon_label_bg_ext_left);
    add_label_bg_ext_spin(row, 3, 0, _("Right:"), &fm_icon_label_bg_ext_right);
    add_label_bg_ext_spin(row, 1, 1, _("Top:"), &fm_icon_label_bg_ext_top);
    add_label_bg_ext_spin(row, 3, 1, _("Bottom:"), &fm_icon_label_bg_ext_bottom);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(label_rows), row, FALSE, FALSE, 0);
    gtk_widget_set_sensitive(label_rows, fm_icon_label_bg);
    gtk_box_pack_start(GTK_BOX(box), label_rows, FALSE, FALSE, 0);
    gtk_widget_show_all(label_rows);
    g_signal_connect(label_check, "toggled", G_CALLBACK(on_icon_label_bg_toggled), label_rows);
    pref_group(box, PREF_CAT_LABELS);

    /* font of the hover popup */
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("_Hover popup font:"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    btn = gtk_font_button_new();
    gtk_font_button_set_title(GTK_FONT_BUTTON(btn), _("Font of the hover popup"));
    gtk_font_button_set_use_font(GTK_FONT_BUTTON(btn), TRUE);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    reset = gtk_button_new_with_label(_("Default"));
    gtk_widget_set_tooltip_text(reset, _("Use the shipped default font"));
    gtk_font_chooser_set_font(GTK_FONT_CHOOSER(btn),
            (fm_hover_popup_font && fm_hover_popup_font[0])
                ? fm_hover_popup_font : fm_default_hover_popup_font);
    gtk_widget_set_sensitive(reset, g_strcmp0(fm_hover_popup_font, fm_default_hover_popup_font) != 0);
    g_signal_connect(btn, "font-set", G_CALLBACK(on_hover_popup_font_set), reset);
    g_signal_connect(reset, "clicked", G_CALLBACK(on_hover_popup_font_reset), btn);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(row), reset, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);

    /* room above and below the hover popup text */
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("Hover popup _vertical padding (px):"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    btn = gtk_spin_button_new_with_range(-10, 30, 1);
    gtk_entry_set_width_chars(GTK_ENTRY(btn), 3);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(btn), fm_hover_popup_pad_vertical);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    gtk_widget_set_tooltip_text(btn, _("Room above and below the text of the hover popup; "
                                       "negative pulls the edges in"));
    g_signal_connect(btn, "value-changed", G_CALLBACK(on_hover_popup_pad_set),
                     &fm_hover_popup_pad_vertical);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);

    /* room to the left and right of the hover popup text */
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("Hover popup _horizontal padding (px):"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    btn = gtk_spin_button_new_with_range(-10, 30, 1);
    gtk_entry_set_width_chars(GTK_ENTRY(btn), 3);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(btn), fm_hover_popup_pad_horizontal);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    gtk_widget_set_tooltip_text(btn, _("Room to the left and right of the text of the hover popup; "
                                       "negative pulls the edges in"));
    g_signal_connect(btn, "value-changed", G_CALLBACK(on_hover_popup_pad_set),
                     &fm_hover_popup_pad_horizontal);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);

    pref_group(box, PREF_CAT_HOVER);
}

static void init_side_font_row(GtkBuilder* builder)
{
    GObject* anchor = gtk_builder_get_object(builder, "si_unit");
    GtkWidget *box = NULL, *w, *row, *label, *btn, *reset, *combo;
    char* def = NULL;

    for (w = anchor ? gtk_widget_get_parent(GTK_WIDGET(anchor)) : NULL; w; w = gtk_widget_get_parent(w))
        if (GTK_IS_BOX(w) && gtk_orientable_get_orientation(GTK_ORIENTABLE(w)) == GTK_ORIENTATION_VERTICAL)
        {
            box = w;
            break;
        }
    if (!box)
    {
        g_warning("pref: no place found for the side pane font option");
        return;
    }

    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("Side _pane font:"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    btn = gtk_font_button_new();
    gtk_font_button_set_title(GTK_FONT_BUTTON(btn), _("Font of the side pane labels"));
    gtk_font_button_set_use_font(GTK_FONT_BUTTON(btn), TRUE);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    if (font_label_group) /* same label width as the file view font row */
    {
        gtk_size_group_add_widget(font_label_group, label);
        g_object_unref(font_label_group); /* the widgets keep it alive */
        font_label_group = NULL;
    }
    reset = gtk_button_new_with_label(_("Default"));
    gtk_widget_set_tooltip_text(reset, _("Use the shipped default font"));

    if (app_config->side_pane_font && app_config->side_pane_font[0])
        gtk_font_chooser_set_font(GTK_FONT_CHOOSER(btn), app_config->side_pane_font);
    else
    {
        def = side_font_default_name();
        if (def)
            gtk_font_chooser_set_font(GTK_FONT_CHOOSER(btn), def);
        g_free(def);
    }
    gtk_widget_set_sensitive(reset, g_strcmp0(app_config->side_pane_font, fm_default_side_pane_font) != 0);
    g_signal_connect(btn, "font-set", G_CALLBACK(on_side_font_set), reset);
    g_signal_connect(reset, "clicked", G_CALLBACK(on_side_font_reset), btn);

    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(row), reset, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);

    /* width of the side pane, one row below the font */
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("Side pane _width:"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    btn = gtk_spin_button_new_with_range(40, 1000, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(btn), app_config->splitter_pos);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    gtk_widget_set_tooltip_text(btn, _("Width of the left pane in pixels"));
    g_signal_connect(btn, "value-changed", G_CALLBACK(on_side_width_set), NULL);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);

    /* the icon size of the side pane: the combo of the dialog moves here, one
     * row below the width, so that all side pane options are together */
    combo = GTK_WIDGET(gtk_builder_get_object(builder, "pane_icon_size"));
    if (combo)
    {
        hide_pref_label(combo); /* the old label stays behind, hidden */
        g_object_ref(combo);
        w = gtk_widget_get_parent(combo);
        if (w && GTK_IS_CONTAINER(w))
            gtk_container_remove(GTK_CONTAINER(w), combo);
        row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        label = gtk_label_new_with_mnemonic(_("Side pane icon _size:"));
        gtk_widget_set_halign(label, GTK_ALIGN_START);
        gtk_label_set_mnemonic_widget(GTK_LABEL(label), combo);
        gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row), combo, FALSE, FALSE, 0);
        gtk_widget_set_margin_top(row, 6);
        gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
        gtk_widget_show_all(row);
        g_object_unref(combo);
    }

    /* extra vertical padding of the places / directory tree rows,
     * one row below the icon size */
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("Si_de pane padding:"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    btn = gtk_spin_button_new_with_range(0, 50, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(btn), fm_side_pane_padding);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    gtk_widget_set_tooltip_text(btn,
            _("Extra vertical padding above and below each Places "
              "or Directory Tree row, in pixels. 0 keeps the "
              "current spacing."));
    g_signal_connect(btn, "value-changed", G_CALLBACK(on_side_padding_set), NULL);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);
    pref_group(box, PREF_CAT_SIDE);
}

extern gboolean fm_cut_label_on; /* app-config.c */

/* Label color of cut files (Display tab): files that were cut (Ctrl+X, Cut in
 * the popup menu) wait for their paste with this label color. Black by
 * default; the button is for dark themes where black would not be seen. */
extern guint fm_cut_label_rgb; /* app-config.c, 0xRRGGBB */

static void on_cut_color_set(GtkColorButton* btn, GtkWidget* reset_btn)
{
    GdkRGBA c;

    gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(btn), &c);
    fm_cut_label_rgb = (((guint)(c.red * 255.0 + 0.5) & 0xff) << 16)
                     | (((guint)(c.green * 255.0 + 0.5) & 0xff) << 8)
                     |  ((guint)(c.blue * 255.0 + 0.5) & 0xff);
    gtk_widget_set_sensitive(reset_btn, fm_cut_label_rgb != 0);
    fm_config_emit_changed(fm_config, "cut_files"); /* tab pages redraw their labels */
}

static void on_cut_color_reset(GtkButton* reset_btn, GtkColorButton* btn)
{
    GdkRGBA black = { 0.0, 0.0, 0.0, 1.0 };

    fm_cut_label_rgb = 0x000000;
    g_signal_handlers_block_by_func(btn, on_cut_color_set, reset_btn);
    gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(btn), &black);
    g_signal_handlers_unblock_by_func(btn, on_cut_color_set, reset_btn);
    gtk_widget_set_sensitive(GTK_WIDGET(reset_btn), FALSE);
    fm_config_emit_changed(fm_config, "cut_files");
}

static void on_cut_color_toggled(GtkToggleButton* check, GtkColorButton* btn)
{
    GtkWidget* reset = g_object_get_data(G_OBJECT(btn), "reset");

    fm_cut_label_on = gtk_toggle_button_get_active(check);
    gtk_widget_set_sensitive(GTK_WIDGET(btn), fm_cut_label_on);
    gtk_widget_set_sensitive(reset, fm_cut_label_on && fm_cut_label_rgb != 0);
    fm_config_emit_changed(fm_config, "cut_files");
}

static void init_cut_color_row(GtkBuilder* builder)
{
    GObject* anchor = gtk_builder_get_object(builder, "si_unit"); /* a Display tab option */
    GtkWidget *box = NULL, *w, *row, *label, *btn, *reset;
    GdkRGBA c;

    for (w = anchor ? gtk_widget_get_parent(GTK_WIDGET(anchor)) : NULL; w; w = gtk_widget_get_parent(w))
        if (GTK_IS_BOX(w) && gtk_orientable_get_orientation(GTK_ORIENTABLE(w)) == GTK_ORIENTATION_VERTICAL)
        {
            box = w;
            break;
        }
    if (!box)
    {
        g_warning("pref: no place found for the cut file label color option");
        return;
    }

    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_check_button_new_with_mnemonic(_("_Cut file color:"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(label), fm_cut_label_on);
    gtk_widget_set_tooltip_text(label, _("Mark files that are cut with this color"));
    c.red = ((fm_cut_label_rgb >> 16) & 0xff) / 255.0;
    c.green = ((fm_cut_label_rgb >> 8) & 0xff) / 255.0;
    c.blue = (fm_cut_label_rgb & 0xff) / 255.0;
    c.alpha = 1.0;
    btn = gtk_color_button_new_with_rgba(&c);
    gtk_color_button_set_title(GTK_COLOR_BUTTON(btn), _("Label color of cut files"));
    gtk_widget_set_tooltip_text(btn, _("Label color of files that are cut and wait to be pasted"));
    reset = gtk_button_new_with_label(_("Default"));
    gtk_widget_set_tooltip_text(reset, _("Use black"));
    gtk_widget_set_sensitive(btn, fm_cut_label_on);
    gtk_widget_set_sensitive(reset, fm_cut_label_on && fm_cut_label_rgb != 0);
    g_object_set_data(G_OBJECT(btn), "reset", reset);
    g_signal_connect(label, "toggled", G_CALLBACK(on_cut_color_toggled), btn);
    g_signal_connect(btn, "color-set", G_CALLBACK(on_cut_color_set), reset);
    g_signal_connect(reset, "clicked", G_CALLBACK(on_cut_color_reset), btn);

    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), reset, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);
    pref_group(box, PREF_CAT_LABELS);
}

/* Label color of copied files: like the cut color, shown as long as the files
 * are on the clipboard and can be pasted. */
extern guint fm_copy_label_rgb; /* app-config.c, 0xRRGGBB */
extern gboolean fm_copy_label_on;

static void on_copy_color_set(GtkColorButton* btn, GtkWidget* reset_btn)
{
    GdkRGBA c;

    gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(btn), &c);
    fm_copy_label_rgb = (((guint)(c.red * 255.0 + 0.5) & 0xff) << 16)
                     | (((guint)(c.green * 255.0 + 0.5) & 0xff) << 8)
                     |  ((guint)(c.blue * 255.0 + 0.5) & 0xff);
    gtk_widget_set_sensitive(reset_btn, fm_copy_label_rgb != 0x98d8a0);
    fm_config_emit_changed(fm_config, "cut_files"); /* tab pages redraw their labels */
}

static void on_copy_color_reset(GtkButton* reset_btn, GtkColorButton* btn)
{
    GdkRGBA green = { 0x98 / 255.0, 0xd8 / 255.0, 0xa0 / 255.0, 1.0 };

    fm_copy_label_rgb = 0x98d8a0;
    g_signal_handlers_block_by_func(btn, on_copy_color_set, reset_btn);
    gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(btn), &green);
    g_signal_handlers_unblock_by_func(btn, on_copy_color_set, reset_btn);
    gtk_widget_set_sensitive(GTK_WIDGET(reset_btn), FALSE);
    fm_config_emit_changed(fm_config, "cut_files");
}

static void on_copy_color_toggled(GtkToggleButton* check, GtkColorButton* btn)
{
    GtkWidget* reset = g_object_get_data(G_OBJECT(btn), "reset");

    fm_copy_label_on = gtk_toggle_button_get_active(check);
    gtk_widget_set_sensitive(GTK_WIDGET(btn), fm_copy_label_on);
    gtk_widget_set_sensitive(reset, fm_copy_label_on && fm_copy_label_rgb != 0x98d8a0);
    fm_config_emit_changed(fm_config, "cut_files");
}

static void init_copy_color_row(GtkBuilder* builder)
{
    GObject* anchor = gtk_builder_get_object(builder, "si_unit"); /* a Display tab option */
    GtkWidget *box = NULL, *w, *row, *label, *btn, *reset;
    GdkRGBA c;

    for (w = anchor ? gtk_widget_get_parent(GTK_WIDGET(anchor)) : NULL; w; w = gtk_widget_get_parent(w))
        if (GTK_IS_BOX(w) && gtk_orientable_get_orientation(GTK_ORIENTABLE(w)) == GTK_ORIENTATION_VERTICAL)
        {
            box = w;
            break;
        }
    if (!box)
    {
        g_warning("pref: no place found for the copied file label color option");
        return;
    }

    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_check_button_new_with_mnemonic(_("Copie_d file color:"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(label), fm_copy_label_on);
    gtk_widget_set_tooltip_text(label, _("Mark files that are copied with this color"));
    c.red = ((fm_copy_label_rgb >> 16) & 0xff) / 255.0;
    c.green = ((fm_copy_label_rgb >> 8) & 0xff) / 255.0;
    c.blue = (fm_copy_label_rgb & 0xff) / 255.0;
    c.alpha = 1.0;
    btn = gtk_color_button_new_with_rgba(&c);
    gtk_color_button_set_title(GTK_COLOR_BUTTON(btn), _("Label color of copied files"));
    gtk_widget_set_tooltip_text(btn, _("Label color of files that are copied and can be pasted"));
    reset = gtk_button_new_with_label(_("Default"));
    gtk_widget_set_tooltip_text(reset, _("Use pastel green"));
    gtk_widget_set_sensitive(btn, fm_copy_label_on);
    gtk_widget_set_sensitive(reset, fm_copy_label_on && fm_copy_label_rgb != 0x98d8a0);
    g_object_set_data(G_OBJECT(btn), "reset", reset);
    g_signal_connect(label, "toggled", G_CALLBACK(on_copy_color_toggled), btn);
    g_signal_connect(btn, "color-set", G_CALLBACK(on_copy_color_set), reset);
    g_signal_connect(reset, "clicked", G_CALLBACK(on_copy_color_reset), btn);

    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), reset, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);
    pref_group(box, PREF_CAT_LABELS);
}

/* Color marks on selected files: a folder/file mark (View > Marks) keeps
 * its label color also while the file is selected, like the cut and copied
 * file colors above. Off, a selected file keeps the theme's selection
 * colors and the mark is seen again when it is deselected. On by default. */
extern gboolean fm_color_marks_on_selected; /* app-config.c */

static void on_color_marks_on_selected_toggled(GtkToggleButton* check, gpointer unused)
{
    fm_color_marks_on_selected = gtk_toggle_button_get_active(check);
    fm_config_emit_changed(fm_config, "folder_marks"); /* tab pages redraw their labels */
}

static void init_color_marks_on_selected_row(GtkBuilder* builder)
{
    GObject* anchor = gtk_builder_get_object(builder, "si_unit"); /* a Display tab option */
    GtkWidget *box = NULL, *w, *check;

    for (w = anchor ? gtk_widget_get_parent(GTK_WIDGET(anchor)) : NULL; w; w = gtk_widget_get_parent(w))
        if (GTK_IS_BOX(w) && gtk_orientable_get_orientation(GTK_ORIENTABLE(w)) == GTK_ORIENTATION_VERTICAL)
        {
            box = w;
            break;
        }
    if (!box)
    {
        g_warning("pref: no place found for the color marks on selected files option");
        return;
    }

    check = gtk_check_button_new_with_label(_("Enable color marks on selected files"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(check), fm_color_marks_on_selected);
    gtk_widget_set_tooltip_text(check, _("Show the color of a file or folder mark also while it is selected, "
                                         "like the cut and copied file colors. Off: a selected file keeps "
                                         "the theme's selection colors, and the mark is seen again when "
                                         "it is deselected"));
    g_signal_connect(check, "toggled", G_CALLBACK(on_color_marks_on_selected_toggled), NULL);
    gtk_widget_set_margin_top(check, 6);
    gtk_box_pack_start(GTK_BOX(box), check, FALSE, FALSE, 0);
    gtk_widget_show(check);
    pref_group(box, PREF_CAT_LABELS);
}

/* ---- Themes tab: bundled themes, System, installed GTK3 themes ----
 * The tab is appended last, so the page numbers of the other tabs do
 * not change. The bundled themes are in themes/nordic-darker (the
 * default), themes/nordic (Bluish), themes/breeze and
 * themes/breeze-dark in the installed data folder;
 * "gtk:<name>" is an installed theme from the usual theme folders;
 * System removes the provider again (pcmanfm_apply_theme() in
 * pcmanfm.c). The choice is the key theme in [ui]. Below it, the
 * Icon theme selector chooses a bundled icon theme,
 * pcmanfm_a_dark_theme (the default) or
 * pcmanfm_a_somewhat_lighter_theme, or the system icon
 * theme, key icon_theme in [ui]
 * (pcmanfm_apply_icon_theme() in pcmanfm.c).
 *
 * The installed themes are scanned lazily: the combo starts with
 * the fixed entries and, when one is configured, that one theme,
 * and the scan runs the first time this page is shown (or the
 * selector opened, if that comes first). Opening Preferences on
 * another tab never scans. */
extern char* fm_theme_name; /* app-config.c: "nordic-darker" (default),
                             * "nordic", "breeze", "breeze-dark",
                             * "system" or "gtk:<name>" */
extern char* fm_icon_theme_name; /* app-config.c:
                                  * "pcmanfm_a_dark_theme" (default),
                                  * "pcmanfm_a_somewhat_lighter_theme"
                                  * or "system" */

static void themes_tab_append_fixed(GtkWidget* combo)
{
    const char* system_name;
    char* system_label;

    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(combo), "nordic",
                              _("Nordic Bluish (built in)"));
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(combo), "nordic-darker",
                              _("Nordic Darker (built in)"));
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(combo), "breeze",
                              _("Breeze (built in)"));
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(combo), "breeze-dark",
                              _("Breeze Dark (built in)"));
    system_name = pcmanfm_system_theme_name();
    system_label = system_name && *system_name
                   ? g_strdup_printf(_("System GTK theme (%s)"),
                                     system_name)
                   : g_strdup(_("System GTK theme"));
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(combo), "system",
                              system_label);
    g_free(system_label);
}

/* A row with no id is the separator above the installed themes. */
static gboolean themes_tab_separator(GtkTreeModel* model,
                                     GtkTreeIter* iter, gpointer unused)
{
    char* id = NULL;
    gboolean separator;

    gtk_tree_model_get(model, iter, 1, &id, -1);
    separator = id == NULL;
    g_free(id);
    return separator;
}

static gboolean themes_tab_is_bundled(const char* value)
{
    return value
        && (strcmp(value, "nordic") == 0
            || strcmp(value, "nordic-darker") == 0
            || strcmp(value, "breeze") == 0
            || strcmp(value, "breeze-dark") == 0);
}

static void on_theme_combo_changed(GtkWidget* combo, gpointer unused)
{
    const char* name = gtk_combo_box_get_active_id(GTK_COMBO_BOX(combo));

    if (!name)
        return; /* the separator, or the list being rebuilt */
    g_free(fm_theme_name);
    fm_theme_name = g_strdup(name);
    if (!pcmanfm_apply_theme())
    {
        /* A theme was asked for but not found: fall back for real,
         * so the dropdown does not claim a theme that is not shown */
        g_free(fm_theme_name);
        fm_theme_name = g_strdup("system");
        g_signal_handlers_block_by_func(combo, on_theme_combo_changed,
                                        NULL);
        gtk_combo_box_set_active_id(GTK_COMBO_BOX(combo), "system");
        g_signal_handlers_unblock_by_func(combo, on_theme_combo_changed,
                                          NULL);
    }
    /* the foreground's light-theme fallback is decided against
     * the theme, so it has to be re-decided with it */
    pcmanfm_apply_fg_color();
    pcmanfm_save_config(FALSE);
}

static void on_icon_theme_combo_changed(GtkWidget* combo,
                                        gpointer unused)
{
    const char* name = gtk_combo_box_get_active_id(GTK_COMBO_BOX(combo));

    if (!name)
        return;
    g_free(fm_icon_theme_name);
    fm_icon_theme_name = g_strdup(name);
    if (!pcmanfm_apply_icon_theme())
    {
        /* Asked for but not found: fall back for real, like the
         * widget theme above */
        g_free(fm_icon_theme_name);
        fm_icon_theme_name = g_strdup("system");
        g_signal_handlers_block_by_func(combo,
                                        on_icon_theme_combo_changed,
                                        NULL);
        gtk_combo_box_set_active_id(GTK_COMBO_BOX(combo), "system");
        g_signal_handlers_unblock_by_func(combo,
                                          on_icon_theme_combo_changed,
                                          NULL);
    }
    pcmanfm_save_config(FALSE);
}

/* Scan the theme folders and fill the selector, once per
 * Preferences dialog. The current choice is kept, including a
 * configured theme that is no longer installed, which stays
 * listed as not found instead of silently changing the config. */
static void themes_tab_populate(GtkWidget* combo)
{
    GPtrArray* names;
    char* current;
    gboolean current_found = FALSE;
    guint i;

    if (g_object_get_data(G_OBJECT(combo), "themes-scanned"))
        return;
    g_object_set_data(G_OBJECT(combo), "themes-scanned",
                      GINT_TO_POINTER(TRUE));
    current = g_strdup(gtk_combo_box_get_active_id(GTK_COMBO_BOX(combo)));
    names = pcmanfm_list_system_themes();

    g_signal_handlers_block_by_func(combo, on_theme_combo_changed,
                                    NULL);
    gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(combo));
    themes_tab_append_fixed(combo);
    if (names->len > 0)
        gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(combo), NULL, "");
    for (i = 0; i < names->len; i++)
    {
        const char* name = g_ptr_array_index(names, i);
        char* id = g_strdup_printf("gtk:%s", name);

        gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(combo), id, name);
        if (current && g_strcmp0(current, id) == 0)
            current_found = TRUE;
        g_free(id);
    }
    if (current && g_str_has_prefix(current, "gtk:") && !current_found)
    {
        char* label = g_strdup_printf(_("%s (not found)"), current + 4);

        if (names->len == 0)
            gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(combo),
                                      NULL, "");
        gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(combo), current,
                                  label);
        g_free(label);
    }
    if (current)
        gtk_combo_box_set_active_id(GTK_COMBO_BOX(combo), current);
    g_signal_handlers_unblock_by_func(combo, on_theme_combo_changed,
                                      NULL);
    g_free(current);
    g_ptr_array_unref(names);
}

static void on_themes_page_map(GtkWidget* page, GtkWidget* combo)
{
    themes_tab_populate(combo);
}

static void on_theme_combo_popup(GtkWidget* combo)
{
    themes_tab_populate(combo);
}

/* "White-ish foreground color": the choice, and below it the color button,
 * which is sensitive for Custom only and otherwise shows the color in use */
extern gint fm_fg_mode; /* app-config.c: 0 theme, 1 white, 2 custom */
extern guint fm_fg_rgb; /* app-config.c, 0xRRGGBB */
extern const guint fm_fg_default_rgb;

static void fg_color_show(GtkWidget* btn)
{
    GtkWidget* reset = g_object_get_data(G_OBJECT(btn), "fm-reset");
    GdkRGBA c = { 1.0, 1.0, 1.0, 1.0 }; /* white */

    if (fm_fg_mode == 2)
    {
        c.red = ((fm_fg_rgb >> 16) & 0xff) / 255.0;
        c.green = ((fm_fg_rgb >> 8) & 0xff) / 255.0;
        c.blue = (fm_fg_rgb & 0xff) / 255.0;
    }
    else if (fm_fg_mode == 0)
        gtk_style_context_lookup_color(gtk_widget_get_style_context(btn),
                                       "theme_fg_color", &c);
    gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(btn), &c); /* no "color-set" */
    gtk_widget_set_sensitive(reset, fm_fg_rgb != fm_fg_default_rgb);
}

static void on_fg_mode_changed(GtkComboBox* combo, GtkWidget* color_row)
{
    const char* id = gtk_combo_box_get_active_id(combo);
    int mode;

    if (!id)
        return;
    mode = g_ascii_digit_value(id[0]);
    fm_fg_mode = mode;
    gtk_widget_set_sensitive(color_row, mode == 2);
    pcmanfm_apply_fg_color();
    fg_color_show(g_object_get_data(G_OBJECT(color_row), "fm-button"));
}

static void on_fg_color_set(GtkColorButton* btn, gpointer unused)
{
    GdkRGBA c;

    gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(btn), &c);
    fm_fg_rgb = (((guint)(c.red * 255.0 + 0.5) & 0xff) << 16)
              | (((guint)(c.green * 255.0 + 0.5) & 0xff) << 8)
              |  ((guint)(c.blue * 255.0 + 0.5) & 0xff);
    pcmanfm_apply_fg_color();
    fg_color_show(GTK_WIDGET(btn));
}

static void on_fg_color_reset(GtkButton* reset, GtkWidget* btn)
{
    fm_fg_rgb = fm_fg_default_rgb;
    pcmanfm_apply_fg_color();
    fg_color_show(btn);
}

/* the theme was changed: the button may show a color of the theme */
static void on_fg_style_updated(GtkWidget* btn, gpointer unused)
{
    if (fm_fg_mode == 0)
        fg_color_show(btn);
}

static void add_fg_color_rows(GtkWidget* page)
{
    GtkWidget *row, *color_row, *label, *combo, *btn, *reset;

    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_margin_start(row, 18); /* a child of Theme: */
    label = gtk_label_new_with_mnemonic(_("White-ish _foreground color:"));
    combo = gtk_combo_box_text_new();
    /* the ids are the values of fm_fg_mode */
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(combo), "1", _("White"));
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(combo), "0", _("From current color theme"));
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(combo), "2", _("Custom"));
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(combo),
                                fm_fg_mode == 1 ? "1" : fm_fg_mode == 2 ? "2" : "0");
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), combo);
    gtk_widget_set_tooltip_text(combo, _("Color of the text and symbolic icons"));
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), combo, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), row, FALSE, FALSE, 0);

    color_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_margin_start(color_row, 36); /* twice the inset: a child of White-ish */
    gtk_style_context_add_class(gtk_widget_get_style_context(color_row),
                                "fm-pref-child-of-child");
    label = gtk_label_new_with_mnemonic(_("Custom co_lor:"));
    btn = gtk_color_button_new();
    gtk_color_button_set_title(GTK_COLOR_BUTTON(btn), _("White-ish foreground color"));
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    reset = gtk_button_new_with_label(_("Reset"));
    g_object_set_data(G_OBJECT(btn), "fm-reset", reset);
    g_object_set_data(G_OBJECT(color_row), "fm-button", btn);
    gtk_box_pack_start(GTK_BOX(color_row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(color_row), btn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(color_row), reset, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), color_row, FALSE, FALSE, 0);
    gtk_widget_set_sensitive(color_row, fm_fg_mode == 2);
    fg_color_show(btn);

    g_signal_connect(combo, "changed", G_CALLBACK(on_fg_mode_changed), color_row);
    g_signal_connect(btn, "color-set", G_CALLBACK(on_fg_color_set), NULL);
    g_signal_connect(btn, "style-updated", G_CALLBACK(on_fg_style_updated), NULL);
    g_signal_connect(reset, "clicked", G_CALLBACK(on_fg_color_reset), btn);
}

static void init_themes_tab(GtkBuilder* builder)
{
    GtkNotebook* nb = GTK_NOTEBOOK(gtk_builder_get_object(builder, "notebook"));
    GtkWidget *page, *row, *label, *combo, *note;
    GtkWidget *icon_row, *icon_label, *icon_combo;
    const char* current;
    const char* icon_current;

    if (!nb)
    {
        g_warning("pref: no notebook found for the Themes tab");
        return;
    }
    page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_set_border_width(GTK_CONTAINER(page), 12);
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("_Theme:"));
    pref_heading_color(label);
    combo = gtk_combo_box_text_new();
    themes_tab_append_fixed(combo);
    current = fm_theme_name ? fm_theme_name : "nordic-darker";
    if (g_str_has_prefix(current, "gtk:"))
    {
        /* the configured theme, listed before any scan so the
         * selector is right even if the tab is never opened */
        gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(combo), NULL, "");
        gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(combo), current,
                                  current + 4);
    }
    else if (!themes_tab_is_bundled(current)
             && g_strcmp0(current, "system") != 0)
        current = "system"; /* unknown value: shown as System */
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(combo), current);
    gtk_combo_box_set_row_separator_func(GTK_COMBO_BOX(combo),
                                         themes_tab_separator,
                                         NULL, NULL);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), combo);
    gtk_widget_set_tooltip_text(combo,
            _("Nordic Bluish, Nordic Darker, Breeze and Breeze "
              "Dark are installed with "
              "the program. The other entries are GTK3 themes "
              "found in the usual theme folders when this tab is "
              "opened. System follows the desktop theme."));
    icon_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    icon_label = gtk_label_new_with_mnemonic(_("_Icon Theme:"));
    pref_heading_color(icon_label);
    icon_combo = gtk_combo_box_text_new();
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(icon_combo),
                              "pcmanfm_a_dark_theme",
                              "pcmanfm_a_dark_theme");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(icon_combo),
                              "pcmanfm_a_somewhat_lighter_theme",
                              "pcmanfm_a_somewhat_lighter_theme");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(icon_combo), "system",
                              _("Icons from the default system "
                                "GTK theme"));
    icon_current = fm_icon_theme_name ? fm_icon_theme_name
                                      : "pcmanfm_a_dark_theme";
    if (g_strcmp0(icon_current, "pcmanfm_a_dark_theme") != 0
        && g_strcmp0(icon_current,
                      "pcmanfm_a_somewhat_lighter_theme") != 0
        && g_strcmp0(icon_current, "system") != 0)
        icon_current = "system"; /* unknown value: shown as System */
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(icon_combo), icon_current);
    gtk_label_set_mnemonic_widget(GTK_LABEL(icon_label), icon_combo);
    gtk_widget_set_tooltip_text(icon_combo,
            _("pcmanfm_a_dark_theme and "
              "pcmanfm_a_somewhat_lighter_theme are installed "
              "with the program: folder, file type and drive "
              "icons in dark and somewhat lighter colors, "
              "with Adwaita for the icons they do not have. "
              "The other entry follows the desktop icon "
              "theme."));
    note = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(note),
        _("<span foreground=\"#F5A65B\">Only the built in "
          "main/color themes are expected to work seamlessly, "
          "many themes break at unusually small font sizes or "
          "just generally look weird in pcmanfm_a.</span>"));
    gtk_widget_set_margin_start(note, 0); /* same indent as Theme: */
    gtk_widget_set_margin_end(note, 18);
    gtk_label_set_line_wrap(GTK_LABEL(note), TRUE);
#if GTK_CHECK_VERSION(3, 16, 0)
    gtk_label_set_xalign(GTK_LABEL(note), 0.0);
#endif
    gtk_widget_set_halign(note, GTK_ALIGN_START);
    g_signal_connect(combo, "changed",
                     G_CALLBACK(on_theme_combo_changed), NULL);
    g_signal_connect(icon_combo, "changed",
                     G_CALLBACK(on_icon_theme_combo_changed), NULL);
    g_signal_connect(combo, "popup",
                     G_CALLBACK(on_theme_combo_popup), NULL);
    g_signal_connect(page, "map",
                     G_CALLBACK(on_themes_page_map), combo);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), combo, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(icon_row), icon_label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(icon_row), icon_combo, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), note, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), row, FALSE, FALSE, 0);
    add_fg_color_rows(page);
    gtk_box_pack_start(GTK_BOX(page), icon_row, FALSE, FALSE, 0);
    gtk_notebook_append_page(nb, page, gtk_label_new(_("Themes")));
    gtk_widget_show_all(page);
}
#else
static void init_themes_tab(GtkBuilder* builder) { }
static void init_cut_color_row(GtkBuilder* builder) { }
static void init_copy_color_row(GtkBuilder* builder) { }
static void init_color_marks_on_selected_row(GtkBuilder* builder) { }
static void init_view_font_row(GtkBuilder* builder) { }
static void init_side_font_row(GtkBuilder* builder) { }
static void init_startup_veil_row(GtkBuilder* builder) { }
static void init_drop_rebuild_row(GtkBuilder* builder) { }
static void init_search_keys_row(GtkBuilder* builder) { }
static void init_rubber_speed_row(GtkBuilder* builder) { }
static void init_rubber_rate_row(GtkBuilder* builder) { }
static void init_rubber_ramp_row(GtkBuilder* builder) { }
static void init_search_strip_width_row(GtkBuilder* builder) { }
static void init_default_resolution_row(GtkBuilder* builder) { }
static void init_sel_size_limit_row(GtkBuilder* builder) { }
static void init_open_confirm_row(GtkBuilder* builder) { }
static void init_edit_desktop_row(GtkBuilder* builder) { }
static void init_fixed_new_tab_row(GtkBuilder* builder) { }
static void init_classic_context_menu_row(GtkBuilder* builder) { }
static void init_sel_size_staged_row(GtkBuilder* builder) { }
static void init_status_and_zoom_rows(GtkBuilder* builder) { }
#endif

/* ---- compact preferences dialog ----
 *
 * The dialog is built by pref.ui plus the rows above, at the theme's font
 * size, spacing and padding, and several things in it ask GTK for the old
 * size outright, so shrinking the contents alone would not shrink the
 * window. After everything is built, pref_compact() walks the whole dialog
 * and tells each of those things the new size:
 *
 * - font: 8 pt everywhere (CSS, class fm-pref-compact on the dialog), and
 *   the font buttons no longer draw their label at the chosen size, which
 *   was the largest text in the dialog (use-size off; the family is still
 *   previewed);
 * - padding of buttons, entries, combos, check boxes, tree view cells and
 *   the notebook/frame/scrolled window borders: a pixel or two (CSS);
 * - box and grid spacing, container border widths and widget margins:
 *   capped (2 px vertical, 4 px horizontal, indents kept up to 18 px);
 * - only labels longer than PREF_LABEL_MAX_CHARS wrap (at word
 *   boundaries, with max-width-chars set: wrap alone still asks for the
 *   whole line as its natural width, max-width-chars is what caps the
 *   request), so the longest settings take two lines instead of widening
 *   the window, and short labels are never squeezed into letter columns;
 * - plain entries ask for at most 28 characters (long commands and paths
 *   scroll inside the entry), combo box renderers for at most 24;
 * - every explicit size request from pref.ui is cleared, the dialog gets
 *   an explicit default size, button boxes (the Close button) do not
 *   expand, and the notebook and its ancestors do, so extra height goes
 *   to the page and not to the action area;
 * - scrolled windows propagate their natural size with no minimum content
 *   size (a minimum from pref.ui would otherwise pin them, and clearing it
 *   without propagating would collapse them), and the page ones cap the
 *   content at PREF_PAGE_MAX_WIDTH by PREF_PAGE_MAX_HEIGHT
 *   (make_pages_scrollable below), so no single row or page can pin the
 *   window wider or taller than that; it scrolls instead.
 * The tabs are on top and the old tab list pane is hidden
 * (pref_hide_tab_list below), which is what the wider page cap spends.
 *
 * The numbers below are the ones to tweak if it ends up too tight or still
 * too big. */
#define PREF_FONT_PT 8
#define PREF_LABEL_MAX_CHARS 60
#define PREF_ENTRY_MAX_CHARS 28
#define PREF_PAGE_MAX_WIDTH 515
#define PREF_PAGE_MAX_HEIGHT 320
#define PREF_WINDOW_WIDTH 545
#define PREF_WINDOW_HEIGHT 400

#if GTK_CHECK_VERSION(3, 20, 0)
/* cell renderer padding is part of a tree view row / combo box width */
static void pref_compact_cells(GtkCellLayout* layout, gboolean combo)
{
    GList *cells = gtk_cell_layout_get_cells(layout), *c;

    for (c = cells; c; c = c->next)
    {
        if (g_object_class_find_property(G_OBJECT_GET_CLASS(c->data), "xpad"))
            g_object_set(c->data, "xpad", 2, "ypad", 1, NULL);
        if (g_object_class_find_property(G_OBJECT_GET_CLASS(c->data), "ellipsize"))
            g_object_set(c->data, "ellipsize", PANGO_ELLIPSIZE_END, NULL);
        if (combo && g_object_class_find_property(G_OBJECT_GET_CLASS(c->data), "width-chars"))
        {
            gint chars = -1;

            g_object_get(c->data, "width-chars", &chars, NULL);
            if (chars < 0 || chars > 24)
                g_object_set(c->data, "width-chars", 24, NULL);
        }
    }
    g_list_free(cells);
}

/* Make w and every ancestor up to the window span the full width:
 * expand and fill in a horizontal parent box, fill the width (but not
 * expand vertically) in a vertical one, and stretch an alignment.
 * Without this a button box can sit as a narrow box in the middle of
 * the dialog, and layout END only moves its buttons within that. */
static void pref_span_width(GtkWidget* w)
{
    GtkWidget* p;

    for (p = w; p && !GTK_IS_WINDOW(p); p = gtk_widget_get_parent(p))
    {
        GtkWidget* par = gtk_widget_get_parent(p);

        gtk_widget_set_hexpand(p, TRUE);
        gtk_widget_set_halign(p, GTK_ALIGN_FILL);
        if (g_object_class_find_property(G_OBJECT_GET_CLASS(p), "xalign"))
            g_object_set(p, "xalign", 1.0, "xscale", 1.0, NULL);
        if (par && GTK_IS_BOX(par))
        {
            gboolean horiz = gtk_orientable_get_orientation(GTK_ORIENTABLE(par))
                             == GTK_ORIENTATION_HORIZONTAL;

            gtk_container_child_set(GTK_CONTAINER(par), p,
                                    "expand", horiz, "fill", horiz, NULL);
        }
    }
}

static void pref_compact_widget(GtkWidget* w)
{
    GtkWidget* parent = gtk_widget_get_parent(w);
    int req_w, req_h;

    /* explicit size requests from pref.ui pin the old size */
    gtk_widget_get_size_request(w, &req_w, &req_h);
    if (req_w > 0 || req_h > 0)
        gtk_widget_set_size_request(w, -1, -1);

    {
        /* the auto-selection delay scale keeps its old margins */
        int margin_cap = GTK_IS_SCALE(w) ? 2 : 0;

        if (gtk_widget_get_margin_top(w) > margin_cap)
            gtk_widget_set_margin_top(w, margin_cap);
        if (gtk_widget_get_margin_bottom(w) > margin_cap)
            gtk_widget_set_margin_bottom(w, margin_cap);
    }
    {
        /* the drop-refresh subitem is inset 6 + 18, past the usual cap */
        int start_cap = 18;

        if (GTK_IS_CHECK_BUTTON(w) && gtk_button_get_label(GTK_BUTTON(w)) &&
            strstr(gtk_button_get_label(GTK_BUTTON(w)), "Make a new view"))
            start_cap = 24;
        if (gtk_style_context_has_class(gtk_widget_get_style_context(w),
                                        "fm-pref-child-of-child"))
            start_cap = 36; /* twice the child inset */
        if (gtk_widget_get_margin_start(w) > start_cap)
            gtk_widget_set_margin_start(w, start_cap);
    }
    if (gtk_widget_get_margin_end(w) > 18)
        gtk_widget_set_margin_end(w, 18);

    if (GTK_IS_WINDOW(w))
        gtk_window_set_default_size(GTK_WINDOW(w), PREF_WINDOW_WIDTH, PREF_WINDOW_HEIGHT);
    else if (GTK_IS_LABEL(w))
    {
        /* frame headings and short labels stay on one line; only the
         * longest settings wrap, and only at word boundaries, so a label
         * can never be squeezed into a column of letters */
        if (!(parent && GTK_IS_FRAME(parent) &&
              gtk_frame_get_label_widget(GTK_FRAME(parent)) == w))
        {
            const char* text = gtk_label_get_text(GTK_LABEL(w));
            int len = text ? (int)g_utf8_strlen(text, -1) : 0;

            gtk_label_set_ellipsize(GTK_LABEL(w), PANGO_ELLIPSIZE_NONE);
            if (len > PREF_LABEL_MAX_CHARS)
            {
                gtk_label_set_line_wrap(GTK_LABEL(w), TRUE);
                gtk_label_set_line_wrap_mode(GTK_LABEL(w), PANGO_WRAP_WORD);
                gtk_label_set_max_width_chars(GTK_LABEL(w), PREF_LABEL_MAX_CHARS);
            }
            else
            {
                gtk_label_set_line_wrap(GTK_LABEL(w), FALSE);
                gtk_label_set_max_width_chars(GTK_LABEL(w), -1);
            }
            if (gtk_label_get_width_chars(GTK_LABEL(w)) > PREF_LABEL_MAX_CHARS)
                gtk_label_set_width_chars(GTK_LABEL(w), PREF_LABEL_MAX_CHARS);
        }
    }
    else if (GTK_IS_FONT_BUTTON(w))
    {
        gtk_font_button_set_use_size(GTK_FONT_BUTTON(w), FALSE);
        gtk_widget_set_valign(w, GTK_ALIGN_CENTER);
    }
    else if (GTK_IS_SPIN_BUTTON(w))
    {
        GtkAdjustment* adj = gtk_spin_button_get_adjustment(GTK_SPIN_BUTTON(w));
        int digits = gtk_spin_button_get_digits(GTK_SPIN_BUTTON(w));
        char buf[32];
        int need = 1, len;

        gtk_widget_set_valign(w, GTK_ALIGN_CENTER);
        /* no wider than the largest value it can show */
        len = g_snprintf(buf, sizeof buf, "%.*f", digits, gtk_adjustment_get_upper(adj));
        if (len > need)
            need = len;
        len = g_snprintf(buf, sizeof buf, "%.*f", digits, gtk_adjustment_get_lower(adj));
        if (len > need)
            need = len;
        if (gtk_entry_get_width_chars(GTK_ENTRY(w)) > need)
            gtk_entry_set_width_chars(GTK_ENTRY(w), need);
    }
    else if (GTK_IS_COMBO_BOX(w) || GTK_IS_BUTTON(w))
        gtk_widget_set_valign(w, GTK_ALIGN_CENTER); /* not stretched by a two-line label */
    else if (GTK_IS_ENTRY(w))
    {
        GtkWidget* p;
        gboolean in_combo = FALSE;

        gtk_widget_set_valign(w, GTK_ALIGN_CENTER);
        for (p = parent; p; p = gtk_widget_get_parent(p))
            if (GTK_IS_COMBO_BOX(p))
            {
                in_combo = TRUE;
                break;
            }
        if (!in_combo &&
            (gtk_entry_get_width_chars(GTK_ENTRY(w)) < 0 ||
             gtk_entry_get_width_chars(GTK_ENTRY(w)) > PREF_ENTRY_MAX_CHARS))
            gtk_entry_set_width_chars(GTK_ENTRY(w), PREF_ENTRY_MAX_CHARS);
    }

    /* button boxes, above all the dialog action area, must not expand
     * vertically: that is what turned the Close button into a square
     * eating all the height the page scrolled window gave up. The box
     * itself spans the width, its buttons sit at the right end, and
     * there is no spacing or padding around it. */
    if (GTK_IS_BUTTON_BOX(w))
    {
        gtk_button_box_set_layout(GTK_BUTTON_BOX(w), GTK_BUTTONBOX_END);
        gtk_box_set_homogeneous(GTK_BOX(w), FALSE);
        gtk_box_set_spacing(GTK_BOX(w), 0);
        gtk_widget_set_vexpand(w, FALSE);
        gtk_widget_set_valign(w, GTK_ALIGN_CENTER);
        pref_span_width(w);
        if (parent && GTK_IS_BOX(parent) &&
            gtk_orientable_get_orientation(GTK_ORIENTABLE(parent)) == GTK_ORIENTATION_VERTICAL)
            gtk_box_set_spacing(GTK_BOX(parent), 0);
    }
    if (GTK_IS_BUTTON(w) && parent &&
        (GTK_IS_BUTTON_BOX(parent) ||
         (gtk_button_get_label(GTK_BUTTON(w)) &&
          strstr(gtk_button_get_label(GTK_BUTTON(w)), "Close"))))
    {
        gtk_widget_set_hexpand(w, FALSE);
        gtk_widget_set_vexpand(w, FALSE);
        gtk_widget_set_halign(w, GTK_ALIGN_END);
        gtk_widget_set_valign(w, GTK_ALIGN_CENTER);
        gtk_widget_set_margin_top(w, 0);
        gtk_widget_set_margin_bottom(w, 0);
        gtk_widget_set_margin_end(w, 0);
        if (GTK_IS_BUTTON_BOX(parent))
        {
            /* a secondary button is put at the opposite end, and a
             * homogeneous cell can hold it away from the edge */
            gtk_button_box_set_child_secondary(GTK_BUTTON_BOX(parent), w, FALSE);
            gtk_button_box_set_child_non_homogeneous(GTK_BUTTON_BOX(parent), w, TRUE);
        }
        if (GTK_IS_BOX(parent))
            /* its cell takes the extra width, the button sits at its end */
            gtk_container_child_set(GTK_CONTAINER(parent), w,
                                    "expand", TRUE, "fill", FALSE, NULL);
        pref_span_width(parent);
    }

    if (GTK_IS_BOX(w))
    {
        int spacing = gtk_box_get_spacing(GTK_BOX(w));
        int max = gtk_orientable_get_orientation(GTK_ORIENTABLE(w)) == GTK_ORIENTATION_VERTICAL ? 2 : 4;

        if (spacing > max)
            gtk_box_set_spacing(GTK_BOX(w), max);
    }
    if (GTK_IS_GRID(w))
    {
        if (gtk_grid_get_row_spacing(GTK_GRID(w)) > 2)
            gtk_grid_set_row_spacing(GTK_GRID(w), 2);
        if (gtk_grid_get_column_spacing(GTK_GRID(w)) > 4)
            gtk_grid_set_column_spacing(GTK_GRID(w), 4);
    }
    /* no border widths: dialog, notebook ancestors, pages and the
     * action area each had a few pixels, stacking into the redundant
     * frame around the whole dialog */
    if (GTK_IS_CONTAINER(w) && gtk_container_get_border_width(GTK_CONTAINER(w)) > 0)
        gtk_container_set_border_width(GTK_CONTAINER(w), 0);

    /* GtkAlignment padding (the frame contents indent in pref.ui), by
     * property name so the deprecated type is not named */
    if (g_object_class_find_property(G_OBJECT_GET_CLASS(w), "left-padding"))
    {
        guint left = 0;

        g_object_get(w, "left-padding", &left, NULL);
        g_object_set(w, "left-padding", MIN(left, (guint)6), "right-padding", 0,
                     "top-padding", 0, "bottom-padding", 0, NULL);
    }

    if (GTK_IS_SCROLLED_WINDOW(w))
    {
#if GTK_CHECK_VERSION(3, 22, 0)
        GtkWidget* child = gtk_bin_get_child(GTK_BIN(w));
        const char* name = child ? gtk_buildable_get_name(GTK_BUILDABLE(child)) : NULL;
        /* the Modules lists are empty by default and their pref.ui
         * size request was cleared above, so without a minimum
         * content height they collapse to nothing */
        gboolean modules = name && (strcmp(name, "modules_blacklist") == 0 ||
                                    strcmp(name, "modules_whitelist") == 0);

        gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(w), TRUE);
        gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(w), TRUE);
        gtk_scrolled_window_set_min_content_width(GTK_SCROLLED_WINDOW(w), 0);
        gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(w),
                                                   modules ? 72 : 0);
#endif
        gtk_scrolled_window_set_overlay_scrolling(GTK_SCROLLED_WINDOW(w), FALSE);
        gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(w), GTK_SHADOW_NONE);
    }
    if (GTK_IS_VIEWPORT(w))
        gtk_viewport_set_shadow_type(GTK_VIEWPORT(w), GTK_SHADOW_NONE);

    if (GTK_IS_TREE_VIEW(w))
    {
        GList *cols = gtk_tree_view_get_columns(GTK_TREE_VIEW(w)), *l;
        const char* name = gtk_buildable_get_name(GTK_BUILDABLE(w));

        if (name && (strcmp(name, "modules_blacklist") == 0 ||
                     strcmp(name, "modules_whitelist") == 0))
        {
            GtkWidget* parent = gtk_widget_get_parent(w);

            /* the box matched modules may show up in: theme base
             * color and the stock inset shadow, see the CSS below */
            gtk_style_context_add_class(gtk_widget_get_style_context(w),
                                        "fm-pref-modules-list");
            gtk_widget_set_size_request(w, -1, 72);
            if (parent && GTK_IS_SCROLLED_WINDOW(parent))
            {
                gtk_style_context_add_class(gtk_widget_get_style_context(parent),
                                            "fm-pref-modules-list");
                gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(parent),
                                                    GTK_SHADOW_IN);
            }
        }

        for (l = cols; l; l = l->next)
        {
            GtkTreeViewColumn* col = l->data;

            gtk_tree_view_column_set_spacing(col, 2);
            if (gtk_tree_view_column_get_sizing(col) == GTK_TREE_VIEW_COLUMN_FIXED)
            {
                gtk_tree_view_column_set_sizing(col, GTK_TREE_VIEW_COLUMN_AUTOSIZE);
                gtk_tree_view_column_set_fixed_width(col, -1);
            }
            pref_compact_cells(GTK_CELL_LAYOUT(col), FALSE);
        }
        g_list_free(cols);
    }
    if (GTK_IS_CELL_LAYOUT(w)) /* combo boxes */
        pref_compact_cells(GTK_CELL_LAYOUT(w), TRUE);

    if (GTK_IS_FRAME(w))
    {
        GtkWidget* label = gtk_frame_get_label_widget(GTK_FRAME(w));

        if (label)
            pref_compact_widget(label);
    }
    if (GTK_IS_NOTEBOOK(w))
    {
        GtkWidget* p;
        int i, n = gtk_notebook_get_n_pages(GTK_NOTEBOOK(w));

        gtk_notebook_set_show_border(GTK_NOTEBOOK(w), FALSE);

        /* extra window size goes to the page, not to the action area */
        for (p = w; gtk_widget_get_parent(p); p = gtk_widget_get_parent(p))
        {
            GtkWidget* par = gtk_widget_get_parent(p);

            if (GTK_IS_WINDOW(par))
                break;
            gtk_widget_set_hexpand(p, TRUE);
            gtk_widget_set_vexpand(p, TRUE);
            if (GTK_IS_BOX(par))
                gtk_container_child_set(GTK_CONTAINER(par), p,
                                        "expand", TRUE, "fill", TRUE, NULL);
        }

        for (i = 0; i < n; i++)
        {
            GtkWidget* page = gtk_notebook_get_nth_page(GTK_NOTEBOOK(w), i);
            GtkWidget* tab = gtk_notebook_get_tab_label(GTK_NOTEBOOK(w), page);

            if (tab)
                pref_compact_widget(tab);
        }
    }
    if (GTK_IS_CONTAINER(w))
    {
        GList *kids = gtk_container_get_children(GTK_CONTAINER(w)), *l;

        for (l = kids; l; l = l->next)
            pref_compact_widget(GTK_WIDGET(l->data));
        g_list_free(kids);
    }
}

static GtkWidget* pref_find_close(GtkWidget* w)
{
    GList *kids, *l;
    GtkWidget* res = NULL;

    if (GTK_IS_BUTTON(w) && gtk_button_get_label(GTK_BUTTON(w)) &&
        (strstr(gtk_button_get_label(GTK_BUTTON(w)), "Close") ||
         strstr(gtk_button_get_label(GTK_BUTTON(w)), "close")))
        return w;
    if (!GTK_IS_CONTAINER(w))
        return NULL;
    kids = gtk_container_get_children(GTK_CONTAINER(w));
    for (l = kids; l && !res; l = l->next)
        res = pref_find_close(GTK_WIDGET(l->data));
    g_list_free(kids);
    return res;
}

static GtkWidget* pref_find_any_button(GtkWidget* w)
{
    GList *kids, *l;
    GtkWidget* res = NULL;

    if (GTK_IS_BUTTON(w))
        return w;
    if (!GTK_IS_CONTAINER(w))
        return NULL;
    kids = gtk_container_get_children(GTK_CONTAINER(w));
    for (l = kids; l && !res; l = l->next)
        res = pref_find_any_button(GTK_WIDGET(l->data));
    g_list_free(kids);
    return res;
}

static gboolean pref_contains_notebook(GtkWidget* w)
{
    GList *kids, *l;
    gboolean res = FALSE;

    if (GTK_IS_NOTEBOOK(w))
        return TRUE;
    if (!GTK_IS_CONTAINER(w))
        return FALSE;
    kids = gtk_container_get_children(GTK_CONTAINER(w));
    for (l = kids; l && !res; l = l->next)
        res = pref_contains_notebook(GTK_WIDGET(l->data));
    g_list_free(kids);
    return res;
}

static void pref_close_clicked(GtkButton* button, GtkDialog* dlg)
{
    (void)button;
    gtk_dialog_response(dlg, GTK_RESPONSE_CLOSE);
}

/* The empty strip above Close is GtkDialog's internal allocation
 * around the action area. A size request is only a minimum, so it
 * cannot shrink that strip, and CSS padding on the action area does
 * not control it either. So Close leaves the action area: it goes in
 * a plain box at the bottom of the content area, as tall as the
 * button and no taller, and the action area is hidden. */
static void pref_move_close(GtkWidget* dlg)
{
    GtkWidget *area, *content, *close, *parent, *box;

    if (!GTK_IS_DIALOG(dlg))
        return;
    area = gtk_dialog_get_action_area(GTK_DIALOG(dlg));
    content = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    if (!area || !content)
        return;
    close = pref_find_close(area);
    if (!close)
        close = pref_find_any_button(area);
    if (!close)
        return;
    parent = gtk_widget_get_parent(close);
    if (!parent)
        return;

    g_object_ref(close);
    gtk_container_remove(GTK_CONTAINER(parent), close);
    /* the dialog's own clicked handler would fire the response a
     * second time, on a dialog the first one already destroyed */
    g_signal_handlers_disconnect_matched(close, G_SIGNAL_MATCH_DATA,
                                         0, 0, NULL, NULL, dlg);
    g_signal_connect(close, "clicked", G_CALLBACK(pref_close_clicked), dlg);

    box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_container_set_border_width(GTK_CONTAINER(box), 0);
    gtk_widget_set_hexpand(box, TRUE);
    gtk_widget_set_vexpand(box, FALSE);
    gtk_widget_set_halign(box, GTK_ALIGN_FILL);
    gtk_widget_set_valign(box, GTK_ALIGN_END);
    gtk_widget_set_margin_top(box, 0);
    gtk_widget_set_margin_bottom(box, 0);
    gtk_widget_set_margin_start(box, 0);
    gtk_widget_set_margin_end(box, 0);

    gtk_widget_set_hexpand(close, FALSE);
    gtk_widget_set_vexpand(close, FALSE);
    gtk_widget_set_halign(close, GTK_ALIGN_END);
    gtk_widget_set_valign(close, GTK_ALIGN_END);
    gtk_widget_set_margin_top(close, 0);
    gtk_widget_set_margin_bottom(close, 0);
    gtk_widget_set_margin_start(close, 0);
    gtk_widget_set_margin_end(close, 0);
    gtk_box_pack_end(GTK_BOX(box), close, FALSE, FALSE, 0);
    g_object_unref(close);

    if (GTK_IS_BOX(content))
        gtk_box_set_spacing(GTK_BOX(content), 0);
    if (GTK_IS_CONTAINER(content))
        gtk_container_set_border_width(GTK_CONTAINER(content), 0);
    /* The dump showed the dialog vbox children in the wrong order
     * with the wrong packing: Close box first, the notebook hbox not
     * absorbing the dialog's extra height (the two 11px gaps), and
     * the empty action_box wrapper still visible at the bottom.
     * Repack the vbox start-packed in explicit order: the notebook
     * hbox expanding and filling, then the Close box, then the
     * hidden action_box. */
    {
        GtkWidget* action_box = gtk_widget_get_parent(area);
        GtkWidget* vbox = action_box ? gtk_widget_get_parent(action_box) : NULL;

        if (!vbox || !GTK_IS_BOX(vbox))
            vbox = gtk_widget_get_parent(content);
        if (!vbox || !GTK_IS_BOX(vbox))
            vbox = content;
        if (GTK_IS_BOX(vbox))
        {
            GList *kids = gtk_container_get_children(GTK_CONTAINER(vbox)), *l;

            gtk_box_set_spacing(GTK_BOX(vbox), 0);
            gtk_box_set_homogeneous(GTK_BOX(vbox), FALSE);
            gtk_container_set_border_width(GTK_CONTAINER(vbox), 0);
            for (l = kids; l; l = l->next)
                g_object_ref(l->data);
            for (l = kids; l; l = l->next)
                gtk_container_remove(GTK_CONTAINER(vbox), GTK_WIDGET(l->data));
            for (l = kids; l; l = l->next)
            {
                GtkWidget* child = l->data;
                gboolean expand;

                if (child == action_box)
                    continue;
                expand = pref_contains_notebook(child);
                gtk_widget_set_vexpand(child, expand);
                gtk_widget_set_valign(child, GTK_ALIGN_FILL);
                gtk_widget_set_margin_top(child, 0);
                gtk_widget_set_margin_bottom(child, 0);
                gtk_box_pack_start(GTK_BOX(vbox), child, expand, TRUE, 0);
            }
            gtk_box_pack_start(GTK_BOX(vbox), box, FALSE, FALSE, 0);
            if (action_box && g_list_find(kids, action_box))
            {
                gtk_box_pack_start(GTK_BOX(vbox), action_box, FALSE, FALSE, 0);
                gtk_widget_set_no_show_all(action_box, TRUE);
                gtk_widget_hide(action_box);
            }
            for (l = kids; l; l = l->next)
                g_object_unref(l->data);
            g_list_free(kids);
            gtk_widget_queue_resize(vbox);
        }
        else
            gtk_box_pack_end(GTK_BOX(content), box, FALSE, FALSE, 0);
    }

    gtk_widget_set_no_show_all(area, TRUE);
    gtk_widget_hide(area);
    gtk_widget_show(box);
    gtk_widget_show(close);
}

/* ---- the font of the Preferences window (Display > Miscellaneous) ---- */
extern char* fm_pref_font; /* app-config.c */

/* over the compact CSS below, which only sets PREF_FONT_PT */
static void pref_font_reload(void)
{
    static GtkCssProvider* provider = NULL;
    char *font, *css;

    if (!provider)
    {
        provider = gtk_css_provider_new();
        gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
                                                  GTK_STYLE_PROVIDER(provider),
                                                  FM_CSS_PRIORITY_APP + 2);
    }
    font = font_to_css(fm_pref_font, PREF_FONT_PT, TRUE);
    css = g_strdup_printf(".fm-pref-compact, .fm-pref-compact * {%s}", font);
    gtk_css_provider_load_from_data(provider, css, -1, NULL);
    g_free(css);
    g_free(font);
}

static void on_pref_font_set(GtkFontButton* btn, GtkWidget* reset_btn)
{
    char* font = gtk_font_chooser_get_font(GTK_FONT_CHOOSER(btn));

    g_free(fm_pref_font);
    fm_pref_font = (font && *font) ? g_strdup(font) : NULL;
    g_free(font);
    gtk_widget_set_sensitive(reset_btn, g_strcmp0(fm_pref_font, fm_default_pref_font) != 0);
    pref_font_reload();
}

static void on_pref_font_reset(GtkButton* reset_btn, GtkFontButton* btn)
{
    g_free(fm_pref_font);
    fm_pref_font = g_strdup(fm_default_pref_font);
    g_signal_handlers_block_by_func(btn, on_pref_font_set, reset_btn);
    gtk_font_chooser_set_font(GTK_FONT_CHOOSER(btn), fm_default_pref_font);
    g_signal_handlers_unblock_by_func(btn, on_pref_font_set, reset_btn);
    gtk_widget_set_sensitive(GTK_WIDGET(reset_btn), FALSE);
    pref_font_reload();
}

static void init_pref_font_row(GtkBuilder* builder)
{
    GtkWidget* anchor = pref_builder_widget(builder, "si_unit");
    GtkWidget* box = anchor ? gtk_widget_get_parent(anchor) : NULL;
    GtkWidget *row, *label, *btn, *reset;

    if (!box || !GTK_IS_BOX(box))
    {
        g_warning("pref: no place found for the Preferences font option");
        return;
    }
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    label = gtk_label_new_with_mnemonic(_("_Preferences font:"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    btn = gtk_font_button_new();
    gtk_font_button_set_title(GTK_FONT_BUTTON(btn), _("Font of the Preferences window"));
    gtk_font_button_set_use_font(GTK_FONT_BUTTON(btn), TRUE);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), btn);
    reset = gtk_button_new_with_label(_("Default"));
    gtk_widget_set_tooltip_text(reset, _("Use the shipped default font"));
    gtk_font_chooser_set_font(GTK_FONT_CHOOSER(btn),
                              fm_pref_font && fm_pref_font[0] ? fm_pref_font
                                                              : fm_default_pref_font);
    gtk_widget_set_sensitive(reset, g_strcmp0(fm_pref_font, fm_default_pref_font) != 0);
    g_signal_connect(btn, "font-set", G_CALLBACK(on_pref_font_set), reset);
    g_signal_connect(reset, "clicked", G_CALLBACK(on_pref_font_reset), btn);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), btn, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(row), reset, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 6);
    /* stays under Miscellaneous User Interface */
    g_object_set_data(G_OBJECT(row), PREF_CAT_KEY, GINT_TO_POINTER(PREF_CAT_MISC + 1));
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);
}

static void pref_compact(GtkWidget* dlg)
{
    static GtkCssProvider* provider = NULL;

    if (!provider)
    {
        char* css = g_strdup_printf(
            ".fm-pref-compact, .fm-pref-compact * { font-size: %dpt; }"
            ".fm-pref-compact *:not(scale):not(trough):not(slider):not(highlight)"
            ":not(marks):not(mark):not(indicator):not(value)"
            " { margin-top: 0; margin-bottom: 0; }"
            ".fm-pref-compact { padding: 0; margin: 0; border-width: 0; }"
            ".fm-pref-compact buttonbox { padding: 0; margin: 0; border-width: 0; min-height: 0; }"
            ".fm-pref-compact button { padding: 1px 6px; margin: 0; min-width: 0; min-height: 0; }"
            ".fm-pref-compact checkbutton, .fm-pref-compact radiobutton { padding: 1px 0; min-height: 0; }"
            ".fm-pref-compact check, .fm-pref-compact radio { min-width: 12px; min-height: 12px; margin: 0 4px 0 0; padding: 0; }"
            ".fm-pref-compact entry { padding: 1px 4px; min-height: 0; }"
            ".fm-pref-compact spinbutton { padding: 0; min-height: 0; }"
            ".fm-pref-compact spinbutton text { padding: 1px 2px; }"
            ".fm-pref-compact spinbutton button { padding: 0; min-width: 18px; min-height: 0; }"
            ".fm-pref-compact combobox { padding: 0; min-height: 0; }"
            ".fm-pref-compact combobox button { padding: 1px 4px; }"
            ".fm-pref-compact combobox arrow { min-width: 12px; min-height: 12px; }"
            ".fm-pref-compact label { padding: 0; min-height: 0; }"
            ".fm-pref-compact frame, .fm-pref-compact frame > border { padding: 0; margin: 0; border-width: 0; }"
            ".fm-pref-compact notebook, .fm-pref-compact notebook > stack { padding: 0; margin: 0; border-width: 0; }"
            ".fm-pref-compact notebook > header { padding: 0; margin: 0; border-width: 0; }"
            ".fm-pref-compact notebook > header > tabs { padding: 0; margin: 0; border-width: 0; }"
            ".fm-pref-compact notebook > header > tabs > tab { padding: 2px 6px; margin: 0; min-width: 0; min-height: 0; }"
            ".fm-pref-compact notebook > header > tabs > tab label,"
            ".fm-pref-compact notebook > header > tabs > tab box { padding: 0; margin: 0; min-width: 0; min-height: 0; }"
            ".fm-pref-compact notebook > header > button { padding: 0; margin: 0; min-width: 0; min-height: 0; }"
            ".fm-pref-compact .dialog-action-area { padding: 0; margin: 0; border-width: 0; min-height: 0; }"
            ".fm-pref-compact scrolledwindow, .fm-pref-compact viewport { padding: 0; margin: 0; }"
            ".fm-pref-compact treeview.view cell { padding: 1px 4px; min-height: 0; }"
            ".fm-pref-compact treeview.view header button { padding: 1px 4px; }"
            ".fm-pref-compact .fm-pref-modules-list"
            " { background-color: @theme_base_color; color: @theme_text_color; }"
            /* preferences widget colors from the chosen theme: the
             * bundled themes are overlays and never styled these,
             * the desktop theme underneath did. Only the six named
             * colors every theme defines are used, the rest is
             * mixed or alpha'd from them, so an external theme
             * decides these colors too. */
            ".fm-pref-compact.background"
            " { background-color: @theme_bg_color; color: @theme_fg_color; }"
            ".fm-pref-compact entry, .fm-pref-compact spinbutton"
            " { background-color: @theme_base_color; background-image: none;"
            " color: @theme_text_color; box-shadow: none; text-shadow: none;"
            " border-color: alpha(@theme_fg_color, 0.25); }"
            ".fm-pref-compact entry:focus, .fm-pref-compact spinbutton:focus"
            " { border-color: @theme_selected_bg_color; }"
            ".fm-pref-compact entry:disabled,"
            ".fm-pref-compact spinbutton:disabled"
            " { background-color: mix(@theme_base_color, @theme_bg_color, 0.5);"
            " color: alpha(@theme_text_color, 0.45); }"
            ".fm-pref-compact entry selection"
            " { background-color: @theme_selected_bg_color;"
            " color: @theme_selected_fg_color; }"
            ".fm-pref-compact entry image"
            " { color: alpha(@theme_text_color, 0.6); }"
            ".fm-pref-compact spinbutton text"
            " { background-color: transparent; color: inherit; }"
            ".fm-pref-compact button"
            " { background-color: mix(@theme_bg_color, @theme_fg_color, 0.06);"
            " background-image: none; color: @theme_fg_color;"
            " box-shadow: none; text-shadow: none;"
            " border-color: alpha(@theme_fg_color, 0.25); }"
            ".fm-pref-compact button:hover"
            " { background-color: mix(@theme_bg_color, @theme_fg_color, 0.12); }"
            ".fm-pref-compact button:active, .fm-pref-compact button:checked"
            " { background-color:"
            " mix(@theme_bg_color, @theme_selected_bg_color, 0.45); }"
            ".fm-pref-compact button:disabled"
            " { background-color: mix(@theme_bg_color, @theme_fg_color, 0.03);"
            " color: alpha(@theme_fg_color, 0.45);"
            " border-color: alpha(@theme_fg_color, 0.15); }"
            ".fm-pref-compact button.flat, .fm-pref-compact button.link,"
            ".fm-pref-compact notebook > header > button,"
            ".fm-pref-compact scrollbar button"
            " { background-color: transparent; background-image: none;"
            " border-color: transparent; box-shadow: none; }"
            ".fm-pref-compact spinbutton button"
            " { background-color: transparent; background-image: none;"
            " color: @theme_fg_color; box-shadow: none;"
            " border-color: alpha(@theme_fg_color, 0.25); }"
            ".fm-pref-compact spinbutton button:hover"
            " { background-color: mix(@theme_base_color, @theme_fg_color, 0.1); }"
            ".fm-pref-compact spinbutton button:disabled"
            " { color: alpha(@theme_fg_color, 0.4); }"
            ".fm-pref-compact combobox arrow, .fm-pref-compact expander arrow"
            " { color: @theme_fg_color; }"
            ".fm-pref-compact check, .fm-pref-compact radio"
            " { background-color: @theme_base_color; background-image: none;"
            " color: @theme_text_color; box-shadow: none;"
            " border-color: alpha(@theme_fg_color, 0.35); }"
            ".fm-pref-compact check:checked, .fm-pref-compact radio:checked,"
            ".fm-pref-compact check:indeterminate,"
            ".fm-pref-compact radio:indeterminate"
            " { background-color: @theme_selected_bg_color;"
            " color: @theme_selected_fg_color;"
            " border-color: @theme_selected_bg_color; }"
            ".fm-pref-compact check:disabled, .fm-pref-compact radio:disabled"
            " { background-color: mix(@theme_base_color, @theme_bg_color, 0.5);"
            " color: alpha(@theme_text_color, 0.45); }"
            ".fm-pref-compact scale trough, .fm-pref-compact progressbar trough"
            " { background-color: mix(@theme_bg_color, @theme_fg_color, 0.15);"
            " background-image: none; border-color: alpha(@theme_fg_color, 0.2); }"
            ".fm-pref-compact scale highlight,"
            ".fm-pref-compact progressbar progress"
            " { background-color: @theme_selected_bg_color;"
            " background-image: none; }"
            ".fm-pref-compact scale slider"
            " { background-color: mix(@theme_bg_color, @theme_fg_color, 0.1);"
            " background-image: none; box-shadow: none;"
            " border-color: alpha(@theme_fg_color, 0.3); }"
            ".fm-pref-compact scale slider:hover"
            " { background-color: mix(@theme_bg_color, @theme_fg_color, 0.18); }"
            ".fm-pref-compact switch"
            " { background-color: mix(@theme_bg_color, @theme_fg_color, 0.15);"
            " background-image: none; color: @theme_fg_color;"
            " border-color: alpha(@theme_fg_color, 0.25); }"
            ".fm-pref-compact switch:checked"
            " { background-color: @theme_selected_bg_color;"
            " color: @theme_selected_fg_color; }"
            ".fm-pref-compact switch slider"
            " { background-color: mix(@theme_bg_color, @theme_fg_color, 0.08);"
            " background-image: none; box-shadow: none;"
            " border-color: alpha(@theme_fg_color, 0.3); }"
            ".fm-pref-compact scrollbar"
            " { background-color: transparent; background-image: none;"
            " border-color: transparent; }"
            ".fm-pref-compact scrollbar slider"
            " { background-color: alpha(@theme_fg_color, 0.35);"
            " background-image: none; border-color: transparent; }"
            ".fm-pref-compact scrollbar slider:hover"
            " { background-color: alpha(@theme_fg_color, 0.5); }"
            ".fm-pref-compact scrollbar slider:active"
            " { background-color: alpha(@theme_fg_color, 0.65); }"
            ".fm-pref-compact separator"
            " { background-color: alpha(@theme_fg_color, 0.2); }"
            ".fm-pref-compact frame > border"
            " { border-color: alpha(@theme_fg_color, 0.2); }"
            ".fm-pref-compact treeview.view, .fm-pref-compact list,"
            ".fm-pref-compact textview text"
            " { background-color: @theme_base_color; color: @theme_text_color; }"
            ".fm-pref-compact treeview.view:selected,"
            ".fm-pref-compact list row:selected"
            " { background-color: @theme_selected_bg_color;"
            " color: @theme_selected_fg_color; }"
            ".fm-pref-compact treeview.view header button"
            " { background-color: @theme_bg_color; color: @theme_fg_color; }"
            /* preferences notebook tabs from the chosen theme:
             * inactive tab labels came from the desktop theme
             * underneath, Adwaita light now, dark on dark */
            ".fm-pref-compact notebook > header"
            " { background-color: @theme_bg_color; background-image: none;"
            " border-color: alpha(@theme_fg_color, 0.2); }"
            ".fm-pref-compact notebook > header > tabs > tab"
            " { background-color: transparent; background-image: none;"
            " color: alpha(@theme_fg_color, 0.7);"
            " border-color: alpha(@theme_fg_color, 0.2); }"
            ".fm-pref-compact notebook > header > tabs > tab label"
            " { color: inherit; }"
            ".fm-pref-compact notebook > header > tabs > tab:hover"
            " { background-color: mix(@theme_bg_color, @theme_fg_color, 0.06);"
            " color: @theme_fg_color; }"
            ".fm-pref-compact notebook > header > tabs > tab:checked"
            " { background-color: mix(@theme_bg_color, @theme_fg_color, 0.06);"
            " color: @theme_fg_color;"
            " border-color: alpha(@theme_fg_color, 0.25); }"
            ".fm-pref-compact notebook > header > tabs > tab:disabled"
            " { color: alpha(@theme_fg_color, 0.4); }"
            ".fm-pref-compact scrollbar { min-width: 9px; min-height: 9px; padding: 0; margin: 0; border-width: 0; }"
            ".fm-pref-compact scrollbar slider { min-width: 7px; min-height: 7px; margin: 1px; padding: 0; border-width: 0; }"
            ".fm-pref-compact scrollbar contents, .fm-pref-compact scrollbar trough"
            " { padding: 0; margin: 0; border-width: 0; }"
            ".fm-pref-compact scrollbar button { min-width: 0; min-height: 0; padding: 0; margin: 0; }"
            ".fm-pref-compact separator { min-width: 1px; min-height: 1px; margin: 0; padding: 0; }"
            ".fm-pref-compact scale { padding: 0; min-height: 0; }"
            ".fm-pref-compact colorswatch { min-width: 24px; min-height: 14px; padding: 0; margin: 0; }"
            /* last, so a parser error here cannot drop the rules above */
            ".fm-pref-compact { -GtkDialog-action-area-border: 0;"
            " -GtkDialog-content-area-border: 0; -GtkDialog-button-spacing: 0;"
            " -GtkDialog-content-area-spacing: 0; }",
            PREF_FONT_PT);

        provider = gtk_css_provider_new();
        {
            GError* err = NULL;

            if (!gtk_css_provider_load_from_data(provider, css, -1, &err))
            {
                g_warning("fm-pref-compact CSS: %s", err ? err->message : "?");
                g_clear_error(&err);
            }
        }
        gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
                                                  GTK_STYLE_PROVIDER(provider),
                                                  FM_CSS_PRIORITY_APP + 1);
        g_free(css);
    }
    gtk_style_context_add_class(gtk_widget_get_style_context(dlg), "fm-pref-compact");
    pref_compact_widget(dlg);
    pref_move_close(dlg);
}
#else
static void pref_compact(GtkWidget* dlg) { (void)dlg; }
static void pref_font_reload(void) { }
static void init_pref_font_row(GtkBuilder* builder) { (void)builder; }
#endif

/* The tabs are on top of the notebook now, so the old tab list pane goes:
 * hide the whole branch that holds it, i.e. the child of the first
 * ancestor that also contains the notebook. The list itself stays alive
 * and keeps syncing its cursor with the page, it is just never shown. */
static void pref_hide_tab_list(GtkNotebook* nb, GtkWidget* tab_list)
{
    GtkWidget* w = tab_list;
    GtkWidget* parent;

    while ((parent = gtk_widget_get_parent(w)) != NULL)
    {
        if (gtk_widget_is_ancestor(GTK_WIDGET(nb), parent))
        {
            gtk_widget_set_no_show_all(w, TRUE);
            gtk_widget_hide(w);
            return;
        }
        w = parent;
    }
    gtk_widget_set_no_show_all(tab_list, TRUE);
    gtk_widget_hide(tab_list);
}

/* ---- the mouse wheel only scrolls the page ----
 *
 * Stops the widget's own scroll handler (which would change its value). The
 * event counts as not handled, so it goes on to the page's scrolled window. */
static gboolean pref_no_wheel(GtkWidget* w, GdkEvent* event, gpointer unused)
{
    g_signal_stop_emission_by_name(w, "scroll-event");
    return FALSE;
}

/* ---- check boxes react on the box only, not on their text ----
 *
 * The button takes the pointer through an input window of its own, which
 * covers all of it. Shrink that window to the part before the label. The
 * keyboard (Space, mnemonics) is not affected. */
#if GTK_CHECK_VERSION(3, 0, 0)
static void pref_check_fit(GtkWidget* btn)
{
    GtkWidget* label = gtk_bin_get_child(GTK_BIN(btn));
    GtkAllocation all, text;
    int x, width;

    if (!label || !gtk_widget_get_realized(btn))
        return;
    gtk_widget_get_allocation(btn, &all);
    gtk_widget_get_allocation(label, &text);
    if (gtk_widget_get_direction(btn) == GTK_TEXT_DIR_RTL)
    {
        x = text.x + text.width;
        width = all.x + all.width - x;
    }
    else
    {
        x = all.x;
        width = text.x - all.x;
    }
    if (width > 0)
        gdk_window_move_resize(gtk_button_get_event_window(GTK_BUTTON(btn)),
                               x, all.y, width, all.height);
}
#endif

/* apply the two rules above to @w and everything inside it */
static void pref_limit_pointer(GtkWidget* w, gpointer unused)
{
    if (GTK_IS_SPIN_BUTTON(w) || GTK_IS_COMBO_BOX(w) || GTK_IS_SCALE(w))
        g_signal_connect(w, "scroll-event", G_CALLBACK(pref_no_wheel), NULL);
#if GTK_CHECK_VERSION(3, 0, 0)
    /* radio buttons are a subclass of check buttons: left as they are */
    if (GTK_IS_CHECK_BUTTON(w) && !GTK_IS_RADIO_BUTTON(w))
    {
        /* GtkButton moves its window back on each size allocation */
        g_signal_connect_after(w, "size-allocate", G_CALLBACK(pref_check_fit), NULL);
        g_signal_connect_after(w, "realize", G_CALLBACK(pref_check_fit), NULL);
    }
#endif
    if (GTK_IS_CONTAINER(w))
        gtk_container_forall(GTK_CONTAINER(w), pref_limit_pointer, NULL);
}

/* Every page of the dialog gets a scrolled window of its own, so that the
 * dialog does not have to be as tall as the longest page (the Display tab has
 * grown a lot): it takes the size of its content up to PREF_PAGE_MAX_WIDTH
 * wide and PREF_PAGE_MAX_HEIGHT tall, and scrolls beyond that. The vertical
 * scrollbar is a plain GtkScrollbar next to it, always there like the file
 * view's, not the scrolled window's own overlay one that only shows while
 * scrolling. */
static void make_pages_scrollable(GtkNotebook* nb)
{
    int i, n = gtk_notebook_get_n_pages(nb);
#if GTK_CHECK_VERSION(3, 22, 0)
    GdkDisplay* display = gdk_display_get_default();
    GdkMonitor* mon = display ? gdk_display_get_primary_monitor(display) : NULL;
    GdkRectangle geo = { 0, 0, 0, 0 };

    if (!mon && display)
        mon = gdk_display_get_monitor(display, 0);
    if (mon)
        gdk_monitor_get_geometry(mon, &geo);
#endif

    for (i = 0; i < n; i++)
    {
        GtkWidget* page = gtk_notebook_get_nth_page(nb, i);
        GtkWidget* label = gtk_notebook_get_tab_label(nb, page);
        GtkWidget *sw, *child, *box, *bar;

        g_object_ref(page);
        if (label)
            g_object_ref(label);
        gtk_notebook_remove_page(nb, i);

        sw = gtk_scrolled_window_new(NULL, NULL);
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_EXTERNAL);
        gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_NONE);
#if GTK_CHECK_VERSION(3, 22, 0)
        gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(sw), TRUE);
        gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(sw), TRUE);
        gtk_scrolled_window_set_max_content_width(GTK_SCROLLED_WINDOW(sw), PREF_PAGE_MAX_WIDTH);
        gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(sw),
                                                   geo.height > 0 ? MIN(PREF_PAGE_MAX_HEIGHT, geo.height * 3 / 5)
                                                                  : PREF_PAGE_MAX_HEIGHT);
#else
        gtk_scrolled_window_set_max_content_width(GTK_SCROLLED_WINDOW(sw), PREF_PAGE_MAX_WIDTH);
        gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(sw), 600);
#endif
        gtk_scrolled_window_set_min_content_width(GTK_SCROLLED_WINDOW(sw), 0);
        gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(sw), 0);
        gtk_container_add(GTK_CONTAINER(sw), page);
        child = gtk_bin_get_child(GTK_BIN(sw));
        if (GTK_IS_VIEWPORT(child))
            gtk_viewport_set_shadow_type(GTK_VIEWPORT(child), GTK_SHADOW_NONE);
        bar = gtk_scrollbar_new(GTK_ORIENTATION_VERTICAL,
                                gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(sw)));
        box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_box_pack_start(GTK_BOX(box), sw, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(box), bar, FALSE, FALSE, 0);
        fm_scrollbar_style(bar, sw);
        gtk_notebook_insert_page(nb, box, label, i);
        gtk_widget_show(sw);
        gtk_widget_show(bar);
        gtk_widget_show(box);
        g_object_unref(page);
        if (label)
            g_object_unref(label);
    }
}

void fm_edit_preference( GtkWindow* parent, int page )
{
    if(!pref_dlg)
    {
        GtkBuilder* builder = gtk_builder_new();
        GtkTreeView* tab_label_list;
        GtkTreeSelection* tree_sel;
        GtkListStore* tab_label_model;
        GObject *obj;
        GtkTreeIter it;
        int i, n;

        gtk_builder_add_from_file(builder, PACKAGE_UI_DIR "/pref.ui", NULL);
        pref_dlg = GTK_WINDOW(gtk_builder_get_object(builder, "dlg"));
        notebook = GTK_NOTEBOOK(gtk_builder_get_object(builder, "notebook"));

        /* General tab */
        /* special handling for single_click */
        b_objects[0] = gtk_builder_get_object(builder, "auto_sel_box");
        b_objects[1] = gtk_builder_get_object(builder, "middle_click");
        g_signal_connect(gtk_builder_get_object(builder, "single_click"),
                         "toggled", G_CALLBACK(on_single_click_toggled),
                         b_objects);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(gtk_builder_get_object(builder, "single_click")),
                                     fm_config->single_click);
#if FM_CHECK_VERSION(1, 4, 0)
        /* special handling for middle_click */
        g_signal_connect(gtk_builder_get_object(builder, "middle_click"),
                         "toggled", G_CALLBACK(on_middle_click_toggled),
                         gtk_builder_get_object(builder, "single_click"));
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(gtk_builder_get_object(builder, "middle_click")),
                                     fm_config->middle_click);
        gtk_widget_show(GTK_WIDGET(gtk_builder_get_object(builder, "middle_click")));
#endif

#if FM_CHECK_VERSION(1, 2, 0)
        init_auto_selection_delay_scale(builder);
#endif

INIT_BOOL(builder, FmConfig, confirm_del, NULL);
/* use_trash / confirm_trash / no_usb_trash are forced in fm_app_config_init()
 * (see app-config.c) and deliberately not exposed in the UI */
{
    GtkWidget *w;
    w = GTK_WIDGET(gtk_builder_get_object(builder, "use_trash"));
    if (w) gtk_widget_hide(w);
    w = GTK_WIDGET(gtk_builder_get_object(builder, "vbox_trash"));
    if (w) gtk_widget_hide(w);
#if FM_CHECK_VERSION(1, 0, 2)
    w = GTK_WIDGET(gtk_builder_get_object(builder, "no_usb_trash"));
    if (w) gtk_widget_hide(w);
#endif
#if FM_CHECK_VERSION(1, 2, 0)
    w = GTK_WIDGET(gtk_builder_get_object(builder, "confirm_trash"));
    if (w) gtk_widget_hide(w);
#endif
}

#if FM_CHECK_VERSION(1, 2, 0)
        INIT_BOOL_SHOW(builder, FmConfig, quick_exec, NULL);
#endif
        init_edit_desktop_row(builder);

        INIT_COMBO(builder, FmAppConfig, bm_open_method, NULL);
#if FM_CHECK_VERSION(1, 2, 0)
        init_drop_default_action_combo(builder);
        gtk_widget_show(GTK_WIDGET(gtk_builder_get_object(builder, "drop_default_action")));
        gtk_widget_show(GTK_WIDGET(gtk_builder_get_object(builder, "drop_default_action_label")));
        INIT_BOOL_SHOW(builder, FmConfig, smart_desktop_autodrop, NULL);
        INIT_BOOL_SHOW(builder, FmAppConfig, focus_previous, NULL);
#endif
        INIT_BOOL_SHOW(builder, FmAppConfig, change_tab_on_drop, NULL);
        init_fixed_new_tab_row(builder);
        gtk_widget_show(GTK_WIDGET(gtk_builder_get_object(builder, "on_unmount_vbox")));
        if (app_config->close_on_unmount)
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(gtk_builder_get_object(builder, "close_on_unmount")), TRUE);
        else
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(gtk_builder_get_object(builder, "go_home_on_unmount")), TRUE);
        g_signal_connect(gtk_builder_get_object(builder, "close_on_unmount"),
                         "toggled", G_CALLBACK(on_close_on_unmount_toggled), app_config);
        init_go_home_on_unmount_label(builder);
        pref_categorize_general(builder); /* after every General row is made */

        /* 'Display' tab */
        /* the sizes of the file views are the zoom levels (icon_size_s/m/xl/xxl in
         * pcmanfm.conf, see tab-page.c); the side pane icon size is in
         * pcmanfm.conf too (side_pane_icon_size, see app-config.c) */
        init_side_pane_icon_size(builder);

        INIT_BOOL(builder, FmConfig, show_thumbnail, NULL);
        INIT_BOOL(builder, FmConfig, thumbnail_local, NULL);
        INIT_SPIN(builder, FmConfig, thumbnail_max, NULL);

        INIT_BOOL(builder, FmConfig, si_unit, NULL);
#if FM_CHECK_VERSION(1, 4, 0)
        INIT_BOOL_SHOW(builder, FmConfig, date_iso_8601, NULL);
#endif
        INIT_BOOL(builder, FmConfig, backup_as_hidden, NULL);
#if FM_CHECK_VERSION(1, 2, 0)
        INIT_BOOL_SHOW(builder, FmConfig, show_full_names, NULL);
        INIT_BOOL_SHOW(builder, FmConfig, shadow_hidden, NULL);
#endif

        init_view_font_row(builder);
        init_side_font_row(builder); /* the row below it */
        init_cut_color_row(builder);
        init_copy_color_row(builder); /* the row below it */
        init_color_marks_on_selected_row(builder); /* below the copied file color */
        init_startup_veil_row(builder);
        init_drop_rebuild_row(builder);
        init_search_keys_row(builder);
        init_rubber_rate_row(builder);
        init_rubber_speed_row(builder);
        init_rubber_ramp_row(builder);
        init_tame_thumbnailers_row(builder);
        init_search_strip_width_row(builder);
        init_sel_size_limit_row(builder);
        init_open_confirm_row(builder);
        init_classic_context_menu_row(builder);
        init_sel_size_staged_row(builder);
        init_status_and_zoom_rows(builder);
        init_pref_font_row(builder);
        init_default_resolution_row(builder); /* Miscellaneous User Interface */
        pref_categorize_display(builder); /* after every Display row is made */

        /* 'Layout' tab */
        INIT_BOOL(builder, FmAppConfig, hide_close_btn, NULL);
        INIT_BOOL(builder, FmAppConfig, always_show_tabs, NULL);
        INIT_SPIN(builder, FmAppConfig, max_tab_chars, NULL);

#if FM_CHECK_VERSION(1, 0, 2)
        INIT_BOOL(builder, FmConfig, no_child_non_expandable, NULL);
        gtk_widget_show(GTK_WIDGET(gtk_builder_get_object(builder, "vbox_dir_tree")));
#endif

#if FM_CHECK_VERSION(1, 2, 0)
        INIT_BOOL(builder, FmConfig, places_home, NULL);
        INIT_BOOL(builder, FmConfig, places_desktop, NULL);
        INIT_BOOL(builder, FmConfig, places_applications, NULL);
        INIT_BOOL(builder, FmConfig, places_trash, NULL);
        INIT_BOOL(builder, FmConfig, places_root, NULL);
        INIT_BOOL(builder, FmConfig, places_computer, NULL);
        INIT_BOOL(builder, FmConfig, places_network, NULL);
        gtk_widget_show(GTK_WIDGET(gtk_builder_get_object(builder, "vbox_places")));
#endif
        pref_restyle_layout(builder); /* heading color and inset, as on the other tabs */

        /* 'Volume management' tab */
        INIT_BOOL(builder, FmAppConfig, mount_on_startup, NULL);
        INIT_BOOL(builder, FmAppConfig, mount_removable, NULL);
        obj = gtk_builder_get_object(builder, "autorun");
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(obj), app_config->autorun);
        g_signal_connect(obj, "toggled", G_CALLBACK(on_autorun_toggled),
                         gtk_builder_get_object(builder, "autorun_choices_area"));
        INIT_BOOL(builder, FmAppConfig, media_in_new_tab, NULL);
        gtk_widget_show(GTK_WIDGET(gtk_builder_get_object(builder, "media_in_new_tab")));
        pref_restyle_volume(builder); /* Auto-Mount header color and inset, as on the other tabs */
        //INIT_BOOL(builder, FmAppConfig, close_on_unmount, NULL);

        /* autorun choices editing area */
        obj = gtk_builder_get_object(builder, "autorun_choices_area");
        if (obj)
        {
            GtkTreeView *view = GTK_TREE_VIEW(gtk_builder_get_object(builder, "autorun_choices"));
            GtkListStore *model = gtk_list_store_new(3, G_TYPE_ICON, G_TYPE_STRING, G_TYPE_STRING);
            GtkTreeSelection *tree_sel;
            GtkTreeViewColumn *col;
            GtkCellRenderer *render;
            GIcon *icon;
            char *desc;
            GList *keys, *l;
            GtkTreeIter it;

            gtk_widget_set_sensitive(GTK_WIDGET(obj), app_config->autorun);
            gtk_widget_show(GTK_WIDGET(obj));

            tree_sel = gtk_tree_view_get_selection(view);
            gtk_tree_selection_set_mode(tree_sel, GTK_SELECTION_MULTIPLE);

            col = gtk_tree_view_column_new();
            render = gtk_cell_renderer_pixbuf_new();
            gtk_tree_view_column_pack_start(col, render, FALSE);
            gtk_tree_view_column_set_attributes(col, render, "gicon", 0, NULL);
            render = gtk_cell_renderer_text_new();
            gtk_tree_view_column_pack_start(col, render, FALSE);
            gtk_tree_view_column_set_attributes(col, render, "text", 1, NULL);
            gtk_tree_view_append_column(view, col);
            keys = g_hash_table_get_keys(app_config->autorun_choices);
            for (l = keys; l; l = l->next)
            {
                gtk_list_store_append(model, &it);
                desc = g_content_type_get_description(l->data);
                icon = g_content_type_get_icon(l->data);
                gtk_list_store_set(model, &it, 0, icon, 1, desc, 2, l->data, -1);
                if (icon)
                    g_object_unref(icon);
                g_free(desc);
            }
            g_list_free(keys);
            gtk_tree_view_set_model(view, GTK_TREE_MODEL(model));
            /* handle 'Remove selected' button */
            obj = gtk_builder_get_object(builder, "remove_autorun_choice");
            g_signal_connect(obj, "clicked", G_CALLBACK(on_remove_autorun_choice_clicked),
                             view);
            /* update button sensitivity by tree selection */
            g_signal_connect(tree_sel, "changed", G_CALLBACK(on_choices_sel_changed),
                             obj);
        }

        /* 'Advanced' tab */
        INIT_ENTRY(builder, FmConfig, terminal, NULL);
        /*INIT_ENTRY(builder, FmAppConfig, su_cmd, NULL);*/
#if FM_CHECK_VERSION(1, 2, 0)
        INIT_ENTRY(builder, FmConfig, format_cmd, NULL);
        gtk_widget_show(GTK_WIDGET(gtk_builder_get_object(builder, "hbox_format")));
#endif

        /* archiver integration */
        init_archiver_combo(builder);
        /* file-roller dropdown to roughly 25% of its width,
         * same shrink as the General tab dropdowns */
        pref_shrink_general_combo(builder, "archiver", 6, 250);

#if FM_CHECK_VERSION(1, 2, 0)
        INIT_BOOL(builder, FmConfig, only_user_templates, NULL);
        INIT_BOOL(builder, FmConfig, template_type_once, NULL);
        INIT_BOOL(builder, FmConfig, template_run_app, NULL);
        gtk_widget_show(GTK_WIDGET(gtk_builder_get_object(builder, "vbox_templates")));
        INIT_BOOL_SHOW(builder, FmConfig, defer_content_test, NULL);
#endif
        INIT_BOOL(builder, FmConfig, force_startup_notify, NULL);

        init_themes_tab(builder); /* last page, before the tab list is built */

        /* initialize the left side list used for switching among tabs */
        tab_label_list = GTK_TREE_VIEW(gtk_builder_get_object(builder, "tab_label_list"));
        tab_label_model = gtk_list_store_new(1, G_TYPE_STRING);
        n = gtk_notebook_get_n_pages(notebook);
        for(i = 0; i < n; ++i)
        {
            /* this can be less efficient than iterating over a GList obtained by gtk_container_get_children().
            * However, the order of pages does matter here. So we use get_nth_page. */
            GtkWidget* page = gtk_notebook_get_nth_page(notebook, i);
            const char* title = gtk_notebook_get_tab_label_text(notebook, page);
            gtk_list_store_insert_with_values(tab_label_model, NULL, i, 0, title, -1);
        }
        gtk_tree_view_set_model(tab_label_list, GTK_TREE_MODEL(tab_label_model));
        gtk_tree_view_set_enable_search(tab_label_list, FALSE);
        gtk_tree_model_get_iter_first(GTK_TREE_MODEL(tab_label_model), &it);
        tree_sel = gtk_tree_view_get_selection(tab_label_list);
        gtk_tree_selection_set_mode(tree_sel, GTK_SELECTION_BROWSE);
        gtk_tree_selection_select_iter(tree_sel, &it);
        g_object_unref(tab_label_model);
#if FM_CHECK_VERSION(1, 2, 0)
        obj = gtk_builder_get_object(builder, "home_path_vbox");
        if (obj)
        {
            gboolean is_set;

            gtk_widget_show(GTK_WIDGET(obj));
            obj = gtk_builder_get_object(builder, "use_home_path");
            g_signal_connect(obj, "toggled", G_CALLBACK(on_use_home_path_toggled),
                             gtk_builder_get_object(builder, "home_path_custom"));
            g_signal_connect(obj, "toggled", G_CALLBACK(on_use_home_path_toggled2),
                             gtk_builder_get_object(builder, "home_path"));
            is_set = app_config->home_path &&
                     strcmp(app_config->home_path, fm_get_home_dir()) != 0;
            if (is_set)
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(obj), TRUE);
            else
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(gtk_builder_get_object(builder, "use_home_default")), TRUE);
            obj = gtk_builder_get_object(builder, "home_path");
            if (is_set)
                gtk_entry_set_text(GTK_ENTRY(obj), app_config->home_path);
            else
                gtk_entry_set_text(GTK_ENTRY(obj), fm_get_home_dir());
            g_signal_connect(obj, "changed", G_CALLBACK(on_home_path_changed), app_config);
            obj = gtk_builder_get_object(builder, "home_path_current");
            if (parent && IS_FM_MAIN_WIN(parent)) /* is called from menu */
                g_signal_connect(obj, "clicked", G_CALLBACK(on_home_path_current_clicked),
                                 gtk_builder_get_object(builder, "home_path"));
            else
                gtk_widget_set_sensitive(GTK_WIDGET(obj), FALSE);
        }
        /* modules blacklist and whitelist */
        obj = gtk_builder_get_object(builder, "modules_tab");
        if (obj)
        {
            GtkTreeView *view = GTK_TREE_VIEW(gtk_builder_get_object(builder, "modules_blacklist"));
            GtkListStore *model = gtk_list_store_new(2, G_TYPE_STRING, G_TYPE_BOOLEAN);
            GtkTreeSelection *tree_sel;
            GtkTreeViewColumn *col;
            GtkCellRenderer *render;
            char **item;
            GtkTreeIter it;

            gtk_widget_show(GTK_WIDGET(obj));
            pref_modules_headings(GTK_WIDGET(obj)); /* header color and inset */

            /* blacklist */
            tree_sel = gtk_tree_view_get_selection(view);
            gtk_tree_selection_set_mode(tree_sel, GTK_SELECTION_MULTIPLE);

            col = gtk_tree_view_column_new();
            render = gtk_cell_renderer_text_new();
            gtk_tree_view_column_pack_start(col, render, FALSE);
            gtk_tree_view_column_set_attributes(col, render, "text", 0, NULL);
            gtk_tree_view_append_column(view, col);
            for (item = fm_config->system_modules_blacklist; item && *item; item++)
            {
                gtk_list_store_append(model, &it);
                gtk_list_store_set(model, &it, 0, *item, 1, FALSE, -1);
            }
            for (item = fm_config->modules_blacklist; item && *item; item++)
            {
                gtk_list_store_append(model, &it);
                gtk_list_store_set(model, &it, 0, *item, 1, TRUE, -1);
            }
            gtk_tree_view_set_model(view, GTK_TREE_MODEL(model));
            /* handle 'Add' button */
            obj = gtk_builder_get_object(builder, "add_to_blacklist");
            g_signal_connect(obj, "clicked", G_CALLBACK(on_add_to_blacklist_clicked),
                             model);
            /* handle 'Remove' button */
            obj = gtk_builder_get_object(builder, "remove_from_blacklist");
            g_signal_connect(obj, "clicked", G_CALLBACK(on_remove_from_blacklist_clicked),
                             view);
            /* update button sensitivity by tree selection */
            g_signal_connect(tree_sel, "changed", G_CALLBACK(on_blacklist_sel_changed),
                             obj);

            /* whitelist */
            view = GTK_TREE_VIEW(gtk_builder_get_object(builder, "modules_whitelist"));
            model = gtk_list_store_new(1, G_TYPE_STRING);
            tree_sel = gtk_tree_view_get_selection(view);
            gtk_tree_selection_set_mode(tree_sel, GTK_SELECTION_MULTIPLE);

            col = gtk_tree_view_column_new();
            render = gtk_cell_renderer_text_new();
            gtk_tree_view_column_pack_start(col, render, FALSE);
            gtk_tree_view_column_set_attributes(col, render, "text", 0, NULL);
            gtk_tree_view_append_column(view, col);
            for (item = fm_config->modules_whitelist; item && *item; item++)
            {
                gtk_list_store_append(model, &it);
                gtk_list_store_set(model, &it, 0, *item, -1);
            }
            gtk_tree_view_set_model(view, GTK_TREE_MODEL(model));
            /* handle 'Add' button */
            obj = gtk_builder_get_object(builder, "add_to_whitelist");
            g_signal_connect(obj, "clicked", G_CALLBACK(on_add_to_whitelist_clicked),
                             model);
            /* handle 'Remove' button */
            obj = gtk_builder_get_object(builder, "remove_from_whitelist");
            g_signal_connect(obj, "clicked", G_CALLBACK(on_remove_from_whitelist_clicked),
                             view);
            /* update button sensitivity by tree selection */
            g_signal_connect(tree_sel, "changed", G_CALLBACK(on_whitelist_sel_changed),
                             obj);
        }
#endif
        init_user_commands_section(builder); /* before the sections are styled */
        pref_categorize_advanced(builder); /* Other Options subcategories */
        make_pages_scrollable(notebook); /* before the page signals are connected */
        g_signal_connect(tree_sel, "changed", G_CALLBACK(on_tab_label_list_sel_changed), notebook);
        g_signal_connect(notebook, "switch-page", G_CALLBACK(on_notebook_page_changed), tab_label_list);
        gtk_notebook_set_tab_pos(notebook, GTK_POS_TOP);
        gtk_notebook_set_show_tabs(notebook, TRUE);
        gtk_notebook_set_scrollable(notebook, TRUE);
        pref_hide_tab_list(notebook, GTK_WIDGET(tab_label_list));
        pref_limit_pointer(GTK_WIDGET(pref_dlg), NULL); /* wheel and check box clicks, see above */
        pref_compact(GTK_WIDGET(pref_dlg)); /* smaller font, spacing and size requests: see above */
        pref_font_reload();

        g_signal_connect(pref_dlg, "response", G_CALLBACK(on_response), &pref_dlg);
        g_signal_connect(pref_dlg, "key-press-event", G_CALLBACK(on_key_press), notebook);
        g_object_unref(builder);

        pcmanfm_ref();
        g_signal_connect(pref_dlg, "destroy", G_CALLBACK(pcmanfm_unref), NULL);
        if(parent)
            gtk_window_set_transient_for(pref_dlg, parent);
    }
    if(page < 0 || page >= gtk_notebook_get_n_pages(notebook))
        page = 0;
    gtk_notebook_set_current_page(notebook, page);
    gtk_window_present(pref_dlg);
}
