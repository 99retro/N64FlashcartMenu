#include <string.h>
#include <usb.h>

#include "views.h"
#include "../sound.h"
#include "../usb_comm.h"

/** @brief How often the dongle is asked for its status while the view is open. */
#define LINK_POLL_PERIOD_MS     (1000)
/** @brief How long to wait for a network list before asking again. */
#define LINK_SCAN_RETRY_MS      (6000)
/** @brief How long to wait for the outcome of a join request. */
#define LINK_JOIN_TIMEOUT_MS    (30000)
/** @brief How long the "connected" message stays before going back to the status. */
#define LINK_JOINED_HOLD_MS     (2500)

#define KEY_PAGES               (3)
#define KEY_ROWS                (4)
#define MAX_PASSWORD_LENGTH     (63)
/** @brief How long to wait for the outcome of a RetroAchievements login. */
#define RA_LOGIN_TIMEOUT_MS     (40000)
/** @brief How long an answer may still belong to the request before the last one. */
#define RA_SETTLE_MS            (1500)

typedef enum {
    STATE_STATUS,
    STATE_NETWORKS,
    STATE_PASSWORD,
    STATE_JOINING,
    STATE_RA,
    STATE_RA_USER,
    STATE_RA_PASSWORD,
    STATE_RA_LOGIN,
    STATE_RA_LIST,
} link_state_t;

/** @brief On-screen keyboard pages (R switches); NULL rows are unused. */
static const char *const keys[KEY_PAGES][KEY_ROWS] = {
    { "1234567890-_.", "qwertyuiop@#$", "asdfghjkl!?&*", "zxcvbnm,;:+=/" },
    { "1234567890-_.", "QWERTYUIOP@#$", "ASDFGHJKL!?&*", "ZXCVBNM,;:+=/" },
    { "~`^%()[]{}<>|", "\\'\"", NULL, NULL },
};
static const char *const key_page_names[KEY_PAGES] = { "abc", "ABC", "#+=" };

static link_state_t state;
static uint64_t state_time;
static uint64_t last_request_time;
static uint64_t joined_time;
static int selected_network;
static char network[33];
static char password[MAX_PASSWORD_LENGTH + 1];
static char ra_user[33];
static char ra_password[MAX_PASSWORD_LENGTH + 1];
static int ra_selected;
/** @brief The text the on-screen keyboard is typing into. */
static char *typing;
static size_t typing_size;
static int key_page;
static int key_row;
static int key_col;


/**
 * @brief Copy text for drawing.
 *
 * The text engine treats '$' and '^' as escape characters (font and style changes), a
 * literal one has to be doubled or the draw call aborts.
 *
 * @param buffer Destination buffer.
 * @param size Size of the destination buffer.
 * @param length Current length of the text in the buffer.
 * @param text Text to append.
 * @return New length of the text in the buffer.
 */
static size_t append_text (char *buffer, size_t size, size_t length, const char *text) {
    for (; (*text != '\0') && ((length + 2) < size); text++) {
        if ((*text == '$') || (*text == '^')) {
            buffer[length++] = *text;
        }
        buffer[length++] = *text;
    }
    buffer[length] = '\0';
    return length;
}

static void set_state (link_state_t next_state) {
    state = next_state;
    state_time = get_ticks_ms();
    last_request_time = 0;
    joined_time = 0;
}

static int key_rows (void) {
    int rows = 0;
    while ((rows < KEY_ROWS) && (keys[key_page][rows] != NULL)) {
        rows += 1;
    }
    return rows;
}

static void key_clamp (void) {
    int rows = key_rows();
    key_row = (key_row + rows) % rows;
    int cols = strlen(keys[key_page][key_row]);
    if (key_col >= cols) {
        key_col = cols - 1;
    }
}

static void type_into (char *buffer, size_t size, bool clear) {
    typing = buffer;
    typing_size = size;
    if (clear) {
        buffer[0] = '\0';
    }
    key_page = 0;
    key_row = 1;
    key_col = 0;
}

