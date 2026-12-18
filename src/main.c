/*
 * Copyright (c) Tony Bybell 1999-2017.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

/* AIX may need this for alloca to work */
#include "gtk/gtkcssprovider.h"
#include "gtk23compat.h"
#if defined _AIX
#pragma alloca
#endif

#include "globals.h"
#include <config.h>
#include <gtk/gtk.h>
#include <adwaita.h>
#include <stdio.h>
#include <stdlib.h>

#ifdef __MINGW32__
#include <windows.h>
#else
#ifdef GDK_WINDOWING_X11
/* Window is used by the legacy Global::socket_xid field in globals.h.
 * GTK4 itself no longer offers GtkPlug/GtkSocket (XEmbed), so the field is
 * only accepted from the command line and immediately discarded. */
#include <X11/Xlib.h>
#endif
#endif

#include "wave_locale.h"

#include "wcp_gtkwave.h"

#if !defined __MINGW32__
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/time.h>
#include <sys/types.h>
#endif

/* GTK4 removed GtkPlug/GtkSocket and the XEmbed machinery they relied on.
 * Keep the -X option parseable for wrapper scripts but never embed. */
#undef WAVE_USE_XID

#ifdef HAVE_GETOPT_LONG
#include <getopt.h>
#else
#include <getopt.h>
#include <unistd.h>
#endif

#include "symbol.h"
#include "main.h"
#include "menu.h"
#include "vcd.h"
#include "lx2.h"
#include "pixmaps.h"
#include "currenttime.h"
#include "fgetdynamic.h"
#include "rc.h"
#include "translate.h"
#include "ptranslate.h"
#include "ttranslate.h"
#include "signal_list.h"
#include "dump_file_main.h"
#include "gw-time-display.h"
#include "gw-vcd-file.h"
#include "gw-fst-file.h"

#include "tcl_helper.h"

#ifdef MAC_INTEGRATION
#include <gtkosxapplication.h>
#endif

char *gtkwave_argv0_cached = NULL;

/* GTK4 shell state.  Declared early so setup helpers (e.g. the -n file
 * selection path) can terminate the application loop. */
static GtkApplication *wave_application = NULL;
static GtkWidget *wave_main_window = NULL;
static GtkWidget *wave_toolbar_view = NULL;
static GtkWidget *wave_toast_overlay = NULL;
static GtkWidget *wave_reload_button = NULL;
static GtkWidget *wave_sst_toggle = NULL;
static GtkWidget *wave_theme_button = NULL;
static gboolean wave_sst_syncing = FALSE;

static void wave_sync_header_actions(void);

static void switch_page(GtkNotebook *notebook, GtkWidget *page, guint page_num, gpointer user_data)
{
    (void)notebook;
    (void)page;
    (void)user_data;

    struct Global *g_old = GLOBALS;

    if (!GLOBALS->contexts || page_num >= GLOBALS->num_notebook_pages) {
        return;
    }

    set_GLOBALS((*GLOBALS->contexts)[page_num]);

    GLOBALS->autoname_bundles = g_old->autoname_bundles;
    GLOBALS->autocoalesce_reversal = g_old->autocoalesce_reversal;
    GLOBALS->autocoalesce = g_old->autocoalesce;
    GLOBALS->wave_scrolling = g_old->wave_scrolling;
    GLOBALS->constant_marker_update = g_old->constant_marker_update;
    GLOBALS->do_zoom_center = g_old->do_zoom_center;
    GLOBALS->use_roundcaps = g_old->use_roundcaps;
    GLOBALS->do_resize_signals = g_old->do_resize_signals;
    GLOBALS->initial_signal_window_width = g_old->initial_signal_window_width;
    GLOBALS->scale_to_time_dimension = g_old->scale_to_time_dimension;
    GLOBALS->use_full_precision = g_old->use_full_precision;
    GLOBALS->show_base = g_old->show_base;
    GLOBALS->display_grid = g_old->display_grid;
    GLOBALS->fullscreen = g_old->fullscreen;
    GLOBALS->show_toolbar = g_old->show_toolbar;
    GLOBALS->time_box = g_old->time_box;
    GLOBALS->highlight_wavewindow = g_old->highlight_wavewindow;
    GLOBALS->fill_waveform = g_old->fill_waveform;
    GLOBALS->lz_removal = g_old->lz_removal;
    GLOBALS->disable_mouseover = g_old->disable_mouseover;
    GLOBALS->clipboard_mouseover = g_old->clipboard_mouseover;
    GLOBALS->keep_xz_colors = g_old->keep_xz_colors;
    GLOBALS->zoom_pow10_snap = g_old->zoom_pow10_snap;
    GLOBALS->hier_ignore_escapes = g_old->hier_ignore_escapes;
    GLOBALS->sst_dbl_action_type = g_old->sst_dbl_action_type;
    GLOBALS->use_gestures = g_old->use_gestures;
    GLOBALS->use_dark = g_old->use_dark;
    GLOBALS->save_on_exit = g_old->save_on_exit;
    GLOBALS->dbl_mant_dig_override = g_old->dbl_mant_dig_override;

    update_time_box();

    if (GLOBALS->second_page_created) {
        wave_gtk_window_set_title(GTK_WINDOW(GLOBALS->mainwindow),
                                  GLOBALS->winname,
                                  GLOBALS->dumpfile_is_modified ? WAVE_SET_TITLE_MODIFIED
                                                                : WAVE_SET_TITLE_NONE,
                                  0);

        redraw_signals_and_waves();
    }

    wave_sync_header_actions();
}

void kill_stems_browser_single(void *V)
{
    struct Global *G = (struct Global *)V;
    if (G && G->anno_ctx) {
#ifdef __MINGW32__
        if (G->anno_ctx->browser_process) {
            TerminateProcess(G->anno_ctx->browser_process, 0);
            CloseHandle(G->anno_ctx->browser_process);
            G->anno_ctx->browser_process = 0;
        }
#else
        if (G->anno_ctx->browser_process) {
#ifdef __CYGWIN__
            G->anno_ctx->cygwin_remote_kill = 1; /* let cygwin child exit() on its own */
#else
            kill(G->anno_ctx->browser_process, SIGKILL);
#endif
            G->anno_ctx->browser_process = (pid_t)0;
        }
#endif
        G->anno_ctx = NULL;
    }
}

void kill_stems_browser(void)
{
    unsigned int ix;

    for (ix = 0; ix < GLOBALS->num_notebook_pages; ix++) {
        struct Global *G = (*GLOBALS->contexts)[ix];
        kill_stems_browser_single(G);
    }
}

#ifdef WAVE_USE_XID
static int plug_destroy(GtkWidget *widget, gpointer data)
{
    (void)widget;
    (void)data;

    exit(0);

    return (FALSE);
}
#endif

#if defined __MINGW32__
static void close_all_fst_files(void) /* so mingw does delete of reader tempfiles */
{
    unsigned int i;
    for (i = 0; i < GLOBALS->num_notebook_pages; i++) {
        if ((*GLOBALS->contexts)[i]->dump_file) {
            g_clear_object(&((*GLOBALS->contexts)[i])->dump_file);
        }
    }
}
#endif

static void wave_window_set_title_text(GtkWindow *window, const gchar *title)
{
    gtk_window_set_title(window, title);

    /* AdwHeaderBar does not mirror GtkWindow::title on its own: keep the
     * AdwWindowTitle we install when the shell is built in sync, splitting
     * filename and directory path into crisp title + subtitle. */
    GtkWidget *title_widget = g_object_get_data(G_OBJECT(window), "wave-window-title");
    if (title_widget && ADW_IS_WINDOW_TITLE(title_widget)) {
        const gchar *prefix = "";
        const gchar *rest = title;
        gchar *prefix_buf = NULL;

        if (g_str_has_prefix(rest, "[Modified] ")) {
            prefix = "[Modified] ";
            rest += strlen("[Modified] ");
        } else if (g_str_has_prefix(rest, "[Loading ")) {
            const gchar *close = strchr(rest, ']');
            if (close && close[1] == ' ') {
                prefix_buf = g_strndup(rest, (gsize)(close - rest + 2));
                prefix = prefix_buf;
                rest = close + 2;
            }
        }

        if (g_str_has_prefix(rest, "GTKWave - ")) {
            rest += strlen("GTKWave - ");
        }

        if (GLOBALS->loaded_file_type == MISSING_FILE || g_strcmp0(rest, "[no file loaded]") == 0) {
            adw_window_title_set_title(ADW_WINDOW_TITLE(title_widget), "GTKWave");
            adw_window_title_set_subtitle(ADW_WINDOW_TITLE(title_widget), "No waveform loaded");
        } else if (rest[0] != '\0' && strchr(rest, G_DIR_SEPARATOR) != NULL) {
            gchar *base = g_path_get_basename(rest);
            gchar *dir = g_path_get_dirname(rest);
            gchar *display_title = (*prefix != '\0') ? g_strconcat(prefix, base, NULL) : g_strdup(base);

            adw_window_title_set_title(ADW_WINDOW_TITLE(title_widget), display_title);
            adw_window_title_set_subtitle(ADW_WINDOW_TITLE(title_widget),
                                          (g_strcmp0(dir, ".") == 0) ? NULL : dir);
            g_free(display_title);
            g_free(base);
            g_free(dir);
        } else {
            gchar *display_title = (*prefix != '\0') ? g_strconcat(prefix, rest, NULL) : g_strdup(rest);
            adw_window_title_set_title(ADW_WINDOW_TITLE(title_widget), display_title);
            adw_window_title_set_subtitle(ADW_WINDOW_TITLE(title_widget), NULL);
            g_free(display_title);
        }

        g_free(prefix_buf);
    }
}

void wave_show_toast(const char *message)
{
    if (!wave_toast_overlay || !wave_main_window || !gtk_widget_get_mapped(wave_main_window) ||
        !message || !*message) {
        return;
    }

    gchar *clean = g_strstrip(g_strdup(message));
    if (*clean == '\0') {
        g_free(clean);
        return;
    }

    /* Keep toasts single-line and readable. */
    for (gchar *p = clean; *p != '\0'; p++) {
        if (*p == '\n' || *p == '\r') {
            *p = ' ';
        }
    }

    AdwToast *toast = adw_toast_new(clean);
    adw_toast_set_timeout(toast, 3);
    adw_toast_overlay_add_toast(ADW_TOAST_OVERLAY(wave_toast_overlay), toast);
    g_free(clean);
}

void wave_gtk_window_set_title(GtkWindow *window, const gchar *title, int typ, int pct)
{
    if (window && title) {
        switch (typ) {
            case WAVE_SET_TITLE_MODIFIED: {
                const char *pfx = "[Modified] ";
                char *t = g_alloca(strlen(pfx) + strlen(title) + 1);

                strcpy(t, pfx);
                strcat(t, title);
                wave_window_set_title_text(window, t);
            } break;

            case WAVE_SET_TITLE_LOADING: {
                char *t = g_alloca(64 + strlen(title) + 1); /* make extra long */

                sprintf(t, "[Loading %d%%] %s", pct, title);
                wave_window_set_title_text(window, t);
            } break;

            case WAVE_SET_TITLE_NONE:
            default:
                wave_window_set_title_text(window, title);
                break;
        }
    }
}

static void print_help(char *nam)
{
#if !defined __MINGW32__ && !defined __FreeBSD__ && !defined __CYGWIN__
#define WAVE_GETOPT_CPUS \
    "  -c, --cpu=NUMCPUS          specify number of CPUs for parallelizable ops\n"
#else
#define WAVE_GETOPT_CPUS
#endif

#if !defined __MINGW32__
#define VCD_GETOPT "  -o, --optimize             optimize VCD to FST\n"
#else
#define VCD_GETOPT
#endif

#define STEMS_GETOPT "  -t, --stems=FILE           specify stems file for source code annotation\n"
#define DUAL_GETOPT "  -D, --dualid=WHICH         specify multisession identifier\n"

#define XID_GETOPT "  -X, --xid=XID              accepted for compatibility (ignored: GTK4)\n"

#if !defined __MINGW32__
#define OUTPUT_GETOPT "  -O, --output=FILE          specify filename for stdout/stderr redirect\n"
#define CHDIR_GETOPT "  -2, --chdir=DIR            specify new current working directory\n"
#else
#define OUTPUT_GETOPT
#define CHDIR_GETOPT
#endif

#if defined(WAVE_HAVE_GCONF) || defined(WAVE_HAVE_GSETTINGS)
#define RPC_GETOPT "  -1, --rpcid=RPCID          specify RPCID of GConf session\n"
#if defined(WAVE_HAVE_GCONF)
#define RPC_GETOPT3 "  -3, --restore              restore previous RPCID numbered session\n"
#else
#define RPC_GETOPT3 "  -3, --restore              restore previous session\n"
#endif
#else
#define RPC_GETOPT
#define RPC_GETOPT3
#endif

    printf(
        "Usage: %s [OPTION]... [DUMPFILE] [SAVEFILE] [RCFILE]\n\n"
        "  -n, --nocli=DIRPATH        use file selection dialog for dumpfile or savefile\n"
        "  -f, --dump=FILE            specify dumpfile name\n" VCD_GETOPT
        "  -a, --save=FILE            specify savefile name\n"
        "  -r, --rcfile=FILE          specify override .rcfile name\n"
        "  -d, --defaultskip          if missing .rcfile, do not use useful defaults\n" DUAL_GETOPT
        "  -l, --logfile=FILE         specify simulation logfile name for time values\n"
        "  -s, --start=TIME           specify start time for FST skip\n"
        "  -e, --end=TIME             specify end time for for FST "
        "skip\n" STEMS_GETOPT WAVE_GETOPT_CPUS
        "  -N, --nowm                 disable window manager for most windows\n"
        "  -M, --nomenus              do not render menubar (for making applets)\n" XID_GETOPT
        RPC_GETOPT CHDIR_GETOPT RPC_GETOPT3
        "  -4, --rcvar                specify single rc variable values individually\n"
        "  -5, --sstexclude           specify sst exclusion filter filename\n"
        "  -6, --dark                 set gtk-application-prefer-dark-theme = TRUE\n"
        "  -7, --saveonexit           prompt user to write save file at exit\n"
        "  -g, --giga                 use gigabyte mempacking when recoding (slower)\n"
        "  -v, --vcd                  use stdin as a VCD dumpfile\n" OUTPUT_GETOPT
        "  --wcp                      enable WCP server\n"
        "  --wcp-port=PORT            set WCP port (defaults to 8765)\n"
        "  --wcp-remote               allow remote WCP connections\n"
        "  -V, --version              display version banner then exit\n"
        "  -h, --help                 display this help then exit\n"
        "  -x, --exit                 exit after loading trace (for loader benchmarks)\n\n"

        "VCD files and save files may be compressed with zip or gzip.\n"
        "GHW files may be compressed with gzip or bzip2.\n"
        "Other formats must remain uncompressed due to their non-linear access.\n"
        "Note that DUMPFILE is optional if the --dump or --nocli options are specified.\n"
        "SAVEFILE and RCFILE are always optional.\n\n"

        "Report bugs to <" PACKAGE_BUGREPORT ">.\n",
        nam);

#ifdef __MINGW32__
    fflush(stdout); /* fix for possible problem with mingw/msys shells */
#endif

    exit(0);
}

