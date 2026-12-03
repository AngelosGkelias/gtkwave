/*
 * Copyright (c) Tony Bybell 2006-2018.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#include <config.h>
#include <gtk/gtk.h>
#include <stdio.h>
#include <stdlib.h>

/*
 * GTK4 removed GtkPlug/GtkSocket (XEmbed) as well as the GTK3 main loop
 * helpers (gtk_main(), gtk_main_iteration(), gtk_events_pending()).
 * TwinWave therefore uses the separate-window mode that GTK3 already used
 * on platforms without embedding support (Wayland, Quartz, Windows).
 */
#if GTK_MAJOR_VERSION >= 4
#define TWINWAVE_GTK4 1
#endif

#ifdef __MINGW32__
#include <windows.h>
#undef MINGW_USE_XID
#else
#if !defined(TWINWAVE_GTK4) && GTK_CHECK_VERSION(3, 0, 0)
#include <gtk/gtkx.h>
#endif
#if !defined(TWINWAVE_GTK4) && GTK_CHECK_VERSION(3, 22, 26)
#if !defined(MAC_INTEGRATION) && defined(GDK_WINDOWING_X11)
#include <gdk/gdkx.h>
#endif
#if !defined(MAC_INTEGRATION) && defined(GDK_WINDOWING_WAYLAND)
#include <gdk/gdkwayland.h>
#endif
#endif
#endif

#include "wave_locale.h"

#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>

#include "debug.h"

/* GtkSocket embedding is X11/GTK3 only; GTK4 has no XEmbed support. */
#if !defined(__MINGW32__) && !defined(TWINWAVE_GTK4) && defined(__GTK_SOCKET_H__) && \
    defined(GDK_WINDOWING_X11)
#define TWINWAVE_HAVE_EMBEDDING 1
#endif

#ifdef TWINWAVE_HAVE_EMBEDDING
static int use_embedded = 1;
#else
static int use_embedded = 0;
#endif
#ifndef TWINWAVE_GTK4
static int twinwayland = 0;
static int is_x11_display = 0;
#else
static GtkWidget *status_label = NULL;
#endif

#ifdef TWINWAVE_HAVE_EMBEDDING
static int plug_removed(GtkWidget *widget, gpointer data)
{
    (void)widget;
    (void)data;

    static int cnt = 2;

    fprintf(stderr, "GtkPlug removed\n");
    cnt--;

    if (cnt == 0) {
        fprintf(stderr, "No GtkPlugs left, exiting.\n");
        exit(0);
    }

    return (FALSE); /* TRUE would keep xsocket open */
}
#endif

int quit_callback(GtkWidget *widget, gpointer data)
{
    (void)widget;

    fprintf(stderr, "%s\n", (char *)data);
    exit(0);

    return (FALSE);
}

static GtkWidget *twinwave_window_new(void)
{
#ifdef TWINWAVE_GTK4
    return gtk_window_new();
#else
    return gtk_window_new(GTK_WINDOW_TOPLEVEL);
#endif
}

/*
 * The launcher forks the viewer processes, so the window must only be
 * presented in the parent after the forks: a GTK4 toplevel presented before
 * fork() is never mapped by the surviving parent process.
 */
static void twinwave_show_main_window(GtkWidget *window)
{
#ifdef TWINWAVE_GTK4
    gtk_window_present(GTK_WINDOW(window));
#else
    gtk_widget_show(window);
#endif
}

static void twinwave_set_title(GtkWidget *window, const char *title)
{
    gtk_window_set_title(GTK_WINDOW(window), title);
#ifdef TWINWAVE_GTK4
    if (status_label) {
        gtk_label_set_text(GTK_LABEL(status_label), title);
    }
#endif
}

static void twinwave_pump_events(void)
{
#ifdef TWINWAVE_GTK4
    while (g_main_context_iteration(NULL, FALSE)) {
    }
#else
    while (gtk_events_pending())
        gtk_main_iteration();
#endif
}

