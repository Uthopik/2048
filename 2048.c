#include <gtk/gtk.h>
#include <gdk/gdkkeysyms.h>
#include <cairo.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include <sys/stat.h>

static const int TARGET_VALUES[] = {256, 512, 1024, 2048, 4096, 8192};
#define NUM_TARGETS ((int)(sizeof(TARGET_VALUES) / sizeof(TARGET_VALUES[0])))

typedef struct {
    double r, g, b;
} RGB;

typedef struct {
    int grid[4][4];
    int score;
    int best;
    int target;
    gboolean game_over;
    gboolean won_notified;
    gboolean overlay_visible;
    gboolean show_grid_lines;

    GtkWidget *window;
    GtkWidget *title_label;
    GtkWidget *subtitle_label;
    GtkWidget *score_label;
    GtkWidget *best_label;
    GtkWidget *board_area;
} GameState;

static void hex_to_rgb(const char *hex, RGB *c) {
    unsigned int v = 0;
    if (hex[0] == '#') hex++;
    if (sscanf(hex, "%x", &v) == 1) {
        c->r = ((v >> 16) & 0xFF) / 255.0;
        c->g = ((v >> 8)  & 0xFF) / 255.0;
        c->b = (v & 0xFF) / 255.0;
    } else {
        c->r = c->g = c->b = 0.0;
    }
}

static char *best_file_path(void) {
    const char *cfg = g_get_user_config_dir();
    char *dir = g_build_filename(cfg, "2048-c", NULL);
    g_mkdir_with_parents(dir, 0700);
    char *path = g_build_filename(dir, "best", NULL);
    g_free(dir);
    return path;
}

static int load_best(void) {
    char *path = best_file_path();
    FILE *f = fopen(path, "r");
    g_free(path);
    if (!f) return 0;
    int val = 0;
    if (fscanf(f, "%d", &val) != 1 || val < 0) val = 0;
    fclose(f);
    return val;
}

static void save_best(int best) {
    char *path = best_file_path();
    FILE *f = fopen(path, "w");
    g_free(path);
    if (!f) return;
    fprintf(f, "%d\n", best);
    fclose(f);
}

static void update_target_ui(GameState *st) {
    char title_buf[32];
    char sub_buf[128];
    snprintf(title_buf, sizeof(title_buf), "%d", st->target);
    snprintf(sub_buf, sizeof(sub_buf), "Join the numbers and get to the %d tile!", st->target);

    if (st->title_label) {
        gtk_label_set_text(GTK_LABEL(st->title_label), title_buf);
    }
    if (st->subtitle_label) {
        gtk_label_set_text(GTK_LABEL(st->subtitle_label), sub_buf);
    }
}

static void update_score_labels(GameState *st) {
    char buf[64];
    snprintf(buf, sizeof(buf), "%d", st->score);
    gtk_label_set_text(GTK_LABEL(st->score_label), buf);

    snprintf(buf, sizeof(buf), "%d", st->best);
    gtk_label_set_text(GTK_LABEL(st->best_label), buf);
}

static void spawn_tile(GameState *st) {
    int empty_r[16], empty_c[16], count = 0;
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            if (st->grid[r][c] == 0) {
                empty_r[count] = r;
                empty_c[count] = c;
                count++;
            }
        }
    }
    if (count == 0) return;
    int idx = rand() % count;
    st->grid[empty_r[idx]][empty_c[idx]] = (rand() % 10 == 0) ? 4 : 2;
}

static gboolean can_move(const GameState *st) {
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            int v = st->grid[r][c];
            if (v == 0) return TRUE;
            if (c + 1 < 4 && st->grid[r][c + 1] == v) return TRUE;
            if (r + 1 < 4 && st->grid[r + 1][c] == v) return TRUE;
        }
    }
    return FALSE;
}

static gboolean has_target_tile(const GameState *st) {
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            if (st->grid[r][c] >= st->target) return TRUE;
        }
    }
    return FALSE;
}

static void start_new_game(GameState *st) {
    memset(st->grid, 0, sizeof(st->grid));
    st->score = 0;
    st->game_over = FALSE;
    st->won_notified = FALSE;
    st->overlay_visible = FALSE;
    spawn_tile(st);
    spawn_tile(st);
    update_score_labels(st);
    gtk_widget_queue_draw(st->board_area);
}

