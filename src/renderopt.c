/*
 * Copyright (c) Tony Bybell 1999-2012
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#include "globals.h"
#include <config.h>
#include "currenttime.h"
#include "print.h"
#include "menu.h"
#include <errno.h>
#include <adwaita.h>

#ifdef WAVE_GTK_UNIX_PRINT
#include <gtk/gtkunixprint.h>
#endif

static const char *render_targets[] = {"PDF", "PS", "MIF", "UNIX"};

static const char *page_size[] = {"Letter (8.5\" x 11\")",
                                  "A4 (11.68\" x 8.26\")",
                                  "Legal (14\" x 8.5\")",
                                  "Letter Prop (6.57\" x 8.5\")",
                                  "A4 Prop (8.26\" x 5.84\")"};

static const char *render_type[] = {"Full", "Minimal"};

static gdouble px[] = {11.00, 11.68, 14.00, 8.50, 8.26};
static gdouble py[] = {8.50, 8.26, 8.50, 6.57, 5.84};

/*
 * GTK4 note: GtkComboBoxText is a deprecated GTK3 convenience widget.  The
 * drop-downs below use GtkDropDown + GtkStringList, which is the native GTK4
 * list-selection API (and also behaves correctly with touch and keyboard).
 */
static GtkWidget *dropdown_new(const char *const *items, guint n_items)
{
    GtkStringList *model = gtk_string_list_new(NULL);
    GtkWidget *dropdown;
    guint i;

    for (i = 0; i < n_items; i++) {
        gtk_string_list_append(model, items[i]);
    }

    /* gtk_drop_down_new() takes ownership of the model. */
    dropdown = gtk_drop_down_new(G_LIST_MODEL(model), NULL);

    return dropdown;
}

static int dropdown_selected(GtkWidget *dropdown)
{
    return (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(dropdown));
}

/*
 * button/menu/entry activations..
 */
static void render_clicked(GObject *object, GParamSpec *pspec, gpointer user_data)
{
    (void)pspec;
    (void)user_data;

    int which = dropdown_selected(GTK_WIDGET(object));
    int i;

    for (i = 0; i < 4; i++)
        GLOBALS->target_mutex_renderopt_c_1[i] = 0;

    if (which < 0 || which > 3) {
        which = 0;
    }

    GLOBALS->target_mutex_renderopt_c_1[which] = 1; /* mark our choice */

    DEBUG(printf("picked: %s\n", render_targets[which]));
}

static void pagesize_clicked(GObject *object, GParamSpec *pspec, gpointer user_data)
{
    (void)pspec;
    (void)user_data;

    int which = dropdown_selected(GTK_WIDGET(object));
    int i;

    for (i = 0; i < 5; i++)
        GLOBALS->page_mutex_renderopt_c_1[i] = 0;

    if (which < 0 || which > 4) {
        which = 0;
    }

    GLOBALS->page_size_type_renderopt_c_1 = which;
    GLOBALS->page_mutex_renderopt_c_1[GLOBALS->page_size_type_renderopt_c_1] =
        1; /* mark our choice */

    DEBUG(printf("picked: %s\n", page_size[GLOBALS->page_size_type_renderopt_c_1]));
}

static void rendertype_clicked(GObject *object, GParamSpec *pspec, gpointer user_data)
{
    (void)pspec;
    (void)user_data;

    int which = dropdown_selected(GTK_WIDGET(object));
    int i;

    for (i = 0; i < 3; i++)
        GLOBALS->render_mutex_renderopt_c_1[i] = 0;

    if (which < 0 || which > 1) {
        which = 0;
    }

    GLOBALS->render_mutex_renderopt_c_1[which] = 1; /* mark our choice */

    DEBUG(printf("picked: %s\n", render_type[which]));
}

static void ps_print_cleanup(GtkWidget *widget, gpointer data)
{
    (void)widget;
    (void)data;

    FILE *wave;

    if (GLOBALS->filesel_ok) {
        DEBUG(printf("PS Print Fini: %s\n", *GLOBALS->fileselbox_text));

        if (!(wave = fopen(*GLOBALS->fileselbox_text, "wb"))) {
            fprintf(stderr,
                    "Error opening PS output file '%s' for writing.\n",
                    *GLOBALS->fileselbox_text);
            perror("Why");
            errno = 0;
        } else {
            print_ps_image(wave,
                           px[GLOBALS->page_size_type_renderopt_c_1],
                           py[GLOBALS->page_size_type_renderopt_c_1]);
            fclose(wave);
        }
    }
}