static void typing_append (char c) {
    size_t length = strlen(typing);
    if ((length + 1) < typing_size) {
        typing[length] = c;
        typing[length + 1] = '\0';
        sound_play_effect(SFX_SETTING);
    } else {
        sound_play_effect(SFX_ERROR);
    }
}

static void process_status (menu_t *menu) {
    if ((get_ticks_ms() - last_request_time) >= LINK_POLL_PERIOD_MS) {
        last_request_time = get_ticks_ms();
        usb_comm_link_request();
    }

    if (menu->actions.back) {
        sound_play_effect(SFX_EXIT);
        menu->next_mode = MENU_MODE_BROWSER;
    } else if (menu->actions.enter && usb_comm_link_status()->online) {
        sound_play_effect(SFX_ENTER);
        selected_network = 0;
        set_state(STATE_NETWORKS);
    } else if (menu->actions.options && usb_comm_link_status()->online) {
        sound_play_effect(SFX_ENTER);
        set_state(STATE_RA);
    }
}

static void process_networks (menu_t *menu) {
    const usb_comm_link_network_t *networks;
    int count = usb_comm_link_networks(&networks);

    // Ask on entry, and again if the answer got lost.
    if ((last_request_time == 0) || ((count < 0) && ((get_ticks_ms() - last_request_time) >= LINK_SCAN_RETRY_MS))) {
        last_request_time = get_ticks_ms();
        usb_comm_link_scan();
        count = -1;
    }

    if (menu->actions.back) {
        sound_play_effect(SFX_EXIT);
        set_state(STATE_STATUS);
    } else if (menu->actions.options) {
        sound_play_effect(SFX_SETTING);
        last_request_time = 0;
    } else if (count > 0) {
        if (menu->actions.go_up) {
            selected_network = (selected_network + count - 1) % count;
            sound_play_effect(SFX_CURSOR);
        } else if (menu->actions.go_down) {
            selected_network = (selected_network + 1) % count;
            sound_play_effect(SFX_CURSOR);
        } else if (menu->actions.enter) {
            sound_play_effect(SFX_ENTER);
            snprintf(network, sizeof(network), "%s", networks[selected_network % count].name);
            type_into(password, sizeof(password), true);
            set_state(STATE_PASSWORD);
        }
    }
}

/**
 * @brief Run the on-screen keyboard for a frame.
 *
 * @param menu Pointer to the menu structure.
 * @return 1 when Start confirmed the text, -1 when B was pressed on an empty text, 0 otherwise.
 */
static int process_keyboard (menu_t *menu) {
    int result = 0;

    if (menu->actions.go_up) {
        key_row -= 1;
        sound_play_effect(SFX_CURSOR);
    } else if (menu->actions.go_down) {
        key_row += 1;
        sound_play_effect(SFX_CURSOR);
    } else if (menu->actions.go_left) {
        key_clamp();
        int cols = strlen(keys[key_page][key_row]);
        key_col = (key_col + cols - 1) % cols;
        sound_play_effect(SFX_CURSOR);
    } else if (menu->actions.go_right) {
        key_clamp();
        key_col = (key_col + 1) % strlen(keys[key_page][key_row]);
        sound_play_effect(SFX_CURSOR);
    } else if (menu->actions.enter) {
        key_clamp();
        typing_append(keys[key_page][key_row][key_col]);
    } else if (menu->actions.lz_context) {
        typing_append(' ');
    } else if (menu->actions.options) {
        key_page = (key_page + 1) % KEY_PAGES;
        sound_play_effect(SFX_SETTING);
    } else if (menu->actions.back) {
        size_t length = strlen(typing);
        sound_play_effect(SFX_EXIT);
        if (length > 0) {
            typing[length - 1] = '\0';
        } else {
            result = -1;
        }
    } else if (menu->actions.settings) {
        sound_play_effect(SFX_ENTER);
        result = 1;
    }
    key_clamp();
    return result;
}

static void process_password (menu_t *menu) {
    int result = process_keyboard(menu);

    if (result > 0) {
        usb_comm_link_join(network, password);
        set_state(STATE_JOINING);
    } else if (result < 0) {
        set_state(STATE_NETWORKS);
    }
}