static void twinwave_main_loop(void)
{
#ifdef TWINWAVE_GTK4
    GMainLoop *loop = g_main_loop_new(NULL, FALSE);

    if (loop) {
        g_main_loop_run(loop);
    }
#else
    gtk_main();
#endif
}

int main(int argc, char **argv)
{
    struct gtkwave_dual_ipc_t *dual_ctx;
    char buf[257], buf2[257];
    int shmid;
    GtkWidget *mainwindow;
    int i;
    int split_point = -1;
#ifdef __MINGW32__
    char mapName[65];
    HANDLE hMapFile;
#endif

#ifndef __MINGW32__
#ifdef TWINWAVE_HAVE_EMBEDDING
    GtkWidget *xsocket[2] = {NULL, NULL};
#endif
#ifndef TWINWAVE_GTK4
    GtkWidget *main_vbox, *vpan;
#endif
#endif

    WAVE_LOCALE_FIX

#ifdef TWINWAVE_GTK4
    if (!gtk_init_check()) {
#else
    if (!gtk_init_check(&argc, &argv)) {
#endif
        printf("Could not initialize GTK!  Is DISPLAY env var/xhost set?\n\n");
        exit(255);
    }

#ifdef __CYGWIN__
    fprintf(stderr, "TWINWAVE| If the viewer crashes with a Bad system call error,\n");
    fprintf(stderr, "TWINWAVE| make sure that Cygserver is enabled.\n");
#endif

    for (i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "+")) {
            split_point = i;
            break;
        }

        if (!strcmp(argv[i], "++")) {
            split_point = i;
            use_embedded = 0;
            break;
        }
    }

    if (split_point < 0) {
        printf("Usage:\n------\n%s arglist1 separator arglist2\n\n"
#ifdef TWINWAVE_HAVE_EMBEDDING
               "The '+' between argument lists splits and creates one window.\n"
               "The '++' between argument lists splits and creates two windows.\n"
#else
               "The '+' or '++' between argument lists splits and creates two windows.\n"
               "Single window operation is not available on this platform.\n"
#endif
               "\n",
               argv[0]);
        exit(255);
    }

    mainwindow = twinwave_window_new();
    gtk_window_set_title(GTK_WINDOW(mainwindow), "TwinWave Initializing");
#ifdef TWINWAVE_GTK4
    /*
     * No XEmbed in GTK4: the two GTKWave viewers are separate top-level
     * windows.  Keep this launcher visible only while they synchronize.
     */
    gtk_widget_set_size_request(GTK_WIDGET(mainwindow), 400, 32);
    status_label = gtk_label_new("TwinWave Initializing");
    gtk_window_set_child(GTK_WINDOW(mainwindow), status_label);
#else
#ifndef MAC_INTEGRATION
    gtk_widget_set_size_request(GTK_WIDGET(mainwindow), 820, 800);
#else
    gtk_widget_set_size_request(GTK_WIDGET(mainwindow),
                                400,
                                32); /* quartz doesn't retarget into mainwindow */
#endif
    gtk_widget_show(mainwindow);
#endif

    g_signal_connect(mainwindow, "destroy", G_CALLBACK(quit_callback), "WM destroy");

#ifndef __MINGW32__
#ifndef TWINWAVE_GTK4
#ifdef GDK_WINDOWING_X11
    {
        GdkDisplay *display = gdk_display_get_default();
        if (GDK_IS_X11_DISPLAY(display)) {
            is_x11_display = 1;
        }
    }
#endif
#ifdef GDK_WINDOWING_WAYLAND
    if (GDK_IS_WAYLAND_DISPLAY(gdk_display_get_default())) {
        twinwayland = 1;
        use_embedded = 0;
    }
#endif
#ifdef GDK_WINDOWING_X11
    if (!is_x11_display) {
        use_embedded = 0;
    }
