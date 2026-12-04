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

#include <fatfs/ff.h>
#include <libdragon.h>
#include <miniz.h>
#include <usb.h>

#include "path.h"
#include "ra_mirror.h"
#include "sound.h"
#include "usb_comm.h"
#include "utils/fs.h"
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
static usb_comm_ra_status_t ra_status;
static usb_comm_online_status_t online_status;
static usb_comm_qr_t qr_code;
static usb_comm_drive_status_t drive_status;
static usb_comm_ra_item_t ra_items[USB_COMM_RA_PAGE];
static int ra_item_count = -1;
static int ra_item_first;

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
 * Text after the command id: version|network|address|signal|clock_synced|language
 * (the language from Link firmware 0.11)
 *
 * @param menu Pointer to the menu structure.
 */
static void command_link (menu_t *menu) {
    char buffer[128];
    char *fields[6] = { "", "", "", "0", "0", "" };

    if (usb_comm_read_string(buffer, sizeof(buffer), '\0')) {
        return;
    }

    char *field = buffer;
    for (int i = 0; i < 6 && field != NULL; i++) {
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
    snprintf(link_status.language, sizeof(link_status.language), "%s", fields[5]);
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

/**
 * @brief Cut the next field off a separated list.
 *
 * @param cursor Where the list goes on; set to NULL after its last field.
 * @param separator Character between fields.
 * @return The field, an empty string when the list is over.
 */
static char *next_field (char **cursor, char separator) {
    char *field = *cursor;
    if (field == NULL) {
        return "";
    }
    char *end = strchr(field, separator);
    if (end != NULL) {
        *end = '\0';
    }
    *cursor = (end != NULL) ? (end + 1) : NULL;
    return field;
}

/**
 * @brief Store the RetroAchievements state sent by the SC64 Link dongle.
 *
 * Text after the command id: enabled|user|login|game|unlocked|total|items
 *
 * @param menu Pointer to the menu structure.
 */
static void command_link_ra (menu_t *menu) {
    char buffer[200];

    if (usb_comm_read_string(buffer, sizeof(buffer), '\0')) {
        return;
    }

    char *cursor = buffer;
    ra_status.enabled = (atoi(next_field(&cursor, '|')) != 0);
    snprintf(ra_status.user, sizeof(ra_status.user), "%s", next_field(&cursor, '|'));
    ra_status.login = atoi(next_field(&cursor, '|'));
    snprintf(ra_status.game, sizeof(ra_status.game), "%s", next_field(&cursor, '|'));
    ra_status.unlocked = atoi(next_field(&cursor, '|'));
    ra_status.total = atoi(next_field(&cursor, '|'));
    ra_status.items = atoi(next_field(&cursor, '|'));
    ra_status.valid = true;
}

/**
 * @brief Store a page of the achievement list sent by the SC64 Link dongle.
 *
 * Text after the command id: first|item|item|... where an item is
 * unlocked<TAB>points<TAB>title<TAB>description
 *
 * @param menu Pointer to the menu structure.
 */
static void command_link_ra_items (menu_t *menu) {
    static char buffer[2048];
    int count = 0;

    if (usb_comm_read_string(buffer, sizeof(buffer), '\0')) {
        return;
    }

    char *cursor = buffer;
    ra_item_first = atoi(next_field(&cursor, '|'));
    while ((count < USB_COMM_RA_PAGE) && (cursor != NULL) && (*cursor != '\0')) {
        char *item = next_field(&cursor, '|');
        usb_comm_ra_item_t *out = &ra_items[count++];
        out->unlocked = (atoi(next_field(&item, '\t')) != 0);
        out->points = atoi(next_field(&item, '\t'));
        snprintf(out->title, sizeof(out->title), "%s", next_field(&item, '\t'));
        snprintf(out->description, sizeof(out->description), "%s", next_field(&item, '\t'));
    }
    ra_item_count = count;
}

/**
 * @brief What this menu can do for the SC64 Link; raised whenever a command is added or changed.
 *
 * The Link compares it with the revision of the menu image it holds to decide whether the
 * menu on the storage is out of date.
 */
#define LINK_MENU_REVISION  "9"

/**
 * @brief Tell the SC64 Link which commands this menu knows. Answer: "version <revision>".
 */
static void command_version (menu_t *menu) {
    usb_purge();
    usb_write(DATATYPE_TEXT, "version " LINK_MENU_REVISION, 8 + sizeof(LINK_MENU_REVISION) - 1);
}

/**
 * File access for the SC64 Link (its web interface manages the storage through it).
 *
 * Requests are small texts; whatever is bigger than that (a directory listing, file data in
 * either direction) goes through a staging area in cart memory that both sides can reach:
 * the Link over USB, the menu through the PI. Every request is answered with
 * "fs ok <number> [<number>]" or "fs err <reason>".
 */
#define FS_STAGE_ADDRESS    (0x12000000)        /* cart memory + 32 MiB, far above the menu ROM */
#define FS_STAGE_SIZE       (1024 * 1024)
#define FS_BUFFER_SIZE      (32 * 1024)

static uint8_t fs_buffer[FS_BUFFER_SIZE] __attribute__((aligned(16)));

static void fs_reply (const char *status, long long first, long long second, const char *text) {
    char reply[160];
    int length = snprintf(reply, sizeof(reply), "fs %s %lld %lld %s", status, first, second, text);

    usb_purge();
    usb_write(DATATYPE_TEXT, reply, MIN(length, (int) (sizeof(reply) - 1)));
}

/** @brief Copy the first bytes of fs_buffer to the staging area (the PI moves whole 16-bit words). */
static void fs_stage_write (size_t offset, size_t length) {
    if (length == 0) {
        return;     // an empty directory or file; a transfer of nothing is an assertion in libdragon
    }
    length = (length + 1) & ~1;
    data_cache_hit_writeback(fs_buffer, length);
    dma_write_raw_async(fs_buffer, FS_STAGE_ADDRESS + offset, length);
    dma_wait();
}

/** @brief Stage the listing text gathered so far; an odd length gets an empty line to stay on a word. */
static size_t fs_stage_text (size_t staged, size_t length) {
    if (length & 1) {
        fs_buffer[length++] = '\n';
    }
    fs_stage_write(staged, length);
    return staged + length;
}

/** @brief Read the rest of the request and turn its last argument into a storage path. */
static path_t *fs_arguments (menu_t *menu, char *buffer, size_t size, int numbers, long *values) {
    if (usb_comm_read_string(buffer, size, '\0')) {
        return NULL;
    }
    char *cursor = buffer;
    for (int i = 0; i < numbers; i++) {
        values[i] = strtol(cursor, &cursor, 10);
        if (*cursor != ' ') {
            return NULL;
        }
        cursor += 1;
    }
    if ((*cursor != '/') || (strstr(cursor, "..") != NULL)) {
        return NULL;
    }
    return path_init(menu->storage_prefix, cursor);
}

/**
 * @brief List a directory into the staging area.
 *
 * Text after the command id: path. One line per entry: D or F, TAB, size, TAB, name.
 * Answer: bytes of listing, number of entries.
 */
static void command_fs_ls (menu_t *menu) {
    char buffer[300];
    dir_t info;
    size_t length = 0;
    size_t staged = 0;
    int entries = 0;

    path_t *path = fs_arguments(menu, buffer, sizeof(buffer), 0, NULL);
    if (path == NULL) {
        return fs_reply("err", 0, 0, "Invalid path");
    }
    // (No directory_exists() here: it says no to the root of the storage.)
    int result = dir_findfirst(path_get(path), &info);
    if (result < -1) {
        path_free(path);
        return fs_reply("err", 0, 0, "No such directory");
    }

    cart_memory_write_enable(true);
    for (; result == 0; result = dir_findnext(path_get(path), &info)) {
        if ((length + 300) > FS_BUFFER_SIZE) {
            if ((staged + FS_BUFFER_SIZE) > FS_STAGE_SIZE) {
                break;
            }
            staged = fs_stage_text(staged, length);
            length = 0;
        }
        length += snprintf(
            (char *) (fs_buffer) + length, 300, "%c\t%lld\t%.255s\n",
            (info.d_type == DT_DIR) ? 'D' : 'F', (long long) (info.d_size), info.d_name
        );
        entries += 1;
    }
    staged = fs_stage_text(staged, length);
    cart_memory_write_enable(false);
    path_free(path);

    fs_reply("ok", staged, entries, "");
}

/**
 * @brief Copy part of a file to the staging area.
 *
 * Text after the command id: offset, length, path. Answer: bytes copied, size of the file.
 */
static void command_fs_get (menu_t *menu) {
    char buffer[300];
    long values[2];
    size_t done = 0;

    path_t *path = fs_arguments(menu, buffer, sizeof(buffer), 2, values);
    if ((path == NULL) || (values[0] < 0) || (values[1] < 0) || (values[1] > FS_STAGE_SIZE)) {
        path_free(path);
        return fs_reply("err", 0, 0, "Invalid arguments");
    }
    int64_t size = file_get_size(path_get(path));
    FILE *f = fopen(path_get(path), "rb");
    path_free(path);
    if (f == NULL) {
        return fs_reply("err", 0, 0, "Could not open the file");
    }
    setbuf(f, NULL);

    cart_memory_write_enable(true);
    if (fseek(f, values[0], SEEK_SET) == 0) {
        while (done < (size_t) (values[1])) {
            size_t length = fread(fs_buffer, 1, MIN((size_t) (values[1]) - done, FS_BUFFER_SIZE), f);
            if (length == 0) {
                break;
            }
            fs_stage_write(done, length);
            done += length;
        }
    }
    cart_memory_write_enable(false);
    fclose(f);

    fs_reply("ok", done, size, "");
}

/**
 * @brief Write part of a file from the staging area.
 *
 * Text after the command id: offset, length, path. Offset 0 creates or empties the file,
 * anything else has to continue where the file ends. Answer: bytes written.
 */
static void command_fs_put (menu_t *menu) {
    char buffer[300];
    long values[2];
    size_t done = 0;

    path_t *path = fs_arguments(menu, buffer, sizeof(buffer), 2, values);
    if ((path == NULL) || (values[0] < 0) || (values[1] < 0) || (values[1] > FS_STAGE_SIZE)) {
        path_free(path);
        return fs_reply("err", 0, 0, "Invalid arguments");
    }
    if ((values[0] > 0) && (file_get_size(path_get(path)) != values[0])) {
        path_free(path);
        return fs_reply("err", 0, 0, "The file is not that long");
    }
    FILE *f = fopen(path_get(path), (values[0] == 0) ? "wb" : "ab");
    path_free(path);
    if (f == NULL) {
        return fs_reply("err", 0, 0, "Could not create the file");
    }
    setbuf(f, NULL);

    while (done < (size_t) (values[1])) {
        size_t length = MIN((size_t) (values[1]) - done, FS_BUFFER_SIZE);
        data_cache_hit_writeback_invalidate(fs_buffer, FS_BUFFER_SIZE);
        dma_read_raw_async(fs_buffer, FS_STAGE_ADDRESS + done, (length + 1) & ~1);
        dma_wait();
        if (fwrite(fs_buffer, 1, length, f) != length) {
            break;
        }
        done += length;
    }
    if ((fclose(f) != 0) || (done != (size_t) (values[1]))) {
        return fs_reply("err", done, 0, "Could not write (storage full?)");
    }

    fs_reply("ok", done, 0, "");
}

/** @brief Delete a file or an empty directory. Text after the command id: path. */
static void command_fs_rm (menu_t *menu) {
    char buffer[300];

    path_t *path = fs_arguments(menu, buffer, sizeof(buffer), 0, NULL);
    if (path == NULL) {
        return fs_reply("err", 0, 0, "Invalid path");
    }
    int result = remove(path_get(path));
    path_free(path);

    fs_reply((result == 0) ? "ok" : "err", 0, 0, (result == 0) ? "" : "Could not delete (a directory has to be empty)");
}

/** @brief Create a directory, parents included. Text after the command id: path. */
static void command_fs_mkdir (menu_t *menu) {
    char buffer[300];

    path_t *path = fs_arguments(menu, buffer, sizeof(buffer), 0, NULL);
    if (path == NULL) {
        return fs_reply("err", 0, 0, "Invalid path");
    }
    bool failed = directory_create(path_get(path));
    path_free(path);

    fs_reply(failed ? "err" : "ok", 0, 0, failed ? "Could not create the directory" : "");
}

/** @brief Rename or move. Text after the command id: path, TAB, new path. */
static void command_fs_mv (menu_t *menu) {
    char buffer[600];

    if (usb_comm_read_string(buffer, sizeof(buffer), '\0')) {
        return fs_reply("err", 0, 0, "Invalid arguments");
    }
    char *target = strchr(buffer, '\t');
    if ((target == NULL) || (buffer[0] != '/') || (target[1] != '/') || (strstr(buffer, "..") != NULL)) {
        return fs_reply("err", 0, 0, "Invalid arguments");
    }
    *target++ = '\0';
    // The C library has no rename() for this file system; FatFs has. The storage is its volume 0.
    char from[320];
    char to[320];
    snprintf(from, sizeof(from), "0:%s", buffer);
    snprintf(to, sizeof(to), "0:%s", target);
    bool renamed = (f_rename(from, to) == FR_OK);

    fs_reply(renamed ? "ok" : "err", 0, 0, renamed ? "" : "Could not rename (the new name may exist)");
}

/**
 * @brief Open the screen of a ROM, as if it had been picked in the file browser.
 *
 * Text after the command id: path. From there "press a" starts the game.
 */
static void command_launch (menu_t *menu) {
    char buffer[300];

    path_t *path = fs_arguments(menu, buffer, sizeof(buffer), 0, NULL);
    if (path == NULL) {
        return fs_reply("err", 0, 0, "Invalid path");
    }
    if (!file_exists(path_get(path))) {
        path_free(path);
        return fs_reply("err", 0, 0, "No such file");
    }
    if (menu->load.usb_path) {
        path_free(menu->load.usb_path);
    }
    menu->load.usb_path = path;
    menu->load.load_history_id = -1;
    menu->load.load_favorite_id = -1;
    menu->next_mode = MENU_MODE_LOAD_ROM;

    fs_reply("ok", 0, 0, "");
}

/**
 * @brief Store a QR code sent by the SC64 Link dongle.
 *
 * Text after the command id: size|rows in hex, each row padded to whole bytes.
 *
 * @param menu Pointer to the menu structure.
 */
static void command_link_qr (menu_t *menu) {
    static char buffer[1024];

    if (usb_comm_read_string(buffer, sizeof(buffer), '\0')) {
        return;
    }

    char *cursor = buffer;
    int size = atoi(next_field(&cursor, '|'));
    int row_bytes = (size + 7) / 8;
    memset(&qr_code, 0, sizeof(qr_code));
    if ((size > 0) && (size <= USB_COMM_QR_MAX) && (cursor != NULL) && ((int)strlen(cursor) >= (size * row_bytes * 2))) {
        for (int i = 0; i < (size * row_bytes); i++) {
            char pair[3] = { cursor[i * 2], cursor[(i * 2) + 1], '\0' };
            qr_code.rows[i / row_bytes][i % row_bytes] = (uint8_t)strtoul(pair, NULL, 16);
        }
        qr_code.size = size;
    }
    qr_code.valid = true;
}

/**
 * @brief Store the Google Drive state sent by the SC64 Link dongle.
 *
 * Text after the command id: state|code|address|account|last
 *
 * @param menu Pointer to the menu structure.
 */
static void command_link_drive (menu_t *menu) {
    char buffer[280];

    if (usb_comm_read_string(buffer, sizeof(buffer), '\0')) {
        return;
    }

    char *cursor = buffer;
    drive_status.state = atoi(next_field(&cursor, '|'));
    snprintf(drive_status.code, sizeof(drive_status.code), "%s", next_field(&cursor, '|'));
    snprintf(drive_status.address, sizeof(drive_status.address), "%s", next_field(&cursor, '|'));
    snprintf(drive_status.account, sizeof(drive_status.account), "%s", next_field(&cursor, '|'));
    snprintf(drive_status.last, sizeof(drive_status.last), "%s", next_field(&cursor, '|'));
    drive_status.valid = true;
}

/**
 * @brief Store the state of the online room sent by the SC64 Link dongle.
 *
 * Text after the command id: state|progress|code|player 1|player 2|player 3|player 4|known
 *
 * @param menu Pointer to the menu structure.
 */
static void command_link_online (menu_t *menu) {
    char buffer[200];

    if (usb_comm_read_string(buffer, sizeof(buffer), '\0')) {
        return;
    }

    char *cursor = buffer;
    online_status.state = atoi(next_field(&cursor, '|'));
    online_status.progress = atoi(next_field(&cursor, '|'));
    snprintf(online_status.code, sizeof(online_status.code), "%s", next_field(&cursor, '|'));
    for (int i = 0; i < 4; i++) {
        snprintf(online_status.players[i], sizeof(online_status.players[i]), "%s", next_field(&cursor, '|'));
    }
    char *known = next_field(&cursor, '|');
    online_status.known = ((known != NULL) && (*known != '\0')) ? atoi(known) : -1;
    online_status.valid = true;
}

static usb_comm_command_t commands[] = {
    { .id = "reboot", .op = command_reboot },
    { .id = "version", .op = command_version },
    { .id = "fs-ls", .op = command_fs_ls },
    { .id = "fs-get", .op = command_fs_get },
    { .id = "fs-put", .op = command_fs_put },
    { .id = "fs-rm", .op = command_fs_rm },
    { .id = "fs-mkdir", .op = command_fs_mkdir },
    { .id = "fs-mv", .op = command_fs_mv },
    { .id = "launch", .op = command_launch },
    { .id = "link-online", .op = command_link_online },
    { .id = "link-qr", .op = command_link_qr },
    { .id = "link-drive", .op = command_link_drive },
    { .id = "link-ra", .op = command_link_ra },
    { .id = "link-ra-items", .op = command_link_ra_items },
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

void usb_comm_link_language (const char *code) {
    char buffer[16];
    int length = snprintf(buffer, sizeof(buffer), "link-lang %s", code);
    usb_write(DATATYPE_TEXT, buffer, length);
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

void usb_comm_qr_request (const char *text) {
    char buffer[200];
    int length = snprintf(buffer, sizeof(buffer), "link-qr\t%s", text);
    if ((length > 0) && (length < (int)sizeof(buffer))) {
        qr_code.valid = false;
        usb_write(DATATYPE_TEXT, buffer, length);
    }
}

const usb_comm_qr_t *usb_comm_qr (void) {
    return &qr_code;
}

void usb_comm_drive_request (void) {
    usb_write(DATATYPE_TEXT, "link-drive?", 11);
}

void usb_comm_drive_connect (void) {
    usb_write(DATATYPE_TEXT, "link-drive-connect", 18);
}

void usb_comm_drive_disconnect (void) {
    usb_write(DATATYPE_TEXT, "link-drive-disconnect", 21);
}

const usb_comm_drive_status_t *usb_comm_drive_status (void) {
    return &drive_status;
}

void usb_comm_online_open (const char *path) {
    char buffer[300];
    int length = snprintf(buffer, sizeof(buffer), "link-online\t%s", path);
    if ((length > 0) && (length < (int)sizeof(buffer))) {
        online_status.valid = false;
        usb_write(DATATYPE_TEXT, buffer, length);
    }
}

void usb_comm_online_join (const char *code, const char *path) {
    char buffer[320];
    int length = snprintf(buffer, sizeof(buffer), "link-online-join\t%s\t%s", code, path);
    if ((length > 0) && (length < (int)sizeof(buffer))) {
        online_status.valid = false;
        usb_write(DATATYPE_TEXT, buffer, length);
    }
}

void usb_comm_online_start (void) {
    usb_write(DATATYPE_TEXT, "link-online-start", 17);
}

void usb_comm_online_request (void) {
    usb_write(DATATYPE_TEXT, "link-online?", 12);
}

void usb_comm_online_close (void) {
    usb_write(DATATYPE_TEXT, "link-online-stop", 16);
}

const usb_comm_online_status_t *usb_comm_online_status (void) {
    return &online_status;
}

void usb_comm_ra_request (void) {
    usb_write(DATATYPE_TEXT, "link-ra?", 8);
}

const usb_comm_ra_status_t *usb_comm_ra_status (void) {
    return &ra_status;
}

void usb_comm_ra_enable (bool enabled) {
    usb_write(DATATYPE_TEXT, enabled ? "link-ra-enable 1" : "link-ra-enable 0", 16);
}

void usb_comm_ra_login (const char *user, const char *password) {
    char buffer[128];
    int length = snprintf(buffer, sizeof(buffer), "link-ra-login\t%s\t%s", user, password);

    ra_status.login = 1;
    usb_write(DATATYPE_TEXT, buffer, length);
}

void usb_comm_ra_logout (void) {
    usb_write(DATATYPE_TEXT, "link-ra-logout", 14);
}

void usb_comm_ra_list (int first) {
    char buffer[32];
    int length = snprintf(buffer, sizeof(buffer), "link-ra-list %d", first);

    ra_item_count = -1;
    usb_write(DATATYPE_TEXT, buffer, length);
}

int usb_comm_ra_items (const usb_comm_ra_item_t **items, int *first) {
    *items = ra_items;
    *first = ra_item_first;
    return ra_item_count;
}