static void process_joining (menu_t *menu) {
    int result = usb_comm_link_join_result();
    bool timed_out = (result < 0) && ((get_ticks_ms() - state_time) >= LINK_JOIN_TIMEOUT_MS);

    if (result == 1) {
        if (joined_time == 0) {
            joined_time = get_ticks_ms();
        } else if ((get_ticks_ms() - joined_time) >= LINK_JOINED_HOLD_MS) {
            set_state(STATE_STATUS);
        }
    } else if (((result == 0) || timed_out) && menu->actions.back) {
        sound_play_effect(SFX_EXIT);
        set_state(STATE_PASSWORD);
    }
}

/** @brief Ask the Link for its RetroAchievements state now and then; false on the frame it does. */
static bool ra_poll (void) {
    if ((get_ticks_ms() - last_request_time) < LINK_POLL_PERIOD_MS) {
        return true;
    }
    last_request_time = get_ticks_ms();
    usb_comm_ra_request();
    return false;
}

static void process_ra (menu_t *menu) {
    const usb_comm_ra_status_t *ra = usb_comm_ra_status();

    // One request per frame: the answer to a button takes the place of this frame's poll.
    if (menu->actions.back) {
        sound_play_effect(SFX_EXIT);
        set_state(STATE_STATUS);
    } else if (!ra->valid) {
        ra_poll();
    } else if (menu->actions.enter) {
        sound_play_effect(SFX_SETTING);
        usb_comm_ra_enable(!ra->enabled);
        last_request_time = get_ticks_ms();
    } else if (menu->actions.options && (ra->items > 0)) {
        sound_play_effect(SFX_ENTER);
        ra_selected = 0;
        set_state(STATE_RA_LIST);
    } else if (menu->actions.settings) {
        sound_play_effect(SFX_ENTER);
        if (ra->user[0] != '\0') {
            usb_comm_ra_logout();
            last_request_time = get_ticks_ms();
        } else {
            type_into(ra_user, sizeof(ra_user), false);
            set_state(STATE_RA_USER);
        }
    } else {
        ra_poll();
    }
}

static void process_ra_user (menu_t *menu) {
    int result = process_keyboard(menu);

    if ((result > 0) && (ra_user[0] != '\0')) {
        type_into(ra_password, sizeof(ra_password), true);
        set_state(STATE_RA_PASSWORD);
    } else if (result < 0) {
        set_state(STATE_RA);
    }
}

static void process_ra_password (menu_t *menu) {
    int result = process_keyboard(menu);

    if ((result > 0) && (ra_password[0] != '\0')) {
        usb_comm_ra_login(ra_user, ra_password);
        ra_password[0] = '\0';
        set_state(STATE_RA_LOGIN);
        last_request_time = get_ticks_ms();
    } else if (result < 0) {
        type_into(ra_user, sizeof(ra_user), false);
        set_state(STATE_RA_USER);
    }
}

/** @brief Outcome of the login in progress: 1 logged in, 0 refused, -1 no answer, 2 still waiting. */
static int ra_login_outcome (void) {
    const usb_comm_ra_status_t *ra = usb_comm_ra_status();
    uint64_t waited = get_ticks_ms() - state_time;

    if (waited < RA_SETTLE_MS) {
        return 2;
    } else if ((ra->login == 0) && (ra->user[0] != '\0')) {
        return 1;
    } else if (ra->login == 2) {
        return 0;
    }
    return (waited >= RA_LOGIN_TIMEOUT_MS) ? -1 : 2;
}

static void process_ra_login (menu_t *menu) {
    int outcome = ra_login_outcome();

    if (outcome == 1) {
        set_state(STATE_RA);
    } else if ((outcome <= 0) && menu->actions.back) {
        sound_play_effect(SFX_EXIT);
        type_into(ra_user, sizeof(ra_user), false);
        set_state(STATE_RA_USER);
    } else if (outcome == 2) {
        ra_poll();
    }
}