static void pdf_print_cleanup(GtkWidget *widget, gpointer data)
{
    (void)widget;
    (void)data;

    FILE *wave;
    FILE *wave2;

    if (GLOBALS->filesel_ok) {
        DEBUG(printf("PDF Print Fini: %s\n", *GLOBALS->fileselbox_text));

        if (!(wave = fopen(*GLOBALS->fileselbox_text, "wb"))) {
            fprintf(stderr,
                    "Error opening PDF output file '%s' for writing.\n",
                    *GLOBALS->fileselbox_text);
            perror("Why");
            errno = 0;
        } else {
            int len = strlen(*GLOBALS->fileselbox_text);
            char *zname = malloc_2(len + 4);
            strcpy(zname, *GLOBALS->fileselbox_text);

#ifdef MAC_INTEGRATION
            if ((len > 4) && (!strcmp(".pdf", zname + len - 4))) {
                zname[len - 4] = 0;
                len -= 4;
            }
#endif
            strcpy(zname + len, ".ps");

            if (!(wave2 = fopen(zname, "wb"))) {
                fprintf(stderr, "Error opening PS output tempfile '%s' for writing.\n", zname);
                perror("Why");
                fclose(wave);
                unlink(*GLOBALS->fileselbox_text);
                errno = 0;
            } else {
#ifdef MAC_INTEGRATION
                const char *tool = "pstopdf";
#else
                const char *tool = "ps2pdf";
#endif
                char *argv[] = {(char *)tool, zname, *GLOBALS->fileselbox_text, NULL};
                int wait_status = 0;
                GError *spawn_err = NULL;

                print_ps_image(wave2,
                               px[GLOBALS->page_size_type_renderopt_c_1],
                               py[GLOBALS->page_size_type_renderopt_c_1]);
                fclose(wave2);
                fclose(wave);

                if (!g_spawn_sync(NULL,
                                  argv,
                                  NULL,
                                  G_SPAWN_SEARCH_PATH,
                                  NULL,
                                  NULL,
                                  NULL,
                                  NULL,
                                  &wait_status,
                                  &spawn_err) ||
                    !g_spawn_check_wait_status(wait_status, &spawn_err)) {
                    fprintf(stderr,
                            "GTKWAVE | ERROR: %s failed: %s\n",
                            tool,
                            spawn_err ? spawn_err->message : "unknown error");
                    g_clear_error(&spawn_err);
                    unlink(*GLOBALS->fileselbox_text);
                }
                unlink(zname);
            }

            free_2(zname);
        }
    }
}

static void mif_print_cleanup(GtkWidget *widget, gpointer data)
{
    (void)widget;
    (void)data;

    FILE *wave;

    if (GLOBALS->filesel_ok) {
        DEBUG(printf("MIF Print Fini: %s\n", *GLOBALS->fileselbox_text));

        if (!(wave = fopen(*GLOBALS->fileselbox_text, "wb"))) {
            fprintf(stderr,
                    "Error opening MIF output file '%s' for writing.\n",
                    *GLOBALS->fileselbox_text);
            perror("Why");
            errno = 0;
        } else {
            print_mif_image(wave,
                            px[GLOBALS->page_size_type_renderopt_c_1],
                            py[GLOBALS->page_size_type_renderopt_c_1]);
            fclose(wave);
        }
    }
}

#ifdef WAVE_GTK_UNIX_PRINT
static void wave_GtkPrintJobCompleteFunc(GtkPrintJob *print_job,
                                        gpointer user_data,
                                        const GError *error)
{
    (void)print_job;
    (void)error;

    if (user_data) {
        const char *ban = "Sent print job";
        char *buf = g_alloca(strlen(ban) + strlen(user_data) + 32);

        sprintf(buf, "%s '%s'", ban, (char *)user_data);
        status_text(buf);

        unlink(user_data);
    }
}