#endif
#ifdef TWINWAVE_HAVE_EMBEDDING
    if (is_x11_display) {
        xsocket[0] = gtk_socket_new();
        xsocket[1] = gtk_socket_new();
        gtk_widget_show(xsocket[0]);
        gtk_widget_show(xsocket[1]);
    }

    if (is_x11_display)
        g_signal_connect(xsocket[0], "plug-removed", G_CALLBACK(plug_removed), NULL);
#endif

#if GTK_CHECK_VERSION(3, 0, 0)
    main_vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
    gtk_box_set_homogeneous(GTK_BOX(main_vbox), FALSE);
#else
    main_vbox = gtk_vbox_new(FALSE, 5);
#endif
    gtk_container_set_border_width(GTK_CONTAINER(main_vbox), 1);
    gtk_container_add(GTK_CONTAINER(mainwindow), main_vbox);
    gtk_widget_show(main_vbox);

#if GTK_CHECK_VERSION(3, 0, 0)
    vpan = gtk_paned_new(GTK_ORIENTATION_VERTICAL);
#else
    vpan = gtk_vpaned_new();
#endif
    gtk_widget_show(vpan);
    gtk_box_pack_start(GTK_BOX(main_vbox), vpan, TRUE, TRUE, 1);

#ifdef TWINWAVE_HAVE_EMBEDDING
    if (is_x11_display) {
        gtk_paned_pack1(GTK_PANED(vpan), xsocket[0], TRUE, FALSE);
        g_signal_connect(xsocket[1], "plug-removed", G_CALLBACK(plug_removed), NULL);
        gtk_paned_pack2(GTK_PANED(vpan), xsocket[1], TRUE, FALSE);
    }
#endif
#endif /* !TWINWAVE_GTK4 */
#endif

