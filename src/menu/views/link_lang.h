/**
 * @file link_lang.h
 * @brief Texts of the SC64 Link view, in the language the Link is set to
 * @ingroup view
 *
 * The Link names its language in its status report (see usb_comm.c); until one arrives the
 * view speaks English. Format strings keep their arguments in the same order in every
 * language. Chinese is drawn with a font of its own (FNT_LINK_ZH): each of its strings
 * starts by switching to it, which lasts to the end of the draw call.
 */

#ifndef LINK_LANG_H__
#define LINK_LANG_H__

typedef enum {
    LS_LANGUAGE_NAME,
    LS_STATUS_ONLINE,
    LS_CLOCK_SET,
    LS_CLOCK_NOT_SET,
    LS_STATUS_ACTIONS,
    LS_STATUS_ACTIONS_RIGHT,
    LS_STATUS_OFFLINE,
    LS_BACK,
    LS_NETWORKS,
    LS_SEARCHING,
    LS_NO_NETWORKS,
    LS_NETWORKS_ACTIONS,
    LS_SEARCH_AGAIN,
    LS_KEYBOARD_ACTIONS,
    LS_START,
    LS_NETWORK_LABEL,
    LS_PASSWORD_LABEL,
    LS_ACCOUNT_LABEL,
    LS_USER_LABEL,
    LS_CONNECT,
    LS_NEXT,
    LS_LOG_IN,
    LS_CONNECTING,
    LS_JOINED,
    LS_JOIN_FAILED,
    LS_NO_ANSWER,
    LS_JOINING,
    LS_RA_ASKING,
    LS_RA,
    LS_NOT_LOGGED_IN,
    LS_ON,
    LS_OFF,
    LS_NONE_YET,
    LS_RA_TURN_OFF,
    LS_RA_TURN_ON,
    LS_RA_LIST_KEY,
    LS_RA_LOG_OUT,
    LS_RA_LOG_IN,
    LS_RA_LOGIN,
    LS_LOGIN_FAILED,
    LS_LOGGING_IN,
    LS_LOADING,
    LS_RA_LIST,
    LS_RA_LIST_ACTIONS,
    LS_RA_LIST_PAGE,
    LS_ONLINE,
    LS_ONLINE_ASKING,
    LS_ONLINE_READING,
    LS_ONLINE_OPENING,
    LS_ONLINE_CODE,
    LS_ONLINE_LAN,
    LS_ONLINE_FAILED,
    LS_ONLINE_STARTING,
    LS_ONLINE_ACTIONS,
    LS_ONLINE_CONSOLE,
    LS_ONLINE_CHOICE,
    LS_ONLINE_CHOICE_ACTIONS,
    LS_ONLINE_CHOICE_RIGHT,
    LS_ONLINE_CODE_LABEL,
    LS_ONLINE_GAME_LABEL,
    LS_ONLINE_ENTER,
    LS_ONLINE_ENTERING,
    LS_ONLINE_GUEST,
    LS_ONLINE_GUEST_FAILED,
    LS_ONLINE_START,
    LS_ONLINE_LEAVE,
    LS_ONLINE_KNOWN,
    LS_ONLINE_UNTRIED,
    LS_ONLINE_OWNER,
    LS_QR_WEB,
    LS_QR_PROFILE,
    LS_DRIVE,
    LS_DRIVE_OFF,
    LS_DRIVE_OFF_NOTE,
    LS_DRIVE_ASKING,
    LS_DRIVE_WAITING,
    LS_DRIVE_CODE,
    LS_DRIVE_ON,
    LS_DRIVE_ON_NOTE,
    LS_DRIVE_FAILED,
    LS_DRIVE_CONNECT,
    LS_DRIVE_DISCONNECT,
    LS_DRIVE_NEVER,
    LS_COUNT,
} link_string_t;

/** @brief Use the language with this code ("en", "pt", "es", "fr", "de", "it", "ja", "zh"); others are ignored. */
void link_lang_set (const char *code);

/** @brief Code of the language after the one in use, for a key that cycles through them. */
const char *link_lang_next (void);

/** @brief A text of the view in the language in use (English where it has none). */
char *link_text (link_string_t id);

#endif
