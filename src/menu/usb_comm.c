/**
 * @file usb_comm.c
 * @brief USB communication component implementation
 * @ingroup ui_components
 */

// NOTE: This code doesn't implement EverDrive-64 USB protocol.
//       Main use of these functions is to aid menu development
//       (for example replace files on the SD card or reboot menu).

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <libdragon.h>
#include <miniz.h>
#include <usb.h>

#include "sound.h"
#include "usb_comm.h"
#include "utils/utils.h"

#define MAX_FILE_SIZE   MiB(4)

/** @brief How long a status report from the SC64 Link stays valid. */
#define LINK_STATUS_TTL_MS  (5000)

static usb_comm_link_status_t link_status;
static uint64_t link_status_time;
static bool link_status_received;
static int link_request_result;
static int link_request_count;
static usb_comm_link_network_t link_networks[USB_COMM_LINK_MAX_NETWORKS];
static int link_network_count = -1;
static int link_join_result = -1;

/** @brief How long the controller is ignored after a remote "press" or "screenshot" command. */
#define REMOTE_CONTROL_HOLD_MS  (20000)

/** @brief Buttons pressed through the USB "press" command, applied on the next frame. */
static typeof(((menu_t *) (0))->actions) pending_actions;
static uint64_t remote_control_until;

/** @brief The supported USB commands structure. */
typedef struct {
    /** @brief The command identifier. */
    const char *id;

    /** @brief The command operation. */
    void (*op) (menu_t *menu);
} usb_comm_command_t;

/**
 * @brief Get a character from the USB input.
 * 
 * @return int The character read, or -1 if no character is available.
 */
static int usb_comm_get_char (void) {
    char c;

    if (USBHEADER_GETSIZE(usb_poll()) <= 0) {
        return -1;
    }

    usb_read(&c, sizeof(c));

    return (int) (c);
}

/**
 * @brief Read a string from the USB input.
 * 
 * @param string Buffer to store the string.
 * @param length Maximum length of the string.
 * @param end Character indicating the end of the string.
 * @return true if the string was read successfully, false otherwise.
 */
static bool usb_comm_read_string (char *string, int length, char end) {
    for (int i = 0; i < length; i++) {
        int c = usb_comm_get_char();

        if (c < 0) {
            return true;
        }

        string[i] = (char) (c);

        if (c == '\0' || c == end) {
            string[i] = '\0';
            break;
        }

        if (i == (length - 1)) {
            return true;
        }
    }

    return false;
}

/**
 * @brief Send an error message over USB.
 * 
 * @param message The error message.
 */
static void usb_comm_send_error (const char *message) {
    usb_purge();
    usb_write(DATATYPE_TEXT, message, strlen(message));
}

/**
 * @brief Reboot the system.
 * 
 * @param menu Pointer to the menu structure.
 */
static void command_reboot (menu_t *menu) {
    // The uploader overwrites SDRAM (including DFS) before sending this command;
    // stop audio immediately so the mixer stops reading from overwritten ROM data.
    sound_deinit();
    menu->next_mode = MENU_MODE_BOOT;

    menu->boot_params->device_type = BOOT_DEVICE_TYPE_ROM;
    menu->boot_params->tv_type = BOOT_TV_TYPE_PASSTHROUGH;
    menu->boot_params->detect_cic_seed = true;
    menu->boot_params->cheat_list = NULL;
    menu->boot_params->clear_rdram = false;
}

/**
 * @brief Receive a file over USB and save it to the storage.
 * 
 * @param menu Pointer to the menu structure.
 */
static void command_receive_file (menu_t *menu) {
    FILE *f;
    char buffer[256];
    uint8_t data[8192];
    char length[8];

    if (usb_comm_read_string(buffer, sizeof(buffer), ' ')) {
        return usb_comm_send_error("Invalid path argument\n");
    }

    if (usb_comm_get_char() != '@') {
        return usb_comm_send_error("Invalid argument\n");
    }

    if (usb_comm_read_string(length, sizeof(length), '@')) {
        return usb_comm_send_error("Invalid file length argument\n");
    }

    path_t *path = path_init(menu->storage_prefix, buffer);

    if ((f = fopen(path_get(path), "wb")) == NULL) {
        path_free(path);
        return usb_comm_send_error("Couldn't create file\n");
    }
    setbuf(f, NULL);
    path_free(path);

    int remaining = atoi(length);

    if (remaining > MAX_FILE_SIZE) {
        return usb_comm_send_error("File size too big\n");
    }

    while (remaining > 0) {
        int block_size = MIN(remaining, sizeof(data));
        usb_read(data, block_size);
        if (fwrite(data, 1, block_size, f) != block_size) {
            fclose(f);
            return usb_comm_send_error("Couldn't write all required data to the file\n");
        }
        remaining -= block_size;
    }

    if (fclose(f)) {
        return usb_comm_send_error("Couldn't flush data to the file\n");
    }

    if (usb_comm_get_char() != '\0') {
        return usb_comm_send_error("Invalid token at the end of data stream\n");
    }
}