static void show_game_over_dialog(GameState *st) {
    GtkWidget *dialog = gtk_message_dialog_new(
        GTK_WINDOW(st->window),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        GTK_MESSAGE_INFO,
        GTK_BUTTONS_NONE,
        "No quedan más movimientos"
    );
    gtk_message_dialog_format_secondary_text(
        GTK_MESSAGE_DIALOG(dialog),
        "Puntuación final: %d  |  Mejor: %d\n¿Quieres empezar una partida nueva o cerrar el juego?",
        st->score, st->best
    );
    gtk_dialog_add_button(GTK_DIALOG(dialog), "Empezar nuevo", GTK_RESPONSE_ACCEPT);
    gtk_dialog_add_button(GTK_DIALOG(dialog), "Cerrar", GTK_RESPONSE_CLOSE);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);

    gint resp = gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);

    if (resp == GTK_RESPONSE_ACCEPT) {
        start_new_game(st);
    } else {
        gtk_main_quit();
    }
}

static void show_win_dialog(GameState *st) {
    GtkWidget *dialog = gtk_message_dialog_new(
        GTK_WINDOW(st->window),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        GTK_MESSAGE_INFO,
        GTK_BUTTONS_NONE,
        "¡Objetivo %d alcanzado!", st->target
    );
    gtk_message_dialog_format_secondary_text(
        GTK_MESSAGE_DIALOG(dialog),
        "Puntuación actual: %d\n¿Quieres seguir jugando o empezar una partida nueva?",
        st->score
    );
    gtk_dialog_add_button(GTK_DIALOG(dialog), "Seguir jugando", GTK_RESPONSE_OK);
    gtk_dialog_add_button(GTK_DIALOG(dialog), "Empezar nuevo", GTK_RESPONSE_ACCEPT);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_OK);

    gint resp = gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);

    if (resp == GTK_RESPONSE_ACCEPT) {
        start_new_game(st);
    }
}

static gboolean move_left(GameState *st) {
    gboolean moved = FALSE;

    for (int r = 0; r < 4; r++) {
        int line[4] = {0, 0, 0, 0};
        int pos = 0;

        for (int c = 0; c < 4; c++) {
            if (st->grid[r][c] != 0) {
                line[pos++] = st->grid[r][c];
            }
        }

        for (int i = 0; i < 3; i++) {
            if (line[i] != 0 && line[i] == line[i + 1]) {
                line[i] *= 2;
                st->score += line[i];
                if (st->score > st->best) {
                    st->best = st->score;
                    save_best(st->best);
                }
                line[i + 1] = 0;
            }
        }

        int merged[4] = {0, 0, 0, 0};
        pos = 0;
        for (int i = 0; i < 4; i++) {
            if (line[i] != 0) {
                merged[pos++] = line[i];
            }
        }

        for (int c = 0; c < 4; c++) {
            if (st->grid[r][c] != merged[c]) {
                moved = TRUE;
            }
            st->grid[r][c] = merged[c];
        }
    }

    return moved;
}

static void rotate_cw(int g[4][4]) {
    int tmp[4][4];
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            tmp[c][3 - r] = g[r][c];
        }
    }
    memcpy(g, tmp, sizeof(tmp));
}

static gboolean apply_direction(GameState *st, int dir) {
    if (st->game_over) return FALSE;

    int rotations = 0;
    if (dir == 1) rotations = 3;
    else if (dir == 2) rotations = 2;
    else if (dir == 3) rotations = 1;

    for (int i = 0; i < rotations; i++) rotate_cw(st->grid);
    gboolean moved = move_left(st);
    for (int i = 0; i < (4 - rotations) % 4; i++) rotate_cw(st->grid);

    if (moved) {
        spawn_tile(st);
        update_score_labels(st);
        gtk_widget_queue_draw(st->board_area);

        if (!st->won_notified && has_target_tile(st)) {
            st->won_notified = TRUE;
            show_win_dialog(st);
        }

        if (!st->game_over && !can_move(st)) {
            st->game_over = TRUE;
            st->overlay_visible = TRUE;
            gtk_widget_queue_draw(st->board_area);
            show_game_over_dialog(st);
        }
    }
    return moved;
}

