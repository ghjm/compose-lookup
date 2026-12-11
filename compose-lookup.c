#include <gtk/gtk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unicode/uchar.h>
#include <xkbcommon/xkbcommon-compose.h>

typedef enum {
    CHARACTER,
    SEQUENCE,
    DESCRIPTION,
    COLUMN_COUNT
} Column;

typedef struct {
    GObject parent_instance;
    char *text[COLUMN_COUNT];
    char *search_text;
    GPtrArray *sequences;
} ComposeRow;

typedef GObjectClass ComposeRowClass;

G_DEFINE_TYPE(ComposeRow, compose_row, G_TYPE_OBJECT)

static void compose_row_finalize(GObject *object)
{
    ComposeRow *row = (ComposeRow *)object;

    for (Column column = 0; column < COLUMN_COUNT; column++)
        g_free(row->text[column]);
    g_free(row->search_text);
    g_clear_pointer(&row->sequences, g_ptr_array_unref);
    G_OBJECT_CLASS(compose_row_parent_class)->finalize(object);
}

static void compose_row_class_init(ComposeRowClass *klass)
{
    G_OBJECT_CLASS(klass)->finalize = compose_row_finalize;
}

static void compose_row_init(ComposeRow *row)
{
    (void)row;
}

static const char *compose_locale(void)
{
    const char *const variables[] = {"LC_ALL", "LC_CTYPE", "LANG"};

    for (size_t i = 0; i < G_N_ELEMENTS(variables); i++) {
        const char *locale = g_getenv(variables[i]);
        if (locale && *locale)
            return locale;
    }
    return "C";
}

static char *format_sequence(const xkb_keysym_t *keys, size_t length)
{
    GString *sequence = g_string_new(NULL);
    size_t start = length > 0 && keys[0] == XKB_KEY_Multi_key ? 1 : 0;
    for (size_t i = start; i < length; i++) {
        char name[128];
        xkb_keysym_get_name(keys[i], name, sizeof(name));
        if (sequence->len)
            g_string_append_c(sequence, ' ');
        g_string_append(sequence, name);
    }
    return g_string_free(sequence, FALSE);
}

static char *describe_character(const char *utf8, gboolean dump)
{
    GString *description = g_string_new(NULL);

    for (const char *p = utf8; *p; p = g_utf8_next_char(p)) {
        gunichar codepoint = g_utf8_get_char(p);
        char name[256];
        UErrorCode error = U_ZERO_ERROR;
        int32_t length = u_charName(codepoint, U_UNICODE_CHAR_NAME, name,
                                    sizeof(name), &error);

        if (p != utf8)
            g_string_append(description, ", ");
        if (U_FAILURE(error) || length <= 0) {
            g_string_append_printf(description, "U+%04X", codepoint);
            continue;
        }
        if (!dump) {
            for (int32_t i = 1; i < length; i++) {
                if (g_ascii_isalpha(name[i - 1]))
                    name[i] = g_ascii_tolower(name[i]);
            }
        }
        g_string_append_len(description, name, length);
    }
    return g_string_free(description, FALSE);
}

typedef struct {
    const char *character;
    const char *terms;
} SearchTerms;

static const SearchTerms search_terms[] = {
#include "search-terms.h"
};

static int compare_search_key(const void *key, const void *item)
{
    const SearchTerms *entry = item;
    return strcmp(key, entry->character);
}

static char *normalize_search_text(const char *text)
{
    g_autofree char *folded = g_utf8_casefold(text, -1);
    return g_utf8_normalize(folded, -1, G_NORMALIZE_NFC);
}

static char *short_latin_name(const char *description)
{
    const char *letter = description;
    if (g_str_has_prefix(description, "Latin Small Letter "))
        letter += strlen("Latin Small Letter ");
    else if (g_str_has_prefix(description, "Latin Capital Letter "))
        letter += strlen("Latin Capital Letter ");
    else
        return NULL;

    const char *accent = strstr(letter, " With ");
    if (!accent)
        return NULL;

    return g_strdup_printf("%.*s %s", (int)(accent - letter), letter,
                           accent + strlen(" With "));
}