static void process_ra_list (menu_t *menu) {
    const usb_comm_ra_item_t *items;
    int total = usb_comm_ra_status()->items;
    int first;
    int count = usb_comm_ra_items(&items, &first);

    if (menu->actions.back || (total <= 0)) {
        sound_play_effect(SFX_EXIT);
        set_state(STATE_RA);
        return;
    }

    if (menu->actions.go_up) {
        ra_selected = (ra_selected + total - 1) % total;
        sound_play_effect(SFX_CURSOR);
    } else if (menu->actions.go_down) {
        ra_selected = (ra_selected + 1) % total;
        sound_play_effect(SFX_CURSOR);
    } else if (menu->actions.go_left) {
        ra_selected = (ra_selected >= USB_COMM_RA_PAGE) ? (ra_selected - USB_COMM_RA_PAGE) : 0;
        sound_play_effect(SFX_CURSOR);
    } else if (menu->actions.go_right) {
        ra_selected = ((ra_selected + USB_COMM_RA_PAGE) < total) ? (ra_selected + USB_COMM_RA_PAGE) : (total - 1);
        sound_play_effect(SFX_CURSOR);
    }

    // Ask for the page the selection is on, and again if the answer got lost.
    int page = ra_selected - (ra_selected % USB_COMM_RA_PAGE);
    bool have_page = (count >= 0) && (first == page);
    if (!have_page && ((last_request_time == 0) || ((get_ticks_ms() - last_request_time) >= RA_SETTLE_MS))) {
        last_request_time = get_ticks_ms();
        usb_comm_ra_list(page);
    } else if (have_page) {
        last_request_time = 0;
    }
}

static void draw_status (void) {
    const usb_comm_link_status_t *link = usb_comm_link_status();
    char shown_network[sizeof(link->network) * 2];

    append_text(shown_network, sizeof(shown_network), 0, link->network);

    if (link->online) {
        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "\n"
            "\n"
            "Status:\n"
            "  Connected (firmware %s)\n\n"
            "Wi-Fi:\n"
            "  Network: %s\n"
            "  Address: %s\n"
            "  Signal:  %d dBm\n\n"
            "Clock:\n"
            "  %s\n",
            link->version,
            shown_network,
            link->address,
            link->signal,
            link->clock_synced ? "Set from the network" : "Not set from the network yet"
        );
        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "A: Wi-Fi setup\n"
            "B: Back"
        );
        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_RIGHT, VALIGN_TOP,
            "R: RetroAchievements\n"
        );
    } else {
        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "\n"
            "\n"
            "Status:\n"
            "  No Link found\n\n"
            "The SC64 Link is a Wi-Fi dongle plugged into the\n"
            "USB port of the flashcart.\n\n"
            "Diagnostics:\n"
            "  USB flashcart type: %d\n"
            "  Requests sent: %d (last result %d)\n",
            usb_getcart(),
            usb_comm_link_request_count(),
            usb_comm_link_request_result()
        );
        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "\n"
            "B: Back"
        );
    }
}

static void draw_networks (void) {
    const usb_comm_link_network_t *networks;
    int count = usb_comm_link_networks(&networks);
    char list[USB_COMM_LINK_MAX_NETWORKS * 90] = "";
    size_t length = 0;

    for (int i = 0; i < count; i++) {
        char shown_name[sizeof(networks[i].name) * 2];
        append_text(shown_name, sizeof(shown_name), 0, networks[i].name);
        length += snprintf(
            list + length, sizeof(list) - length, "%s %-32s %4d dBm\n",
            (i == (selected_network % count)) ? ">" : " ", shown_name, networks[i].signal
        );
    }

    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "\n"
        "\n"
        "Choose a Wi-Fi network:\n\n"
        "%s",
        (count < 0) ? "Searching..." : ((count == 0) ? "No networks found." : list)
    );
    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "A: Select\n"
        "B: Back"
    );
    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_RIGHT, VALIGN_TOP,
        "\n"
        "R: Search again"
    );
}