/**
 * @brief Store a status report sent by the SC64 Link dongle.
 *
 * Text after the command id: version|network|address|signal|clock_synced
 *
 * @param menu Pointer to the menu structure.
 */
static void command_link (menu_t *menu) {
    char buffer[128];
    char *fields[5] = { "", "", "", "0", "0" };

    if (usb_comm_read_string(buffer, sizeof(buffer), '\0')) {
        return;
    }

    char *field = buffer;
    for (int i = 0; i < 5 && field != NULL; i++) {
        char *separator = strchr(field, '|');
        if (separator != NULL) {
            *separator = '\0';
        }
        fields[i] = field;
        field = (separator != NULL) ? (separator + 1) : NULL;
    }

    snprintf(link_status.version, sizeof(link_status.version), "%s", fields[0]);
    snprintf(link_status.network, sizeof(link_status.network), "%s", fields[1]);
    snprintf(link_status.address, sizeof(link_status.address), "%s", fields[2]);
    link_status.signal = atoi(fields[3]);
    link_status.clock_synced = (atoi(fields[4]) != 0);
    link_status_time = get_ticks_ms();
    link_status_received = true;
}

/**
 * @brief Report the size and CRC-32 of a file on the storage.
 *
 * Text after the command id: path. Answers "crc <path> <size> <crc32>\n", which lets
 * the sender verify a file written with send-file (or identify one before replacing it).
 *
 * @param menu Pointer to the menu structure.
 */
static void command_file_crc (menu_t *menu) {
    FILE *f;
    char buffer[256];
    char reply[320];
    uint8_t data[4096];
    size_t size = 0;
    size_t length;
    mz_ulong crc = mz_crc32(MZ_CRC32_INIT, NULL, 0);

    if (usb_comm_read_string(buffer, sizeof(buffer), '\0')) {
        return usb_comm_send_error("Invalid path argument\n");
    }

    path_t *path = path_init(menu->storage_prefix, buffer);
    f = fopen(path_get(path), "rb");
    path_free(path);
    if (f == NULL) {
        return usb_comm_send_error("Couldn't open file\n");
    }
    setbuf(f, NULL);

    while ((length = fread(data, 1, sizeof(data), f)) > 0) {
        crc = mz_crc32(crc, data, length);
        size += length;
    }
    fclose(f);

    length = snprintf(reply, sizeof(reply), "crc %s %u %08lX\n", buffer, (unsigned int) (size), (unsigned long) (crc));
    usb_purge();
    usb_write(DATATYPE_TEXT, reply, length);
}

/**
 * @brief Press a button on behalf of the user, on the next frame.
 *
 * Text after the command id: up, down, left, right, a, b, r, start or l.
 * Together with the screenshot command this lets the menu be driven and checked remotely.
 *
 * @param menu Pointer to the menu structure.
 */
static void command_press (menu_t *menu) {
    char button[16];

    if (usb_comm_read_string(button, sizeof(button), '\0')) {
        return usb_comm_send_error("Invalid button argument\n");
    }

    remote_control_until = get_ticks_ms() + REMOTE_CONTROL_HOLD_MS;

    if (strcmp(button, "up") == 0) {
        pending_actions.go_up = true;
    } else if (strcmp(button, "down") == 0) {
        pending_actions.go_down = true;
    } else if (strcmp(button, "left") == 0) {
        pending_actions.go_left = true;
    } else if (strcmp(button, "right") == 0) {
        pending_actions.go_right = true;
    } else if (strcmp(button, "a") == 0) {
        pending_actions.enter = true;
    } else if (strcmp(button, "b") == 0) {
        pending_actions.back = true;
    } else if (strcmp(button, "r") == 0) {
        pending_actions.options = true;
    } else if (strcmp(button, "start") == 0) {
        pending_actions.settings = true;
    } else if (strcmp(button, "l") == 0) {
        pending_actions.lz_context = true;
    } else {
        usb_comm_send_error("Unknown button\n");
    }
}

/**
 * @brief Send the frame currently on screen.
 *
 * Answers with the text "screenshot <width> <height> <stride>\n" followed by a raw binary
 * packet with the 16 bit (RGBA 5551, big endian) framebuffer.
 *
 * @param menu Pointer to the menu structure.
 */
static void command_screenshot (menu_t *menu) {
    char header[48];

    remote_control_until = get_ticks_ms() + REMOTE_CONTROL_HOLD_MS;
    rspq_wait();
    surface_t framebuffer = display_get_current_framebuffer();
    int length = snprintf(header, sizeof(header), "screenshot %u %u %u\n", framebuffer.width, framebuffer.height, framebuffer.stride);

    usb_purge();
    usb_write(DATATYPE_TEXT, header, length);
    // The transfer outlasts the library's write timeout, the flashcart finishes it on its own.
    usb_write(DATATYPE_RAWBINARY, framebuffer.buffer, framebuffer.stride * framebuffer.height);
}