static void unix_print_response(GtkPrintUnixDialog *dialog, gint response, gpointer user_data)
{
    (void)user_data;

    if (response == GTK_RESPONSE_OK) {
        GtkPrinter *gp = gtk_print_unix_dialog_get_selected_printer(dialog);
        GtkPrintSettings *gprs = gtk_print_unix_dialog_get_settings(dialog);
        GtkPageSetup *gps = gtk_print_unix_dialog_get_page_setup(dialog);
        GtkPrintJob *gpj;

        if (gp == NULL) {
            status_text("No printer selected.");
            gtk_window_destroy(GTK_WINDOW(dialog));
            return;
        }

        gpj = gtk_print_job_new(GLOBALS->loaded_file_name ? GLOBALS->loaded_file_name
                                                          : "GTKWave",
                                gp,
                                gprs,
                                gps);
        gboolean job_stat;
        GError *job_error = NULL;
        FILE *wave;
        char *save_tmpfilename;
        int fd_dummy = -1;

        if (gtk_printer_accepts_ps(gp)) {
            save_tmpfilename = tmpnam_2(NULL, &fd_dummy);

            if (!(wave = fopen(save_tmpfilename, "r+b"))) {
                fprintf(stderr,
                        "Error opening PS output file '%s' for writing.\n",
                        save_tmpfilename);
                perror("Why");
                errno = 0;
            } else {
                if (GLOBALS->gp_tfn)
                    free_2(GLOBALS->gp_tfn);
                GLOBALS->gp_tfn = strdup_2(save_tmpfilename);

                print_ps_image(wave,
                               px[GLOBALS->page_size_type_renderopt_c_1],
                               py[GLOBALS->page_size_type_renderopt_c_1]);
                fflush(wave);
                fclose(wave);
                job_stat = gtk_print_job_set_source_file(gpj, GLOBALS->gp_tfn, &job_error);
                if (job_stat) {
                    gtk_print_job_send(gpj,
                                       (GtkPrintJobCompleteFunc)wave_GtkPrintJobCompleteFunc,
                                       GLOBALS->gp_tfn,
                                       NULL);
                    if (GLOBALS->gprs)
                        g_object_unref(GLOBALS->gprs);
                    if (GLOBALS->gps)
                        g_object_unref(GLOBALS->gps);
                    GLOBALS->gprs = gtk_print_settings_copy(gprs);
                    GLOBALS->gps = gtk_page_setup_copy(gps);
                } else {
                    fprintf(stderr,
                            "GTKWAVE | ERROR: could not attach PS source file: %s\n",
                            job_error ? job_error->message : "unknown error");
                    g_clear_error(&job_error);
                    g_object_unref(gpj);
                    unlink(GLOBALS->gp_tfn);
                }
            }

#if !defined __MINGW32__
            free_2(save_tmpfilename);
#endif
            if (fd_dummy >= 0)
                close(fd_dummy);
        } else {
            g_object_unref(gpj);
            status_text("gtk_printer_accepts_ps() == FALSE, cannot print.");
        }
    } else if (response == GTK_RESPONSE_APPLY) {
        status_text("Preview not available.");
    }

    gtk_window_destroy(GTK_WINDOW(dialog));
}
#endif

static void unix_print_cleanup(GtkWidget *widget, gpointer data)
{
    (void)widget;
    (void)data;

#ifdef WAVE_GTK_UNIX_PRINT
    GtkWidget *ropt =
        gtk_print_unix_dialog_new("GTK Print UNIX Options", GTK_WINDOW(GLOBALS->mainwindow));

    if (GLOBALS->gprs) {
        gtk_print_unix_dialog_set_settings(GTK_PRINT_UNIX_DIALOG(ropt), GLOBALS->gprs);
    }
    if (GLOBALS->gps) {
        gtk_print_unix_dialog_set_page_setup(GTK_PRINT_UNIX_DIALOG(ropt), GLOBALS->gps);
    }

    gtk_print_unix_dialog_set_manual_capabilities(GTK_PRINT_UNIX_DIALOG(ropt),
                                                  GTK_PRINT_CAPABILITY_GENERATE_PS |
                                                      GTK_PRINT_CAPABILITY_COPIES);

#ifdef MAC_INTEGRATION
    osx_menu_sensitivity(FALSE);
#endif

    /*
     * gtk_dialog_run() was removed in GTK4.  Drive the print dialog
     * asynchronously through its response signal instead of spinning a nested
     * main loop.
     */
    gtkwave_signal_connect(ropt,
                           "response",
                           G_CALLBACK(unix_print_response),
                           NULL);
    gtk_window_set_modal(GTK_WINDOW(ropt), TRUE);
    gtk_window_present(GTK_WINDOW(ropt));
#endif
}