static char *build_search_text(const ComposeRow *row)
{
    const SearchTerms *entry = bsearch(row->text[CHARACTER], search_terms,
                                       G_N_ELEMENTS(search_terms), sizeof(search_terms[0]),
                                       compare_search_key);
    g_autofree char *short_name = short_latin_name(row->text[DESCRIPTION]);
    g_autofree char *text = g_strjoin("\n", row->text[CHARACTER], row->text[DESCRIPTION],
                                     entry ? entry->terms : "", short_name ? short_name : "",
                                     NULL);
    return normalize_search_text(text);
}

static gboolean is_single_character(const char *text)
{
    gboolean has_base = FALSE;
    for (const char *p = text; *p; p = g_utf8_next_char(p)) {
        if (U_GET_GC_MASK(g_utf8_get_char(p)) & U_GC_M_MASK)
            continue;
        if (has_base)
            return FALSE;
        has_base = TRUE;
    }
    return has_base;
}

static gboolean key_in_layout(GdkDisplay *display, int layout, xkb_keysym_t keysym)
{
    g_autofree GdkKeymapKey *keys = NULL;
    int count;
    if (!gdk_display_map_keyval(display, keysym, &keys, &count))
        return FALSE;

    for (int i = 0; i < count; i++) {
        if (keys[i].group == layout)
            return TRUE;

        int effective_group;
        if (gdk_display_translate_key(display, keys[i].keycode, 0, layout,
                                      NULL, &effective_group, NULL, NULL) &&
            keys[i].group == effective_group)
            return TRUE;
    }
    return FALSE;
}

static gboolean sequence_in_layout(GdkDevice *keyboard, int layout, GHashTable *available,
                                   const xkb_keysym_t *keys, size_t length)
{
    for (size_t i = 0; i < length; i++) {
        gpointer key = GUINT_TO_POINTER(keys[i]);
        gpointer present;
        if (!g_hash_table_lookup_extended(available, key, NULL, &present)) {
            present = GINT_TO_POINTER(key_in_layout(gdk_device_get_display(keyboard),
                                                    layout, keys[i]));
            g_hash_table_insert(available, key, present);
        }
        if (!present)
            return FALSE;
    }
    return TRUE;
}

static GListStore *load_rows(gboolean dump, GdkDevice *keyboard)
{
    struct xkb_context *context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (!context) {
        g_printerr("Could not create an XKB context.\n");
        return NULL;
    }

    const char *locale = compose_locale();
    struct xkb_compose_table *table =
        xkb_compose_table_new_from_locale(context, locale, XKB_COMPOSE_COMPILE_NO_FLAGS);
    xkb_context_unref(context);
    if (!table) {
        g_printerr("Could not load the Compose table for %s.\n", locale);
        return NULL;
    }

    struct xkb_compose_table_iterator *iterator = xkb_compose_table_iterator_new(table);
    if (!iterator) {
        g_printerr("Could not create a Compose table iterator.\n");
        xkb_compose_table_unref(table);
        return NULL;
    }

    GListStore *rows = g_list_store_new(compose_row_get_type());
    g_autoptr(GHashTable) by_character = dump ? NULL : g_hash_table_new(g_str_hash, g_str_equal);
    int layout = keyboard ? gdk_device_get_active_layout_index(keyboard) : -1;
    g_autoptr(GHashTable) available = layout >= 0 ? g_hash_table_new(NULL, NULL) : NULL;
    struct xkb_compose_table_entry *entry;
    while ((entry = xkb_compose_table_iterator_next(iterator))) {
        const char *utf8 = xkb_compose_table_entry_utf8(entry);
        if (!*utf8 || (!dump && !is_single_character(utf8)))
            continue;

        size_t length;
        const xkb_keysym_t *keys = xkb_compose_table_entry_sequence(entry, &length);
        if (available && !sequence_in_layout(keyboard, layout, available, keys, length))
            continue;

        ComposeRow *row = dump ? NULL : g_hash_table_lookup(by_character, utf8);
        if (row) {
            g_ptr_array_add(row->sequences, g_bytes_new(keys, length * sizeof(*keys)));
            continue;
        }

        row = g_object_new(compose_row_get_type(), NULL);
        row->text[CHARACTER] = g_strdup(utf8);
        row->text[DESCRIPTION] = describe_character(utf8, dump);

        if (dump) {
            row->text[SEQUENCE] = format_sequence(keys, length);
        } else {
            row->sequences = g_ptr_array_new_with_free_func((GDestroyNotify)g_bytes_unref);
            g_ptr_array_add(row->sequences, g_bytes_new(keys, length * sizeof(*keys)));
            row->search_text = build_search_text(row);
            g_hash_table_insert(by_character, row->text[CHARACTER], row);
        }

        g_list_store_append(rows, row);
        g_object_unref(row);
    }

    xkb_compose_table_iterator_free(iterator);
    xkb_compose_table_unref(table);
    return rows;
}