/*
 * file selection for -n/--nocli flag
 */

static void wave_get_filename_cleanup(GtkWidget *widget, gpointer data)
{
    (void)widget;
    (void)data;

    /* file.c's GTK4 file dialog runs its own bootstrap GMainLoop for the -n
     * case and quits it after invoking this callback, so there is no nested
     * gtk_main() to terminate here. */
}

static char *wave_get_filename(char *dfile)
{
    if (dfile) {
        int len = strlen(dfile);
        GLOBALS->ftext_main_main_c_1 = malloc_2(strlen(dfile) + 2);
        strcpy(GLOBALS->ftext_main_main_c_1, dfile);
#if !defined __MINGW32__
        if ((len) && (dfile[len - 1] != '/')) {
            strcpy(GLOBALS->ftext_main_main_c_1 + len, "/");
        }
#else
        if ((len) && (dfile[len - 1] != '\\')) {
            strcpy(GLOBALS->ftext_main_main_c_1 + len, "\\");
        }
#endif
    }
    fileselbox("GTKWave: Select a dumpfile...",
               &GLOBALS->ftext_main_main_c_1,
               G_CALLBACK(wave_get_filename_cleanup),
               G_CALLBACK(wave_get_filename_cleanup),
               NULL,
               0);

    return (GLOBALS->ftext_main_main_c_1);
}

/*
 * Modify the name of the executable (argv[0]) handed to Tk_MainEx;
 * The new executable name has _[pid] appended. This gives a unique
 * (and known) name to the interpreter (for use with send).
 */
void addPidToExecutableName(int argc, char *argv[], char *argv_mod[])
{
    char *pos;
    char *buffer;

    int i;
    for (i = 0; i < argc; i++) {
        argv_mod[i] = argv[i];
    }

    buffer = malloc_2(strlen(argv[0]) + 1 + 10);
    pos = buffer;
    strcpy(pos, argv[0]);
    pos = buffer + strlen(buffer);
    strcpy(pos, "_");
    pos = buffer + strlen(buffer);
    sprintf(pos, "%d", getpid());

    argv_mod[0] = buffer;
}

static gboolean window_drop_files(GtkDropTarget *target,
                                  const GValue *value,
                                  double x,
                                  double y,
                                  gpointer user_data)
{
    (void)target;
    (void)x;
    (void)y;
    (void)user_data;

    if (!G_VALUE_HOLDS(value, GDK_TYPE_FILE_LIST)) {
        return FALSE;
    }

    GSList *files = gdk_file_list_get_files(g_value_get_boxed(value));
    GString *uris = g_string_new(NULL);

    for (GSList *l = files; l; l = l->next) {
        gchar *uri = g_file_get_uri(G_FILE(l->data));

        if (uri) {
            if (uris->len) {
                g_string_append_c(uris, '\n');
            }
            g_string_append(uris, uri);
            g_free(uri);
        }
    }

    /* gdk_file_list_get_files() transfers the container only; the GFile
     * elements stay owned by the boxed GdkFileList in the GValue. */
    g_slist_free(files);

    if (uris->len && (process_url_list(uris->str) != 0)) {
        redraw_signals_and_waves();
    }

    g_string_free(uris, TRUE);

    return TRUE;
}

static void window_setup_dnd(GtkWidget *window)
{
    /* GTK4 replaces gtk_drag_dest_set()/GtkSelectionData with an event
     * controller.  File managers expose dropped files as a GdkFileList. */
    GtkDropTarget *target = gtk_drop_target_new(GDK_TYPE_FILE_LIST, GDK_ACTION_COPY);

    g_signal_connect(target, "drop", G_CALLBACK(window_drop_files), NULL);
    gtk_widget_add_controller(window, GTK_EVENT_CONTROLLER(target));
}

static GtkWidget *toolbar_append_button(GtkWidget *toolbar,
                                        const gchar *icon_name,
                                        const char *tooltip_text,
                                        GCallback callback,
                                        gpointer user_data)
{
    /* GTK4 removed GtkToolbar/GtkToolItem.  A flat GtkBox of icon buttons
     * keeps the same density and reachability while using native widgets. */
    GtkWidget *button = gtk_button_new_from_icon_name(icon_name);

    gtk_widget_set_tooltip_text(button, tooltip_text);
    gtk_widget_add_css_class(button, "flat");
    gtk_accessible_update_property(GTK_ACCESSIBLE(button),
                                   GTK_ACCESSIBLE_PROPERTY_LABEL,
                                   tooltip_text,
                                   -1);
    g_signal_connect(button, "clicked", G_CALLBACK(callback), user_data);
    gtk_box_append(GTK_BOX(toolbar), button);

    return button;
}

static GtkWidget *toolbar_append_separator(GtkWidget *toolbar)
{
    GtkWidget *separator = gtk_separator_new(GTK_ORIENTATION_VERTICAL);

    gtk_widget_set_margin_top(separator, 6);
    gtk_widget_set_margin_bottom(separator, 6);
    gtk_widget_set_margin_start(separator, 2);
    gtk_widget_set_margin_end(separator, 2);
    gtk_box_append(GTK_BOX(toolbar), separator);

    return separator;
}

static GtkWidget *toolbar_append_widget(GtkWidget *toolbar, GtkWidget *widget)
{
    gtk_box_append(GTK_BOX(toolbar), widget);

    return widget;
}

static GtkWidget *build_toolbar(void)
{
    GtkWidget *toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);

    gtk_widget_add_css_class(toolbar, "toolbar");
    gtk_widget_add_css_class(toolbar, "gtkwave-toolbar");

    toolbar_append_button(toolbar,
                          "edit-cut-symbolic",
                          "Cut Traces (Ctrl+X)",
                          G_CALLBACK(menu_cut_traces),
                          NULL);
    toolbar_append_button(toolbar,
                          "edit-copy-symbolic",
                          "Copy Traces (Ctrl+C)",
                          G_CALLBACK(menu_copy_traces),
                          NULL);
    toolbar_append_button(toolbar,
                          "edit-paste-symbolic",
                          "Paste Traces (Ctrl+V)",
                          G_CALLBACK(menu_paste_traces),
                          NULL);

    toolbar_append_separator(toolbar);

    toolbar_append_button(toolbar,
                          "zoom-fit-best-symbolic",
                          "Zoom Fit (Alt+F)",
                          G_CALLBACK(service_zoom_fit),
                          NULL);
    toolbar_append_button(toolbar,
                          "zoom-in-symbolic",
                          "Zoom In (Alt+I / Ctrl+Scroll)",
                          G_CALLBACK(service_zoom_in),
                          NULL);
    toolbar_append_button(toolbar,
                          "zoom-out-symbolic",
                          "Zoom Out (Alt+O / Ctrl+Scroll)",
                          G_CALLBACK(service_zoom_out),
                          NULL);
    toolbar_append_button(toolbar,
                          "edit-undo-symbolic",
                          "Zoom Undo (Alt+U)",
                          G_CALLBACK(service_zoom_undo),
                          NULL);
    toolbar_append_button(toolbar,
                          "go-first-symbolic",
                          "Zoom to Start (Home)",
                          G_CALLBACK(service_zoom_left),
                          NULL);
    toolbar_append_button(toolbar,
                          "go-last-symbolic",
                          "Zoom to End (End)",
                          G_CALLBACK(service_zoom_right),
                          NULL);

    toolbar_append_separator(toolbar);

    toolbar_append_button(toolbar,
                          "go-previous-symbolic",
                          "Find Previous Edge (Left)",
                          G_CALLBACK(service_left_edge),
                          NULL);
    toolbar_append_button(toolbar,
                          "go-next-symbolic",
                          "Find Next Edge (Right)",
                          G_CALLBACK(service_right_edge),
                          NULL);

    toolbar_append_separator(toolbar);

    toolbar_append_button(toolbar,
                          "preferences-system-time-symbolic",
                          "Time Range & Settings",
                          G_CALLBACK(show_time_dialog),
                          NULL);

    GLOBALS->time_box = gw_time_display_new();
    gw_time_display_set_project(GW_TIME_DISPLAY(GLOBALS->time_box), GLOBALS->project);
    gtk_widget_set_halign(GLOBALS->time_box, GTK_ALIGN_END);
    gtk_widget_set_valign(GLOBALS->time_box, GTK_ALIGN_CENTER);
    gtk_widget_set_hexpand(GLOBALS->time_box, TRUE);
    gtk_widget_set_margin_end(GLOBALS->time_box, 4);

    toolbar_append_widget(toolbar, GLOBALS->time_box);

    gtk_widget_set_visible(toolbar,
                           (GLOBALS->show_toolbar && GLOBALS->loaded_file_type != MISSING_FILE)
                               ? TRUE
                               : FALSE);

    return toolbar;
}

static void add_custom_css(void)
{
    GtkCssProvider *css_provider = gtk_css_provider_new();
    gtk_css_provider_load_from_resource(css_provider, "/io/github/gtkwave/GTKWave/gtkwave.css");

    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
                                               GTK_STYLE_PROVIDER(css_provider),
                                               GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css_provider);
}
#ifdef EXPERIMENTAL_PLUGIN_SUPPORT
#include <libpeas.h>

static void on_activate(GtkButton *button, gpointer user_data)
{
    (void)button;

    GwPlugin *plugin = user_data;
    gw_plugin_activate(plugin, GLOBALS->project);
    g_printerr("activate\n");
}

static void add_plugins_to_menu(GtkWidget *container)
{
    GwPluginManager *manager = gw_plugin_manager_new();

    GtkWidget *menu_button = gtk_menu_button_new();
    GtkWidget *popover = gtk_popover_new();
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

    gtk_menu_button_set_label(GTK_MENU_BUTTON(menu_button), "Plugins");
    gtk_widget_set_margin_start(box, 6);
    gtk_widget_set_margin_end(box, 6);
    gtk_widget_set_margin_top(box, 6);
    gtk_widget_set_margin_bottom(box, 6);
    gtk_popover_set_child(GTK_POPOVER(popover), box);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(menu_button), popover);

    PeasEngine *engine = peas_engine_get_default();

    g_printerr("Found %d plugins\n", g_list_model_get_n_items(G_LIST_MODEL(engine)));

    for (guint i = 0; i < g_list_model_get_n_items(G_LIST_MODEL(engine)); i++) {
        PeasPluginInfo *info = g_list_model_get_item(G_LIST_MODEL(engine), i);

        gchar *name = g_strdup_printf("%d - %s", i, peas_plugin_info_get_name(info));

        GwPlugin *plugin = gw_plugin_manager_build(manager, i);

        GtkWidget *menu_item = gtk_button_new_with_label(name);
        gtk_widget_add_css_class(menu_item, "flat");
        gtk_box_append(GTK_BOX(box), menu_item);
        g_signal_connect(menu_item, "clicked", G_CALLBACK(on_activate), plugin);

        g_free(name);

        g_object_unref(info);
    }

    gtk_box_append(GTK_BOX(container), menu_button);
}
#endif

static void on_dbus_method_call(GDBusConnection *connection,
                                const gchar *sender,
                                const gchar *object_path,
                                const gchar *interface_name,
                                const gchar *method_name,
                                GVariant *parameters,
                                GDBusMethodInvocation *invocation,
                                gpointer user_data

)
{
    if (g_strcmp0(method_name, "Reload") == 0) {
        g_dbus_method_invocation_return_value(invocation, NULL);

        if (in_main_iteration()) {
            return;
        }
        reload_into_new_context();
    }
}

static const GDBusInterfaceVTable DBUS_VTABLE = {
    .method_call = on_dbus_method_call,
};

static void on_bus_acquired(GDBusConnection *connection, const gchar *name, gpointer user_data)
{
    GDBusNodeInfo *node_info =
        g_dbus_node_info_new_for_xml("<node><interface name='io.github.gtkwave.GTKWave'><method "
                                     "name='Reload' /></interface></node>",
                                     NULL);

    g_dbus_connection_register_object(connection,
                                      "/io/github/gtkwave/GTKWave",
                                      node_info->interfaces[0],
                                      &DBUS_VTABLE,
                                      NULL,
                                      NULL,
                                      NULL);

    g_dbus_node_info_unref(node_info);
}

static void dbus_init(void)
{
    g_bus_own_name(G_BUS_TYPE_SESSION,
                   "io.github.gtkwave.GTKWave",
                   G_BUS_NAME_OWNER_FLAGS_ALLOW_REPLACEMENT | G_BUS_NAME_OWNER_FLAGS_REPLACE,
                   on_bus_acquired,
                   NULL,
                   NULL,
                   NULL,
                   NULL);
}

/*
 * GTK4 shell state.  GTKWave historically ran a bare gtk_main() loop; the
 * libadwaita shell now owns a real AdwApplication whose lifetime spans the
 * same window/context machinery.  G_APPLICATION_NON_UNIQUE preserves the
 * long-standing behaviour that every invocation is an independent process
 * (twinwave, "Open New Window", multiple dumps from one shell).
 * The storage itself is declared near the top of the file.
 */

static void wave_app_activate(GtkApplication *app, gpointer user_data)
{
    (void)app;
    (void)user_data;

    if (wave_main_window) {
        gtk_window_present(GTK_WINDOW(wave_main_window));
    }
}

static gboolean main_window_close_request(GtkWindow *window, gpointer user_data)
{
    /* menu.c historically handled "delete_event"; the GTK4 equivalent is
     * close-request.  Returning TRUE keeps the window alive while the user
     * decides in the quit confirmation dialog. */
    return file_quit_cmd_callback(GTK_WIDGET(window), user_data);
}

/* menu.c keeps this action handler, but it is not declared in menu.h. */
extern void menu_new_viewer_tab(gpointer null_data, guint callback_action, GtkWidget *widget);

static void on_open_waveform_clicked(GtkButton *button, gpointer user_data)
{
    (void)button;
    (void)user_data;

    menu_new_viewer_tab(NULL, 0, NULL);
}

static void on_reload_clicked(GtkButton *button, gpointer user_data)
{
    (void)button;
    (void)user_data;

    menu_reload_waveform_marshal(NULL, NULL);
}

static void wave_update_theme_button_icon(void)
{
    if (!wave_theme_button) {
        return;
    }

    AdwStyleManager *sm = adw_style_manager_get_default();
    gboolean is_dark = sm ? adw_style_manager_get_dark(sm) : FALSE;

    gtk_button_set_icon_name(GTK_BUTTON(wave_theme_button),
                             is_dark ? "display-brightness-symbolic"
                                     : "weather-clear-night-symbolic");
    gtk_widget_set_tooltip_text(wave_theme_button,
                                is_dark ? "Switch to Light Appearance"
                                        : "Switch to Dark Appearance");
}

static void on_theme_toggle_clicked(GtkButton *button, gpointer user_data)
{
    (void)button;
    (void)user_data;

    AdwStyleManager *sm = adw_style_manager_get_default();
    if (!sm) {
        return;
    }

    gboolean is_dark = adw_style_manager_get_dark(sm);
    adw_style_manager_set_color_scheme(sm,
                                       is_dark ? ADW_COLOR_SCHEME_FORCE_LIGHT
                                               : ADW_COLOR_SCHEME_FORCE_DARK);
    wave_update_theme_button_icon();
}