#ifdef __MINGW32__
    shmid = getpid();
    sprintf(mapName, "twinwave%d", shmid);
    hMapFile = CreateFileMapping(INVALID_HANDLE_VALUE,
                                 NULL,
                                 PAGE_READWRITE,
                                 0,
                                 2 * sizeof(struct gtkwave_dual_ipc_t),
                                 mapName);
    if (hMapFile != NULL) {
        dual_ctx = MapViewOfFile(hMapFile,
                                 FILE_MAP_ALL_ACCESS,
                                 0,
                                 0,
                                 2 * sizeof(struct gtkwave_dual_ipc_t));

        if (dual_ctx) {
            memset(dual_ctx, 0, 2 * sizeof(struct gtkwave_dual_ipc_t));
            memcpy(&dual_ctx[0].matchword, DUAL_MATCHWORD, 4);
            memcpy(&dual_ctx[1].matchword, DUAL_MATCHWORD, 4);

            /* child 0 */
            {
                int idx;
                int n_items = split_point + 5;
                int slen;
                char **arglist = calloc(n_items, sizeof(char *));
                char *mylist;
                STARTUPINFO si;
                PROCESS_INFORMATION pi;
                BOOL rc;

                memset(&si, 0, sizeof(STARTUPINFO));
                memset(&pi, 0, sizeof(PROCESS_INFORMATION));

                sprintf(buf, "0+%08X", shmid);
#if defined(MINGW_USE_XID) && defined(__GTK_SOCKET_H__) && defined(GDK_WINDOWING_X11)
                sprintf(buf2, "%x", gtk_socket_get_id(GTK_SOCKET(xsocket[0])));
#else
                sprintf(buf2, "%x", 0);
#endif

                arglist[0] = "gtkwave.exe";
                arglist[1] = "-D";
                arglist[2] = buf;
                arglist[3] = "-X";
                arglist[4] = buf2;

                for (i = 1; i < split_point; i++) {
                    arglist[i + 4] = argv[i];
                }

                arglist[i + 4] = NULL;

                slen = 1;
                for (idx = 0; idx < i + 4; idx++) {
                    slen += strlen(arglist[idx]);
                    slen++;
                }
                mylist = calloc(1, slen);
                for (idx = 0; idx < i + 4; idx++) {
                    strcat(mylist, arglist[idx]);
                    strcat(mylist, " ");
                }

                si.cb = sizeof(si);

                rc = CreateProcess(NULL, /* arglist[0] */
                                   mylist,
                                   NULL,
                                   NULL,
                                   FALSE,
                                   0,
                                   NULL,
                                   NULL,
                                   &si,
                                   &pi);

                if (!rc) {
                    fprintf(stderr, "Child 0 failed '%s' '%s'\n", arglist[0], mylist);
                    exit(255);
                }

                free(mylist);
                free(arglist);
            }

            /* child 1 */
            {
                int idx;
                int n_items = argc - split_point + 5;
                int slen;
                char **arglist = calloc(n_items, sizeof(char *));
                char *mylist;
                STARTUPINFO si;
                PROCESS_INFORMATION pi;
                BOOL rc;

                memset(&si, 0, sizeof(STARTUPINFO));
                memset(&pi, 0, sizeof(PROCESS_INFORMATION));

                sprintf(buf, "1+%08X", shmid);
#if defined(MINGW_USE_XID) && defined(__GTK_SOCKET_H__) && defined(GDK_WINDOWING_X11)
                sprintf(buf2, "%x", gtk_socket_get_id(GTK_SOCKET(xsocket[1])));
#else
                sprintf(buf2, "%x", 0);
#endif

                arglist[0] = "gtkwave.exe";
                arglist[1] = "-D";
                arglist[2] = buf;
                arglist[3] = "-X";
                arglist[4] = buf2;

                for (i = split_point + 1; i < argc; i++) {
                    arglist[i - split_point + 4] = argv[i];
                }

                i -= split_point;
                arglist[i + 4] = NULL;

                slen = 1;
                for (idx = 0; idx < i + 4; idx++) {
                    slen += strlen(arglist[idx]);
                    slen++;
                }
                mylist = calloc(1, slen);
                for (idx = 0; idx < i + 4; idx++) {
                    strcat(mylist, arglist[idx]);
                    strcat(mylist, " ");
                }

                si.cb = sizeof(si);

                rc = CreateProcess(NULL, /* arglist[0] */
                                   mylist,
                                   NULL,
                                   NULL,
                                   FALSE,
                                   0,
                                   NULL,
                                   NULL,
                                   &si,
                                   &pi);

                if (!rc) {
                    fprintf(stderr, "Child 1 failed '%s' '%s'\n", arglist[0], mylist);
                    exit(255);
                }

                free(mylist);
                free(arglist);
            }

            twinwave_show_main_window(mainwindow);

            for (;;) {
                Sleep(1000 / 5);
                twinwave_pump_events();

                if ((!dual_ctx[0].viewer_is_initialized) && (dual_ctx[1].viewer_is_initialized)) {
                    twinwave_set_title(mainwindow, "TwinWave Waiting on Viewer #1");
                } else if ((dual_ctx[0].viewer_is_initialized) &&
                           (!dual_ctx[1].viewer_is_initialized)) {
                    twinwave_set_title(mainwindow, "TwinWave Waiting on Viewer #2");
                } else if ((dual_ctx[0].viewer_is_initialized) &&
                           (dual_ctx[1].viewer_is_initialized)) {
                    twinwave_set_title(mainwindow, "TwinWave");
                    break;
                }
            }
#ifdef MINGW_USE_XID
            twinwave_main_loop();
#endif
        }
    }