static int dump_rows(GListModel *rows)
{
    for (guint i = 0; i < g_list_model_get_n_items(rows); i++) {
        ComposeRow *row = g_list_model_get_item(rows, i);
        int written = printf("%s\t%s\t%s\n", row->text[CHARACTER],
                             row->text[SEQUENCE], row->text[DESCRIPTION]);
        g_object_unref(row);
        if (written < 0)
            break;
    }

    if (fflush(stdout) == EOF || ferror(stdout)) {
        g_printerr("Could not write Compose rows to stdout.\n");
        return 1;
    }
    return 0;
}

typedef struct {
    GtkWindow *window;
    GtkSingleSelection *selection;
    GtkColumnView *results;
    GtkCustomFilter *filter;
    GtkBox *sequences;
    GtkScrolledWindow *sequence_scroller;
    char *query;
    gboolean copying;
} Picker;

static void picker_free(gpointer data)
{
    Picker *picker = data;
    g_free(picker->query);
    g_object_unref(picker->selection);
    g_object_unref(picker->filter);
    g_free(picker);
}

static gboolean row_matches(gpointer item, gpointer data)
{
    ComposeRow *row = item;
    Picker *picker = data;

    if (!picker->query)
        return TRUE;

    return strstr(row->search_text, picker->query) != NULL;
}

static const char *dead_key_glyph(xkb_keysym_t key)
{
    static const char *const glyphs[] = {
        "`", "´", "^", "~", "¯", "˘", "˙", "¨", "˚", "˝", "ˇ", "¸", "˛",
        "◌ͅ", "゛", "゜", "◌̣", "◌̉", "◌̛", "◌̸", "◌̓", "◌̔", "◌̏",
        "◌̥", "◌̱", "◌̭", "◌̰", "◌̮", "◌̤", "◌̑", "◌̦", "¤",
    };

    if (key >= XKB_KEY_dead_grave && key <= XKB_KEY_dead_currency)
        return glyphs[key - XKB_KEY_dead_grave];
    return NULL;
}

static GtkWidget *keycap_new(xkb_keysym_t key)
{
    char name[128];
    xkb_keysym_get_name(key, name, sizeof(name));

    const char *glyph = dead_key_glyph(key);
    const char *kind = NULL;
    char utf8[7] = {0};
    if (g_str_has_prefix(name, "dead_")) {
        kind = "Dead key";
        if (!glyph)
            glyph = name + strlen("dead_");
    } else if (key == XKB_KEY_Multi_key) {
        glyph = "Compose";
    } else if (key == XKB_KEY_Return || key == XKB_KEY_KP_Enter) {
        glyph = "Enter";
    } else {
        gunichar character = xkb_keysym_to_utf32(key);
        if (character == ' ') {
            glyph = "Space";
        } else if (g_unichar_isprint(character) && !g_unichar_isspace(character)) {
            g_unichar_to_utf8(character, utf8);
            glyph = utf8;
        }
    }

    if (g_str_has_prefix(name, "KP_")) {
        kind = "Keypad";
        if (!glyph)
            glyph = name + strlen("KP_");
    }

    GtkWidget *keycap = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_add_css_class(keycap, "compose-keycap");
    gtk_widget_set_tooltip_text(keycap, name);
    gtk_box_append(GTK_BOX(keycap), gtk_label_new(glyph ? glyph : name));
    if (kind) {
        GtkWidget *caption = gtk_label_new(kind);
        gtk_widget_add_css_class(caption, "compose-key-kind");
        gtk_box_append(GTK_BOX(keycap), caption);
    }
    return keycap;
}