static void tile_style(int val, RGB *bg, RGB *fg) {
    const char *bg_hex = "#eee4da";
    const char *fg_hex = "#776e65";

    switch (val) {
        case 2:    bg_hex = "#eee4da"; fg_hex = "#776e65"; break;
        case 4:    bg_hex = "#ede0c8"; fg_hex = "#776e65"; break;
        case 8:    bg_hex = "#f2b179"; fg_hex = "#f9f6f2"; break;
        case 16:   bg_hex = "#f59563"; fg_hex = "#f9f6f2"; break;
        case 32:   bg_hex = "#f67c5f"; fg_hex = "#f9f6f2"; break;
        case 64:   bg_hex = "#f65e3b"; fg_hex = "#f9f6f2"; break;
        case 128:  bg_hex = "#edcf72"; fg_hex = "#f9f6f2"; break;
        case 256:  bg_hex = "#edcc61"; fg_hex = "#f9f6f2"; break;
        case 512:  bg_hex = "#edc850"; fg_hex = "#f9f6f2"; break;
        case 1024: bg_hex = "#edc53f"; fg_hex = "#f9f6f2"; break;
        case 2048: bg_hex = "#edc22e"; fg_hex = "#f9f6f2"; break;
        default:   bg_hex = "#3c3a32"; fg_hex = "#f9f6f2"; break;
    }
    hex_to_rgb(bg_hex, bg);
    hex_to_rgb(fg_hex, fg);
}

static void draw_rounded_rect(cairo_t *cr, double x, double y, double w, double h, double r) {
    double deg = M_PI / 180.0;
    if (r > w / 2.0) r = w / 2.0;
    if (r > h / 2.0) r = h / 2.0;

    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r,     r, -90 * deg,   0 * deg);
    cairo_arc(cr, x + w - r, y + h - r, r,   0 * deg,  90 * deg);
    cairo_arc(cr, x + r,     y + h - r, r,  90 * deg, 180 * deg);
    cairo_arc(cr, x + r,     y + r,     r, 180 * deg, 270 * deg);
    cairo_close_path(cr);
}

static gboolean on_draw_board(GtkWidget *widget, cairo_t *cr, gpointer user_data) {
    GameState *st = (GameState *)user_data;
    int width = gtk_widget_get_allocated_width(widget);
    int height = gtk_widget_get_allocated_height(widget);

    RGB bg_page, board_bg, empty_tile;
    hex_to_rgb("#faf8ef", &bg_page);
    hex_to_rgb("#bbada0", &board_bg);
    hex_to_rgb("#cdc1b4", &empty_tile);

    cairo_set_source_rgb(cr, bg_page.r, bg_page.g, bg_page.b);
    cairo_paint(cr);

    double pad = 16.0;
    double size = fmin((double)width - pad * 2.0, (double)height - pad * 2.0);
    if (size < 120.0) size = 120.0;
    double bx = (width - size) / 2.0;
    double by = (height - size) / 2.0;

    cairo_set_source_rgb(cr, board_bg.r, board_bg.g, board_bg.b);
    draw_rounded_rect(cr, bx, by, size, size, 10.0);
    cairo_fill(cr);

    double gap = size * 0.032;
    double cell = (size - gap * 5.0) / 4.0;

    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);

    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            double cx = bx + gap + c * (cell + gap);
            double cy = by + gap + r * (cell + gap);
            int val = st->grid[r][c];

            if (val == 0) {
                cairo_set_source_rgb(cr, empty_tile.r, empty_tile.g, empty_tile.b);
                draw_rounded_rect(cr, cx, cy, cell, cell, 6.0);
                cairo_fill(cr);
            } else {
                RGB t_bg, t_fg;
                tile_style(val, &t_bg, &t_fg);
                cairo_set_source_rgb(cr, t_bg.r, t_bg.g, t_bg.b);
                draw_rounded_rect(cr, cx, cy, cell, cell, 6.0);
                cairo_fill(cr);

                char label[16];
                snprintf(label, sizeof(label), "%d", val);

                double font_size = cell * 0.42;
                if (val >= 100 && val < 1000) font_size = cell * 0.34;
                else if (val >= 1000) font_size = cell * 0.27;
                cairo_set_font_size(cr, font_size);

                cairo_text_extents_t ext;
                cairo_text_extents(cr, label, &ext);

                double tx = cx + (cell - ext.width) / 2.0 - ext.x_bearing;
                double ty = cy + (cell - ext.height) / 2.0 - ext.y_bearing;

                cairo_set_source_rgb(cr, t_fg.r, t_fg.g, t_fg.b);
                cairo_move_to(cr, tx, ty);
                cairo_show_text(cr, label);
            }

            if (st->show_grid_lines) {
                cairo_set_source_rgba(cr, 0.2, 0.18, 0.15, 0.25);
                cairo_set_line_width(cr, 1.0);
                draw_rounded_rect(cr, cx, cy, cell, cell, 6.0);
                cairo_stroke(cr);
            }
        }
    }

    if (st->overlay_visible && st->game_over) {
        cairo_set_source_rgba(cr, 0.98, 0.96, 0.93, 0.78);
        draw_rounded_rect(cr, bx, by, size, size, 10.0);
        cairo_fill(cr);

        cairo_set_source_rgb(cr, 0.47, 0.43, 0.39);
        cairo_set_font_size(cr, size * 0.085);
        const char *msg = "Sin movimientos";
        cairo_text_extents_t ext;
        cairo_text_extents(cr, msg, &ext);
        cairo_move_to(cr, bx + (size - ext.width) / 2.0 - ext.x_bearing,
                      by + size / 2.0 - ext.height / 2.0 - ext.y_bearing);
        cairo_show_text(cr, msg);
    }

    return FALSE;
}

