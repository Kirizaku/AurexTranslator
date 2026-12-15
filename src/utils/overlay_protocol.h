/******************************************************************************
    at-overlay - in-game overlay for AurexTranslator

    Copyright (C) 2026 by Daniil Nabiulin
    Copyright (C) 2021 by David Rosca <nowrep@gmail.com> (obs-vkcapture)

    This program is free software; you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation; either version 2 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <http://www.gnu.org/licenses/>.
******************************************************************************/

// Wire protocol between the injected hook and the app
//
// NOTE: hand-duplicated from
// aurextranslator-plugins/include/host/overlay_protocol.h (itself derived
// from obs-vkcapture/src/capture.h), keep the shared definitions identical
// when editing either one.
//
// This is a SUBSET of the plugin repo's header: only the wire-format structs
// and constants the app needs to act as the capture server. The plugin-side
// file also declares capture_init()/capture_update_socket()/etc. - that is
// the injected hook's own internal API, not part of the wire protocol, and
// has no business here

#pragma once

#include <stdint.h>
#include <assert.h>

#if defined(_MSC_VER)
#  define AT_PACK_PUSH __pragma(pack(push, 1))
#  define AT_PACK_POP  __pragma(pack(pop))
#  define AT_PACKED
#else
#  define AT_PACK_PUSH
#  define AT_PACK_POP
#  define AT_PACKED __attribute__((packed))
#endif