static void on_sst_toggle_toggled(GtkToggleButton *button, gpointer user_data)
{
    (void)user_data;

    if (wave_sst_syncing || !GLOBALS->expanderwindow) {
        return;
    }

    gboolean active = gtk_toggle_button_get_active(button);
    gtk_expander_set_expanded(GTK_EXPANDER(GLOBALS->expanderwindow), active);
    gtk_widget_set_visible(GLOBALS->expanderwindow, active);
}

static void on_expander_expanded_notify(GObject *object, GParamSpec *pspec, gpointer user_data)
{
    (void)pspec;
    (void)user_data;

    if (!wave_sst_toggle || (GtkWidget *)object != GLOBALS->expanderwindow) {
        return;
    }

    gboolean expanded = gtk_expander_get_expanded(GTK_EXPANDER(object));
    wave_sst_syncing = TRUE;
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(wave_sst_toggle), expanded);
    wave_sst_syncing = FALSE;
}

static void wave_sync_header_actions(void)
{
    gboolean has_file = (GLOBALS->loaded_file_type != MISSING_FILE);
    gboolean can_reload =
        has_file && (GLOBALS->loaded_file_type != DUMPLESS_FILE) && (!GLOBALS->disable_menus);

    if (wave_reload_button) {
        gtk_widget_set_visible(wave_reload_button, can_reload);
        gtk_widget_set_sensitive(wave_reload_button, can_reload);
    }

    if (wave_sst_toggle) {
        gboolean has_sst = has_file && (GLOBALS->expanderwindow != NULL);
        gtk_widget_set_visible(wave_sst_toggle, has_sst);
        if (has_sst) {
            gboolean expanded = gtk_widget_get_visible(GLOBALS->expanderwindow) &&
                                gtk_expander_get_expanded(GTK_EXPANDER(GLOBALS->expanderwindow));
            wave_sst_syncing = TRUE;
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(wave_sst_toggle), expanded);
            wave_sst_syncing = FALSE;
        }
    }

    if (GLOBALS->missing_file_toolbar) {
        gtk_widget_set_visible(GLOBALS->missing_file_toolbar,
                               (has_file && GLOBALS->show_toolbar) ? TRUE : FALSE);
        gtk_widget_set_sensitive(GLOBALS->missing_file_toolbar, has_file);
    }

    wave_update_theme_button_icon();
}

static void add_shortcut_row(AdwPreferencesGroup *group,
                             const char *title,
                             const char *shortcut)
{
    GtkWidget *row = adw_action_row_new();
    GtkWidget *label = gtk_label_new(shortcut);

    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
    gtk_widget_add_css_class(label, "dim-label");
    gtk_widget_add_css_class(label, "monospace");
    gtk_widget_set_valign(label, GTK_ALIGN_CENTER);
    adw_action_row_add_suffix(ADW_ACTION_ROW(row), label);
    adw_preferences_group_add(group, row);
}

static gboolean shortcuts_win_key_pressed(GtkEventControllerKey *controller,
                                          guint keyval,
                                          guint keycode,
                                          GdkModifierType state,
                                          gpointer user_data)
{
    (void)controller;
    (void)keycode;
    (void)state;

    if (keyval == GDK_KEY_Escape) {
        gtk_window_close(GTK_WINDOW(user_data));
        return GDK_EVENT_STOP;
    }
    return GDK_EVENT_PROPAGATE;
}

void wave_show_shortcuts_window(void)
{
    GtkWidget *win = adw_window_new();
    GtkWidget *tv = adw_toolbar_view_new();
    GtkWidget *hb = adw_header_bar_new();
    GtkWidget *page = adw_preferences_page_new();
    GtkEventController *key = gtk_event_controller_key_new();

    gtk_window_set_title(GTK_WINDOW(win), "Keyboard Shortcuts");
    gtk_window_set_default_size(GTK_WINDOW(win), 520, 560);
    gtk_window_set_modal(GTK_WINDOW(win), FALSE);
    if (wave_main_window) {
        gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(wave_main_window));
    }
    gtk_window_set_destroy_with_parent(GTK_WINDOW(win), TRUE);

    g_signal_connect(key, "key-pressed", G_CALLBACK(shortcuts_win_key_pressed), win);
    gtk_widget_add_controller(win, key);

    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(tv), hb);

    AdwPreferencesGroup *nav = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    adw_preferences_group_set_title(nav, "Zoom &amp; Navigation");
    add_shortcut_row(nav, "Zoom to Cursor", "Ctrl + Scroll / Pinch");
    add_shortcut_row(nav, "Zoom In / Out", "Alt+I / Alt+O");
    add_shortcut_row(nav, "Zoom Fit / Undo", "Alt+F / Alt+U");
    add_shortcut_row(nav, "Box Zoom Region", "Right-Click Drag");
    add_shortcut_row(nav, "Smooth Pan &amp; Scroll", "2-Finger Trackpad / Scroll");
    add_shortcut_row(nav, "Jump to Start / End", "Home / End");
    add_shortcut_row(nav, "Next / Previous Signal Edge", "Right / Left");
    adw_preferences_page_add(ADW_PREFERENCES_PAGE(page), nav);

    AdwPreferencesGroup *files = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    adw_preferences_group_set_title(files, "Files &amp; Windows");
    add_shortcut_row(files, "Open Waveform in New Tab", "Ctrl+T");
    add_shortcut_row(files, "Reload Waveform", "Shift+Ctrl+R");
    add_shortcut_row(files, "Read / Write Save File", "Ctrl+O / Ctrl+S");
    add_shortcut_row(files, "Close Tab / Quit", "Ctrl+W / Ctrl+Q");
    add_shortcut_row(files, "Signal Search", "Alt+S");
    adw_preferences_page_add(ADW_PREFERENCES_PAGE(page), files);

    AdwPreferencesGroup *traces = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    adw_preferences_group_set_title(traces, "Traces &amp; Markers");
    add_shortcut_row(traces, "Cut / Copy / Paste Traces", "Ctrl+X / Ctrl+C / Ctrl+V");
    add_shortcut_row(traces, "Select All / Clear Selection", "Ctrl+A / Shift+Ctrl+A");
    add_shortcut_row(traces, "Drop Named Marker", "Alt+N");
    add_shortcut_row(traces, "Collect / Manage Named Markers", "Alt+M");
    add_shortcut_row(traces, "Insert Blank / Comment", "Alt+B / Alt+C");
    adw_preferences_page_add(ADW_PREFERENCES_PAGE(page), traces);

    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(tv), page);
    adw_window_set_content(ADW_WINDOW(win), tv);
    gtk_window_present(GTK_WINDOW(win));
}

static void on_shortcuts_clicked(GtkButton *button, gpointer user_data)
{
    (void)button;
    (void)user_data;

    wave_show_shortcuts_window();
}

extern void menu_quit_close(gpointer null_data, guint callback_action, GtkWidget *widget);

static void on_tab_close_clicked(GtkButton *button, gpointer user_data)
{
    GtkWidget *page_widget = GTK_WIDGET(user_data);

    (void)button;

    if (!GLOBALS->notebook || !page_widget) {
        return;
    }

    gint page_num = gtk_notebook_page_num(GTK_NOTEBOOK(GLOBALS->notebook), page_widget);
    if (page_num >= 0) {
        gtk_notebook_set_current_page(GTK_NOTEBOOK(GLOBALS->notebook), page_num);
        menu_quit_close(NULL, 0, NULL);
    }
}

static GtkWidget *create_tab_label_widget(const char *full_path, GtkWidget *page_widget)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gchar *base = (full_path && *full_path) ? g_path_get_basename(full_path) : g_strdup("Untitled");
    GtkWidget *label = gtk_label_new(base);
    GtkWidget *close_btn = gtk_button_new_from_icon_name("window-close-symbolic");

    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_max_width_chars(GTK_LABEL(label), 28);
    if (full_path && *full_path) {
        gtk_widget_set_tooltip_text(box, full_path);
    }

    gtk_widget_add_css_class(close_btn, "flat");
    gtk_widget_add_css_class(close_btn, "gtkwave-tab-close");
    gtk_widget_set_tooltip_text(close_btn, "Close Tab (Ctrl+W)");
    gtk_widget_set_focus_on_click(close_btn, FALSE);
    g_signal_connect(close_btn, "clicked", G_CALLBACK(on_tab_close_clicked), page_widget);

    gtk_box_append(GTK_BOX(box), label);
    gtk_box_append(GTK_BOX(box), close_btn);

    g_free(base);
    return box;
}

static GtkWidget *create_empty_state_page(void)
{
    GtkWidget *status = adw_status_page_new();
    GtkWidget *button = gtk_button_new_with_label("Open Waveform…");

    adw_status_page_set_icon_name(ADW_STATUS_PAGE(status), "document-open-symbolic");
    adw_status_page_set_title(ADW_STATUS_PAGE(status), "No waveform loaded");
    adw_status_page_set_description(ADW_STATUS_PAGE(status),
                                    "Open a dump file, or drag one onto this window to get "
                                    "started.");

    gtk_widget_add_css_class(button, "pill");
    gtk_widget_add_css_class(button, "suggested-action");
    gtk_widget_set_halign(button, GTK_ALIGN_CENTER);
    gtk_widget_set_size_request(button, 220, -1);
    g_signal_connect(button, "clicked", G_CALLBACK(on_open_waveform_clicked), NULL);
    adw_status_page_set_child(ADW_STATUS_PAGE(status), button);

    /* Opaque so the (empty) signal/wave widgets behind the overlay do not
     * bleed through the status page. */
    gtk_widget_add_css_class(status, "background");

    return status;
}

int main(int argc, char *argv[])
{
    return (main_2(0, argc, argv));
}