static void ok_callback(void)
{
    GLOBALS->ps_fullpage = GLOBALS->render_mutex_renderopt_c_1[0];
    if (GLOBALS->target_mutex_renderopt_c_1[0]) {
        fileselbox("Print To PDF File",
                   &GLOBALS->filesel_print_pdf_renderopt_c_1,
                   G_CALLBACK(pdf_print_cleanup),
                   G_CALLBACK(NULL),
                   "*.pdf",
                   1);
    } else if (GLOBALS->target_mutex_renderopt_c_1[1]) {
        fileselbox("Print To PS File",
                   &GLOBALS->filesel_print_ps_renderopt_c_1,
                   G_CALLBACK(ps_print_cleanup),
                   G_CALLBACK(NULL),
                   "*.ps",
                   1);
    } else if (GLOBALS->target_mutex_renderopt_c_1[2]) {
        fileselbox("Print To MIF File",
                   &GLOBALS->filesel_print_mif_renderopt_c_1,
                   G_CALLBACK(mif_print_cleanup),
                   G_CALLBACK(NULL),
                   "*.fm",
                   1);
    } else {
        unix_print_cleanup(NULL, NULL);
    }
}

static void ok_clicked(GtkButton *button, gpointer user_data)
{
    (void)button;
    (void)user_data;

    ok_callback();
}

static void renderbox_dismiss(void)
{
    GLOBALS->is_active_renderopt_c_3 = 0;
    GLOBALS->window_renderopt_c_6 = NULL;
}

static gboolean renderbox_close_request(GtkWindow *window, gpointer user_data)
{
    (void)window;
    (void)user_data;

    renderbox_dismiss();
    return FALSE; /* let GTK destroy the window */
}

static void exit_clicked(GtkButton *button, gpointer user_data)
{
    (void)button;
    (void)user_data;

    GtkWindow *window = GTK_WINDOW(GLOBALS->window_renderopt_c_6);

    renderbox_dismiss();
    if (window != NULL) {
        gtk_window_destroy(window);
    }
}

static gboolean renderbox_key_pressed(GtkEventControllerKey *controller,
                                      guint keyval,
                                      guint keycode,
                                      GdkModifierType state,
                                      gpointer data)
{
    (void)controller;
    (void)keycode;
    (void)state;
    (void)data;

    if (keyval == GDK_KEY_Escape) {
        exit_clicked(NULL, NULL);
        return GDK_EVENT_STOP;
    }

    return GDK_EVENT_PROPAGATE;
}

static GtkWidget *renderbox_labeled_column(const char *label_text, GtkWidget *widget)
{
    GtkWidget *col = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    GtkWidget *label = gtk_label_new(label_text);
    gtk_label_set_xalign(GTK_LABEL(label), 0.0);
    gtk_widget_add_css_class(label, "dim-label");
    gtk_widget_add_css_class(label, "caption");
    gtk_box_append(GTK_BOX(col), label);
    gtk_box_append(GTK_BOX(col), widget);
    return col;
}

