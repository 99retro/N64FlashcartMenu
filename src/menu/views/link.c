#include <string.h>
#include <usb.h>

#include "views.h"
#include "link_lang.h"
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
    STATE_DRIVE,
    STATE_ONLINE_CHOICE,
    STATE_ONLINE_CODE,
    STATE_ONLINE,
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
/** @brief What the QR code on the screen says, and when the Link was asked for it. */
static char qr_text[128];
static uint64_t qr_asked;
/** @brief The game "play online" was asked for, and whether the view is to open on it. */
static char online_path[256];
static bool online_wanted;
/** @brief The code of another console's room, as typed, and whether this console is in one. */
static char online_code[7];
static bool online_guest;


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

/**
 * @brief Draw the QR code of a text, its top right corner at a point.
 *
 * The Link encodes it: asked once per text, and again after a few seconds without an answer.
 * Until the answer is in nothing is drawn.
 *
 * @param text What the code says.
 * @param right X of its right edge, light border included.
 * @param top Y of its top edge.
 */
static void draw_qr (const char *text, int right, int top) {
    const usb_comm_qr_t *qr = usb_comm_qr();

    if (strcmp(qr_text, text) != 0) {
        snprintf(qr_text, sizeof(qr_text), "%s", text);
        usb_comm_qr_request(text);
        qr_asked = get_ticks_ms();
        return;
    }
    if (!qr->valid) {
        if ((get_ticks_ms() - qr_asked) > 3000) {
            usb_comm_qr_request(text);
            qr_asked = get_ticks_ms();
        }
        return;
    }
    if (qr->size == 0) {
        return;
    }

    int scale = (qr->size <= 33) ? 4 : 3;
    int quiet = 3 * scale;
    int side = qr->size * scale;
    int x0 = right - quiet - side;
    int y0 = top + quiet;

    rdpq_mode_push();
        rdpq_set_mode_fill(RGBA32(0xFF, 0xFF, 0xFF, 0xFF));
        rdpq_fill_rectangle(x0 - quiet, top, right, top + side + (2 * quiet));
        rdpq_set_mode_fill(RGBA32(0x00, 0x00, 0x00, 0xFF));
        for (int y = 0; y < qr->size; y++) {
            int start = -1;
            for (int x = 0; x <= qr->size; x++) {           // dark modules in a row are one rectangle
                bool dark = (x < qr->size) && ((qr->rows[y][x / 8] >> (7 - (x % 8))) & 1);
                if (dark && (start < 0)) {
                    start = x;
                } else if (!dark && (start >= 0)) {
                    rdpq_fill_rectangle(x0 + (start * scale), y0 + (y * scale), x0 + (x * scale), y0 + ((y + 1) * scale));
                    start = -1;
                }
            }
        }
    rdpq_mode_pop();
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
    } else if (menu->actions.settings && usb_comm_link_status()->online) {
        sound_play_effect(SFX_ENTER);
        set_state(STATE_DRIVE);
    } else if (menu->actions.lz_context && usb_comm_link_status()->online) {
        // The Link keeps the language (its box over the game uses it too) and reports it back.
        sound_play_effect(SFX_SETTING);
        usb_comm_link_language(link_lang_next());
        last_request_time = get_ticks_ms();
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
            link_text(LS_STATUS_ONLINE),
            link->version,
            shown_network,
            link->address,
            link->signal,
            link_text(link->clock_synced ? LS_CLOCK_SET : LS_CLOCK_NOT_SET)
        );
        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            link_text(LS_STATUS_ACTIONS)
        );
        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_RIGHT, VALIGN_TOP,
            link_text(LS_STATUS_ACTIONS_RIGHT),
            link_text(LS_LANGUAGE_NAME)
        );
        if (link->address[0] != '\0') {                     // the web interface, for a phone's camera
            char web[40];
            snprintf(web, sizeof(web), "http://%s/", link->address);
            ui_components_main_text_draw(STL_DEFAULT, ALIGN_RIGHT, VALIGN_TOP, "\n\n%s", link_text(LS_QR_WEB));
            draw_qr(web, 600, 104);
        }
    } else {
        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            link_text(LS_STATUS_OFFLINE),
            usb_getcart(),
            usb_comm_link_request_count(),
            usb_comm_link_request_result()
        );
        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            link_text(LS_BACK)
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
        link_text(LS_NETWORKS),
        (count < 0) ? link_text(LS_SEARCHING) : ((count == 0) ? link_text(LS_NO_NETWORKS) : list)
    );
    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        link_text(LS_NETWORKS_ACTIONS)
    );
    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_RIGHT, VALIGN_TOP,
        link_text(LS_SEARCH_AGAIN)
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
        link_text(LS_KEYBOARD_ACTIONS),
        key_page_names[(key_page + 1) % KEY_PAGES]
    );
    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_RIGHT, VALIGN_TOP,
        link_text(LS_START),
        confirm
    );
}

