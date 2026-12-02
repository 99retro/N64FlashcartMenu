/**
 * @file usb_comm.h
 * @brief USB communication subsystem
 * @ingroup menu
 *
 * This file contains the declarations for the USB communication subsystem
 * used in the menu system.
 */

#ifndef USB_COMM_H__
#define USB_COMM_H__

#include "menu_state.h"

/** @brief Status reported by an SC64 Link dongle attached to the flashcart USB port. */
typedef struct {
    /** @brief A status report arrived in the last few seconds. */
    bool online;
    /** @brief Link firmware version. */
    char version[16];
    /** @brief Wi-Fi network name. */
    char network[40];
    /** @brief IP address on that network. */
    char address[20];
    /** @brief Wi-Fi signal in dBm, 0 when unknown. */
    int signal;
    /** @brief The Link has set the flashcart RTC from network time. */
    bool clock_synced;
} usb_comm_link_status_t;

/** @brief How many Wi-Fi networks the SC64 Link reports at most. */
#define USB_COMM_LINK_MAX_NETWORKS  (8)

/** @brief A Wi-Fi network in range of the SC64 Link. */
typedef struct {
    /** @brief Network name. */
    char name[33];
    /** @brief Signal in dBm. */
    int signal;
} usb_comm_link_network_t;

/**
 * @brief Poll the USB communication subsystem.
 *
 * This function polls the USB communication subsystem to handle any
 * incoming or outgoing data.
 *
 * @param menu Pointer to the menu structure.
 */
void usb_comm_poll(menu_t *menu);

/**
 * @brief Apply the buttons pressed through USB to this frame's actions.
 *
 * Call it right after the controller actions were read.
 *
 * @param menu Pointer to the menu structure.
 */
void usb_comm_inject_actions(menu_t *menu);

/**
 * @brief Ask the SC64 Link dongle for its status.
 *
 * The answer arrives later through usb_comm_poll().
 */
void usb_comm_link_request(void);

/**
 * @brief Get the last status reported by the SC64 Link dongle.
 *
 * @return Pointer to the status; `online` is false when no dongle answered recently.
 */
const usb_comm_link_status_t *usb_comm_link_status(void);

/**
 * @brief Ask the SC64 Link dongle to look for Wi-Fi networks.
 *
 * The list arrives later through usb_comm_poll().
 */
void usb_comm_link_scan(void);

/**
 * @brief Get the Wi-Fi networks found by the last scan.
 *
 * @param networks Set to the list of networks.
 * @return Number of networks, or -1 while the answer has not arrived.
 */
int usb_comm_link_networks(const usb_comm_link_network_t **networks);

/**
 * @brief Ask the SC64 Link dongle to join a Wi-Fi network.
 *
 * @param network Network name.
 * @param password Network password.
 */
void usb_comm_link_join(const char *network, const char *password);

/**
 * @brief Outcome of the last join request.
 *
 * @return 1 connected, 0 could not connect, -1 while the answer has not arrived.
 */
int usb_comm_link_join_result(void);

/**
 * @brief Result of the last status request (diagnostics).
 *
 * @return 1 sent, 0 not sent (no USB capable flashcart or unread data pending), -1 timed out.
 */
int usb_comm_link_request_result(void);

/**
 * @brief Number of status requests made since boot (diagnostics).
 *
 * @return Request count.
 */
int usb_comm_link_request_count(void);

#endif /* USB_COMM_H__ */
