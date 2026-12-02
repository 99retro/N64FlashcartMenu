#include "views.h"
#include "../sound.h"
#include "../usb_comm.h"
#include <usb.h>

/** @brief How often the dongle is asked for its status while the view is open. */
#define LINK_POLL_PERIOD_MS (1000)

static uint64_t last_request_time;


static void process (menu_t *menu) {
    if ((get_ticks_ms() - last_request_time) >= LINK_POLL_PERIOD_MS) {
        last_request_time = get_ticks_ms();
        usb_comm_link_request();
    }

    if (menu->actions.back) {
        sound_play_effect(SFX_EXIT);
        menu->next_mode = MENU_MODE_BROWSER;
    }
}

static void draw (menu_t *menu, surface_t *d) {
    const usb_comm_link_status_t *link = usb_comm_link_status();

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
            link->network,
            link->address,
            link->signal,
            link->clock_synced ? "Set from the network" : "Not set from the network yet"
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
    }

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "\n"
        "B: Back"
    );

    rdpq_detach_show();
}


void view_link_init (menu_t *menu) {
    last_request_time = 0;
}

void view_link_display (menu_t *menu, surface_t *display) {
    process(menu);
    draw(menu, display);
}