static void draw_joining (void) {
    int result = usb_comm_link_join_result();
    bool timed_out = (result < 0) && ((get_ticks_ms() - state_time) >= LINK_JOIN_TIMEOUT_MS);
    const char *message = link_text(LS_CONNECTING);
    char shown_network[sizeof(network) * 2];

    append_text(shown_network, sizeof(shown_network), 0, network);

    if (result == 1) {
        message = link_text(LS_JOINED);
    } else if (result == 0) {
        message = link_text(LS_JOIN_FAILED);
    } else if (timed_out) {
        message = link_text(LS_NO_ANSWER);
    }

    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        link_text(LS_JOINING),
        shown_network,
        message
    );
    if ((result == 0) || timed_out) {
        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            link_text(LS_BACK)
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
            link_text(LS_RA_ASKING)
        );
        ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_LEFT, VALIGN_TOP, link_text(LS_BACK));
        return;
    }

    append_text(shown_user, sizeof(shown_user), 0, ra->user);
    append_text(shown_game, sizeof(shown_game), 0, ra->game);

    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        link_text(LS_RA),
        (ra->user[0] != '\0') ? shown_user : link_text(LS_NOT_LOGGED_IN),
        link_text(ra->enabled ? LS_ON : LS_OFF),
        (ra->game[0] != '\0') ? shown_game : link_text(LS_NONE_YET),
        ra->unlocked,
        ra->total
    );
    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        link_text(ra->enabled ? LS_RA_TURN_OFF : LS_RA_TURN_ON)
    );
    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_RIGHT, VALIGN_TOP,
        "%s\n"
        "%s",
        (ra->items > 0) ? link_text(LS_RA_LIST_KEY) : "",
        link_text((ra->user[0] != '\0') ? LS_RA_LOG_OUT : LS_RA_LOG_IN)
    );
    if (ra->user[0] != '\0') {
        // The account is the player's page there: the games played, the history, the achievements.
        char profile[sizeof(ra->user) + 40];
        snprintf(profile, sizeof(profile), "https://retroachievements.org/user/%s", ra->user);
        ui_components_main_text_draw(STL_DEFAULT, ALIGN_RIGHT, VALIGN_TOP, "\n\n%s", link_text(LS_QR_PROFILE));
        draw_qr(profile, 600, 104);
    }
}

static void draw_ra_login (void) {
    int outcome = ra_login_outcome();
    char shown_user[sizeof(ra_user) * 2];

    append_text(shown_user, sizeof(shown_user), 0, ra_user);

    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        link_text(LS_RA_LOGIN),
        shown_user,
        link_text((outcome == 0) ? LS_LOGIN_FAILED : ((outcome < 0) ? LS_NO_ANSWER : LS_LOGGING_IN))
    );
    if (outcome <= 0) {
        ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_LEFT, VALIGN_TOP, link_text(LS_BACK));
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
        snprintf(list, sizeof(list), "%s", link_text(LS_LOADING));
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
        link_text(LS_RA_LIST),
        shown_game,
        ra->unlocked,
        ra->total,
        list,
        shown_description
    );
    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        link_text(LS_RA_LIST_ACTIONS),
        ra_selected + 1,
        ra->items
    );
    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_RIGHT, VALIGN_TOP,
        link_text(LS_RA_LIST_PAGE)
    );
}