#else
    shmid = shmget(0, 2 * sizeof(struct gtkwave_dual_ipc_t), IPC_CREAT | 0600);
    if (shmid >= 0) {
        struct shmid_ds ds;

        dual_ctx = shmat(shmid, NULL, 0);
        if (dual_ctx != (void *) -1) {
            memset(dual_ctx, 0, 2 * sizeof(struct gtkwave_dual_ipc_t));
            memcpy(&dual_ctx[0].matchword, DUAL_MATCHWORD, 4);
            memcpy(&dual_ctx[1].matchword, DUAL_MATCHWORD, 4);

#ifdef __linux__
            shmctl(shmid, IPC_RMID, &ds); /* mark for destroy */
#endif

            if (fork()) {
                if (fork()) {
                    struct timeval tv;

                    twinwave_show_main_window(mainwindow);

                    for (;;) {
                        tv.tv_sec = 0;
                        tv.tv_usec = 1000000 / 5;
                        select(0, NULL, NULL, NULL, &tv);

                        twinwave_pump_events();

                        if ((!dual_ctx[0].viewer_is_initialized) &&
                            (dual_ctx[1].viewer_is_initialized)) {
                            twinwave_set_title(mainwindow, "TwinWave Waiting on Viewer #1");
                        } else if ((dual_ctx[0].viewer_is_initialized) &&
                                   (!dual_ctx[1].viewer_is_initialized)) {
                            twinwave_set_title(mainwindow, "TwinWave Waiting on Viewer #2");
                        } else if ((dual_ctx[0].viewer_is_initialized) &&
                                   (dual_ctx[1].viewer_is_initialized)) {
                            twinwave_set_title(mainwindow, "TwinWave");
                            break;
                        }
                    }

#ifndef __linux__
                    twinwave_pump_events();
                    sleep(2);
                    shmctl(shmid, IPC_RMID, &ds); /* mark for destroy */
#endif
                    if (use_embedded) {
                        twinwave_main_loop();
                    }
                } else {
                    int n_items = split_point + 5;
                    char **arglist = calloc(n_items, sizeof(char *));

                    sprintf(buf, "0+%08X", shmid);
                    if (use_embedded) {
#ifdef TWINWAVE_HAVE_EMBEDDING
#ifdef MAC_INTEGRATION
                        sprintf(buf2, "%x", gtk_socket_get_id(GTK_SOCKET(xsocket[0])));
#else
                        sprintf(buf2, "%lx", (long)gtk_socket_get_id(GTK_SOCKET(xsocket[0])));
#endif
#endif
                    } else {
                        sprintf(buf2, "%x", 0);
                    }

                    arglist[0] = "gtkwave";
                    arglist[1] = "-D";
                    arglist[2] = buf;
                    arglist[3] = "-X";
                    arglist[4] = buf2;

                    for (i = 1; i < split_point; i++) {
                        arglist[i + 4] = argv[i];
                    }

                    arglist[i + 4] = NULL;

                    execvp(arglist[0], arglist);

                    fprintf(stderr, "Child failed\n");
                    exit(255);
                }
            } else {
                int n_items = argc - split_point + 5;
                char **arglist = calloc(n_items, sizeof(char *));

                sprintf(buf, "1+%08X", shmid);
                if (use_embedded) {
#ifdef TWINWAVE_HAVE_EMBEDDING
#ifdef MAC_INTEGRATION
                    sprintf(buf2, "%x", gtk_socket_get_id(GTK_SOCKET(xsocket[1])));
#else
                    sprintf(buf2, "%lx", (long)gtk_socket_get_id(GTK_SOCKET(xsocket[1])));
#endif
#endif
                } else {
                    sprintf(buf2, "%x", 0);
                }

                arglist[0] = "gtkwave";
                arglist[1] = "-D";
                arglist[2] = buf;
                arglist[3] = "-X";
                arglist[4] = buf2;

                for (i = split_point + 1; i < argc; i++) {
                    arglist[i - split_point + 4] = argv[i];
                }
                i -= split_point;
                arglist[i + 4] = NULL;

                execvp(arglist[0], arglist);

                fprintf(stderr, "Child failed\n");
                exit(255);
            }
        }
    }
#endif

    return (0);
}