static void selection_changed(GtkSingleSelection *selection, GParamSpec *property,
                              gpointer data)
{
    (void)property;
    Picker *picker = data;
    ComposeRow *row = gtk_single_selection_get_selected_item(selection);

    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(GTK_WIDGET(picker->sequences))))
        gtk_box_remove(picker->sequences, child);

    if (!row) {
        const char *message = g_list_model_get_n_items(G_LIST_MODEL(selection))
                              ? "Select a character to see its key sequences"
                              : "No matching characters";
        GtkWidget *hint = gtk_label_new(message);
        gtk_label_set_xalign(GTK_LABEL(hint), 0);
        gtk_box_append(picker->sequences, hint);
    } else {
        for (guint i = 0; i < row->sequences->len; i++) {
            gsize size;
            const xkb_keysym_t *keys = g_bytes_get_data(g_ptr_array_index(row->sequences, i),
                                                         &size);
            GtkWidget *line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
            for (gsize j = 0; j < size / sizeof(*keys); j++)
                gtk_box_append(GTK_BOX(line), keycap_new(keys[j]));
            gtk_box_append(picker->sequences, line);
        }
    }
    gtk_adjustment_set_value(gtk_scrolled_window_get_vadjustment(picker->sequence_scroller), 0);
}

static void search_changed(GtkEditable *entry, gpointer data)
{
    Picker *picker = data;
    gtk_single_selection_set_selected(picker->selection, GTK_INVALID_LIST_POSITION);
    g_free(picker->query);
    picker->query = normalize_search_text(gtk_editable_get_text(entry));
    gtk_filter_changed(GTK_FILTER(picker->filter), GTK_FILTER_CHANGE_DIFFERENT);
    if (g_list_model_get_n_items(G_LIST_MODEL(picker->selection)) > 0)
        gtk_column_view_scroll_to(picker->results, 0, NULL, GTK_LIST_SCROLL_NONE, NULL);
    selection_changed(picker->selection, NULL, picker);
}

static void copy_finished(GObject *process, GAsyncResult *result, gpointer data)
{
    GtkWindow *window = data;
    Picker *picker = g_object_get_data(G_OBJECT(window), "picker");
    g_autoptr(GError) error = NULL;

    picker->copying = FALSE;
    if (g_subprocess_wait_check_finish(G_SUBPROCESS(process), result, &error))
        gtk_window_destroy(window);
    else
        g_printerr("Could not copy Compose output: %s\n", error->message);

    g_object_unref(window);
}

static void copy_row(Picker *picker, ComposeRow *row)
{
    if (!row || picker->copying)
        return;

    const char *argv[] = {"wl-copy", "--type", "text/plain;charset=utf-8",
                          "--", row->text[CHARACTER], NULL};
    g_autoptr(GError) error = NULL;
    g_autoptr(GSubprocess) process = g_subprocess_newv(argv, G_SUBPROCESS_FLAGS_NONE,
                                                     &error);
    if (!process) {
        g_printerr("Could not start wl-copy: %s\n", error->message);
        return;
    }

    picker->copying = TRUE;
    g_subprocess_wait_check_async(process, NULL, copy_finished,
                                  g_object_ref(picker->window));
}

static void search_activated(GtkSearchEntry *entry, gpointer data)
{
    (void)entry;
    Picker *picker = data;
    ComposeRow *row = gtk_single_selection_get_selected_item(picker->selection);
    if (row)
        copy_row(picker, row);
    else
        gtk_single_selection_set_selected(picker->selection, 0);
}

static void row_activated(GtkColumnView *view, guint position, gpointer data)
{
    ComposeRow *row = g_list_model_get_item(G_LIST_MODEL(gtk_column_view_get_model(view)),
                                            position);
    copy_row(data, row);
    g_clear_object(&row);
}

static gboolean window_key_pressed(GtkEventControllerKey *controller, guint keyval,
                                   guint keycode, GdkModifierType state, gpointer data)
{
    (void)controller;
    (void)keycode;
    (void)state;
    Picker *picker = data;

    if (keyval != GDK_KEY_Escape)
        return FALSE;

    gtk_window_destroy(picker->window);
    return TRUE;
}

static void cell_setup(GtkSignalListItemFactory *factory, GtkListItem *item, gpointer data)
{
    (void)factory;
    GtkWidget *label = gtk_label_new(NULL);
    if (GPOINTER_TO_INT(data) == CHARACTER)
        gtk_widget_add_css_class(label, "compose-character");
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
    gtk_list_item_set_child(item, label);
}