/**
 * @brief Draw the on-screen keyboard under two lines: what it is for and the text typed.
 *
 * @param context_label Label of the first line.
 * @param context What the text is typed for.
 * @param label Label of the text being typed.
 * @param confirm What Start does.
 */
static void draw_keyboard (const char *context_label, const char *context, const char *label, const char *confirm) {
    char keyboard[KEY_ROWS * 64] = "";
    char shown_context[128];
    char shown_typing[(MAX_PASSWORD_LENGTH + 1) * 2];
    size_t length = 0;

    append_text(shown_context, sizeof(shown_context), 0, context);
    append_text(shown_typing, sizeof(shown_typing), 0, typing);

    for (int row = 0; row < key_rows(); row++) {
        const char *line = keys[key_page][row];
        length = append_text(keyboard, sizeof(keyboard), length, "  ");
        for (int col = 0; line[col] != '\0'; col++) {
            bool selected = (row == key_row) && (col == key_col);
            char key[4] = { selected ? '[' : ' ', line[col], selected ? ']' : ' ', '\0' };
            length = append_text(keyboard, sizeof(keyboard), length, key);
        }
        length = append_text(keyboard, sizeof(keyboard), length, "\n\n");
    }

    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "\n"
        "\n"
        "%-9s %s\n"
        "%-9s %s_\n\n"
        "%s",
        context_label,
        shown_context,
        label,
        shown_typing,
        keyboard
    );
    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "A: Type   L|Z: Space   R: %s\n"
        "B: Delete",
        key_page_names[(key_page + 1) % KEY_PAGES]
    );
    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_RIGHT, VALIGN_TOP,
        "\n"
        "Start: %s",
        confirm
    );
}

static void draw_joining (void) {
    int result = usb_comm_link_join_result();
    bool timed_out = (result < 0) && ((get_ticks_ms() - state_time) >= LINK_JOIN_TIMEOUT_MS);
    const char *message = "Connecting...";
    char shown_network[sizeof(network) * 2];

    append_text(shown_network, sizeof(shown_network), 0, network);

    if (result == 1) {
        message = "Connected. The network was saved.";
    } else if (result == 0) {
        message = "Could not connect. Check the password.\nThe Link stays on the network it had.";
    } else if (timed_out) {
        message = "No answer from the Link.";
    }

    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "\n"
        "\n"
        "Network: %s\n\n"
        "%s\n",
        shown_network,
        message
    );
    if ((result == 0) || timed_out) {
        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "\n"
            "B: Back"
        );
    }
}

static void draw_ra (void) {
    const usb_comm_ra_status_t *ra = usb_comm_ra_status();
    char shown_user[sizeof(ra->user) * 2];
    char shown_game[sizeof(ra->game) * 2];

    if (!ra->valid) {
        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "\n"
            "\n"
            "RetroAchievements:\n"
            "  Asking the Link...\n\n"
            "No answer means its firmware is older than 0.8.\n"
        );
        ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_LEFT, VALIGN_TOP, "\nB: Back");
        return;
    }

    append_text(shown_user, sizeof(shown_user), 0, ra->user);
    append_text(shown_game, sizeof(shown_game), 0, ra->game);

    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "\n"
        "\n"
        "RetroAchievements account:\n"
        "  %s\n\n"
        "Achievements in games:\n"
        "  %s\n\n"
        "Last game:\n"
        "  %s\n"
        "  %d of %d achievements unlocked\n",
        (ra->user[0] != '\0') ? shown_user : "Not logged in",
        ra->enabled ? "On" : "Off (games run untouched)",
        (ra->game[0] != '\0') ? shown_game : "None yet",
        ra->unlocked,
        ra->total
    );
    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "A: Turn %s\n"
        "B: Back",
        ra->enabled ? "off" : "on"
    );
    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_RIGHT, VALIGN_TOP,
        "%s\n"
        "Start: Log %s",
        (ra->items > 0) ? "R: Achievements" : "",
        (ra->user[0] != '\0') ? "out" : "in"
    );
}