void renderbox(const char *title)
{
    GtkWidget *window, *vbox, *hbox, *small_hbox;
    GtkWidget *button1, *button2;
    int i;

    /* fix problem where ungrab doesn't occur if button pressed + simultaneous accelerator key
     * occurs */
    if (GLOBALS->in_button_press_wavewindow_c_1) {
        XXX_gdk_pointer_ungrab(GDK_CURRENT_TIME);
    }

    if (GLOBALS->wave_script_args) {
        char *s1 = NULL;
        char *s2 = NULL;
        char *s3 = NULL;

        while ((!s1) && (GLOBALS->wave_script_args->curr))
            s1 = wave_script_args_fgetmalloc_stripspaces(GLOBALS->wave_script_args);
        while ((!s2) && (GLOBALS->wave_script_args->curr))
            s2 = wave_script_args_fgetmalloc_stripspaces(GLOBALS->wave_script_args);
        while ((!s3) && (GLOBALS->wave_script_args->curr))
            s3 = wave_script_args_fgetmalloc_stripspaces(GLOBALS->wave_script_args);

        if (s1 && s2 && s3) {
            memset(GLOBALS->target_mutex_renderopt_c_1, 0, sizeof(GLOBALS->target_mutex_renderopt_c_1));
            GLOBALS->target_mutex_renderopt_c_1[0] = 1; /* PS */
#ifdef WAVE_GTK_UNIX_PRINT
            for (i = 0; i < 4; i++)
#else
            for (i = 0; i < 3; i++)
#endif
            {
                if (!strcmp(s1, render_targets[i])) {
                    fprintf(stderr, "GTKWAVE | Print using '%s'\n", render_targets[i]);
                    memset(GLOBALS->target_mutex_renderopt_c_1, 0, sizeof(GLOBALS->target_mutex_renderopt_c_1));
                    GLOBALS->target_mutex_renderopt_c_1[i] = 1;
                    break;
                }
            }

            memset(GLOBALS->page_mutex_renderopt_c_1, 0, sizeof(GLOBALS->page_mutex_renderopt_c_1));
            GLOBALS->page_mutex_renderopt_c_1[0] = 1; /* 8.5 x 11 */
            GLOBALS->page_size_type_renderopt_c_1 = 0;
            for (i = 0; i < 5; i++) {
                if (!strcmp(s2, page_size[i])) {
                    fprintf(stderr, "GTKWAVE | Print using '%s'\n", page_size[i]);
                    memset(GLOBALS->page_mutex_renderopt_c_1, 0, sizeof(GLOBALS->page_mutex_renderopt_c_1));
                    GLOBALS->page_mutex_renderopt_c_1[i] = 1;
                    GLOBALS->page_size_type_renderopt_c_1 = i;
                    break;
                }
            }

            memset(GLOBALS->render_mutex_renderopt_c_1, 0, sizeof(GLOBALS->render_mutex_renderopt_c_1));
            GLOBALS->render_mutex_renderopt_c_1[0] = 1; /* Full */
            for (i = 0; i < 2; i++) {
                if (!strcmp(s3, render_type[i])) {
                    fprintf(stderr, "GTKWAVE | Print using '%s'\n", render_type[i]);
                    memset(GLOBALS->render_mutex_renderopt_c_1, 0, sizeof(GLOBALS->render_mutex_renderopt_c_1));
                    GLOBALS->render_mutex_renderopt_c_1[i] = 1;
                    break;
                }
            }

            free_2(s1);
            free_2(s2);
            free_2(s3);
            ok_callback();
        } else {
            fprintf(stderr, "Missing script entries for renderbox, exiting.\n");
            exit(255);
        }

        return;
    }

    if (GLOBALS->is_active_renderopt_c_3) {
        if (GLOBALS->window_renderopt_c_6) {
            gtk_window_present(GTK_WINDOW(GLOBALS->window_renderopt_c_6));
        }
        return;
    }

    GLOBALS->is_active_renderopt_c_3 = 1;

    /* create a new AdwWindow */
    window = adw_window_new();
    GLOBALS->window_renderopt_c_6 = window;

    if (GLOBALS->disable_window_manager) {
        gtk_window_set_decorated(GTK_WINDOW(window), FALSE);
    }

    gtk_window_set_title(GTK_WINDOW(window), title);
    gtk_window_set_default_size(GTK_WINDOW(window), 460, -1);
    gtk_window_set_resizable(GTK_WINDOW(window), FALSE);
    gtk_window_set_destroy_with_parent(GTK_WINDOW(window), TRUE);

    if (GLOBALS->mainwindow != NULL && !GLOBALS->disable_window_manager) {
        gtk_window_set_transient_for(GTK_WINDOW(window), GTK_WINDOW(GLOBALS->mainwindow));
    }

    GtkEventController *key = gtk_event_controller_key_new();
    g_signal_connect(key, "key-pressed", G_CALLBACK(renderbox_key_pressed), NULL);
    gtk_widget_add_controller(window, key);

    gtkwave_signal_connect(window,
                           "close-request",
                           G_CALLBACK(renderbox_close_request),
                           NULL);

    GtkWidget *toolbar_view = adw_toolbar_view_new();
    GtkWidget *header = adw_header_bar_new();
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(toolbar_view), header);

    vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_widget_set_margin_top(vbox, 14);
    gtk_widget_set_margin_bottom(vbox, 16);
    gtk_widget_set_margin_start(vbox, 16);
    gtk_widget_set_margin_end(vbox, 16);

    small_hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_box_set_homogeneous(GTK_BOX(small_hbox), TRUE);

    GtkWidget *dropdown = dropdown_new(render_targets,
#ifdef WAVE_GTK_UNIX_PRINT
                                       4
#else
                                       3
#endif
    );

    for (i = 0; i < 4; i++) {
        GLOBALS->target_mutex_renderopt_c_1[i] = 0;
    }

    GLOBALS->target_mutex_renderopt_c_1[0] = 1; /* "ps" */
    gtk_drop_down_set_selected(GTK_DROP_DOWN(dropdown), 0);

    gtk_widget_set_hexpand(dropdown, TRUE);
    gtk_widget_set_tooltip_text(dropdown, "Output file format or print target");
    gtk_box_append(GTK_BOX(small_hbox), renderbox_labeled_column("Format", dropdown));
    gtkwave_signal_connect(dropdown,
                           "notify::selected",
                           G_CALLBACK(render_clicked),
                           NULL);

    dropdown = dropdown_new(page_size, 5);

    for (i = 0; i < 5; i++) {
        GLOBALS->page_mutex_renderopt_c_1[i] = 0;
    }

    GLOBALS->page_mutex_renderopt_c_1[0] = 1; /* "letter" */
    gtk_drop_down_set_selected(GTK_DROP_DOWN(dropdown), 0);

    gtk_widget_set_hexpand(dropdown, TRUE);
    gtk_widget_set_tooltip_text(dropdown, "Paper dimensions for rendered output");
    gtk_box_append(GTK_BOX(small_hbox), renderbox_labeled_column("Page Size", dropdown));
    gtkwave_signal_connect(dropdown,
                           "notify::selected",
                           G_CALLBACK(pagesize_clicked),
                           NULL);

    dropdown = dropdown_new(render_type, 2);

    for (i = 0; i < 2; i++) {
        GLOBALS->render_mutex_renderopt_c_1[i] = 0;
    }

    GLOBALS->render_mutex_renderopt_c_1[0] = 1; /* "full" */
    gtk_drop_down_set_selected(GTK_DROP_DOWN(dropdown), 0);

    gtk_widget_set_hexpand(dropdown, TRUE);
    gtk_widget_set_tooltip_text(dropdown, "Render full page width or minimal margins");
    gtk_box_append(GTK_BOX(small_hbox), renderbox_labeled_column("Page Mode", dropdown));
    gtkwave_signal_connect(dropdown,
                           "notify::selected",
                           G_CALLBACK(rendertype_clicked),
                           NULL);

    gtk_box_append(GTK_BOX(vbox), small_hbox);

    hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(hbox, GTK_ALIGN_END);
    gtk_widget_set_margin_top(hbox, 4);

    button2 = gtk_button_new_with_label("Close");
    gtkwave_signal_connect(button2, "clicked", G_CALLBACK(exit_clicked), NULL);
    gtk_box_append(GTK_BOX(hbox), button2);

    button1 = gtk_button_new_with_label("Select Output File");
    gtk_widget_add_css_class(button1, "suggested-action");
    gtkwave_signal_connect(button1, "clicked", G_CALLBACK(ok_clicked), NULL);
    gtk_widget_set_receives_default(button1, TRUE);
    gtk_box_append(GTK_BOX(hbox), button1);

    gtk_box_append(GTK_BOX(vbox), hbox);

    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(toolbar_view), vbox);
    adw_window_set_content(ADW_WINDOW(window), toolbar_view);

    gtk_window_set_default_widget(GTK_WINDOW(window), button1);
    gtk_window_present(GTK_WINDOW(window));
}