/**
 * @brief Store the Wi-Fi networks found by the SC64 Link dongle.
 *
 * Text after the command id: name|signal|name|signal|...
 *
 * @param menu Pointer to the menu structure.
 */
static void command_link_networks (menu_t *menu) {
    char buffer[400];
    int count = 0;

    if (usb_comm_read_string(buffer, sizeof(buffer), '\0')) {
        return;
    }

    char *name = buffer;
    while ((count < USB_COMM_LINK_MAX_NETWORKS) && (name != NULL) && (*name != '\0')) {
        char *signal = strchr(name, '|');
        if (signal == NULL) {
            break;
        }
        *signal++ = '\0';
        char *next = strchr(signal, '|');
        if (next != NULL) {
            *next++ = '\0';
        }
        snprintf(link_networks[count].name, sizeof(link_networks[count].name), "%s", name);
        link_networks[count].signal = atoi(signal);
        count += 1;
        name = next;
    }

    link_network_count = count;
}

/**
 * @brief Store the outcome of a join request made to the SC64 Link dongle.
 *
 * Text after the command id: 1 (connected) or 0 (could not connect).
 *
 * @param menu Pointer to the menu structure.
 */
static void command_link_wifi_result (menu_t *menu) {
    char buffer[8];

    if (usb_comm_read_string(buffer, sizeof(buffer), '\0')) {
        return;
    }

    link_join_result = (atoi(buffer) != 0) ? 1 : 0;
}

static usb_comm_command_t commands[] = {
    { .id = "reboot", .op = command_reboot },
    { .id = "link-networks", .op = command_link_networks },
    { .id = "link-wifi-result", .op = command_link_wifi_result },
    { .id = "press", .op = command_press },
    { .id = "screenshot", .op = command_screenshot },
    { .id = "file-crc", .op = command_file_crc },
    { .id = "link", .op = command_link },
    { .id = "send-file", .op = command_receive_file }, // Note that this is a crossover with the `id` related to the PC commands.
    { .id = NULL },
};

/**
 * @brief Poll the USB input for commands.
 * 
 * @param menu Pointer to the menu structure.
 */
void usb_comm_poll (menu_t *menu) {
    uint32_t header = usb_poll();

    if (USBHEADER_GETTYPE(header) != DATATYPE_TEXT) {
        usb_purge();
        return;
    }

    if (USBHEADER_GETSIZE(header) > 0) {
        char cmd_id[32];

        if (usb_comm_read_string(cmd_id, sizeof(cmd_id), ' ')) {
            usb_comm_send_error("Command id too long\n");
        } else {
            usb_comm_command_t *cmd = commands;

            while (cmd->id != NULL) {
                if (strcmp(cmd->id, cmd_id) == 0) {
                    cmd->op(menu);
                    break;
                }
                cmd++;
            }

            usb_purge();

            if (cmd->id == NULL) {
                usb_comm_send_error("Unknown command\n");
            }
        }
    }
}

void usb_comm_link_request (void) {
    link_request_result = usb_write(DATATYPE_TEXT, "link?", 5);
    link_request_count += 1;
}

int usb_comm_link_request_result (void) {
    return link_request_result;
}

int usb_comm_link_request_count (void) {
    return link_request_count;
}

const usb_comm_link_status_t *usb_comm_link_status (void) {
    link_status.online = link_status_received && ((get_ticks_ms() - link_status_time) < LINK_STATUS_TTL_MS);
    return &link_status;
}

void usb_comm_inject_actions (menu_t *menu) {
    if (get_ticks_ms() < remote_control_until) {
        // Someone is driving the menu remotely: ignore the controller meanwhile, a held
        // or drifting stick would otherwise win on every frame.
        memset(&menu->actions, 0, sizeof(menu->actions));
    }

    menu->actions.go_up |= pending_actions.go_up;
    menu->actions.go_down |= pending_actions.go_down;
    menu->actions.go_left |= pending_actions.go_left;
    menu->actions.go_right |= pending_actions.go_right;
    menu->actions.enter |= pending_actions.enter;
    menu->actions.back |= pending_actions.back;
    menu->actions.options |= pending_actions.options;
    menu->actions.settings |= pending_actions.settings;
    menu->actions.lz_context |= pending_actions.lz_context;
    memset(&pending_actions, 0, sizeof(pending_actions));
}

void usb_comm_link_scan (void) {
    link_network_count = -1;
    usb_write(DATATYPE_TEXT, "link-scan", 9);
}

int usb_comm_link_networks (const usb_comm_link_network_t **networks) {
    *networks = link_networks;
    return link_network_count;
}

void usb_comm_link_join (const char *network, const char *password) {
    char buffer[128];
    int length = snprintf(buffer, sizeof(buffer), "link-wifi\t%s\t%s", network, password);

    link_join_result = -1;
    usb_write(DATATYPE_TEXT, buffer, length);
}

int usb_comm_link_join_result (void) {
    return link_join_result;
}
