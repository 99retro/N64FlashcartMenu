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
    /** @brief Language the Link is set to ("en", "pt", ...); empty from a Link that does not say. */
    char language[4];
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

/** @brief RetroAchievements on the SC64 Link, as it last reported it. */
typedef struct {
    /** @brief A report arrived since boot. */
    bool valid;
    /** @brief Achievements are being tracked (off: games run untouched). */
    bool enabled;
    /** @brief Account the Link is logged in with, empty when it is not. */
    char user[33];
    /** @brief Login asked for from here: 0 idle or done, 1 in progress, 2 failed. */
    int login;
    /** @brief Last game the Link tracked, empty when none. */
    char game[49];
    /** @brief Achievements unlocked in that game. */
    int unlocked;
    /** @brief Achievements that game has. */
    int total;
    /** @brief Entries of its achievement list that can be asked for. */
    int items;
} usb_comm_ra_status_t;

/** @brief Online play on the SC64 Link (its netplay room), as it last reported it. */
typedef struct {
    /** @brief A report arrived since the room was asked for. */
    bool valid;
    /** @brief 0 no room, 1 reading the game, 2 opening the room, 3 room open, 4 playing, 5 failed. */
    int state;
    /** @brief Percent of the game read, while the state is 1. */
    int progress;
    /** @brief Room code for players elsewhere; empty when the room is on this network only. */
    char code[8];
    /** @brief Player names by player number, empty where there is nobody; "console" is the room's own. */
    char players[4][24];
    /** @brief The game is known to work online: 1 yes, 0 not tried, -1 not looked up (yet, or an older Link). */
    int known;
} usb_comm_online_status_t;

/** @brief Largest QR code the SC64 Link is asked for (version 8: 49 modules a side). */
#define USB_COMM_QR_MAX     (49)

/** @brief A QR code encoded by the SC64 Link, for the menu to draw. */
typedef struct {
    /** @brief The answer to the last request arrived. */
    bool valid;
    /** @brief Modules a side; 0 when the text did not fit. */
    int size;
    /** @brief The modules, row by row: a dark one is a 1, the first of a row the top bit. */
    uint8_t rows[USB_COMM_QR_MAX][(USB_COMM_QR_MAX + 7) / 8];
} usb_comm_qr_t;

/** @brief The save copies in Google Drive on the SC64 Link, as it last reported them. */
typedef struct {
    /** @brief A report arrived since boot. */
    bool valid;
    /** @brief 0 not connected, 1 asking Google for a code, 2 the code is to be typed, 3 connected, 4 failed. */
    int state;
    /** @brief The code to type at Google's page, while the state is 2. */
    char code[24];
    /** @brief The address of that page. */
    char address[80];
    /** @brief The Google account connected, when the Link knows it. */
    char account[80];
    /** @brief When a copy last went up, as the Link writes it; empty when none did since it started. */
    char last[24];
} usb_comm_drive_status_t;

/** @brief How many achievements the SC64 Link sends per request. */
#define USB_COMM_RA_PAGE    (10)

/** @brief One achievement of the last game the Link tracked. */
typedef struct {
    bool unlocked;
    int points;
    char title[49];
    char description[105];
} usb_comm_ra_item_t;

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
 * @brief Ask the SC64 Link to use a language; it answers with a status report.
 *
 * @param code Language code ("en", "pt", "es", "fr", "de", "it", "ja", "zh").
 */
void usb_comm_link_language(const char *code);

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

/**
 * @brief Ask the SC64 Link for the QR code of a text; the answer arrives through usb_comm_poll().
 *
 * @param text What the code says (an address).
 */
void usb_comm_qr_request(const char *text);

/**
 * @brief Get the QR code last sent by the SC64 Link.
 *
 * @return Pointer to the code; `valid` is false between a request and its answer.
 */
const usb_comm_qr_t *usb_comm_qr(void);

/** @brief Ask the SC64 Link about its Google Drive connection; the answer arrives through usb_comm_poll(). */
void usb_comm_drive_request(void);

/** @brief Have the SC64 Link ask Google for a code to connect a Drive with. */
void usb_comm_drive_connect(void);

/** @brief Have the SC64 Link forget the Google account. */
void usb_comm_drive_disconnect(void);

/**
 * @brief Get the Google Drive state last reported by the SC64 Link.
 *
 * @return Pointer to the state; `valid` is false until a report arrived.
 */
const usb_comm_drive_status_t *usb_comm_drive_status(void);

/**
 * @brief Ask the SC64 Link to open an online room for a game.
 *
 * @param path The ROM on the storage, without the storage prefix ("/folder/game.z64").
 */
void usb_comm_online_open(const char *path);

/**
 * @brief Ask the SC64 Link to join the online room of another console by its code.
 *
 * @param code The room code shown on the other console.
 * @param path The same ROM on this storage, without the storage prefix.
 */
void usb_comm_online_join(const char *code, const char *path);

/** @brief Start the game for everyone in the room this console opened. */
void usb_comm_online_start(void);

/** @brief Ask the SC64 Link for the state of its online room; the answer arrives through usb_comm_poll(). */
void usb_comm_online_request(void);

/** @brief Close the online room on the SC64 Link. */
void usb_comm_online_close(void);

/**
 * @brief Get the online room state last reported by the SC64 Link.
 *
 * @return Pointer to the state; `valid` is false until a report arrived.
 */
const usb_comm_online_status_t *usb_comm_online_status(void);

/**
 * @brief Ask the SC64 Link for its RetroAchievements state.
 *
 * The answer arrives later through usb_comm_poll().
 */
void usb_comm_ra_request(void);

/**
 * @brief Get the RetroAchievements state last reported by the SC64 Link.
 *
 * @return Pointer to the state; `valid` is false until a report arrived.
 */
const usb_comm_ra_status_t *usb_comm_ra_status(void);

/**
 * @brief Turn achievement tracking on the SC64 Link on or off.
 *
 * @param enabled true to track achievements.
 */
void usb_comm_ra_enable(bool enabled);

/**
 * @brief Log the SC64 Link in to RetroAchievements.
 *
 * The outcome shows up in the `login` and `user` fields of the state.
 *
 * @param user Account name.
 * @param password Account password; the Link keeps a token, not the password.
 */
void usb_comm_ra_login(const char *user, const char *password);

/** @brief Log the SC64 Link out of RetroAchievements. */
void usb_comm_ra_logout(void);

/**
 * @brief Ask the SC64 Link for a page of the achievement list.
 *
 * @param first Index of the first achievement wanted.
 */
void usb_comm_ra_list(int first);

/**
 * @brief Get the page of the achievement list that arrived last.
 *
 * @param items Set to the achievements.
 * @param first Set to the index of the first one.
 * @return Number of achievements, or -1 while the answer has not arrived.
 */
int usb_comm_ra_items(const usb_comm_ra_item_t **items, int *first);

#endif /* USB_COMM_H__ */