static gboolean on_key_press(GtkWidget *widget, GdkEventKey *event, gpointer user_data) {
    (void)widget;
    GameState *st = (GameState *)user_data;

    switch (event->keyval) {
        case GDK_KEY_Left:
        case GDK_KEY_KP_Left:
            apply_direction(st, 0);
            return TRUE;
        case GDK_KEY_Up:
        case GDK_KEY_KP_Up:
            apply_direction(st, 1);
            return TRUE;
        case GDK_KEY_Right:
        case GDK_KEY_KP_Right:
            apply_direction(st, 2);
            return TRUE;
        case GDK_KEY_Down:
        case GDK_KEY_KP_Down:
            apply_direction(st, 3);
            return TRUE;
        default:
            return FALSE;
    }
}

static void on_new_game_clicked(GtkButton *button, gpointer user_data) {
    (void)button;
    GameState *st = (GameState *)user_data;
    start_new_game(st);
    gtk_widget_grab_focus(st->window);
}

static void on_menu_new_game(GtkMenuItem *item, gpointer user_data) {
    (void)item;
    GameState *st = (GameState *)user_data;
    start_new_game(st);
}

static void on_menu_quit(GtkMenuItem *item, gpointer user_data) {
    (void)item;
    (void)user_data;
    gtk_main_quit();
}

static void on_menu_toggle_grid(GtkCheckMenuItem *item, gpointer user_data) {
    GameState *st = (GameState *)user_data;
    st->show_grid_lines = gtk_check_menu_item_get_active(item);
    gtk_widget_queue_draw(st->board_area);
}

static void on_target_selected(GtkCheckMenuItem *item, gpointer user_data) {
    if (!gtk_check_menu_item_get_active(item)) return;
    GameState *st = (GameState *)user_data;
    int new_target = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(item), "target-value"));
    st->target = new_target;
    update_target_ui(st);

    if (!st->won_notified && has_target_tile(st)) {
        st->won_notified = TRUE;
        show_win_dialog(st);
    }
}

static void on_menu_help(GtkMenuItem *item, gpointer user_data) {
    (void)item;
    GameState *st = (GameState *)user_data;
    GtkWidget *dlg = gtk_message_dialog_new(
        GTK_WINDOW(st->window),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        GTK_MESSAGE_OTHER,
        GTK_BUTTONS_OK,
        "Cómo jugar a 2048"
    );
    gtk_message_dialog_format_secondary_text(
        GTK_MESSAGE_DIALOG(dlg),
        "Usa las flechas del teclado para mover las fichas y sumar números iguales hasta alcanzar %d (configurable en Settings).",
        st->target
    );
    gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
}