#ifdef __cplusplus
extern "C" {
#endif

AT_PACK_PUSH

struct capture_client_data {
    uint8_t type;
    char exe[48];
    uint32_t pid;
    uint8_t proto;
    uint8_t caps;
    uint8_t padding[73];
} AT_PACKED;

#define AT_OVERLAY_PROTO_VERSION 4
#define AT_OVERLAY_CAP_INTERACT 1
#define AT_OVERLAY_CAP_UI 2

#define CAPTURE_CLIENT_DATA_TYPE 10
#define CAPTURE_CLIENT_DATA_SIZE 128
static_assert(sizeof(struct capture_client_data) == CAPTURE_CLIENT_DATA_SIZE, "size mismatch");

struct capture_control_data {
    uint8_t capturing;            // text overlay session active
    uint8_t allow_frame_capture;  // frame delivery permitted (independent of the above)
    uint8_t device_uuid_valid;
    uint8_t device_uuid[16];
    uint8_t padding[13];
} AT_PACKED;

#define CAPTURE_CONTROL_DATA_SIZE 32
static_assert(sizeof(struct capture_control_data) == CAPTURE_CONTROL_DATA_SIZE, "size mismatch");

struct capture_gpu_texture_data {
    uint8_t type;
    uint8_t nfd;
    int32_t width;
    int32_t height;
    int32_t format;
    int32_t strides[4];
    int32_t offsets[4];
    uint64_t modifier;
    uint32_t winid;
    uint8_t flip;
    uint32_t color_space;
    uint8_t device_uuid[16];
    uint8_t padding[49];
} AT_PACKED;

#define CAPTURE_GPU_TEXTURE_DATA_TYPE 11
#define CAPTURE_GPU_TEXTURE_DATA_SIZE 128
static_assert(sizeof(struct capture_gpu_texture_data) == CAPTURE_GPU_TEXTURE_DATA_SIZE, "size mismatch");

#define CAPTURE_GPU_FALLBACK_DATA_TYPE 12
#define CAPTURE_GPU_READY_DATA_TYPE 30

struct capture_text_data {
    uint8_t  type;       // CAPTURE_TEXT_DATA_TYPE
    uint8_t  visible;    // 0 hides the panel without discarding the text
    uint16_t reserved0;
    uint32_t src_len;    // bytes of UTF-8 source label, no NUL
    uint32_t text_len;   // bytes of UTF-8 text, no NUL
    uint32_t reserved1;
} AT_PACKED;

#define CAPTURE_TEXT_DATA_TYPE        13
#define CAPTURE_TEXT_DATA_HEADER_SIZE 16
static_assert(sizeof(struct capture_text_data) == CAPTURE_TEXT_DATA_HEADER_SIZE, "size mismatch");

#define CAPTURE_TEXT_SRC_MAX   64
#define CAPTURE_TEXT_TEXT_MAX  8192

struct capture_style_data {
    uint8_t  type;         // CAPTURE_STYLE_DATA_TYPE
    uint8_t  align;        // 0 = left, 1 = center, 2 = right
    uint16_t reserved0;
    uint32_t text_color;   // 0xRRGGBBAA
    uint32_t bg_color;     // 0xRRGGBBAA; alpha is the panel's opacity
    float    font_size;    // pt; hook clamps to [8, 96]; ignored when font_size_auto is set
    float    zone_x;
    float    zone_y;
    float    zone_w;
    float    zone_h;
    uint8_t  font_size_auto; // 0 = use font_size; 1 = size the text to fill the panel's own drawn box (zone_w/zone_h) instead
    uint8_t  corner_radius;  // px; hook clamps to [0, 64]; 0 = square corners
    uint8_t  margin_top;     // px; hook clamps to [0, 64]
    uint8_t  margin_bottom;  // px; hook clamps to [0, 64]
    uint8_t  margin_left;    // px; hook clamps to [0, 64]
    uint8_t  margin_right;   // px; hook clamps to [0, 64]
    uint8_t  padding[26];
} AT_PACKED;

// App -> hook: edit the panel with the mouse, in the game, or stop (only sent to a hook with
// AT_OVERLAY_CAP_INTERACT)
struct capture_interact_data {
    uint8_t  type;       // CAPTURE_INTERACT_DATA_TYPE
    uint8_t  on;         // 1 = request mouse control for editing, 0 = return control to the game
    uint16_t reserved0;
    uint32_t reserved1;
} AT_PACKED;

#define CAPTURE_INTERACT_DATA_TYPE 16
#define CAPTURE_INTERACT_DATA_SIZE 8
static_assert(sizeof(struct capture_interact_data) == CAPTURE_INTERACT_DATA_SIZE, "size mismatch");

// Hook -> app: what happened in the game
struct capture_event_data {
    uint8_t  type;         // CAPTURE_EVENT_DATA_TYPE
    uint8_t  kind;         // AT_OVERLAY_EVENT_*
    uint8_t  interacting;  // EVENT_INTERACT: 1 = the overlay has the mouse now
    uint8_t  reason;       // EVENT_INTERACT: AT_OVERLAY_INTERACT_* why it is not (or no longer) on
    float    zone_x;       // EVENT_ZONE: the panel as the user placed it (same meaning as in capture_style_data)
    float    zone_y;
    float    zone_w;
    float    zone_h;
    uint32_t request_id;
    uint8_t  persist_settings;
    uint8_t  padding[7];
} AT_PACKED;

#define CAPTURE_EVENT_DATA_TYPE 17
#define CAPTURE_EVENT_DATA_SIZE 32
static_assert(sizeof(struct capture_event_data) == CAPTURE_EVENT_DATA_SIZE, "size mismatch");

struct capture_settings_ack {
    uint8_t type;
    uint8_t padding[3];
    uint32_t request_id;
} AT_PACKED;

#define CAPTURE_SETTINGS_ACK_TYPE 26
static_assert(sizeof(struct capture_settings_ack) == 8, "size mismatch");

#define AT_OVERLAY_EVENT_INTERACT 1   // whether the overlay has the mouse changed
#define AT_OVERLAY_EVENT_ZONE     2   // the panel was moved or resized

#define AT_OVERLAY_INTERACT_NONE     0
#define AT_OVERLAY_INTERACT_REFUSED  1   // the game (or the system) does not let the mouse go
#define AT_OVERLAY_INTERACT_CLOSED   2   // the user closed it in the game (Done button, Esc)
#define AT_OVERLAY_INTERACT_NO_WINDOW 3  // the game's window is not known to the hook

#define CAPTURE_STYLE_DATA_TYPE 14
#define CAPTURE_STYLE_DATA_SIZE 64
static_assert(sizeof(struct capture_style_data) == CAPTURE_STYLE_DATA_SIZE, "size mismatch");

struct capture_font_data {
    uint8_t  type;
    uint8_t  reserved0;
    uint16_t reserved1;
    uint32_t path_len;
} AT_PACKED;

#define CAPTURE_FONT_DATA_TYPE        15
#define CAPTURE_FONT_DATA_HEADER_SIZE 8
static_assert(sizeof(struct capture_font_data) == CAPTURE_FONT_DATA_HEADER_SIZE, "size mismatch");

#define CAPTURE_FONT_PATH_MAX 512

// App -> hook: what the controls drawn in the game show (state of the app, not a setting of
// the overlay). Only sent to a hook with AT_OVERLAY_CAP_UI
struct capture_ui_data {
    uint8_t  type;        // CAPTURE_UI_DATA_TYPE
    uint8_t  flags;       // AT_OVERLAY_UI_*
    uint16_t speed_ms;    // text output speed: the interval the text is flushed at; 0 = not known
    uint8_t  show_flags;  // AT_OVERLAY_SHOW_*: what the text of the overlay is made of
    uint16_t font_index;  // the font in use, as an index of the list (capture_fonts_data); AT_OVERLAY_FONT_NONE if it is not one of them
    uint8_t  history_limit; // how many translations the history keeps (1..100)
    uint8_t  edit_keycode;  // native edit shortcut key; 0 when unavailable
    uint8_t  edit_modifiers; // native modifier mask
    char     locale[16];
    uint8_t  menu_scale_auto; // 1 = scale controls from the game viewport
    uint8_t  menu_scale_percent; // manual control scale, 60..150
    uint8_t  padding[4];
} AT_PACKED;

#define CAPTURE_UI_DATA_TYPE 18
#define CAPTURE_UI_DATA_SIZE 32
static_assert(sizeof(struct capture_ui_data) == CAPTURE_UI_DATA_SIZE, "size mismatch");

#define AT_OVERLAY_UI_SPEECH_ENABLED   0x01   // speech is on
#define AT_OVERLAY_UI_SPEECH_BUSY      0x02   // speaking right now
#define AT_OVERLAY_UI_HOOK_ACTIVE      0x04   // a text hook is attached
#define AT_OVERLAY_UI_SPEED_AVAILABLE  0x08   // the text output speed can be changed
#define AT_OVERLAY_UI_PLUGIN_SETTINGS  0x10   // the plugin has settings
#define AT_OVERLAY_UI_PLUGIN_HOOKS     0x20   // the plugin has hooks to choose from
#define AT_OVERLAY_UI_TRANSLATION_HIDDEN 0x80
#define AT_OVERLAY_UI_OCR_AVAILABLE    0x40   // the zones the text is read from can be chosen in the game (the app reads the game's frames)

#define AT_OVERLAY_SHOW_SOURCE          0x01   // the source of the text is shown
#define AT_OVERLAY_SHOW_ORIGINAL        0x02   // the original text is shown
#define AT_OVERLAY_SHOW_TRANSLATOR_NAME 0x04   // the name of the translator is shown

#define AT_OVERLAY_FONT_NONE            0xFFFF

// App -> hook: the translation history, oldest entry first, entries separated by
// AT_OVERLAY_HISTORY_SEPARATOR, UTF-8, no NUL; text_len bytes follow the header. The app sends
// the newest entries that fit in CAPTURE_HISTORY_TEXT_MAX
struct capture_history_data {
    uint8_t  type;        // CAPTURE_HISTORY_DATA_TYPE
    uint8_t  reserved0;
    uint16_t reserved1;
    uint32_t text_len;
} AT_PACKED;

#define CAPTURE_HISTORY_DATA_TYPE        19
#define CAPTURE_HISTORY_DATA_HEADER_SIZE 8
#define CAPTURE_HISTORY_TEXT_MAX         24576
#define AT_OVERLAY_HISTORY_SEPARATOR     '\x1e'
static_assert(sizeof(struct capture_history_data) == CAPTURE_HISTORY_DATA_HEADER_SIZE, "size mismatch");

// App -> hook: the fonts the panel can be set in, names only, separated by
// AT_OVERLAY_HISTORY_SEPARATOR, UTF-8, no NUL; text_len bytes follow the header. The first one is
// the default font. Which one is in use is capture_ui_data.font_index; choosing one is
// AT_OVERLAY_CMD_SET_FONT. Only sent to a hook with AT_OVERLAY_CAP_UI
struct capture_fonts_data {
    uint8_t  type;        // CAPTURE_FONTS_DATA_TYPE
    uint8_t  reserved0;
    uint16_t reserved1;
    uint32_t text_len;
} AT_PACKED;

#define CAPTURE_FONTS_DATA_TYPE        20
#define CAPTURE_FONTS_DATA_HEADER_SIZE 8
#define CAPTURE_FONTS_TEXT_MAX         32768
static_assert(sizeof(struct capture_fonts_data) == CAPTURE_FONTS_DATA_HEADER_SIZE, "size mismatch");

// App -> hook: the OCR zone and the area inside it that is left out, as fractions of the game's
// frame (x, y of the top left corner, width, height), for the controls that choose them. Only sent to
// a hook with AT_OVERLAY_CAP_UI
struct capture_ocr_data {
    uint8_t  type;           // CAPTURE_OCR_DATA_TYPE
    uint8_t  flags;          // AT_OVERLAY_OCR_*
    uint16_t reserved;
    float    zone[4];
    float    ignore[4];
    uint8_t  padding[4];
} AT_PACKED;

#define CAPTURE_OCR_DATA_TYPE 22
#define CAPTURE_OCR_DATA_SIZE 40
static_assert(sizeof(struct capture_ocr_data) == CAPTURE_OCR_DATA_SIZE, "size mismatch");

#define AT_OVERLAY_OCR_HAS_ZONE    0x01
#define AT_OVERLAY_OCR_HAS_IGNORE  0x02

// App -> hook: the pictures of the buttons (the same ones the translator window of the app has),
// each as an alpha mask of size x size bytes, one after the other in the order of AT_OVERLAY_ICON_*;
// the hook draws them in the colour of the text. Only sent to a hook with AT_OVERLAY_CAP_UI
struct capture_icons_data {
    uint8_t  type;        // CAPTURE_ICONS_DATA_TYPE
    uint8_t  count;       // AT_OVERLAY_ICON_COUNT
    uint8_t  size;        // the side of a picture, in pixels
    uint8_t  reserved;
    uint32_t data_len;    // count * size * size
} AT_PACKED;

#define CAPTURE_ICONS_DATA_TYPE        23
#define CAPTURE_ICONS_DATA_HEADER_SIZE 8
#define CAPTURE_ICONS_DATA_MAX         65536
static_assert(sizeof(struct capture_icons_data) == CAPTURE_ICONS_DATA_HEADER_SIZE, "size mismatch");

#define AT_OVERLAY_ICON_OCR_ZONE       0
#define AT_OVERLAY_ICON_IGNORE_ZONE    1
#define AT_OVERLAY_ICON_COPY           2
#define AT_OVERLAY_ICON_HISTORY        3
#define AT_OVERLAY_ICON_CLEAR          4
#define AT_OVERLAY_ICON_RETRANSLATE    5
#define AT_OVERLAY_ICON_INJECT         6
#define AT_OVERLAY_ICON_SPEED          7
#define AT_OVERLAY_ICON_HOOK_SELECT    8
#define AT_OVERLAY_ICON_SPEECH_ON      9
#define AT_OVERLAY_ICON_SPEECH_OFF     10
#define AT_OVERLAY_ICON_SPEAK          11
#define AT_OVERLAY_ICON_STOP           12
#define AT_OVERLAY_ICON_SETTINGS       13
#define AT_OVERLAY_ICON_DONE           14
#define AT_OVERLAY_ICON_COUNT          15

// App -> hook: the settings of the plugin that reads the hooked game's text, to be edited in the game
// (the PluginSettingsDialog of the app). Kind 1 opens them with this content, 2 closes them. The
// text: records separated by AT_OVERLAY_HISTORY_SEPARATOR, the first the title of the window, then one
// for each setting, its fields separated by AT_OVERLAY_HOOK_FIELD_SEPARATOR: key, type ('bool' or
// 'list'), label, hint, example, the value, the default. A bool's value is '0' or '1', a list's
// the lines of it. Only sent to a hook with AT_OVERLAY_CAP_UI
struct capture_plugin_data {
    uint8_t  type;        // CAPTURE_PLUGIN_DATA_TYPE
    uint8_t  kind;        // AT_OVERLAY_PLUGIN_*
    uint16_t reserved;
    uint32_t text_len;
} AT_PACKED;

#define CAPTURE_PLUGIN_DATA_TYPE        24
#define CAPTURE_PLUGIN_DATA_HEADER_SIZE 8
#define CAPTURE_PLUGIN_TEXT_MAX         24576
static_assert(sizeof(struct capture_plugin_data) == CAPTURE_PLUGIN_DATA_HEADER_SIZE, "size mismatch");

#define AT_OVERLAY_PLUGIN_OPEN  1
#define AT_OVERLAY_PLUGIN_CLOSE 2

// Hook -> app: something that does not fit the fixed size of an event. Kind AT_OVERLAY_TEXT_PLUGIN_APPLY:
// the values the user applied, a record for each setting: its key and its value, separated by
// AT_OVERLAY_HOOK_FIELD_SEPARATOR, the records by AT_OVERLAY_HISTORY_SEPARATOR
struct capture_text_event {
    uint8_t  type;        // CAPTURE_TEXT_EVENT_TYPE
    uint8_t  kind;        // AT_OVERLAY_TEXT_*
    uint16_t reserved;
    uint32_t text_len;
} AT_PACKED;

#define CAPTURE_TEXT_EVENT_TYPE        25
#define CAPTURE_TEXT_EVENT_HEADER_SIZE 8
#define CAPTURE_TEXT_EVENT_MAX         16384
static_assert(sizeof(struct capture_text_event) == CAPTURE_TEXT_EVENT_HEADER_SIZE, "size mismatch");

#define AT_OVERLAY_TEXT_PLUGIN_APPLY 1
// Hook -> app: the font file the overlay's font picker chose by browsing; the text is its path,
// UTF-8. The app applies it the way it applies AT_OVERLAY_CMD_SET_FONT, so that the settings of
// the app and of the overlay stay in sync
#define AT_OVERLAY_TEXT_FONT_PATH 2

// App -> hook: the text blocks the hook has found in the game (the app's HookTextModel), for the
// controls that choose which of them are shown. A record per block, in the order the app shows
// them, records separated by AT_OVERLAY_HISTORY_SEPARATOR, and in each record, separated by
// AT_OVERLAY_HOOK_FIELD_SEPARATOR: the label, the flags (one character: '0' + AT_OVERLAY_HOOK_*)
// and the current text. order_version changes when the blocks or their order do, and the commands
// that name a block by its place in the list carry it, so that one meant for an older list is
// dropped. Only sent to a hook with AT_OVERLAY_CAP_UI
struct capture_hooks_data {
    uint8_t  type;           // CAPTURE_HOOKS_DATA_TYPE
    uint8_t  mode;           // AT_OVERLAY_HOOK_MODE_*
    uint16_t burst_ms;       // how long to wait for other blocks (the mode FOLLOW_LAST)
    uint32_t order_version;
    uint32_t text_len;
} AT_PACKED;

#define CAPTURE_HOOKS_DATA_TYPE        21
#define CAPTURE_HOOKS_DATA_HEADER_SIZE 12
#define CAPTURE_HOOKS_TEXT_MAX         24576
#define AT_OVERLAY_HOOK_FIELD_SEPARATOR '\x1f'
static_assert(sizeof(struct capture_hooks_data) == CAPTURE_HOOKS_DATA_HEADER_SIZE, "size mismatch");

#define AT_OVERLAY_HOOK_MODE_FOLLOW_LAST  0   // only the block that changed last is shown
#define AT_OVERLAY_HOOK_MODE_SHOW_ALL     1   // every ticked block is shown

#define AT_OVERLAY_HOOK_SELECTED  0x01   // ticked: shown in the overlay
#define AT_OVERLAY_HOOK_GROUP     0x02   // several blocks made one
#define AT_OVERLAY_HOOK_PICKED    0x04   // picked (highlighted) to be made a group with the other picked blocks

// After the blocks, AT_OVERLAY_HOOK_SECTION_SEPARATOR and the saved ones (kept for the next launch):
// records separated by AT_OVERLAY_HISTORY_SEPARATOR, each a kind ('0' a block, '1' a group), the
// label and a text, separated by AT_OVERLAY_HOOK_FIELD_SEPARATOR. Blocks first, then groups, in the
// order of the app's list: AT_OVERLAY_CMD_HOOK_DELETE_SAVED names one by its place in it
#define AT_OVERLAY_HOOK_SECTION_SEPARATOR '\x1d'

// Hook -> app, capture_event_data of kind AT_OVERLAY_EVENT_COMMAND: a button of the controls in
// the game was pressed. The command is in `reason`, its arguments (if any) in zone_x..zone_h
#define AT_OVERLAY_EVENT_COMMAND 3

#define AT_OVERLAY_CMD_COPY          1   // copy the text to the clipboard
#define AT_OVERLAY_CMD_CLEAR         2   // clear the translations
#define AT_OVERLAY_CMD_RETRANSLATE   3
#define AT_OVERLAY_CMD_SPEECH_TOGGLE 4   // speech on / off
#define AT_OVERLAY_CMD_SPEAK_LAST    5
#define AT_OVERLAY_CMD_SPEECH_STOP   6

// The look of the panel (the settings of the overlay; the app applies them and sends the style back)
#define AT_OVERLAY_CMD_SET_TRANSPARENCY  7    // arg0: 0..100 (percent of the background that shows)
#define AT_OVERLAY_CMD_SET_FONT_SIZE     8    // arg0: pt, arg1: 1 = size the text to the panel
#define AT_OVERLAY_CMD_SET_TEXT_COLOR    9    // arg0..3: r, g, b, a in 0..255
#define AT_OVERLAY_CMD_SET_BG_COLOR      10   // arg0..2: r, g, b in 0..255 (preserves the current alpha)
#define AT_OVERLAY_CMD_SET_CORNER_RADIUS 11   // arg0: px
#define AT_OVERLAY_CMD_SET_ALIGN         12   // arg0: 0 = left, 1 = center, 2 = right
#define AT_OVERLAY_CMD_SET_MARGINS       13   // arg0..3: top, bottom, left, right in px
#define AT_OVERLAY_CMD_SET_SHOW          14   // arg0: AT_OVERLAY_SHOW_* as a number
#define AT_OVERLAY_CMD_SET_FONT          15   // arg0: the index in the list of fonts

// What only a text hook has (the buttons are there while AT_OVERLAY_UI_HOOK_ACTIVE is set)
#define AT_OVERLAY_CMD_INJECT_HOOK       16   // inject the hook again
#define AT_OVERLAY_CMD_SET_SPEED         17   // arg0: ms the text is collected for before it is shown
#define AT_OVERLAY_CMD_HOOK_OPEN         18   // the list of blocks is opened: start from what is shown
#define AT_OVERLAY_CMD_HOOK_TOGGLE       19   // arg0: place in the list, arg1: order_version, arg2: 1 = ticked
#define AT_OVERLAY_CMD_HOOK_MOVE         20   // arg0: place in the list, arg1: order_version, arg2: the place of the block it goes next to
#define AT_OVERLAY_CMD_HOOK_APPLY        21   // show the ticked blocks now
#define AT_OVERLAY_CMD_HOOK_SAVE         22   // keep the ticked blocks for the next launch
#define AT_OVERLAY_CMD_HOOK_CLEAR        23   // forget the text of the blocks
#define AT_OVERLAY_CMD_HOOK_SET_MODE     24   // arg0: AT_OVERLAY_HOOK_MODE_*
#define AT_OVERLAY_CMD_HOOK_SET_WAIT     25   // arg0: ms
#define AT_OVERLAY_CMD_HOOK_PICK         29   // arg0: place in the list, arg1: order_version, arg2: 1 = picked for a group
#define AT_OVERLAY_CMD_HOOK_GROUP        30   // make a group of the picked blocks
#define AT_OVERLAY_CMD_HOOK_UNGROUP      31   // arg0: place in the list, arg1: order_version
#define AT_OVERLAY_CMD_HOOK_DELETE_SAVED 32   // arg0: place in the saved list, arg1: order_version

#define AT_OVERLAY_CMD_SET_HISTORY_LIMIT 33   // arg0: how many translations the history keeps (1..100)
#define AT_OVERLAY_CMD_PLUGIN_OPEN       34   // open the settings of the plugin (the app answers with capture_plugin_data)
#define AT_OVERLAY_CMD_HOOK_ADD_PLUGIN   35   // arg0: place in the list, arg1: order_version: add the block (or the picked ones) to the hooks of the plugin
#define AT_OVERLAY_CMD_HOOK_SAVE_ONE     36   // arg0: place in the list, arg1: order_version: tick the block and keep it for the next launch
#define AT_OVERLAY_CMD_SET_TRANSLATION_HIDDEN 38 // arg0: 1 to hide the translation window
#define AT_OVERLAY_CMD_EDIT_SHORTCUT     37   // shortcut pressed in the foreground game
#define AT_OVERLAY_CMD_SET_MENU_SCALE    39   // arg0: automatic; arg1: manual scale percent

// The zones the text is read from (arguments: x, y, width, height as fractions of the frame)
#define AT_OVERLAY_CMD_OCR_SET_ZONE      26   // the OCR zone (the ignored area is dropped, as when the zone is drawn on the desktop)
#define AT_OVERLAY_CMD_OCR_SET_IGNORE    27   // the area inside the zone that is not read
#define AT_OVERLAY_CMD_OCR_BEGIN         28   // arg0: 0 = the OCR zone is being chosen (the area left out goes), 1 = the area left out inside it

#define AT_OVERLAY_FRAME_MAPPING "Local\\at_overlay_frame"

// Linux: POSIX shared memory (shm_open) + named semaphores (sem_open)
#define AT_OVERLAY_FRAME_MAPPING_POSIX  "/at_overlay_frame"
#define AT_OVERLAY_CAPTURE_REQUEST_SEM  "/at_overlay_capture_request"
#define AT_OVERLAY_CAPTURE_READY_SEM    "/at_overlay_capture_ready"

#define AT_OVERLAY_FRAME_MAX_WIDTH   3840
#define AT_OVERLAY_FRAME_MAX_HEIGHT  2160
#define AT_OVERLAY_FRAME_FORMAT_BGRA8 1
#define AT_OVERLAY_FRAME_FORMAT_D3D11_SHARED 2
/* For D3D11 shared textures, stride carries these flags instead of a pitch */
#define AT_OVERLAY_D3D11_FLAG_KEYED_MUTEX 0x1u
#define AT_OVERLAY_D3D11_FLAG_FLIP_Y 0x2u

struct at_overlay_frame_header {
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t format;
    uint32_t frame_counter;
    uint32_t reserved[3];
} AT_PACKED;

#define AT_OVERLAY_FRAME_HEADER_SIZE 32
static_assert(sizeof(struct at_overlay_frame_header) == AT_OVERLAY_FRAME_HEADER_SIZE, "size mismatch");

#define AT_OVERLAY_FRAME_MAPPING_SIZE \
    (AT_OVERLAY_FRAME_HEADER_SIZE + (uint64_t)AT_OVERLAY_FRAME_MAX_WIDTH * AT_OVERLAY_FRAME_MAX_HEIGHT * 4)

AT_PACK_POP

// Windows
#define AT_OVERLAY_CAPTURE_PIPE "\\\\.\\pipe\\at_overlay_capture"

// Linux
#define AT_OVERLAY_CAPTURE_SOCKET "/com/at_overlay/capture"

// On-demand frame handshake (Windows)
#define AT_OVERLAY_CAPTURE_REQUEST_EVENT "Local\\at_overlay_capture_request"
#define AT_OVERLAY_CAPTURE_READY_EVENT   "Local\\at_overlay_capture_ready"

// Windows: the Vulkan layer loads into every Vulkan process
#define AT_OVERLAY_VK_TARGETS_FILE "at-overlay-vktargets.txt"

#ifdef __cplusplus
}
#endif