/** @brief The save copies in Google Drive: A connects (a code to scan or type), Start disconnects. */
static void process_drive (menu_t *menu) {
    const usb_comm_drive_status_t *drive = usb_comm_drive_status();

    if (menu->actions.back) {
        sound_play_effect(SFX_EXIT);
        set_state(STATE_STATUS);
    } else if (menu->actions.enter && drive->valid && ((drive->state == 0) || (drive->state == 4))) {
        sound_play_effect(SFX_ENTER);
        usb_comm_drive_connect();
        last_request_time = get_ticks_ms();
    } else if (menu->actions.settings && drive->valid && (drive->state == 3)) {
        sound_play_effect(SFX_SETTING);
        usb_comm_drive_disconnect();
        last_request_time = get_ticks_ms();
    } else if ((get_ticks_ms() - last_request_time) >= LINK_POLL_PERIOD_MS) {
        last_request_time = get_ticks_ms();
        usb_comm_drive_request();
    }
}

static void draw_drive (void) {
    const usb_comm_drive_status_t *drive = usb_comm_drive_status();
    char detail[360];
    char shown_account[sizeof(drive->account) * 2];
    const char *status = link_text(LS_DRIVE_ASKING);
    char *left = link_text(LS_BACK);
    char *right = "";

    detail[0] = '\0';
    append_text(shown_account, sizeof(shown_account), 0, drive->account);
    if (!drive->valid) {
        status = link_text(LS_LOADING);
    } else if (drive->state == 2) {
        // The page's address without the scheme, as it would be typed.
        const char *address = strstr(drive->address, "://");
        address = (address != NULL) ? (address + 3) : drive->address;
        if (strncmp(address, "www.", 4) == 0) {
            address += 4;
        }
        status = link_text(LS_DRIVE_WAITING);
        snprintf(detail, sizeof(detail), link_text(LS_DRIVE_CODE), address, drive->code);
    } else if (drive->state == 3) {
        status = link_text(LS_DRIVE_ON);
        snprintf(detail, sizeof(detail), link_text(LS_DRIVE_ON_NOTE),
            (drive->account[0] != '\0') ? shown_account : "Google",
            (drive->last[0] != '\0') ? drive->last : link_text(LS_DRIVE_NEVER));
        right = link_text(LS_DRIVE_DISCONNECT);
    } else if (drive->state != 1) {
        status = link_text((drive->state == 4) ? LS_DRIVE_FAILED : LS_DRIVE_OFF);
        snprintf(detail, sizeof(detail), "%s", link_text(LS_DRIVE_OFF_NOTE));
        left = link_text(LS_DRIVE_CONNECT);
    }

    ui_components_main_text_draw(STL_DEFAULT, ALIGN_LEFT, VALIGN_TOP, link_text(LS_DRIVE), status, detail);
    ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_LEFT, VALIGN_TOP, left);
    ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_RIGHT, VALIGN_TOP, right);
    if (drive->valid && (drive->state == 2) && (drive->address[0] != '\0')) {
        char scan[160];
        snprintf(scan, sizeof(scan), "%s?user_code=%s", drive->address, drive->code);
        draw_qr(scan, 600, 104);
    }
}

/** @brief How many players the room has, as last reported. */
static int online_players (void) {
    int count = 0;
    for (int i = 0; i < 4; i++) {
        count += (usb_comm_online_status()->players[i][0] != '\0');
    }
    return count;
}

/** @brief The game's name for the screen: its file name without the folders and the extension. */
static void online_game (char *game, size_t size) {
    char *name = strrchr(online_path, '/');
    append_text(game, size, 0, (name != NULL) ? (name + 1) : online_path);
    char *extension = strrchr(game, '.');
    if (extension != NULL) {
        *extension = '\0';
    }
}