static GtkWidget *create_stat_box(const char *title, GtkWidget **out_val_label) {
    GtkWidget *frame = gtk_frame_new(NULL);
    gtk_frame_set_shadow_type(GTK_FRAME(frame), GTK_SHADOW_NONE);

    GtkCssProvider *prov = gtk_css_provider_new();
    gtk_css_provider_load_from_data(
        prov,
        "frame { background-color: #bbada0; border-radius: 6px; padding: 6px 14px; }"
        "label.stat-title { color: #eee4da; font-size: 10px; font-weight: bold; }"
        "label.stat-val { color: #ffffff; font-size: 18px; font-weight: bold; }",
        -1, NULL
    );

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
    gtk_widget_set_halign(box, GTK_ALIGN_CENTER);

    GtkWidget *lbl_title = gtk_label_new(title);
    gtk_style_context_add_class(gtk_widget_get_style_context(lbl_title), "stat-title");
    gtk_style_context_add_provider(gtk_widget_get_style_context(lbl_title),
                                   GTK_STYLE_PROVIDER(prov), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);

    GtkWidget *lbl_val = gtk_label_new("0");
    gtk_style_context_add_class(gtk_widget_get_style_context(lbl_val), "stat-val");
    gtk_style_context_add_provider(gtk_widget_get_style_context(lbl_val),
                                   GTK_STYLE_PROVIDER(prov), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);

    gtk_style_context_add_provider(gtk_widget_get_style_context(frame),
                                   GTK_STYLE_PROVIDER(prov), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);

    gtk_box_pack_start(GTK_BOX(box), lbl_title, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), lbl_val, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(frame), box);

    *out_val_label = lbl_val;
    g_object_unref(prov);
    return frame;
}