int main_2(int opt_vcd, int argc, char *argv[])
{
    static const char *winprefix = "GTKWave - ";
    static const char *winstd = "GTKWave (stdio) ";
    char *output_name = NULL;
    char *chdir_cache = NULL;

    int magic_word_filetype = G_FT_UNKNOWN;

    int c;
    char is_vcd = 0;
    char is_smartsave = 0;
    char is_giga = 0;
    char fast_exit = 0;
    char opt_errors_encountered = 0;
    char is_missing_file = 0;

    char *wname = NULL;
    char *override_rc = NULL;
    FILE *wave = NULL;
    int wcp_port = -1;
    int wcp_enable = 0;
    int wcp_allow_remote = 0;

    GtkWidget *whole_table = NULL;
    GtkWidget *menubar = NULL;
    GtkWidget *panedwindow;
    struct Global *old_g = NULL;

    int mainwindow_already_built = 0;

    struct rc_override *rc_override_head = NULL, *rc_override_curr = NULL;

    WAVE_LOCALE_FIX

    /* Initialize the GLOBALS structure for the first time... */

    if (!GLOBALS) {
        set_GLOBALS(initialize_globals());
        mainwindow_already_built = 0;

        GLOBALS->logfiles = calloc(1, sizeof(void *)); /* calloc is deliberate! */
    } else {
        old_g = GLOBALS;

        set_GLOBALS(initialize_globals());

        GLOBALS->second_page_created = old_g->second_page_created = 1;

        GLOBALS->notebook = old_g->notebook;
        GLOBALS->num_notebook_pages = old_g->num_notebook_pages;
        GLOBALS->num_notebook_pages_cumulative = old_g->num_notebook_pages_cumulative;
        GLOBALS->contexts = old_g->contexts;

        GLOBALS->mainwindow = old_g->mainwindow;

        /* busy.c */
        GLOBALS->busycursor_busy_c_1 = old_g->busycursor_busy_c_1;

        /* logfiles.c */
        GLOBALS->logfiles = old_g->logfiles;

        /* menu.c */
        GLOBALS->vcd_jmp_buf = old_g->vcd_jmp_buf;

        /* rc.c */
        GLOBALS->possibly_use_rc_defaults = old_g->possibly_use_rc_defaults;
        GLOBALS->ignore_savefile_pane_pos = old_g->ignore_savefile_pane_pos;
        GLOBALS->ignore_savefile_pos = old_g->ignore_savefile_pos;
        GLOBALS->ignore_savefile_size = old_g->ignore_savefile_size;

        g_set_object(&GLOBALS->color_theme, old_g->color_theme);
        GLOBALS->hierarchy_icons = old_g->hierarchy_icons;

        GLOBALS->autoname_bundles = old_g->autoname_bundles;
        GLOBALS->autocoalesce = old_g->autocoalesce;
        GLOBALS->autocoalesce_reversal = old_g->autocoalesce_reversal;
        GLOBALS->constant_marker_update = old_g->constant_marker_update;
        GLOBALS->convert_to_reals = old_g->convert_to_reals;
        GLOBALS->disable_mouseover = old_g->disable_mouseover;
        GLOBALS->clipboard_mouseover = old_g->clipboard_mouseover;
        GLOBALS->keep_xz_colors = old_g->keep_xz_colors;
        GLOBALS->disable_tooltips = old_g->disable_tooltips;
        GLOBALS->do_initial_zoom_fit = old_g->do_initial_zoom_fit;
        GLOBALS->do_resize_signals = old_g->do_resize_signals;
        GLOBALS->initial_signal_window_width = old_g->initial_signal_window_width;
        GLOBALS->scale_to_time_dimension = old_g->scale_to_time_dimension;
        GLOBALS->enable_fast_exit = old_g->enable_fast_exit;
        GLOBALS->enable_ghost_marker = old_g->enable_ghost_marker;
        GLOBALS->enable_horiz_grid = old_g->enable_horiz_grid;
        GLOBALS->fill_waveform = old_g->fill_waveform;
        GLOBALS->lz_removal = old_g->lz_removal;
        GLOBALS->enable_vert_grid = old_g->enable_vert_grid;
        GLOBALS->sst_expanded = old_g->sst_expanded;
        GLOBALS->hier_max_level = old_g->hier_max_level;
        GLOBALS->hier_max_level_shadow = old_g->hier_max_level_shadow;
        GLOBALS->paned_pack_semantics = old_g->paned_pack_semantics;
        GLOBALS->left_justify_sigs = old_g->left_justify_sigs;
        GLOBALS->ps_maxveclen = old_g->ps_maxveclen;
        GLOBALS->show_base = old_g->show_base;
        GLOBALS->display_grid = old_g->display_grid;
        GLOBALS->fullscreen = old_g->fullscreen;
        GLOBALS->show_toolbar = old_g->show_toolbar;
        GLOBALS->time_box = old_g->time_box;
        GLOBALS->highlight_wavewindow = old_g->highlight_wavewindow;
        GLOBALS->use_big_fonts = old_g->use_big_fonts;
        GLOBALS->use_full_precision = old_g->use_full_precision;
        GLOBALS->use_frequency_delta = old_g->use_frequency_delta;
        GLOBALS->use_maxtime_display = old_g->use_maxtime_display;
        GLOBALS->use_nonprop_fonts = old_g->use_nonprop_fonts;
        GLOBALS->use_roundcaps = old_g->use_roundcaps;
        GLOBALS->vector_padding = old_g->vector_padding;
        GLOBALS->wave_scrolling = old_g->wave_scrolling;
        GLOBALS->do_zoom_center = old_g->do_zoom_center;
        GLOBALS->zoom_pow10_snap = old_g->zoom_pow10_snap;
        GLOBALS->cursor_snap = old_g->cursor_snap;
        GLOBALS->hier_delimeter = old_g->hier_delimeter;
        GLOBALS->hier_was_explicitly_set = old_g->hier_was_explicitly_set;
        GLOBALS->page_divisor = old_g->page_divisor;
        GLOBALS->ps_maxveclen = old_g->ps_maxveclen;
        GLOBALS->vector_padding = old_g->vector_padding;
        GLOBALS->zoombase = old_g->zoombase;
        GLOBALS->use_pango_fonts = old_g->use_pango_fonts;
        GLOBALS->hier_ignore_escapes = old_g->hier_ignore_escapes;

        GLOBALS->ruler_origin = old_g->ruler_origin;
        GLOBALS->ruler_step = old_g->ruler_step;

        GLOBALS->settings = old_g->settings;
        GLOBALS->do_dynamic_treefilter = old_g->do_dynamic_treefilter;
        GLOBALS->dragzoom_threshold = old_g->dragzoom_threshold;

        GLOBALS->missing_file_toolbar = old_g->missing_file_toolbar;

        GLOBALS->analog_redraw_skip_count = old_g->analog_redraw_skip_count;
        GLOBALS->context_tabposition = old_g->context_tabposition;
        GLOBALS->disable_empty_gui = old_g->disable_empty_gui;
        GLOBALS->strace_repeat_count = old_g->strace_repeat_count;

        GLOBALS->sst_dbl_action_type = old_g->sst_dbl_action_type;
        GLOBALS->use_gestures = old_g->use_gestures;
        GLOBALS->use_dark = old_g->use_dark;
        GLOBALS->save_on_exit = old_g->save_on_exit;
        GLOBALS->dbl_mant_dig_override = old_g->dbl_mant_dig_override;

        GLOBALS->cr_line_width = old_g->cr_line_width;
        GLOBALS->cairo_050_offset = old_g->cairo_050_offset;

        strcpy2_into_new_context(GLOBALS,
                                 &GLOBALS->sst_exclude_filename,
                                 &old_g->sst_exclude_filename);

        strcpy2_into_new_context(GLOBALS, &GLOBALS->editor_name, &old_g->editor_name);
        strcpy2_into_new_context(GLOBALS, &GLOBALS->fontname_logfile, &old_g->fontname_logfile);
        strcpy2_into_new_context(GLOBALS, &GLOBALS->fontname_signals, &old_g->fontname_signals);
        strcpy2_into_new_context(GLOBALS, &GLOBALS->fontname_waves, &old_g->fontname_waves);
        strcpy2_into_new_context(GLOBALS, &GLOBALS->argvlist, &old_g->argvlist);

        mainwindow_already_built = 1;
    }

    GLOBALS->whoami = malloc_2(strlen(argv[0]) + 1); /* cache name in case we fork later */
    strcpy(GLOBALS->whoami, argv[0]);

    if (!mainwindow_already_built) {
#ifdef __MINGW32__
        gtk_disable_setlocale();
#endif
        if (!gtk_init_check()) {
#if defined(__APPLE__)
#ifndef MAC_INTEGRATION
            if (!getenv("DISPLAY")) {
                fprintf(stderr, "DISPLAY environment variable is not set.  Have you ensured\n");
                fprintf(stderr, "that x11 has been initialized through open-x11, launching\n");
                fprintf(stderr, "gtkwave in an xterm or x11 window, etc?\n\n");
                fprintf(stderr, "Attempting to initialize using DISPLAY=:0.0 value...\n\n");
                setenv("DISPLAY", ":0.0", 0);
                if (gtk_init_check()) {
                    goto do_primary_inits;
                }
            }
#endif
#endif
            fprintf(stderr, "Could not initialize GTK!  Is DISPLAY env var/xhost set?\n\n");
            print_help(argv[0]);
        }

        /* Real AdwApplication lifecycle.  GTK4 removed gtk_main(); the
         * application owns startup/activate/shutdown and the main loop. */
        wave_application =
            GTK_APPLICATION(adw_application_new("io.github.gtkwave.GTKWave",
                                                G_APPLICATION_NON_UNIQUE));
        g_signal_connect(wave_application, "activate", G_CALLBACK(wave_app_activate), NULL);

        GError *app_error = NULL;
        if (!g_application_register(G_APPLICATION(wave_application), NULL, &app_error)) {
            fprintf(stderr,
                    "GTKWAVE | Could not register application: %s\n",
                    app_error ? app_error->message : "unknown error");
            g_clear_error(&app_error);
        }
    }

    if (GLOBALS->hierarchy_icons == NULL) {
        GLOBALS->hierarchy_icons = gw_hierarchy_icons_new();
    }

#if defined(__APPLE__)
#ifndef MAC_INTEGRATION
do_primary_inits:
#endif
#endif

    if (!mainwindow_already_built) {
        dbus_init();
    }

    if (!gtkwave_argv0_cached)
        gtkwave_argv0_cached = argv[0]; /* for new window option */

    init_filetrans_data(); /* for file translation splay trees */
    init_proctrans_data(); /* for proc translation structs */
    init_ttrans_data(); /* for transaction proc translation structs */

    if (!mainwindow_already_built) {
        atexit(remove_all_proc_filters);
        atexit(remove_all_ttrans_filters);
#if defined __MINGW32__
        atexit(close_all_fst_files);
#endif
    }

    if (mainwindow_already_built) {
        optind = 1;
    } else
        while (1) {
            int option_index = 0;

            static struct option long_options[] = {
                {"dump", 1, 0, 'f'},        {"optimize", 0, 0, 'o'},
                {"nocli", 1, 0, 'n'},       {"save", 1, 0, 'a'},
                {"rcfile", 1, 0, 'r'},      {"defaultskip", 0, 0, 'd'},
                {"logfile", 1, 0, 'l'},     {"start", 1, 0, 's'},
                {"end", 1, 0, 'e'},         {"cpus", 1, 0, 'c'},
                {"stems", 1, 0, 't'},       {"nowm", 0, 0, 'N'},
                {"vcd", 0, 0, 'v'},         {"version", 0, 0, 'V'},
                {"help", 0, 0, 'h'},        {"exit", 0, 0, 'x'},
                {"xid", 1, 0, 'X'},         {"nomenus", 0, 0, 'M'},
                {"dualid", 1, 0, 'D'},      {"giga", 0, 0, 'g'},
                {"wish", 0, 0, 'W'},        {"output", 1, 0, 'O'},
                {"slider-zoom", 0, 0, 'z'}, {"rpcid", 1, 0, '1'},
                {"chdir", 1, 0, '2'},       {"restore", 0, 0, '3'},
                {"rcvar", 1, 0, '4'},       {"sstexclude", 1, 0, '5'},
                {"dark", 0, 0, '6'},        {"saveonexit", 0, 0, '7'},
                {"wcp", 0, 0, 0},           {"wcp-port", 1, 0, 0},
                {"wcp-remote", 0, 0, 0},    {0, 0, 0, 0}};

            c = getopt_long(argc,
                            argv,
                            "zf:Fon:a:r:dl:s:e:c:t:NvVhxX:MD:IgC:O:1:2:34:5:67",
                            long_options,
                            &option_index);

            if (c == -1)
                break; /* no more args */

            switch (c) {
                case 'V':
                    printf(WAVE_VERSION_INFO "\n\n"
                                             "This is free software; see the source for copying "
                                             "conditions.  There is NO\n"
                                             "warranty; not even for MERCHANTABILITY or FITNESS "
                                             "FOR A PARTICULAR PURPOSE.\n");
                    exit(0);

                case 'D': {
                    char *s = optarg;
                    char *plus = strchr(s, '+');
                    if ((plus) && (*(plus + 1))) {
                        sscanf(plus + 1, "%x", &GLOBALS->dual_attach_id_main_c_1);
                        if (plus != s) {
                            char p = *(plus - 1);

                            if (p == '0') {
                                GLOBALS->dual_id = 0;
                                break;
                            } else if (p == '1') {
                                GLOBALS->dual_id = 1;
                                break;
                            }
                        }
                    }

                    fprintf(stderr,
                            "Malformed dual session ID.  Must be of form m+nnnnnnnn where m is 0 "
                            "or 1,\n"
                            "and n is a hexadecimal shared memory ID for use with shmat()\n");
                    exit(255);
                } break;

                case 0:
                    if (!strcmp(long_options[option_index].name, "wcp")) {
                        wcp_enable = 1;
                    } else if (!strcmp(long_options[option_index].name, "wcp-port")) {
                        wcp_port = atoi(optarg);
                    } else if (!strcmp(long_options[option_index].name, "wcp-remote")) {
                        wcp_allow_remote = 1;
                    }
                    break;

                case 'A':
                    is_smartsave = 1;
                    break;

                case 'v':
                    is_vcd = 1;
                    if (GLOBALS->loaded_file_name)
                        free_2(GLOBALS->loaded_file_name);
                    GLOBALS->loaded_file_name = malloc_2(4 + 1);
                    strcpy(GLOBALS->loaded_file_name, "-vcd");
                    break;

                case 'o':
                    opt_vcd = 1;
                    break;

                case 'n':
                    wave_get_filename(optarg);
                    if (GLOBALS->filesel_ok) {
                        if (GLOBALS->loaded_file_name)
                            free_2(GLOBALS->loaded_file_name);
                        GLOBALS->loaded_file_name = GLOBALS->ftext_main_main_c_1;
                        GLOBALS->ftext_main_main_c_1 = NULL;
                    }
                    break;

                case 'h':
                    print_help(argv[0]);
                    break;

                case 'X':
                    /* XEmbed has no GTK4 equivalent.  Accept the option so
                     * existing wrapper scripts do not fail, then ignore it. */
                    fprintf(stderr,
                            "GTKWAVE | -X/--xid is ignored: XEmbed embedding is not "
                            "supported by the GTK4 build.\n");
                    GLOBALS->socket_xid = 0;
                    break;

                case '1':
                    sscanf(optarg, "%d", &wave_rpc_id);
                    if (wave_rpc_id < 0)
                        wave_rpc_id = 0;
                    break;

                case '2': {
                    char *chdir_env = getenv("GTKWAVE_CHDIR");

                    if (chdir_cache) {
                        free_2(chdir_cache);
                    }

                    chdir_cache = strdup_2(chdir_env ? chdir_env : optarg);
                    if (chdir(chdir_cache) < 0) {
                        fprintf(stderr, "GTKWAVE | Could not chdir '%s', exiting.\n", chdir_cache);
                        perror("Why");
                        exit(255);
                    }
                } break;

                case '3':
#if defined(WAVE_HAVE_GCONF) || defined(WAVE_HAVE_GSETTINGS)
                {
                    is_vcd = 0;
                    wave_gconf_restore(&GLOBALS->loaded_file_name,
                                       &wname,
                                       &override_rc,
                                       &chdir_cache,
                                       &opt_vcd);
                    if (chdir_cache) {
                        if (chdir(chdir_cache) < 0) {
                            fprintf(stderr,
                                    "GTKWAVE | Could not chdir '%s', exiting.\n",
                                    chdir_cache);
                            perror("Why");
                            exit(255);
                        }
                    }
                    fprintf(stderr,
                            "GTKWAVE | restore cwd      '%s'\n",
                            chdir_cache ? chdir_cache : "(none)");
                    fprintf(stderr,
                            "GTKWAVE | restore dumpfile '%s'\n",
                            GLOBALS->loaded_file_name ? GLOBALS->loaded_file_name : "(none)");
                    fprintf(stderr, "GTKWAVE | restore savefile '%s'\n", wname ? wname : "(none)");
                    fprintf(stderr,
                            "GTKWAVE | restore rcfile   '%s'\n",
                            override_rc ? override_rc : "(none)");
                    fprintf(stderr, "GTKWAVE | restore optimize '%s'\n", opt_vcd ? "yes" : "no");
                }
#endif
                break;

                case 'M':
                    GLOBALS->disable_menus = 1;
                    break;

                case 'x':
                    fast_exit = 1;
                    break;

                case 'd':
                    GLOBALS->possibly_use_rc_defaults = 0;
                    break;

                case 'f':
                    is_vcd = 0;
                    if (GLOBALS->loaded_file_name)
                        free_2(GLOBALS->loaded_file_name);
                    GLOBALS->loaded_file_name = malloc_2(strlen(optarg) + 1);
                    strcpy(GLOBALS->loaded_file_name, optarg);
                    break;

                case 'a':
                    if (wname)
                        free_2(wname);
                    wname = malloc_2(strlen(optarg) + 1);
                    strcpy(wname, optarg);
                    break;

                case 'r':
                    if (override_rc)
                        free_2(override_rc);
                    override_rc = malloc_2(strlen(optarg) + 1);
                    strcpy(override_rc, optarg);
                    break;

                case '4': {
                    struct rc_override *rco = calloc_2(1, sizeof(struct rc_override));
                    rco->str = strdup_2(optarg);

                    if (rc_override_curr) {
                        rc_override_curr->next = rco;
                        rc_override_curr = rco;
                    } else {
                        rc_override_head = rc_override_curr = rco;
                    }
                } break;

                case '5': {
                    if (GLOBALS->sst_exclude_filename) {
                        free_2(GLOBALS->sst_exclude_filename);
                    }
                    GLOBALS->sst_exclude_filename = strdup_2(optarg);
                } break;

                case '6':
                    GLOBALS->use_dark = TRUE;
                    break;

                case '7':
                    GLOBALS->save_on_exit = TRUE;
                    break;

                case 's':
                    if (GLOBALS->skip_start)
                        free_2(GLOBALS->skip_start);
                    GLOBALS->skip_start = malloc_2(strlen(optarg) + 1);
                    strcpy(GLOBALS->skip_start, optarg);
                    break;

                case 'e':
                    if (GLOBALS->skip_end)
                        free_2(GLOBALS->skip_end);
                    GLOBALS->skip_end = malloc_2(strlen(optarg) + 1);
                    strcpy(GLOBALS->skip_end, optarg);
                    break;

                case 't':
                    if (GLOBALS->stems_name)
                        free_2(GLOBALS->stems_name);
                    GLOBALS->stems_name = malloc_2(strlen(optarg) + 1);
                    strcpy(GLOBALS->stems_name, optarg);
                    break;

                case 'c':
#if !defined __MINGW32__ && !defined __FreeBSD__ && !defined __CYGWIN__
                    GLOBALS->num_cpus = atoi(optarg);
                    if (GLOBALS->num_cpus < 1)
                        GLOBALS->num_cpus = 1;
                    if (GLOBALS->num_cpus > 8)
                        GLOBALS->num_cpus = 8;
#else
                    fprintf(stderr,
                            "GTKWAVE | Warning: '%c' option does not exist in this executable\n",
                            c);
#endif
                    break;

                case 'N':
                    GLOBALS->disable_window_manager = 1;
                    break;

                case 'l': {
                    struct logfile_chain *l = calloc_2(1, sizeof(struct logfile_chain));
                    struct logfile_chain *ltraverse;
                    l->name = malloc_2(strlen(optarg) + 1);
                    strcpy(l->name, optarg);

                    if (GLOBALS->logfile) {
                        ltraverse = GLOBALS->logfile;
                        while (ltraverse->next)
                            ltraverse = ltraverse->next;
                        ltraverse->next = l;
                    } else {
                        GLOBALS->logfile = l;
                    }
                } break;

                case 'g':
                    is_giga = 1;
                    break;

                case 'O':
                    if (output_name)
                        free_2(output_name);
                    output_name = malloc_2(strlen(optarg) + 1);
                    strcpy(output_name, optarg);
                    break;

                case '?':
                    opt_errors_encountered = 1;
                    break;

                default:
                    /* unreachable */
                    break;
            }
        } /* ...while(1) */

    if (opt_errors_encountered) {
        print_help(argv[0]);
    }

    if (optind < argc) {
        while (optind < argc) {
            if (argv[optind][0] == '-') {
                if (!strcmp(argv[optind], "--")) {
                    break;
                }
            }

            if (!GLOBALS->loaded_file_name) {
                is_vcd = 0;
                GLOBALS->loaded_file_name = malloc_2(strlen(argv[optind]) + 1);
                strcpy(GLOBALS->loaded_file_name, argv[optind++]);
            } else if (!wname) {
                wname = malloc_2(strlen(argv[optind]) + 1);
                strcpy(wname, argv[optind++]);
            } else if (!override_rc) {
                override_rc = malloc_2(strlen(argv[optind]) + 1);
                strcpy(override_rc, argv[optind++]);
                break; /* skip any extra args */
            }
        }
    }

#ifdef WAVE_USE_XID
    if (GLOBALS->socket_xid) {
        gboolean is_x11_display = FALSE;
#ifdef GDK_WINDOWING_X11
        {
            GdkDisplay *display = gdk_display_get_default();
            if (GDK_IS_X11_DISPLAY(display)) {
                is_x11_display = TRUE;
            }
        }
#endif
        if (!is_x11_display) {
            fprintf(stderr, "GTKWAVE | Ignoring -X; GtkPlug only works on X11.\n");
            GLOBALS->socket_xid = 0;
        }
    }
#endif

    if (wcp_enable) {
        if (wcp_port < 0 || wcp_port > UINT16_MAX) {
            wcp_port = WCP_DEFAULT_PORT;
        }
        if (!wcp_gtkwave_init((uint16_t)wcp_port, wcp_allow_remote)) {
            fprintf(stderr, "GTKWAVE | WCP server failed to start\n");
            exit(255);
        }
    }

    /* attempt to load a dump+save file if only a savefile is specified at the command line */
    if ((GLOBALS->loaded_file_name) && (!wname) &&
        (suffix_check(GLOBALS->loaded_file_name, ".gtkw") ||
         suffix_check(GLOBALS->loaded_file_name, ".sav"))) {
        char *extracted_name = extract_dumpname_from_save_file(GLOBALS->loaded_file_name,
                                                               &GLOBALS->dumpfile_is_modified,
                                                               &opt_vcd);
        if (extracted_name) {
            if (mainwindow_already_built) {
                deal_with_rpc_open_2(GLOBALS->loaded_file_name, NULL, TRUE);
                GLOBALS->loaded_file_name = extracted_name;
                /* wname is still NULL */
            } else {
                wname = GLOBALS->loaded_file_name;
                GLOBALS->loaded_file_name = extracted_name;
            }
        } else {
            char *dfn = NULL;
            char *sfn = NULL;
            off_t dumpsiz = -1;
            time_t dumptim = -1;

            read_save_helper(GLOBALS->loaded_file_name, &dfn, &sfn, &dumpsiz, &dumptim, &opt_vcd);

            fprintf(stderr,
                    "GTKWAVE | Could not initialize '%s' found in '%s', exiting.\n",
                    dfn ? dfn : "(null)",
                    GLOBALS->loaded_file_name);
            if (dfn)
                free_2(dfn);
            if (sfn)
                free_2(sfn);
            exit(255);
        }
    } else /* same as above but with --save specified */
        if ((!GLOBALS->loaded_file_name) && wname) {
            GLOBALS->loaded_file_name =
                extract_dumpname_from_save_file(wname, &GLOBALS->dumpfile_is_modified, &opt_vcd);
            /* still can be NULL if file not found... */
            if (!GLOBALS->loaded_file_name) {
                char *dfn = NULL;
                char *sfn = NULL;
                off_t dumpsiz = -1;
                time_t dumptim = -1;

                read_save_helper(wname, &dfn, &sfn, &dumpsiz, &dumptim, &opt_vcd);

                fprintf(stderr,
                        "GTKWAVE | Could not initialize '%s' found in '%s', exiting.\n",
                        dfn ? dfn : "(null)",
                        wname);
                if (dfn)
                    free_2(dfn);
                if (sfn)
                    free_2(sfn);
                exit(255);
            }
        }

    if (!old_g) /* copy all variables earlier when old_g is set */
    {
        read_rc_file(override_rc);
    }

    if (!GLOBALS->loaded_file_name) {
        /* if rc can gates off gui, default is not to disable */
        if (GLOBALS->disable_empty_gui) {
            print_help(argv[0]);
        }
    }

    if (is_giga) {
        GLOBALS->settings.vlist_prepack = 1;
    }

    if (output_name) {
#if !defined __MINGW32__
        int iarg;
        time_t walltime;
        int fd_replace = open(output_name, O_CREAT | O_WRONLY | O_TRUNC, S_IRUSR | S_IWUSR);
        if (fd_replace < 0) {
            fprintf(stderr, "Could not open redirect file, exiting.\n");
            perror("Why");
            exit(255);
        }

        dup2(fd_replace, 1);
        dup2(fd_replace, 2);

        time(&walltime);
        printf(WAVE_VERSION_INFO "\nDate: %s\n\n", asctime(localtime(&walltime)));

        for (iarg = 0; iarg < argc; iarg++) {
            if (iarg)
                printf("\t");
            printf("%s\n", argv[iarg]);
        }

        printf("\n\n");
        fflush(stdout);

#endif
        free_2(output_name);
        output_name = NULL;
    }

    fprintf(stderr, "\n%s\n\n", WAVE_VERSION_INFO);

    if (!old_g) /* copy all variables earlier when old_g is set */
    {
        while (rc_override_head) {
            int rco_succ;
            char *rco_copy_str = strdup_2(rc_override_head->str);
            rco_succ = insert_rc_variable(rc_override_head->str);
            fprintf(stderr, "RCVAR   | '%s' %s\n", rco_copy_str, rco_succ ? "FOUND" : "NOT FOUND");
            free_2(rco_copy_str);
            rc_override_curr = rc_override_head->next;
            free_2(rc_override_head->str);
            free_2(rc_override_head);
            rc_override_head = rc_override_curr;
        }
    }

    if (!GLOBALS->loaded_file_name) {
        GLOBALS->loaded_file_name = strdup_2("[no file loaded]");
        is_missing_file = 1;
        fprintf(stderr, "GTKWAVE | Use the -h, --help command line flags to display help.\n");
    }

    /* load either the vcd or aet file depending on suffix then mode setting */
    if (is_vcd) {
        GLOBALS->winname = malloc_2(strlen(winstd) + 4 + 1);
        strcpy(GLOBALS->winname, winstd);
    } else {
        GLOBALS->winname = malloc_2(strlen(GLOBALS->loaded_file_name) + strlen(winprefix) + 1);
        strcpy(GLOBALS->winname, winprefix);
    }

    strcat(GLOBALS->winname, GLOBALS->loaded_file_name);
    sst_exclusion_loader();

loader_check_head:

    if (!is_missing_file) {
        magic_word_filetype = determine_gtkwave_filetype(GLOBALS->loaded_file_name);
    }

    if (is_missing_file) {
        GLOBALS->loaded_file_type = MISSING_FILE;
    } else if (suffix_check(GLOBALS->loaded_file_name, ".lxt") ||
               suffix_check(GLOBALS->loaded_file_name, ".lx2") ||
               suffix_check(GLOBALS->loaded_file_name, ".lxt2")) {
        fprintf(
            stderr,
            "GTKWAVE | LXT and LXT2 files are no longer supported by this version of GTKWave.\n");
        vcd_exit(255);
    } else if ((magic_word_filetype == G_FT_FST) ||
               suffix_check(GLOBALS->loaded_file_name, ".fst")) {
        GLOBALS->stems_type = WAVE_ANNO_FST;
        GLOBALS->aet_name = malloc_2(strlen(GLOBALS->loaded_file_name) + 1);
        strcpy(GLOBALS->aet_name, GLOBALS->loaded_file_name);
        GLOBALS->loaded_file_type = FST_FILE;
        GLOBALS->dump_file =
            fst_main(GLOBALS->loaded_file_name, GLOBALS->skip_start, GLOBALS->skip_end);
        if (GLOBALS->dump_file == NULL) {
            fprintf(stderr,
                    "GTKWAVE | Could not initialize '%s'%s.\n",
                    GLOBALS->loaded_file_name,
                    GLOBALS->vcd_jmp_buf ? "" : ", exiting");
            vcd_exit(255);
        }
    } else if (suffix_check(GLOBALS->loaded_file_name, ".vzt")) {
        fprintf(stderr,
                "GTKWAVE | VZT files are no longer supported by this version of GTKWave.\n");
        vcd_exit(255);
    } else if (suffix_check(GLOBALS->loaded_file_name, ".aet") ||
               suffix_check(GLOBALS->loaded_file_name, ".ae2")) {
        fprintf(stderr,
                "GTKWAVE | AET2 files are no longer supported by this version of GTKWave.\n");
        vcd_exit(255);
    } else if (suffix_check(GLOBALS->loaded_file_name, ".ghw") ||
               suffix_check(GLOBALS->loaded_file_name, ".ghw.gz") ||
               suffix_check(GLOBALS->loaded_file_name, ".ghw.bz2")) {
        GLOBALS->loaded_file_type = GHW_FILE;
        GLOBALS->dump_file = ghw_main(GLOBALS->loaded_file_name);
        if (GLOBALS->dump_file == NULL) {
            /* error message printed in ghw_main() */
            vcd_exit(255);
        }
    } else if (strlen(GLOBALS->loaded_file_name) > 4) /* case for .aet? type filenames */
    {
        char sufbuf[5];
        memcpy(sufbuf, GLOBALS->loaded_file_name + strlen(GLOBALS->loaded_file_name) - 5, 4);
        sufbuf[4] = 0;
        if (!strcasecmp(sufbuf, ".aet")) /* strncasecmp() in windows? */
        {
            fprintf(stderr,
                    "GTKWAVE | AET2 files are no longer supported by this version of GTKWave.\n");
            vcd_exit(255);
        } else {
            goto load_vcd;
        }
    } else /* nothing else left so default to "something" */
    {
    load_vcd:
#if !defined __MINGW32__
        if (opt_vcd) {
            GLOBALS->unoptimized_vcd_file_name = calloc_2(1, strlen(GLOBALS->loaded_file_name) + 1);
            strcpy(GLOBALS->unoptimized_vcd_file_name, GLOBALS->loaded_file_name);
            optimize_vcd_file();
            /* is_vcd = 0; */ /* scan-build */
            GLOBALS->optimize_vcd = 1;
            goto loader_check_head;
        }

#endif

        if (strcmp(GLOBALS->loaded_file_name, "-vcd")) {
            GLOBALS->loaded_file_type = VCD_RECODER_FILE;
        } else {
            GLOBALS->loaded_file_type = DUMPLESS_FILE;
        }
        GLOBALS->dump_file = vcd_recoder_main(GLOBALS->loaded_file_name);
    }

    // /* reset/initialize various markers and time values */
    // for (i = 0; i < WAVE_NUM_NAMED_MARKERS; i++)
    //     GLOBALS->named_markers[i] = -1; /* reset all named markers */

    if (GLOBALS->dump_file != NULL) {
        GwTimeRange *time_range = gw_dump_file_get_time_range(GLOBALS->dump_file);
        GLOBALS->tims.first = gw_time_range_get_start(time_range);
        GLOBALS->tims.last = gw_time_range_get_end(time_range);

        GLOBALS->tims.start = GLOBALS->tims.first;
        GLOBALS->tims.laststart = GLOBALS->tims.first;
        GLOBALS->tims.end = GLOBALS->tims.last; /* until the configure_event of wavearea */
        GLOBALS->tims.zoom = GLOBALS->tims.prevzoom = 0; /* 1 pixel/ns default */
        gw_marker_set_enabled(gw_project_get_primary_marker(GLOBALS->project), FALSE);
        gw_marker_set_enabled(gw_project_get_baseline_marker(GLOBALS->project), FALSE);
        gw_marker_set_enabled(gw_project_get_ghost_marker(GLOBALS->project), FALSE);

        if (GLOBALS->loaded_file_name) {
            wcp_gtkwave_notify_waveforms_loaded(GLOBALS->loaded_file_name);
        }

        if (gw_time_range_get_end(time_range) >> DBL_MANT_DIG) {
            fprintf(stderr,
                    "GTKWAVE | Warning: max_time bits > DBL_MANT_DIG (%d), GUI may malfunction!\n",
                    DBL_MANT_DIG);
            if (!GLOBALS->dbl_mant_dig_override) {
                fprintf(
                    stderr,
                    "GTKWAVE | Exiting, use dbl_mant_dig_override rc var set to 1 to disable.\n");
                exit(255);
            }
        }
    }

    if ((wname) || (is_smartsave)) {
        int wave_is_compressed;
        char *str = NULL;

        GLOBALS->is_gtkw_save_file = (!wname) || suffix_check(wname, ".gtkw");

        if ((!wname) /* && (is_smartsave) */) {
            char *pnt = g_alloca(strlen(GLOBALS->loaded_file_name) + 1);
            char *pnt2;
            strcpy(pnt, GLOBALS->loaded_file_name);

            if ((strlen(pnt) > 2) && (!strcasecmp(pnt + strlen(pnt) - 3, ".gz"))) {
                pnt[strlen(pnt) - 3] = 0x00;
            } else if ((strlen(pnt) > 3) && (!strcasecmp(pnt + strlen(pnt) - 4, ".zip"))) {
                pnt[strlen(pnt) - 4] = 0x00;
            }

            pnt2 = pnt + strlen(pnt);
            if (pnt != pnt2) {
                do {
                    if (*pnt2 == '.') {
                        *pnt2 = 0x00;
                        break;
                    }
                } while (pnt2-- != pnt);
            }

            wname = malloc_2(strlen(pnt) + 6);
            strcpy(wname, pnt);
            strcat(wname, ".gtkw");
        }

        if (((strlen(wname) > 2) && (!strcasecmp(wname + strlen(wname) - 3, ".gz"))) ||
            ((strlen(wname) > 3) && (!strcasecmp(wname + strlen(wname) - 4, ".zip")))) {
            int dlen;
            dlen = strlen(WAVE_DECOMPRESSOR);
            str = g_alloca(strlen(wname) + dlen + 1);
            strcpy(str, WAVE_DECOMPRESSOR);
            strcpy(str + dlen, wname);
            wave = popen(str, "r");
            wave_is_compressed = ~0;
        } else {
            wave = fopen(wname, "rb");
            wave_is_compressed = 0;

            GLOBALS->filesel_writesave =
                malloc_2(strlen(wname) + 1); /* don't handle compressed files */
            strcpy(GLOBALS->filesel_writesave, wname);
        }

        if (!wave) {
            fprintf(stderr, "** WARNING: Error opening save file '%s', skipping.\n", wname);
        } else {
            char *iline;
            int s_ctx_iter;

            WAVE_STRACE_ITERATOR(s_ctx_iter)
            {
                GLOBALS->strace_ctx =
                    &GLOBALS->strace_windows[GLOBALS->strace_current_window = s_ctx_iter];
                GLOBALS->strace_ctx->shadow_encountered_parsewavline = 0;
            }

            if (GLOBALS->is_lx2) {
                while ((iline = fgetmalloc(wave))) {
                    parsewavline_lx2(iline, NULL, 0);
                    free_2(iline);
                }

                lx2_import_masked();

                if (wave_is_compressed) {
                    pclose(wave);
                    wave = popen(str, "r");
                } else {
                    fclose(wave);
                    wave = fopen(wname, "rb");
                }

                if (!wave) {
                    fprintf(stderr, "** WARNING: Error opening save file '%s', skipping.\n", wname);
                    EnsureGroupsMatch();
                    goto savefile_bail;
                }
            }

            read_save_helper_relative_init(wname);
            GLOBALS->default_flags = TR_RJUSTIFY;
            GLOBALS->default_fpshift = 0;
            GLOBALS->shift_timebase_default_for_add = GW_TIME_CONSTANT(0);
            GLOBALS->strace_current_window = 0; /* in case there are shadow traces */
            GLOBALS->which_t_color = 0;
            while ((iline = fgetmalloc(wave))) {
                parsewavline(iline, NULL, 0);
                GLOBALS->strace_ctx->shadow_encountered_parsewavline |=
                    GLOBALS->strace_ctx->shadow_active;
                free_2(iline);
            }
            GLOBALS->which_t_color = 0;
            GLOBALS->default_flags = TR_RJUSTIFY;
            GLOBALS->default_fpshift = 0;
            GLOBALS->shift_timebase_default_for_add = GW_TIME_CONSTANT(0);

            if (wave_is_compressed)
                pclose(wave);
            else
                fclose(wave);

            EnsureGroupsMatch();

            WAVE_STRACE_ITERATOR(s_ctx_iter)
            {
                GLOBALS->strace_ctx =
                    &GLOBALS->strace_windows[GLOBALS->strace_current_window = s_ctx_iter];

                if (GLOBALS->strace_ctx->shadow_encountered_parsewavline) {
                    GLOBALS->strace_ctx->shadow_encountered_parsewavline = 0;

                    if (GLOBALS->strace_ctx->shadow_straces) {
                        GLOBALS->strace_ctx->shadow_active = 1;

                        swap_strace_contexts();
                        strace_maketimetrace(1);
                        swap_strace_contexts();

                        GLOBALS->strace_ctx->shadow_active = 0;
                    }
                }
            }
        }
    }

savefile_bail:
    GLOBALS->current_translate_file = 0;

    if (fast_exit) {
        printf("Exiting early because of --exit request.\n");
        exit(0);
    }

    if ((GLOBALS->loaded_file_type != MISSING_FILE) && (!GLOBALS->zoom_was_explicitly_set) &&
        ((GLOBALS->tims.last - GLOBALS->tims.first) <= 400))
        GLOBALS->do_initial_zoom_fit = 1; /* force zoom on small traces */

    calczoom(GLOBALS->tims.zoom);

    if (!mainwindow_already_built) {
        add_custom_css();
        if (GLOBALS->use_dark) {
            adw_style_manager_set_color_scheme(adw_style_manager_get_default(),
                                               ADW_COLOR_SCHEME_FORCE_DARK);
        }

        if (GLOBALS->disable_window_manager) {
            fprintf(stderr,
                    "GTKWAVE | -N/--nowm has no GTK4 equivalent; using a normal "
                    "decorated window.\n");
        }

        wave_main_window = adw_application_window_new(wave_application);
        GLOBALS->mainwindow = wave_main_window;

        wave_gtk_window_set_title(GTK_WINDOW(GLOBALS->mainwindow),
                                  GLOBALS->winname,
                                  GLOBALS->dumpfile_is_modified ? WAVE_SET_TITLE_MODIFIED
                                                                : WAVE_SET_TITLE_NONE,
                                  0);

        if ((GLOBALS->initial_window_width > 0) && (GLOBALS->initial_window_height > 0)) {
            gtk_window_set_default_size(GTK_WINDOW(GLOBALS->mainwindow),
                                        GLOBALS->initial_window_width,
                                        GLOBALS->initial_window_height);
        } else {
            gtk_window_set_default_size(GTK_WINDOW(GLOBALS->mainwindow),
                                        GLOBALS->initial_window_x,
                                        GLOBALS->initial_window_y);
        }

        wave_toolbar_view = adw_toolbar_view_new();
        adw_application_window_set_content(ADW_APPLICATION_WINDOW(wave_main_window),
                                           wave_toolbar_view);

        g_signal_connect(wave_main_window,
                         "close-request",
                         G_CALLBACK(main_window_close_request),
                         NULL);

        window_setup_dnd(wave_main_window);
    }

    if (!mainwindow_already_built) {
        /* Native libadwaita shell: AdwHeaderBar carries primary actions, title,
         * SST sidebar toggle, theme switch, and shortcuts; the menu bar and
         * compact waveform toolbar sit cleanly inside AdwToolbarView's top bar. */
        GtkWidget *top_bar = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        GtkWidget *header = adw_header_bar_new();
        GtkWidget *title_widget = adw_window_title_new(GLOBALS->winname, NULL);
        GtkWidget *open_button = gtk_button_new_from_icon_name("document-open-symbolic");
        GtkWidget *sst_toggle = gtk_toggle_button_new();
        GtkWidget *reload_button = gtk_button_new_from_icon_name("view-refresh-symbolic");
        GtkWidget *theme_button = gtk_button_new_from_icon_name("weather-clear-night-symbolic");
        GtkWidget *shortcuts_button =
            gtk_button_new_from_icon_name("preferences-desktop-keyboard-shortcuts-symbolic");

        adw_header_bar_set_title_widget(ADW_HEADER_BAR(header), title_widget);
        g_object_set_data(G_OBJECT(wave_main_window), "wave-window-title", title_widget);

        wave_gtk_window_set_title(GTK_WINDOW(GLOBALS->mainwindow),
                                  GLOBALS->winname,
                                  GLOBALS->dumpfile_is_modified ? WAVE_SET_TITLE_MODIFIED
                                                                : WAVE_SET_TITLE_NONE,
                                  0);

        gtk_widget_add_css_class(open_button, "flat");
        gtk_widget_set_tooltip_text(open_button, "Open Waveform (Ctrl+T)");
        gtk_accessible_update_property(GTK_ACCESSIBLE(open_button),
                                       GTK_ACCESSIBLE_PROPERTY_LABEL,
                                       "Open Waveform",
                                       -1);
        g_signal_connect(open_button, "clicked", G_CALLBACK(on_open_waveform_clicked), NULL);
        adw_header_bar_pack_start(ADW_HEADER_BAR(header), open_button);

        gtk_button_set_icon_name(GTK_BUTTON(sst_toggle), "sidebar-show-symbolic");
        gtk_widget_add_css_class(sst_toggle, "flat");
        gtk_widget_set_tooltip_text(sst_toggle, "Toggle Hierarchy Panel (SST)");
        gtk_accessible_update_property(GTK_ACCESSIBLE(sst_toggle),
                                       GTK_ACCESSIBLE_PROPERTY_LABEL,
                                       "Toggle Hierarchy Panel",
                                       -1);
        g_signal_connect(sst_toggle, "toggled", G_CALLBACK(on_sst_toggle_toggled), NULL);
        adw_header_bar_pack_start(ADW_HEADER_BAR(header), sst_toggle);
        wave_sst_toggle = sst_toggle;

        gtk_widget_add_css_class(shortcuts_button, "flat");
        gtk_widget_set_tooltip_text(shortcuts_button, "Keyboard Shortcuts");
        gtk_accessible_update_property(GTK_ACCESSIBLE(shortcuts_button),
                                       GTK_ACCESSIBLE_PROPERTY_LABEL,
                                       "Keyboard Shortcuts",
                                       -1);
        g_signal_connect(shortcuts_button, "clicked", G_CALLBACK(on_shortcuts_clicked), NULL);
        adw_header_bar_pack_end(ADW_HEADER_BAR(header), shortcuts_button);

        gtk_widget_add_css_class(theme_button, "flat");
        gtk_accessible_update_property(GTK_ACCESSIBLE(theme_button),
                                       GTK_ACCESSIBLE_PROPERTY_LABEL,
                                       "Toggle Color Scheme",
                                       -1);
        g_signal_connect(theme_button, "clicked", G_CALLBACK(on_theme_toggle_clicked), NULL);
        adw_header_bar_pack_end(ADW_HEADER_BAR(header), theme_button);
        wave_theme_button = theme_button;

        AdwStyleManager *sm = adw_style_manager_get_default();
        if (sm) {
            g_signal_connect_swapped(sm,
                                     "notify::dark",
                                     G_CALLBACK(wave_update_theme_button_icon),
                                     NULL);
        }

        gtk_widget_add_css_class(reload_button, "flat");
        gtk_widget_set_tooltip_text(reload_button, "Reload Waveform (Shift+Ctrl+R)");
        gtk_accessible_update_property(GTK_ACCESSIBLE(reload_button),
                                       GTK_ACCESSIBLE_PROPERTY_LABEL,
                                       "Reload Waveform",
                                       -1);
        g_signal_connect(reload_button, "clicked", G_CALLBACK(on_reload_clicked), NULL);
        adw_header_bar_pack_end(ADW_HEADER_BAR(header), reload_button);
        wave_reload_button = reload_button;

        gtk_box_append(GTK_BOX(top_bar), header);

        if (!GLOBALS->disable_menus) {
            menubar = alt_menu_top(GLOBALS->mainwindow);
            if (menubar) {
                gtk_widget_add_css_class(menubar, "gtkwave-menubar");
                gtk_widget_set_hexpand(menubar, TRUE);
                gtk_box_append(GTK_BOX(top_bar), menubar);
            }

#ifdef EXPERIMENTAL_PLUGIN_SUPPORT
            add_plugins_to_menu(top_bar);
#endif
        }

        GtkWidget *tb = build_toolbar();
        gtk_box_append(GTK_BOX(top_bar), tb);
        GLOBALS->missing_file_toolbar = tb;

        adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(wave_toolbar_view), top_bar);

        whole_table = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

    } /* of ...if(mainwindow_already_built) */

    load_all_fonts(); /* must be done before create_signalwindow() */
    GLOBALS->signalwindow = create_signalwindow();

    /* must be created after the signalwindow because it uses the signal_list vadjustment */
    GLOBALS->wavewindow = create_wavewindow();

    redraw_signals_and_waves();

    if (GLOBALS->do_resize_signals) {
        int os;

        if (GLOBALS->initial_signal_window_width > GLOBALS->max_signal_name_pixel_width) {
            os = GLOBALS->initial_signal_window_width;
        } else {
            os = GLOBALS->max_signal_name_pixel_width;
        }

        os = (os < 48) ? 48 : os;
        gtk_widget_set_size_request(GTK_WIDGET(GLOBALS->signalwindow), os + 30, -1);
    } else {
        if (GLOBALS->initial_signal_window_width) {
            int os;

            os = GLOBALS->initial_signal_window_width;
            os = (os < 48) ? 48 : os;
            gtk_widget_set_size_request(GTK_WIDGET(GLOBALS->signalwindow), os + 30, -1);
        }
    }

    if (GLOBALS->loaded_file_type != MISSING_FILE) {
        GLOBALS->toppanedwindow = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
        GLOBALS->sstpane = treeboxframe("SST");

        GLOBALS->expanderwindow = gtk_expander_new_with_mnemonic("_SST");
        gtk_expander_set_expanded(GTK_EXPANDER(GLOBALS->expanderwindow),
                                  (GLOBALS->sst_expanded == TRUE));
        gtk_expander_set_child(GTK_EXPANDER(GLOBALS->expanderwindow), GLOBALS->sstpane);
        g_signal_connect(GLOBALS->expanderwindow,
                         "notify::expanded",
                         G_CALLBACK(on_expander_expanded_notify),
                         NULL);
    }

    GLOBALS->panedwindow = panedwindow = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);

    /* GTK4 removed the child-packing properties: express the old
     * pack1(resize=0,shrink=0)/pack2(resize=1,shrink=0) semantics directly. */