/** @brief Open a room for the game, or enter another console's with its code. */
static void process_online_choice (menu_t *menu) {
    if (menu->actions.back) {
        sound_play_effect(SFX_EXIT);
        menu->next_mode = MENU_MODE_BROWSER;
    } else if (menu->actions.enter) {
        sound_play_effect(SFX_ENTER);
        online_guest = false;
        usb_comm_online_open(online_path);
        set_state(STATE_ONLINE);
        last_request_time = get_ticks_ms();
    } else if (menu->actions.options) {
        sound_play_effect(SFX_ENTER);
        type_into(online_code, sizeof(online_code), true);
        set_state(STATE_ONLINE_CODE);
    }
}

static void process_online_code (menu_t *menu) {
    int result = process_keyboard(menu);

    if ((result > 0) && (strlen(online_code) == (sizeof(online_code) - 1))) {
        online_guest = true;
        usb_comm_online_join(online_code, online_path);
        set_state(STATE_ONLINE);
        last_request_time = get_ticks_ms();
    } else if (result < 0) {
        set_state(STATE_ONLINE_CHOICE);
    }
}

/** @brief The online room: asked about every second; B closes or leaves it. The Link starts the game. */
static void process_online (menu_t *menu) {
    const usb_comm_online_status_t *online = usb_comm_online_status();

    if (menu->actions.back) {
        sound_play_effect(SFX_EXIT);
        usb_comm_online_close();
        menu->next_mode = MENU_MODE_BROWSER;
    } else if (menu->actions.enter && !online_guest && online->valid && (online->state == 3) && (online_players() > 1)) {
        // This console's room: whoever is in plays (an emulator that made its own starts it itself).
        sound_play_effect(SFX_ENTER);
        usb_comm_online_start();
        last_request_time = get_ticks_ms();
    } else if ((get_ticks_ms() - last_request_time) >= LINK_POLL_PERIOD_MS) {
        last_request_time = get_ticks_ms();
        usb_comm_online_request();
    }
}

static void draw_online (void) {
    const usb_comm_online_status_t *online = usb_comm_online_status();
    char game[sizeof(online_path) * 2 + 120];
    char names[160];
    char status[420];
    size_t length = 0;

    online_game(game, sizeof(online_path) * 2);
    if (online->valid && (online->known >= 0)) {            // under the game: whether it is known to work
        size_t used = strlen(game);
        snprintf(game + used, sizeof(game) - used, "\n  %s", link_text(online->known ? LS_ONLINE_KNOWN : LS_ONLINE_UNTRIED));
    }

    names[0] = '\0';
    for (int i = 0; i < 4; i++) {
        if (online->players[i][0] == '\0') {
            continue;
        }
        if (length > 0) {
            length = append_text(names, sizeof(names), length, ", ");
        }
        // "console" is the room's own: this one when it opened the room, the owner's in someone else's.
        bool console = (strcmp(online->players[i], "console") == 0);
        length = append_text(names, sizeof(names), length,
            console ? link_text(online_guest ? LS_ONLINE_OWNER : LS_ONLINE_CONSOLE) : online->players[i]);
    }

    if (!online->valid) {
        snprintf(status, sizeof(status), "%s", link_text(LS_ONLINE_ASKING));
    } else if (online->state == 1) {
        snprintf(status, sizeof(status), link_text(LS_ONLINE_READING), online->progress);
    } else if (online->state == 2) {
        snprintf(status, sizeof(status), "%s", link_text(online_guest ? LS_ONLINE_ENTERING : LS_ONLINE_OPENING));
    } else if ((online->state == 3) && online_guest) {
        snprintf(status, sizeof(status), link_text(LS_ONLINE_GUEST), names);
    } else if ((online->state == 3) && (online->code[0] != '\0')) {
        snprintf(status, sizeof(status), link_text(LS_ONLINE_CODE), online->code, names);
    } else if (online->state == 3) {
        snprintf(status, sizeof(status), link_text(LS_ONLINE_LAN), names);
    } else if (online->state == 4) {
        snprintf(status, sizeof(status), "%s", link_text(LS_ONLINE_STARTING));
    } else {
        snprintf(status, sizeof(status), "%s", link_text(online_guest ? LS_ONLINE_GUEST_FAILED : LS_ONLINE_FAILED));
    }

    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        link_text(LS_ONLINE),
        game,
        status
    );
    if (!online_guest && online->valid && (online->state == 3) && (online->code[0] != '\0')) {
        // An invitation to pass on: the project's page, with the room's code.
        char invitation[80];
        snprintf(invitation, sizeof(invitation), "https://99retro.github.io/sc64-link/join.html#%s", online->code);
        draw_qr(invitation, 600, 150);                      // (under the game's name, which may be a long line)
    }
    bool can_start = !online_guest && online->valid && (online->state == 3) && (online_players() > 1);
    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        link_text(can_start ? LS_ONLINE_START : online_guest ? LS_ONLINE_LEAVE : LS_ONLINE_ACTIONS)
    );
}