static void cell_bind(GtkSignalListItemFactory *factory, GtkListItem *item, gpointer data)
{
    (void)factory;
    ComposeRow *row = gtk_list_item_get_item(item);
    const char *text = row->text[GPOINTER_TO_INT(data)];
    GtkWidget *label = gtk_list_item_get_child(item);
    gtk_label_set_text(GTK_LABEL(label), text);
    gtk_widget_set_tooltip_text(label, text);
}

static void keyboard_layout_changed(GdkDevice *keyboard, GParamSpec *property,
                                    GtkWindow *window)
{
    (void)property;
    g_autoptr(GListStore) rows = load_rows(FALSE, keyboard);
    if (!rows)
        return;

    Picker *picker = g_object_get_data(G_OBJECT(window), "picker");
    gtk_single_selection_set_selected(picker->selection, GTK_INVALID_LIST_POSITION);
    GtkFilterListModel *filtered = GTK_FILTER_LIST_MODEL(
        gtk_single_selection_get_model(picker->selection));
    gtk_filter_list_model_set_model(filtered, G_LIST_MODEL(rows));
    selection_changed(picker->selection, NULL, picker);
}

static void activate(GtkApplication *app, gpointer data)
{
    GtkWindow *window = gtk_application_get_active_window(app);
    if (window) {
        gtk_window_present(window);
        return;
    }

    GdkDisplay *display = gdk_display_get_default();
    // Wayland can still be using a provisional keymap at activation.
    gdk_display_sync(display);
    GdkSeat *seat = gdk_display_get_default_seat(display);
    GdkDevice *keyboard = seat ? gdk_seat_get_keyboard(seat) : NULL;
    GListStore *rows = load_rows(FALSE, keyboard);
    if (!rows) {
        *(int *)data = 1;
        g_application_quit(G_APPLICATION(app));
        return;
    }

    Picker *picker = g_new0(Picker, 1);
    window = GTK_WINDOW(gtk_application_window_new(app));
    picker->window = window;
    g_object_set_data_full(G_OBJECT(window), "picker", picker, picker_free);
    gtk_window_set_title(window, "Compose Key Sequences");
    gtk_window_set_default_size(window, 650, 500);

    picker->filter = gtk_custom_filter_new(row_matches, picker, NULL);
    GtkFilterListModel *filtered =
        gtk_filter_list_model_new(G_LIST_MODEL(rows),
                                  GTK_FILTER(g_object_ref(picker->filter)));
    picker->selection = gtk_single_selection_new(G_LIST_MODEL(filtered));
    gtk_single_selection_set_autoselect(picker->selection, FALSE);
    gtk_single_selection_set_can_unselect(picker->selection, TRUE);
    gtk_single_selection_set_selected(picker->selection, GTK_INVALID_LIST_POSITION);
    GtkWidget *view = gtk_column_view_new(GTK_SELECTION_MODEL(g_object_ref(picker->selection)));
    picker->results = GTK_COLUMN_VIEW(view);

    const Column columns[] = {CHARACTER, DESCRIPTION};
    const char *const titles[] = {"Char", "Unicode name"};
    for (guint i = 0; i < G_N_ELEMENTS(columns); i++) {
        Column column = columns[i];
        GtkListItemFactory *factory = gtk_signal_list_item_factory_new();
        g_signal_connect(factory, "setup", G_CALLBACK(cell_setup), GINT_TO_POINTER(column));
        g_signal_connect(factory, "bind", G_CALLBACK(cell_bind), GINT_TO_POINTER(column));

        GtkColumnViewColumn *view_column = gtk_column_view_column_new(titles[i], factory);
        if (column == CHARACTER)
            gtk_column_view_column_set_fixed_width(view_column, 90);
        gtk_column_view_column_set_resizable(view_column, TRUE);
        gtk_column_view_column_set_expand(view_column, column == DESCRIPTION);
        gtk_column_view_append_column(GTK_COLUMN_VIEW(view), view_column);
        g_object_unref(view_column);
    }

    GtkWidget *search = gtk_search_entry_new();
    g_object_set(search, "placeholder-text", "Search by character, name, or keyword", NULL);
    gtk_widget_set_margin_top(search, 8);
    gtk_widget_set_margin_bottom(search, 8);
    gtk_widget_set_margin_start(search, 8);
    gtk_widget_set_margin_end(search, 8);
    g_signal_connect(search, "changed", G_CALLBACK(search_changed), picker);
    g_signal_connect(search, "activate", G_CALLBACK(search_activated), picker);
    g_signal_connect(view, "activate", G_CALLBACK(row_activated), picker);

    GtkEventController *keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(window_key_pressed), picker);
    gtk_widget_add_controller(GTK_WIDGET(window), keys);

    GtkWidget *scroller = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroller, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), view);

    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(content), search);
    gtk_box_append(GTK_BOX(content), scroller);
    gtk_box_append(GTK_BOX(content), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));

    GtkWidget *heading = gtk_label_new("Key sequences");
    gtk_widget_add_css_class(heading, "heading");
    gtk_label_set_xalign(GTK_LABEL(heading), 0);
    gtk_widget_set_margin_top(heading, 8);
    gtk_widget_set_margin_bottom(heading, 4);
    gtk_widget_set_margin_start(heading, 12);
    gtk_box_append(GTK_BOX(content), heading);

    picker->sequences = GTK_BOX(gtk_box_new(GTK_ORIENTATION_VERTICAL, 8));
    gtk_widget_set_margin_top(GTK_WIDGET(picker->sequences), 4);
    gtk_widget_set_margin_start(GTK_WIDGET(picker->sequences), 12);
    gtk_widget_set_margin_end(GTK_WIDGET(picker->sequences), 12);
    gtk_widget_set_margin_bottom(GTK_WIDGET(picker->sequences), 8);

    picker->sequence_scroller = GTK_SCROLLED_WINDOW(gtk_scrolled_window_new());
    gtk_widget_set_size_request(GTK_WIDGET(picker->sequence_scroller), -1, 150);
    gtk_scrolled_window_set_child(picker->sequence_scroller, GTK_WIDGET(picker->sequences));
    gtk_box_append(GTK_BOX(content), GTK_WIDGET(picker->sequence_scroller));
    g_signal_connect(picker->selection, "notify::selected-item",
                     G_CALLBACK(selection_changed), picker);
    selection_changed(picker->selection, NULL, picker);
    if (keyboard) {
        g_signal_connect_object(keyboard, "notify::active-layout-index",
                                G_CALLBACK(keyboard_layout_changed), window, 0);
        g_signal_connect_object(keyboard, "notify::layout-names",
                                G_CALLBACK(keyboard_layout_changed), window, 0);
    }

    g_autoptr(GtkCssProvider) css = gtk_css_provider_new();
    gtk_css_provider_load_from_string(css,
        ".compose-character { font-size: 1.8em; }"
        ".compose-keycap { font-size: 1.35em; min-width: 1.4em; padding: 4px 10px;"
        " border: 1px solid currentColor; border-radius: 5px; }"
        ".compose-key-kind { font-size: 0.68em; }");
    gtk_style_context_add_provider_for_display(gtk_widget_get_display(GTK_WIDGET(window)),
                                               GTK_STYLE_PROVIDER(css),
                                               GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);

    gtk_window_set_child(window, content);
    gtk_widget_grab_focus(search);
    gtk_window_present(window);
}

int main(int argc, char **argv)
{
    gboolean dump = argc == 2 && strcmp(argv[1], "--dump") == 0;
    if (argc != 1 && !dump) {
        fprintf(stderr, "Usage: %s [--dump]\n", argv[0]);
        return 1;
    }

    if (dump) {
        g_autoptr(GListStore) rows = load_rows(TRUE, NULL);
        return rows ? dump_rows(G_LIST_MODEL(rows)) : 1;
    }

    const char *app_id = "org.compose_lookup.ComposeLookup";
    g_set_prgname(app_id);
    g_autoptr(GtkApplication) app = gtk_application_new(app_id, G_APPLICATION_NON_UNIQUE);
    int load_status = 0;
    g_signal_connect(app, "activate", G_CALLBACK(activate), &load_status);
    int status = g_application_run(G_APPLICATION(app), argc, argv);
    return status ? status : load_status;
}