static void draw_ra_login (void) {
    int outcome = ra_login_outcome();
    char shown_user[sizeof(ra_user) * 2];

    append_text(shown_user, sizeof(shown_user), 0, ra_user);

    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "\n"
        "\n"
        "User: %s\n\n"
        "%s\n",
        shown_user,
        (outcome == 0) ? "Could not log in. Check the user name and the password."
            : ((outcome < 0) ? "No answer from the Link." : "Logging in...")
    );
    if (outcome <= 0) {
        ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_LEFT, VALIGN_TOP, "\nB: Back");
    }
}

static void draw_ra_list (void) {
    const usb_comm_ra_status_t *ra = usb_comm_ra_status();
    const usb_comm_ra_item_t *items;
    int first;
    int count = usb_comm_ra_items(&items, &first);
    int page = ra_selected - (ra_selected % USB_COMM_RA_PAGE);
    char list[USB_COMM_RA_PAGE * 120] = "";
    char shown_game[sizeof(ra->game) * 2];
    char shown_description[sizeof(items[0].description) * 2] = "";
    size_t length = 0;

    append_text(shown_game, sizeof(shown_game), 0, ra->game);

    if ((count < 0) || (first != page)) {
        snprintf(list, sizeof(list), "Loading...\n");
    } else {
        for (int i = 0; i < count; i++) {
            bool selected = ((first + i) == ra_selected);
            char shown_title[sizeof(items[i].title) * 2];
            append_text(shown_title, sizeof(shown_title), 0, items[i].title);
            length += snprintf(
                list + length, sizeof(list) - length, "%s %s %3d  %s\n",
                selected ? ">" : " ", items[i].unlocked ? "[x]" : "[ ]", items[i].points, shown_title
            );
            if (selected) {
                append_text(shown_description, sizeof(shown_description), 0, items[i].description);
            }
        }
    }

    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "\n"
        "\n"
        "%s: %d of %d unlocked\n\n"
        "%s\n"
        "%s\n",
        shown_game,
        ra->unlocked,
        ra->total,
        list,
        shown_description
    );
    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "Up|Down: Achievement %d of %d\n"
        "B: Back",
        ra_selected + 1,
        ra->items
    );
    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_RIGHT, VALIGN_TOP,
        "\n"
        "Left|Right: Page"
    );
}

static void process (menu_t *menu) {
    switch (state) {
        case STATE_STATUS: process_status(menu); break;
        case STATE_NETWORKS: process_networks(menu); break;
        case STATE_PASSWORD: process_password(menu); break;
        case STATE_JOINING: process_joining(menu); break;
        case STATE_RA: process_ra(menu); break;
        case STATE_RA_USER: process_ra_user(menu); break;
        case STATE_RA_PASSWORD: process_ra_password(menu); break;
        case STATE_RA_LOGIN: process_ra_login(menu); break;
        case STATE_RA_LIST: process_ra_list(menu); break;
    }
}

static void draw (menu_t *menu, surface_t *d) {
    rdpq_attach(d, NULL);

    ui_components_background_draw();

    ui_components_layout_draw();

    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_CENTER, VALIGN_TOP,
        "SC64 LINK"
        "\n"
        "\n"
    );

    switch (state) {
        case STATE_STATUS: draw_status(); break;
        case STATE_NETWORKS: draw_networks(); break;
        case STATE_PASSWORD: draw_keyboard("Network:", network, "Password:", "Connect"); break;
        case STATE_JOINING: draw_joining(); break;
        case STATE_RA: draw_ra(); break;
        case STATE_RA_USER: draw_keyboard("Account:", "RetroAchievements", "User:", "Next"); break;
        case STATE_RA_PASSWORD: draw_keyboard("User:", ra_user, "Password:", "Log in"); break;
        case STATE_RA_LOGIN: draw_ra_login(); break;
        case STATE_RA_LIST: draw_ra_list(); break;
    }

    rdpq_detach_show();
}


void view_link_init (menu_t *menu) {
    set_state(STATE_STATUS);
}

void view_link_display (menu_t *menu, surface_t *display) {
    process(menu);
    draw(menu, display);
}