#ifdef HAVE_PANED_PACK
    if (GLOBALS->paned_pack_semantics) {
        gtk_paned_set_start_child(GTK_PANED(panedwindow), GLOBALS->signalwindow);
        gtk_paned_set_resize_start_child(GTK_PANED(panedwindow), FALSE);
        gtk_paned_set_shrink_start_child(GTK_PANED(panedwindow), FALSE);
        gtk_paned_set_end_child(GTK_PANED(panedwindow), GLOBALS->wavewindow);
        gtk_paned_set_resize_end_child(GTK_PANED(panedwindow), TRUE);
        gtk_paned_set_shrink_end_child(GTK_PANED(panedwindow), FALSE);
    } else
#endif
    {
        gtk_paned_set_start_child(GTK_PANED(panedwindow), GLOBALS->signalwindow);
        gtk_paned_set_end_child(GTK_PANED(panedwindow), GLOBALS->wavewindow);
    }

    if (GLOBALS->panedwindow_size_cache) {
        gtk_paned_set_position(GTK_PANED(GLOBALS->panedwindow), GLOBALS->panedwindow_size_cache);
        GLOBALS->panedwindow_size_cache = 0;
    }

    if (GLOBALS->dnd_sigview) {
        dnd_setup(GLOBALS->dnd_sigview, FALSE);
    }

    if (GLOBALS->loaded_file_type != MISSING_FILE) {
        gtk_paned_set_start_child(GTK_PANED(GLOBALS->toppanedwindow), GLOBALS->expanderwindow);
        gtk_paned_set_resize_start_child(GTK_PANED(GLOBALS->toppanedwindow), FALSE);
        gtk_paned_set_shrink_start_child(GTK_PANED(GLOBALS->toppanedwindow), FALSE);
        gtk_paned_set_end_child(GTK_PANED(GLOBALS->toppanedwindow), panedwindow);
        gtk_paned_set_resize_end_child(GTK_PANED(GLOBALS->toppanedwindow), TRUE);
        gtk_paned_set_shrink_end_child(GTK_PANED(GLOBALS->toppanedwindow), FALSE);

        if (GLOBALS->toppanedwindow_size_cache) {
            gtk_paned_set_position(GTK_PANED(GLOBALS->toppanedwindow),
                                   GLOBALS->toppanedwindow_size_cache);
            GLOBALS->toppanedwindow_size_cache = 0;
        }
    }

    if (GLOBALS->treeopen_chain_head) {
        struct string_chain_t *t = GLOBALS->treeopen_chain_head;
        struct string_chain_t *t2;
        while (t) {
            if (GLOBALS->treestore_main) {
                force_open_tree_node(t->str, 0, NULL);
            }

            t2 = t->next;
            if (t->str)
                free_2(t->str);
            free_2(t);
            t = t2;
        }

        GLOBALS->treeopen_chain_head = GLOBALS->treeopen_chain_curr = NULL;
    }

    if (!mainwindow_already_built) {
        /* top_table is already the first child of whole_table. */
        if (!GLOBALS->do_resize_signals) {
            int dri;
            for (dri = 0; dri < 2; dri++) {
                GLOBALS->signalwindow_width_dirty = 1;
                redraw_signals_and_waves();
            }
        }
    }

    if (!GLOBALS->notebook) {
        GLOBALS->num_notebook_pages = 1;
        GLOBALS->this_context_page = 0;
        GLOBALS->contexts = calloc(1, sizeof(struct Global **));
        /* calloc is deliberate! */ /* scan-build */
        *GLOBALS->contexts = calloc(1, sizeof(struct Global *));
        /* calloc is deliberate! */ /* scan-build */
        (*GLOBALS->contexts)[0] = GLOBALS;

        GLOBALS->dead_context = calloc(1, sizeof(struct Global **));
        /* calloc is deliberate! */ /* scan-build */
        *GLOBALS->dead_context = calloc(1, sizeof(struct Global *));
        /* calloc is deliberate! */ /* scan-build */
        *(GLOBALS->dead_context)[0] = NULL;

        GLOBALS->notebook = gtk_notebook_new();
        gtk_notebook_set_tab_pos(GTK_NOTEBOOK(GLOBALS->notebook),
                                 GLOBALS->context_tabposition ? GTK_POS_LEFT : GTK_POS_TOP);

        gtk_notebook_set_show_tabs(GTK_NOTEBOOK(GLOBALS->notebook),
                                   0); /* hide for first time until next tabs */
        gtk_notebook_set_show_border(GTK_NOTEBOOK(GLOBALS->notebook),
                                     0); /* hide for first time until next tabs */
        g_signal_connect(GLOBALS->notebook, "switch-page", G_CALLBACK(switch_page), NULL);
    } else {
        unsigned int ix;

        GLOBALS->this_context_page = GLOBALS->num_notebook_pages;
        GLOBALS->num_notebook_pages++;
        GLOBALS->num_notebook_pages_cumulative++; /* this never decreases, acts as an incrementing
                                                     flipper id for side tabs */
        *GLOBALS->contexts =
            realloc(*GLOBALS->contexts, GLOBALS->num_notebook_pages * sizeof(struct Global *));
        /* realloc is deliberate! */ /* scan-build */
        (*GLOBALS->contexts)[GLOBALS->this_context_page] = GLOBALS;

        for (ix = 0; ix < GLOBALS->num_notebook_pages; ix++) {
            (*GLOBALS->contexts)[ix]->num_notebook_pages = GLOBALS->num_notebook_pages;
            (*GLOBALS->contexts)[ix]->num_notebook_pages_cumulative =
                GLOBALS->num_notebook_pages_cumulative;
            (*GLOBALS->contexts)[ix]->dead_context =
                (*GLOBALS->contexts)[0]
                    ->dead_context; /* mirroring this is OK as page 0 always has value! */
        }

        gtk_notebook_set_show_tabs(GTK_NOTEBOOK(GLOBALS->notebook), ~0); /* then appear */
        gtk_notebook_set_show_border(GTK_NOTEBOOK(GLOBALS->notebook), ~0); /* then appear */
        gtk_notebook_set_scrollable(GTK_NOTEBOOK(GLOBALS->notebook), ~0);
    }

    {
        GtkWidget *page_widget =
            GLOBALS->toppanedwindow ? GLOBALS->toppanedwindow : panedwindow;

        if ((GLOBALS->loaded_file_type == MISSING_FILE) && (!GLOBALS->toppanedwindow)) {
            /* Empty state: keep the normal paned hierarchy alive underneath
             * (other code assumes it exists) but cover it with an
             * AdwStatusPage until a dump is opened or dropped. */
            GtkWidget *overlay = gtk_overlay_new();
            GtkWidget *status = create_empty_state_page();

            gtk_widget_set_hexpand(status, TRUE);
            gtk_widget_set_vexpand(status, TRUE);
            gtk_overlay_set_child(GTK_OVERLAY(overlay), page_widget);
            gtk_overlay_add_overlay(GTK_OVERLAY(overlay), status);
            page_widget = overlay;
        }

        if (!GLOBALS->context_tabposition) {
            GtkWidget *tab_label = create_tab_label_widget(GLOBALS->loaded_file_name, page_widget);
            gtk_notebook_append_page(GTK_NOTEBOOK(GLOBALS->notebook), page_widget, tab_label);
            gtk_notebook_set_tab_reorderable(GTK_NOTEBOOK(GLOBALS->notebook), page_widget, TRUE);
        } else {
            char buf[40];

            sprintf(buf, "%d", GLOBALS->num_notebook_pages_cumulative);

            gtk_notebook_append_page(GTK_NOTEBOOK(GLOBALS->notebook),
                                     page_widget,
                                     gtk_label_new(buf));
        }
    }

    if (mainwindow_already_built) {
        gtk_notebook_set_current_page(GTK_NOTEBOOK(GLOBALS->notebook), GLOBALS->this_context_page);
        wave_sync_header_actions();
        return (0);
    }

    gtk_widget_set_hexpand(GLOBALS->notebook, TRUE);
    gtk_widget_set_vexpand(GLOBALS->notebook, TRUE);
    gtk_box_append(GTK_BOX(whole_table), GLOBALS->notebook);

    gtk_widget_set_hexpand(whole_table, TRUE);
    gtk_widget_set_vexpand(whole_table, TRUE);

    wave_toast_overlay = adw_toast_overlay_new();
    adw_toast_overlay_set_child(ADW_TOAST_OVERLAY(wave_toast_overlay), whole_table);
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(wave_toolbar_view), wave_toast_overlay);
    wave_sync_header_actions();

    GwMarker *primary_marker = gw_project_get_primary_marker(GLOBALS->project);
    if (gw_marker_is_enabled(primary_marker)) {
        if (gw_marker_get_position(primary_marker) < GLOBALS->tims.first) {
            gw_marker_set_position(primary_marker, GLOBALS->tims.first);
        }
    }
    update_time_box();

    set_window_xypos(GLOBALS->initial_window_xpos, GLOBALS->initial_window_ypos);
    GLOBALS->xy_ignore_main_c_1 = 1;

    if (wave_main_window) {
        gtk_window_present(GTK_WINDOW(wave_main_window));
    }

    if (GLOBALS->logfile) {
        struct logfile_chain *lprev;
        char buf[50];
        int which = 1;
        while (GLOBALS->logfile) {
            sprintf(buf, "Logfile viewer [%d]", which++);
            logbox(buf, 480, GLOBALS->logfile->name);
            lprev = GLOBALS->logfile;
            GLOBALS->logfile = GLOBALS->logfile->next;
            free_2(lprev->name);
            free_2(lprev);
        }
    }

    activate_stems_reader(GLOBALS->stems_name);

    gtk_events_pending_gtk_main_iteration();

    if (1) /* here in order to calculate window manager delta if present... window is completely
              rendered by here */
    {
        int dummy_x, dummy_y;
        get_window_xypos(&dummy_x, &dummy_y);
    }

    init_busy();