int main(int argc, char *argv[]) {
    gtk_init(&argc, &argv);
    srand((unsigned int)time(NULL));

    GameState st;
    memset(&st, 0, sizeof(st));
    st.best = load_best();
    st.target = 2048;
    st.show_grid_lines = FALSE;

    st.window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(st.window), "2048 Game");
    gtk_window_set_default_size(GTK_WINDOW(st.window), 460, 600);
    gtk_window_set_position(GTK_WINDOW(st.window), GTK_WIN_POS_CENTER);
    g_signal_connect(st.window, "destroy", G_CALLBACK(gtk_main_quit), NULL);
    g_signal_connect(st.window, "key-press-event", G_CALLBACK(on_key_press), &st);

    GtkCssProvider *win_css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(
        win_css,
        "window { background-color: #faf8ef; }"
        "label.title-big { color: #776e65; font-size: 36px; font-weight: bold; }"
        "label.subtitle { color: #776e65; font-size: 13px; }"
        "button.new-game-btn { background-color: #8f7a66; color: #f9f6f2; font-weight: bold; border-radius: 6px; padding: 6px 14px; border: none; }"
        "button.new-game-btn:hover { background-color: #9f8b77; }",
        -1, NULL
    );
    gtk_style_context_add_provider_for_screen(
        gdk_screen_get_default(), GTK_STYLE_PROVIDER(win_css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION
    );

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(st.window), root);

    /* Barra de menú */
    GtkWidget *menubar = gtk_menu_bar_new();

    GtkWidget *file_menu = gtk_menu_new();
    GtkWidget *file_item = gtk_menu_item_new_with_label("File");
    GtkWidget *new_item = gtk_menu_item_new_with_label("New Game");
    GtkWidget *quit_item = gtk_menu_item_new_with_label("Quit");
    g_signal_connect(new_item, "activate", G_CALLBACK(on_menu_new_game), &st);
    g_signal_connect(quit_item, "activate", G_CALLBACK(on_menu_quit), &st);
    gtk_menu_shell_append(GTK_MENU_SHELL(file_menu), new_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(file_menu), quit_item);
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(file_item), file_menu);

    GtkWidget *settings_menu = gtk_menu_new();
    GtkWidget *settings_item = gtk_menu_item_new_with_label("Settings");

    GtkWidget *target_menu = gtk_menu_new();
    GtkWidget *target_item = gtk_menu_item_new_with_label("Target tile");
    GSList *group = NULL;
    for (int i = 0; i < NUM_TARGETS; i++) {
        char lbl[16];
        snprintf(lbl, sizeof(lbl), "%d", TARGET_VALUES[i]);
        GtkWidget *radio = gtk_radio_menu_item_new_with_label(group, lbl);
        group = gtk_radio_menu_item_get_group(GTK_RADIO_MENU_ITEM(radio));
        if (TARGET_VALUES[i] == st.target) {
            gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(radio), TRUE);
        }
        g_object_set_data(G_OBJECT(radio), "target-value", GINT_TO_POINTER(TARGET_VALUES[i]));
        g_signal_connect(radio, "toggled", G_CALLBACK(on_target_selected), &st);
        gtk_menu_shell_append(GTK_MENU_SHELL(target_menu), radio);
    }
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(target_item), target_menu);
    gtk_menu_shell_append(GTK_MENU_SHELL(settings_menu), target_item);

    GtkWidget *grid_item = gtk_check_menu_item_new_with_label("Tile border");
    g_signal_connect(grid_item, "toggled", G_CALLBACK(on_menu_toggle_grid), &st);
    gtk_menu_shell_append(GTK_MENU_SHELL(settings_menu), grid_item);
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(settings_item), settings_menu);

    GtkWidget *help_menu = gtk_menu_new();
    GtkWidget *help_item = gtk_menu_item_new_with_label("Help");
    GtkWidget *about_item = gtk_menu_item_new_with_label("How to Play");
    g_signal_connect(about_item, "activate", G_CALLBACK(on_menu_help), &st);
    gtk_menu_shell_append(GTK_MENU_SHELL(help_menu), about_item);
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(help_item), help_menu);

    gtk_menu_shell_append(GTK_MENU_SHELL(menubar), file_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(menubar), settings_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(menubar), help_item);
    gtk_box_pack_start(GTK_BOX(root), menubar, FALSE, FALSE, 0);

    /* Cabecera superior: título + marcadores SCORE / BEST */
    GtkWidget *top_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_margin_top(top_row, 14);
    gtk_widget_set_margin_start(top_row, 18);
    gtk_widget_set_margin_end(top_row, 18);

    st.title_label = gtk_label_new("2048");
    gtk_style_context_add_class(gtk_widget_get_style_context(st.title_label), "title-big");
    gtk_box_pack_start(GTK_BOX(top_row), st.title_label, FALSE, FALSE, 0);

    GtkWidget *scores_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_pack_end(GTK_BOX(top_row), scores_box, FALSE, FALSE, 0);

    GtkWidget *score_frame = create_stat_box("SCORE", &st.score_label);
    GtkWidget *best_frame  = create_stat_box("BEST", &st.best_label);
    gtk_box_pack_start(GTK_BOX(scores_box), score_frame, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(scores_box), best_frame, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(root), top_row, FALSE, FALSE, 0);

    /* Segunda fila: instrucción + botón New Game */
    GtkWidget *sub_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_widget_set_margin_top(sub_row, 8);
    gtk_widget_set_margin_start(sub_row, 18);
    gtk_widget_set_margin_end(sub_row, 18);

    st.subtitle_label = gtk_label_new("Join the numbers and get to the 2048 tile!");
    gtk_style_context_add_class(gtk_widget_get_style_context(st.subtitle_label), "subtitle");
    gtk_box_pack_start(GTK_BOX(sub_row), st.subtitle_label, FALSE, FALSE, 0);

    GtkWidget *btn_new = gtk_button_new_with_label("New Game");
    gtk_style_context_add_class(gtk_widget_get_style_context(btn_new), "new-game-btn");
    g_signal_connect(btn_new, "clicked", G_CALLBACK(on_new_game_clicked), &st);
    gtk_box_pack_end(GTK_BOX(sub_row), btn_new, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(root), sub_row, FALSE, FALSE, 0);

    /* Tablero en Cairo */
    st.board_area = gtk_drawing_area_new();
    g_signal_connect(st.board_area, "draw", G_CALLBACK(on_draw_board), &st);
    gtk_box_pack_start(GTK_BOX(root), st.board_area, TRUE, TRUE, 4);

    update_target_ui(&st);
    start_new_game(&st);

    gtk_widget_show_all(st.window);
    gtk_main();

    g_object_unref(win_css);
    return 0;
}