static void draw_online_choice (void) {
    char game[sizeof(online_path) * 2];

    online_game(game, sizeof(game));
    ui_components_main_text_draw(STL_DEFAULT, ALIGN_LEFT, VALIGN_TOP, link_text(LS_ONLINE_CHOICE), game);
    ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_LEFT, VALIGN_TOP, link_text(LS_ONLINE_CHOICE_ACTIONS));
    ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_RIGHT, VALIGN_TOP, link_text(LS_ONLINE_CHOICE_RIGHT));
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
        case STATE_DRIVE: process_drive(menu); break;
        case STATE_ONLINE_CHOICE: process_online_choice(menu); break;
        case STATE_ONLINE_CODE: process_online_code(menu); break;
        case STATE_ONLINE: process_online(menu); break;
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
        case STATE_PASSWORD: draw_keyboard(link_text(LS_NETWORK_LABEL), network, link_text(LS_PASSWORD_LABEL), link_text(LS_CONNECT)); break;
        case STATE_JOINING: draw_joining(); break;
        case STATE_RA: draw_ra(); break;
        case STATE_RA_USER: draw_keyboard(link_text(LS_ACCOUNT_LABEL), "RetroAchievements", link_text(LS_USER_LABEL), link_text(LS_NEXT)); break;
        case STATE_RA_PASSWORD: draw_keyboard(link_text(LS_USER_LABEL), ra_user, link_text(LS_PASSWORD_LABEL), link_text(LS_LOG_IN)); break;
        case STATE_RA_LOGIN: draw_ra_login(); break;
        case STATE_RA_LIST: draw_ra_list(); break;
        case STATE_DRIVE: draw_drive(); break;
        case STATE_ONLINE_CHOICE: draw_online_choice(); break;
        case STATE_ONLINE_CODE: {
            char game[sizeof(online_path) * 2];
            online_game(game, sizeof(game));
            draw_keyboard(link_text(LS_ONLINE_GAME_LABEL), game, link_text(LS_ONLINE_CODE_LABEL), link_text(LS_ONLINE_ENTER));
            break;
        }
        case STATE_ONLINE: draw_online(); break;
    }

    rdpq_detach_show();
}


void view_link_online (const char *path) {
    snprintf(online_path, sizeof(online_path), "%s", path);
    online_wanted = true;
}

void view_link_init (menu_t *menu) {
    if (online_wanted) {
        online_wanted = false;
        set_state(STATE_ONLINE_CHOICE);
        return;
    }
    set_state(STATE_STATUS);
}

void view_link_display (menu_t *menu, surface_t *display) {
    link_lang_set(usb_comm_link_status()->language);
    process(menu);
    draw(menu, display);
}