#if defined(WAVE_HAVE_GCONF) || defined(WAVE_HAVE_GSETTINGS)
    if (GLOBALS->loaded_file_type != MISSING_FILE) {
        if (!chdir_cache) {
            wave_gconf_client_set_string("/current/pwd", getenv("PWD"));
        }
        wave_gconf_client_set_string("/current/dumpfile",
                                     GLOBALS->optimize_vcd ? GLOBALS->unoptimized_vcd_file_name
                                                           : GLOBALS->loaded_file_name);
        wave_gconf_client_set_string("/current/optimized_vcd", GLOBALS->optimize_vcd ? "1" : "0");
        wave_gconf_client_set_string("/current/savefile", GLOBALS->filesel_writesave);
    }
#endif

    if (GLOBALS->dual_attach_id_main_c_1) {
        fprintf(stderr,
                "GTKWAVE | Attaching %08X as dual head session %d\n",
                GLOBALS->dual_attach_id_main_c_1,
                GLOBALS->dual_id);

#ifdef __MINGW32__
        {
            HANDLE hMapFile;
            char mapName[257];

            sprintf(mapName, "twinwave%d", GLOBALS->dual_attach_id_main_c_1);
            hMapFile = OpenFileMapping(FILE_MAP_ALL_ACCESS, FALSE, mapName);
            if (hMapFile == NULL) {
                fprintf(stderr,
                        "Could not attach shared memory map name '%s', exiting.\n",
                        mapName);
                exit(255);
            }
            GLOBALS->dual_ctx = MapViewOfFile(hMapFile,
                                              FILE_MAP_ALL_ACCESS,
                                              0,
                                              0,
                                              2 * sizeof(struct gtkwave_dual_ipc_t));
            if (GLOBALS->dual_ctx == NULL) {
                fprintf(stderr, "Could not map view of file '%s', exiting.\n", mapName);
                exit(255);
            }
        }
#else
        GLOBALS->dual_ctx = shmat(GLOBALS->dual_attach_id_main_c_1, NULL, 0);
#endif
        if (GLOBALS->dual_ctx != (void *)-1) {
            if (memcmp(GLOBALS->dual_ctx[GLOBALS->dual_id].matchword, DUAL_MATCHWORD, 4)) {
                fprintf(stderr, "Not a valid shared memory ID for dual head operation, exiting.\n");
                exit(255);
            }

            GLOBALS->dual_ctx[GLOBALS->dual_id].viewer_is_initialized = 1;
            for (;;) {
                GtkAdjustment *hadj;
                GwTime pageinc, gt;
#ifndef __MINGW32__
                struct timeval tv;
#endif
                if (GLOBALS->dual_ctx[1 - GLOBALS->dual_id].use_new_times) {
                    GLOBALS->dual_race_lock = 1;

                    gt = GLOBALS->dual_ctx[GLOBALS->dual_id].left_margin_time =
                        GLOBALS->dual_ctx[1 - GLOBALS->dual_id].left_margin_time;

                    GLOBALS->dual_ctx[GLOBALS->dual_id].marker =
                        GLOBALS->dual_ctx[1 - GLOBALS->dual_id].marker;
                    GLOBALS->dual_ctx[GLOBALS->dual_id].baseline =
                        GLOBALS->dual_ctx[1 - GLOBALS->dual_id].baseline;
                    GLOBALS->dual_ctx[GLOBALS->dual_id].zoom =
                        GLOBALS->dual_ctx[1 - GLOBALS->dual_id].zoom;
                    GLOBALS->dual_ctx[1 - GLOBALS->dual_id].use_new_times = 0;
                    GLOBALS->dual_ctx[GLOBALS->dual_id].use_new_times = 0;

                    GwMarker *baseline_marker = gw_project_get_baseline_marker(GLOBALS->project);

                    // TODO: don't use sentinel value
                    if (GLOBALS->dual_ctx[GLOBALS->dual_id].baseline !=
                        (gw_marker_is_enabled(baseline_marker)
                             ? gw_marker_get_position(baseline_marker)
                             : -1)) {
                        if (gw_marker_is_enabled(primary_marker) &&
                            (GLOBALS->dual_ctx[GLOBALS->dual_id].marker == -1)) {
                            GwTrace *t;

                            for (t = GLOBALS->traces.first; t; t = t->t_next) {
                                if (t->asciivalue) {
                                    free_2(t->asciivalue);
                                    t->asciivalue = NULL;
                                }
                            }

                            for (t = GLOBALS->traces.buffer; t; t = t->t_next) {
                                if (t->asciivalue) {
                                    free_2(t->asciivalue);
                                    t->asciivalue = NULL;
                                }
                            }
                        }

                        // TODO: don't use sentinel values for disabled markers
                        gw_marker_set_position(primary_marker,
                                               GLOBALS->dual_ctx[GLOBALS->dual_id].marker);
                        gw_marker_set_enabled(primary_marker,
                                              GLOBALS->dual_ctx[GLOBALS->dual_id].marker >= 0);
                        gw_marker_set_position(baseline_marker,
                                               GLOBALS->dual_ctx[GLOBALS->dual_id].baseline);
                        gw_marker_set_enabled(baseline_marker,
                                              GLOBALS->dual_ctx[GLOBALS->dual_id].baseline >= 0);

                        update_time_box();
                        GLOBALS->signalwindow_width_dirty = 1;
                        button_press_release_common();
                    } else if (GLOBALS->dual_ctx[GLOBALS->dual_id].marker !=
                               (gw_marker_is_enabled(primary_marker)
                                    ? gw_marker_get_position(primary_marker)
                                    : -1)) {
                        if (gw_marker_is_enabled(primary_marker) &&
                            (GLOBALS->dual_ctx[GLOBALS->dual_id].marker == -1)) {
                            GwTrace *t;

                            for (t = GLOBALS->traces.first; t; t = t->t_next) {
                                if (t->asciivalue) {
                                    free_2(t->asciivalue);
                                    t->asciivalue = NULL;
                                }
                            }

                            for (t = GLOBALS->traces.buffer; t; t = t->t_next) {
                                if (t->asciivalue) {
                                    free_2(t->asciivalue);
                                    t->asciivalue = NULL;
                                }
                            }
                        }

                        // TODO: don't use sentinel values for disabled markers
                        gw_marker_set_position(primary_marker,
                                               GLOBALS->dual_ctx[GLOBALS->dual_id].marker);
                        gw_marker_set_enabled(primary_marker,
                                              GLOBALS->dual_ctx[GLOBALS->dual_id].marker >= 0);

                        update_time_box();
                        GLOBALS->signalwindow_width_dirty = 1;
                        button_press_release_common();
                    }

                    GLOBALS->tims.prevzoom = GLOBALS->tims.zoom;
                    GLOBALS->tims.zoom = GLOBALS->dual_ctx[GLOBALS->dual_id].zoom;

                    if (gt < GLOBALS->tims.first)
                        gt = GLOBALS->tims.first;
                    else if (gt > GLOBALS->tims.last)
                        gt = GLOBALS->tims.last;

                    hadj = GTK_ADJUSTMENT(GLOBALS->wave_hslider);
                    gtk_adjustment_set_value(hadj, gt);

                    pageinc = (GwTime)(((gdouble)GLOBALS->wavewidth) * GLOBALS->nspx);
                    if (gt < (GLOBALS->tims.last - pageinc + 1))
                        GLOBALS->tims.timecache = gt;
                    else {
                        GLOBALS->tims.timecache = GLOBALS->tims.last - pageinc + 1;
                        if (GLOBALS->tims.timecache < GLOBALS->tims.first)
                            GLOBALS->tims.timecache = GLOBALS->tims.first;
                    }

                    time_update();
                }

                while (g_main_context_iteration(NULL, FALSE)) {
                    /* drain pending events for the dual-head IPC loop */
                }

                GLOBALS->dual_race_lock = 0;

#ifdef __MINGW32__
                Sleep(1000 / 25);
#else
                tv.tv_sec = 0;
                tv.tv_usec = 1000000 / 25;
                select(0, NULL, NULL, NULL, &tv);
#endif
            }
        } else {
            fprintf(stderr,
                    "Could not attach to %08X, exiting.\n",
                    GLOBALS->dual_attach_id_main_c_1);
            exit(255);
        }
    } else {
        if (wave_application) {
            g_application_run(G_APPLICATION(wave_application), 0, NULL);
        }
    }

    wcp_gtkwave_shutdown();

