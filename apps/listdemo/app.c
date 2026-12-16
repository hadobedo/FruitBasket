// List Demo - the console test for lists (ui.list_view, phone_list_*). Not served: make send APP=listdemo PS5=<ip>.
// Two pages of rows with icons, a second line and a count of Cross presses. Fewer / More change how many show,
// "To row 1" moves the selector back up, and "Next page" cycles pages while keeping each page's selection.
// Triggers (files in /data/fruitbasket/apps/listdemo/): "stress" rewrites every row's second
// line once a second (on / off), "long" puts 200-byte titles in (on / off).
#include <stdio.h>
#include <string.h>
#include "phone.h"
#include "app_gen.h"

#define PAGE_ROWS 24
#define PAGES 2
static double page_changed = -1;
static int g_page, g_counts[PAGES] = {12, PAGE_ROWS}, g_selection[PAGES] = {-1, -1};
static int g_taps[PAGES * PAGE_ROWS], g_last = -1, g_stress, g_long, g_tick;
static const char *const NAMES[] = {"Apples", "Bananas", "Cherries", "Dates", "Figs", "Grapes", "Kiwis", "Lemons"};

static void row(int slot) {
    int i = g_page * PAGE_ROWS + slot;  // stable item ID, independent of the reused display slot
    char t[256], s[64];
    if (g_long) snprintf(t, sizeof t, "%s %d - a long title to check that long text is cut with an ellipsis and does not push "
                         "the value off the row, then some more words so it goes past one hundred and twenty eight bytes", NAMES[i % 8], i + 1);
    else snprintf(t, sizeof t, "%s %d", NAMES[i % 8], i + 1);
    if (g_stress) snprintf(s, sizeof s, "Tick %d", g_tick); else snprintf(s, sizeof s, "Row %d of %d", i + 1, PAGES * PAGE_ROWS);
    phone_list_row(0, slot, 1 + i % 4, t, s);
    phone_list_value(0, slot, g_taps[i]);
}
static void refresh_rows(void) {
    for (int slot = 0; slot < PAGE_ROWS; slot++) row(slot);
    phone_list_count(0, g_counts[g_page]);
}
static void focus_row(int slot) {
    if (slot >= g_counts[g_page]) return;
    g_selection[g_page] = g_page * PAGE_ROWS + slot;
    phone_list_focus(0, slot);
}
static void status(void) {
    phone_text(0, phone_lists_supported() ? "Lists: on" : "Lists: off on this FruitBasket");
    int focus = g_selection[g_page];
    char b[96]; snprintf(b, sizeof b, "%d rows. Pressed: %s%d. Selector: %s%d. Page %d/%d", g_counts[g_page],
                         g_last < 0 ? "-" : "", g_last + 1, focus < 0 ? "-" : "", focus + 1, g_page + 1, PAGES);
    for (char *p = b; (p = strstr(p, "-0")); ) memmove(p + 1, p + 2, strlen(p + 2) + 1);   // ("-" for none)
    phone_text(1, b);
}
void app_init(void) {
    refresh_rows();
    status();
}
void app_tick(double now) {
    static double last;
    if (phone_trigger("stress")) { g_stress = !g_stress; phone_log("stress %s", g_stress ? "on" : "off"); }
    if (phone_trigger("long")) { g_long = !g_long; phone_log("long titles %s", g_long ? "on" : "off"); refresh_rows(); }
    if (g_stress && now - last >= 1) { last = now; g_tick++; refresh_rows(); }
    status();
}
void app_event(int ev) {
    int *count = &g_counts[g_page];
    if (PHONE_EV_IS_ROW(ev) || PHONE_EV_IS_ROW_FOCUS(ev)) {
        int slot = PHONE_EV_ROW_OF(ev);
        if (slot >= *count) return;
        int i = g_page * PAGE_ROWS + slot;
        if (PHONE_EV_IS_ROW(ev)) {
            // Next page can also deliver Cross from the old list. Wait one display tick.
            if (phone_now() - page_changed < 0.09) return;
            g_last = i;
            phone_list_value(0, slot, ++g_taps[i]);
            phone_log("row %d pressed (%d)", i, g_taps[i]);
        } else {
            g_selection[g_page] = i;
            phone_log("row %d focused", i);
        }
    } else if (ev == EV_LISTDEMO_FEWER) {
        *count = *count >= 4 ? *count - 4 : 0;
        phone_list_count(0, *count);
        if (!*count) g_selection[g_page] = -1;
        else if (g_selection[g_page] >= g_page * PAGE_ROWS + *count) focus_row(*count - 1);
    } else if (ev == EV_LISTDEMO_MORE) {
        *count = *count + 4 <= PAGE_ROWS ? *count + 4 : PAGE_ROWS;
        phone_list_count(0, *count);
        if (*count == 4) focus_row(0);
    } else if (ev == EV_LISTDEMO_TOP) {
        focus_row(0);
    } else if (ev == EV_LISTDEMO_NEXT) {
        page_changed = phone_now();
        g_page = (g_page + 1) % PAGES;
        refresh_rows();
        int selected = g_selection[g_page];
        focus_row(selected < 0 ? 0 : selected % PAGE_ROWS);
    }
    status();
}
