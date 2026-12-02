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

typedef enum {
    STATE_STATUS,
    STATE_NETWORKS,
    STATE_PASSWORD,
    STATE_JOINING,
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

static void password_append (char c) {
    size_t length = strlen(password);
    if (length < MAX_PASSWORD_LENGTH) {
        password[length] = c;
        password[length + 1] = '\0';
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
            password[0] = '\0';
            key_page = 0;
            key_row = 1;
            key_col = 0;
            set_state(STATE_PASSWORD);
        }
    }
}

static void process_password (menu_t *menu) {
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
        password_append(keys[key_page][key_row][key_col]);
    } else if (menu->actions.lz_context) {
        password_append(' ');
    } else if (menu->actions.options) {
        key_page = (key_page + 1) % KEY_PAGES;
        sound_play_effect(SFX_SETTING);
    } else if (menu->actions.back) {
        size_t length = strlen(password);
        sound_play_effect(SFX_EXIT);
        if (length > 0) {
            password[length - 1] = '\0';
        } else {
            set_state(STATE_NETWORKS);
            return;
        }
    } else if (menu->actions.settings) {
        sound_play_effect(SFX_ENTER);
        usb_comm_link_join(network, password);
        set_state(STATE_JOINING);
        return;
    }
    key_clamp();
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

static void draw_password (void) {
    char keyboard[KEY_ROWS * 64] = "";
    char shown_network[sizeof(network) * 2];
    char shown_password[sizeof(password) * 2];
    size_t length = 0;

    append_text(shown_network, sizeof(shown_network), 0, network);
    append_text(shown_password, sizeof(shown_password), 0, password);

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
        "Network:  %s\n"
        "Password: %s_\n\n"
        "%s",
        shown_network,
        shown_password,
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
        "Start: Connect"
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

static void process (menu_t *menu) {
    switch (state) {
        case STATE_STATUS: process_status(menu); break;
        case STATE_NETWORKS: process_networks(menu); break;
        case STATE_PASSWORD: process_password(menu); break;
        case STATE_JOINING: process_joining(menu); break;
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
        case STATE_PASSWORD: draw_password(); break;
        case STATE_JOINING: draw_joining(); break;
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