#ifdef MAC_INTEGRATION
    exit(0); /* gtk_target_list_find crashes in OSX/Quartz is return instead of exit */
#else
    return (0);
#endif
}

void get_window_size(int *x, int *y)
{
    GtkWidget *window = GLOBALS->mainwindow;
    int width = 0, height = 0;

    if (!x || !y) {
        return;
    }

    if (window) {
        width = gtk_widget_get_width(window);
        height = gtk_widget_get_height(window);
        if ((width <= 0) || (height <= 0)) {
            gtk_window_get_default_size(GTK_WINDOW(window), &width, &height);
        }
    }

    *x = width;
    *y = height;
}

void set_window_size(int x, int y)
{
    if (GLOBALS->block_xy_update) {
        return;
    }

    if (GLOBALS->mainwindow == NULL) {
        GLOBALS->initial_window_width = x;
        GLOBALS->initial_window_height = y;
    } else {
        /* GTK4 has no gtk_window_resize(); default size is the supported
         * way to express the initial geometry. */
        gtk_window_set_default_size(GTK_WINDOW(GLOBALS->mainwindow), x, y);
    }
}

void get_window_xypos(int *root_x, int *root_y)
{
    if (!root_x || !root_y) {
        return;
    }

    *root_x = 0;
    *root_y = 0;

    if (!GLOBALS->mainwindow)
        return;

    /* GTK4 deliberately hides toplevel coordinates (and Wayland forbids
     * positioning them).  Report a stable origin so the delta bookkeeping
     * around save-file positions stays well defined. */
    if (!GLOBALS->initial_window_get_valid) {
        if (gtk_widget_get_mapped(GLOBALS->mainwindow)) {
            GLOBALS->initial_window_get_valid = 1;
            GLOBALS->initial_window_xpos_get = *root_x;
            GLOBALS->initial_window_ypos_get = *root_y;

            GLOBALS->xpos_delta =
                GLOBALS->initial_window_xpos_set - GLOBALS->initial_window_xpos_get;
            GLOBALS->ypos_delta =
                GLOBALS->initial_window_ypos_set - GLOBALS->initial_window_ypos_get;
        }
    }
}

void set_window_xypos(int root_x, int root_y)
{
    if (GLOBALS->xy_ignore_main_c_1)
        return;

    GLOBALS->initial_window_xpos = root_x;
    GLOBALS->initial_window_ypos = root_y;

    if (!GLOBALS->mainwindow)
        return;

    if ((GLOBALS->initial_window_xpos >= 0) || (GLOBALS->initial_window_ypos >= 0)) {
        if (GLOBALS->initial_window_xpos < 0) {
            GLOBALS->initial_window_xpos = 0;
        }
        if (GLOBALS->initial_window_ypos < 0) {
            GLOBALS->initial_window_ypos = 0;
        }

        /* GTK4 removed gtk_window_move(); on Wayland positioning is not
         * permitted at all.  Keep the requested coordinates for the save
         * file but let the compositor place the window. */

        if (!GLOBALS->initial_window_set_valid) {
            GLOBALS->initial_window_set_valid = 1;
            GLOBALS->initial_window_xpos_set = GLOBALS->initial_window_xpos;
            GLOBALS->initial_window_ypos_set = GLOBALS->initial_window_ypos;
        }
    }
}

/*
 * bring up stems browser
 */
int stems_are_active(void)
{
#ifdef __MINGW32__
    if (GLOBALS->anno_ctx && GLOBALS->anno_ctx->browser_process) {
        /* nothing */
        return (1);
    }
#else
    if (GLOBALS->anno_ctx && GLOBALS->anno_ctx->browser_process) {
        int mystat = 0;
        pid_t pid = waitpid(GLOBALS->anno_ctx->browser_process, &mystat, WNOHANG);
        if (!pid) {
            status_text("Stems reader already active.\n");
            return (1);
        } else {
            shmdt((void *)GLOBALS->anno_ctx);
            GLOBALS->anno_ctx = NULL;
        }
    }
#endif
    return (0);
}

void activate_stems_reader(char *stems_name)
{
#ifdef __CYGWIN__
    /* ajb : ok static as this is a one-time warning message... */
    static int cyg_called = 0;
#endif

    if (!stems_name)
        return;

#ifdef __CYGWIN__
    if (GLOBALS->stems_type != WAVE_ANNO_NONE) {
        if (!cyg_called) {
            char *cygserver_env = getenv("CYGWIN");
            gboolean found = cygserver_env && (strstr(cygserver_env, "server") != NULL);

            if (!found) {
                fprintf(stderr,
                        "GTKWAVE | "
                        "=================================================================\n");
                fprintf(stderr, "GTKWAVE | If the viewer crashes with a Bad system call error,\n");
                fprintf(stderr, "GTKWAVE | make sure that Cygserver is enabled.\n");
                fprintf(stderr,
                        "GTKWAVE | The Cygserver services are used by Cygwin applications only\n");
                fprintf(stderr,
                        "GTKWAVE | if you set the environment variable CYGWIN to contain the\n");
                fprintf(stderr,
                        "GTKWAVE | string \"server\". You must do this before starting this "
                        "program.\n");
                fprintf(stderr, "GTKWAVE |\n");
                fprintf(stderr,
                        "GTKWAVE | If this still does not work, you may have to enable the "
                        "cygserver\n");
                fprintf(stderr,
                        "GTKWAVE | by entering \"cygserver-config\" and answering \"yes\" followed "
                        "by\n");
                fprintf(stderr, "GTKWAVE | \"net start cygserver\".\n");
                fprintf(stderr,
                        "GTKWAVE | "
                        "=================================================================\n");
            }
            cyg_called = 1;
        }
    }
#endif

    if (GLOBALS->stems_type != WAVE_ANNO_NONE) {
#ifdef __MINGW32__
        int shmid = getpid();
        char mapName[257];
        HANDLE hMapFile;
        STARTUPINFO si;
        PROCESS_INFORMATION pi;
        BOOL rc;

        memset(&si, 0, sizeof(STARTUPINFO));
        memset(&pi, 0, sizeof(PROCESS_INFORMATION));
        si.cb = sizeof(si);

        sprintf(mapName, "rtlbrowse%d", shmid);
        hMapFile = CreateFileMapping(INVALID_HANDLE_VALUE,
                                     NULL,
                                     PAGE_READWRITE,
                                     0,
                                     sizeof(struct gtkwave_annotate_ipc_t),
                                     mapName);
        if (hMapFile != NULL) {
            GLOBALS->anno_ctx = MapViewOfFile(hMapFile,
                                              FILE_MAP_ALL_ACCESS,
                                              0,
                                              0,
                                              sizeof(struct gtkwave_annotate_ipc_t));
            if (GLOBALS->anno_ctx) {
                char mylist[257];

                sprintf(mylist, "rtlbrowse.exe --ipc %x", shmid);

                memset(GLOBALS->anno_ctx, 0, sizeof(struct gtkwave_annotate_ipc_t));

                memcpy(GLOBALS->anno_ctx->matchword, WAVE_MATCHWORD, 4);
                GLOBALS->anno_ctx->aet_type = GLOBALS->stems_type;
                strcpy(GLOBALS->anno_ctx->aet_name, GLOBALS->aet_name);
                strcpy(GLOBALS->anno_ctx->stems_name, stems_name);

                update_time_box();

                rc = CreateProcess(NULL, mylist, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi);

                if (!rc) {
                    UnmapViewOfFile(GLOBALS->anno_ctx);
                    CloseHandle(hMapFile);
                    GLOBALS->anno_ctx = NULL;
                    GLOBALS->stems_type = WAVE_ANNO_NONE;
                } else {
                    GLOBALS->anno_ctx->browser_process = pi.hProcess;
                }
            } else {
                CloseHandle(hMapFile);
                GLOBALS->stems_type = WAVE_ANNO_NONE;
            }
        }
#else
        int shmid = shmget(0, sizeof(struct gtkwave_annotate_ipc_t), IPC_CREAT | 0600);
        if (shmid >= 0) {
            struct shmid_ds ds;

            struct gtkwave_annotate_ipc_t *anno_ctx = shmat(shmid, NULL, 0);
            if (anno_ctx != (void *)-1) {
                pid_t pid;

                GLOBALS->anno_ctx = anno_ctx;

                memset(GLOBALS->anno_ctx, 0, sizeof(struct gtkwave_annotate_ipc_t));

                memcpy(GLOBALS->anno_ctx->matchword, WAVE_MATCHWORD, 4);
                GLOBALS->anno_ctx->aet_type = GLOBALS->stems_type;
                strcpy(GLOBALS->anno_ctx->aet_name, GLOBALS->aet_name);
                strcpy(GLOBALS->anno_ctx->stems_name, stems_name);

                GLOBALS->anno_ctx->gtkwave_process = getpid();
                update_time_box();

#ifdef __linux__
                shmctl(shmid, IPC_RMID, &ds); /* mark for destroy */
#endif

                pid = fork();

                if (((int)pid) < 0) {
                    /* can't do anything about this */
                } else {
                    if (pid) /* parent==original server_pid */
                    {
#ifndef __CYGWIN__
                        static int kill_installed = 0;

                        if (!kill_installed) {
                            kill_installed = 1;
                            atexit(kill_stems_browser);
                        }
#endif
                        GLOBALS->anno_ctx->browser_process = pid;
#ifndef __linux__
                        sleep(2);
                        shmctl(shmid, IPC_RMID, &ds); /* mark for destroy */
#endif
                    } else {
                        char buf[64];
#ifdef MAC_INTEGRATION
                        const gchar *p = gtkosx_application_get_executable_path();
#endif
                        sprintf(buf, "%x", shmid);

#ifdef MAC_INTEGRATION
                        if (p && strstr(p, "Contents/")) {
                            const char *xec = "../Resources/bin/rtlbrowse";
                            char *res = strdup_2(p);
                            char *slsh = strrchr(res, '/');
                            if (slsh) {
                                *(slsh + 1) = 0;
                                res = realloc_2(res, strlen(res) + strlen(xec) + 1);
                                strcat(res, xec);
                                execlp(res, "rtlbrowse", buf, NULL);
                                fprintf(stderr, "GTKWAVE | Could not find '%s' in .app!\n", res);
                                free_2(res);
                            }
                        }
#endif
                        execlp("rtlbrowse", "rtlbrowse", "--ipc", buf, NULL);
                        fprintf(stderr,
                                "GTKWAVE | Could not find rtlbrowse executable, exiting!\n");
                        exit(255); /* control never gets here if successful */
                    }
                }
            } else {
                shmctl(shmid, IPC_RMID, &ds); /* actually destroy */
                GLOBALS->stems_type = WAVE_ANNO_NONE;
            }
        }
#endif
    } else {
        fprintf(stderr, "GTKWAVE | Unsupported dumpfile type for rtlbrowse.\n");
    }
}

#if !defined __MINGW32__
void optimize_vcd_file(void)
{
    if (!strcmp("-vcd", GLOBALS->unoptimized_vcd_file_name)) {
#ifdef __CYGWIN__
        char *buf = strdup_2("vcd2fst -- - vcd.fst");
        system(buf);
        free_2(buf);
        GLOBALS->loaded_file_name = strdup_2("vcd.fst");
        GLOBALS->is_optimized_stdin_vcd = 1;
#else
        pid_t pid;
        char *buf = malloc_2(strlen("vcd") + 4 + 1);
        sprintf(buf, "%s.fst", "vcd");
        pid = fork();
        if (((int)pid) < 0) {
            /* can't do anything about this */
        } else {
            if (pid) {
                int mystat;
                int rc = waitpid(pid, &mystat, 0);
                if (rc > 0) {
                    free_2(GLOBALS->loaded_file_name);
                    GLOBALS->loaded_file_name = buf;
                    GLOBALS->is_optimized_stdin_vcd = 1;
                }
            } else {
                execlp("vcd2fst", "vcd2fst", "--", "-", buf, NULL);
                exit(255);
            }
        }
#endif
    } else {
#ifdef __CYGWIN__
        char *buf = malloc_2(9 + (strlen(GLOBALS->unoptimized_vcd_file_name) + 1) +
                             (strlen(GLOBALS->unoptimized_vcd_file_name) + 4 + 1));
        sprintf(buf,
                "vcd2fst %s %s.fst",
                GLOBALS->unoptimized_vcd_file_name,
                GLOBALS->unoptimized_vcd_file_name);
        system(buf);
        free_2(buf);
        buf = malloc_2(strlen(GLOBALS->unoptimized_vcd_file_name) + 4 + 1);
        sprintf(buf, "%s.fst", GLOBALS->unoptimized_vcd_file_name);
        GLOBALS->loaded_file_name = buf;
#else
        pid_t pid;
        char *buf = malloc_2(strlen(GLOBALS->unoptimized_vcd_file_name) + 4 + 1);
        sprintf(buf, "%s.fst", GLOBALS->unoptimized_vcd_file_name);
        pid = fork();
        if (((int)pid) < 0) {
            /* can't do anything about this */
        } else {
            if (pid) {
                int mystat;
                int rc = waitpid(pid, &mystat, 0);
                if (rc > 0) {
                    free_2(GLOBALS->loaded_file_name);
                    GLOBALS->loaded_file_name = buf;
                }
            } else {
#ifdef MAC_INTEGRATION
                const gchar *p = gtkosx_application_get_executable_path();
                if (p && strstr(p, "Contents/")) {
                    const char *xec = "../Resources/bin/vcd2fst";
                    char *res = strdup_2(p);
                    char *slsh = strrchr(res, '/');
                    if (slsh) {
                        *(slsh + 1) = 0;
                        res = realloc_2(res, strlen(res) + strlen(xec) + 1);
                        strcat(res, xec);
                        execlp(res, "vcd2fst", GLOBALS->unoptimized_vcd_file_name, buf, NULL);
                        fprintf(stderr, "GTKWAVE | Could not find '%s' in .app!\n", res);
                        free_2(res);
                    }
                }
#endif
                execlp("vcd2fst", "vcd2fst", GLOBALS->unoptimized_vcd_file_name, buf, NULL);
                fprintf(stderr, "GTKWAVE | Could not find vcd2fst executable, exiting!\n");
                exit(255);
            }
        }
#endif
    }
}
#endif
