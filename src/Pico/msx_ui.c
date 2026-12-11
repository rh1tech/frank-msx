/*
 * frank-msx — fMSX for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * https://github.com/rh1tech/frank-msx
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * msx_ui.c — the F11 file manager and the F12 settings: state machine
 *            and renderer.
 *
 * Every page is an MSX SCREEN 0: white on blue, 40 columns, the MSX
 * font. The title is a reverse-video line, the selection a reverse-video
 * bar, the file list an MSX-DOS "DIR", dialogs are framed with the MSX
 * graphic characters, and the last row is BASIC's key line naming the
 * keys of the page.
 */

#include "msx_ui.h"
#include "msx_loader.h"
#include "msx_platform.h"
#include "msx_settings.h"
#include "msx_state.h"
#include "msx_tape.h"
#include "msx_text.h"
#include "msx_video.h"

#include "MSX.h"
#include "EMULib.h"

#include <stdio.h>
#include <string.h>

#include "frank/platform.h"

/* Virtual key constants — mirror the subset our platform.c uses. */
#define XK_F11         0xFFC8
#define XK_Escape      0xFF1B
#define XK_Return      0xFF0D
#define XK_Up          0xFF52
#define XK_Down        0xFF54
#define XK_Left        0xFF51
#define XK_Right       0xFF53
#define XK_Page_Up     0xFF55
#define XK_Page_Down   0xFF56
#define XK_Tab         0xFF09
#define XK_Delete      0xFFFF

/* The screen: MSX SCREEN 0 colours */
#define FG         MT_WHITE
#define BG         MT_DK_BLUE
#define BORDER     MT_LT_BLUE
#define HINT       MT_LT_YELLOW
#define DIM        MT_LT_BLUE   /* what cannot be used here */

/* Rows of every page */
#define ROW_TITLE  0
#define ROW_FIRST  2           /* first content row */
#define ROW_HINT   23
#define LIST_ROWS  18          /* file list: rows 4..21 */
#define MAX_ROWS   LIST_ROWS

/* Targets shown on the first page. First five rows map 1:1 to
 * msx_target_t; the two trailing rows are state-save actions that
 * route straight to the state-slot picker, bypassing the slot-action
 * context menu. */
#define TARGET_ROW_SAVE_STATE  (MSX_TARGET_COUNT + 0)
#define TARGET_ROW_LOAD_STATE  (MSX_TARGET_COUNT + 1)
#define TARGET_PAGE_ROWS       (MSX_TARGET_COUNT + 2)

static const char *TARGET_LABELS[TARGET_PAGE_ROWS] = {
    "Cartridge A",
    "Cartridge B",
    "Disk A",
    "Disk B",
    "Cassette",
    "Save state",
    "Load state",
};

typedef enum {
    UI_HIDDEN = 0,
    UI_SELECT_TARGET,        /* pick Cart A/B, Disk A/B, Tape          */
    UI_SLOT_ACTION,          /* context menu for the chosen slot/drive */
    UI_SELECT_FILE,          /* browse SD to pick a ROM/DSK to mount   */
    UI_SELECT_MAPPER,        /* after picking a cart ROM, choose mapper */
    UI_STATES,               /* Save-state slot picker                 */
    UI_STATES_CONFIRM_DELETE,/* "Delete slot N?" prompt                */
    UI_SETTINGS,
    UI_SETTINGS_CONFIRM,
    UI_BUSY,
    UI_MESSAGE,
} ui_state_t;

static volatile ui_state_t s_state = UI_HIDDEN;
static int  s_target      = 0;
static int  s_file        = 0;
static int  s_scroll      = 0;
static int  s_slot_action = 0;   /* row in UI_SLOT_ACTION */
static int  s_setting_row = 0;
static int  s_settings_scroll = 0;
static int  s_mapper_row  = 0;    /* row in UI_SELECT_MAPPER */
static int  s_pending_file_idx = -1; /* entry chosen before mapper picker */
static int  s_state_row   = 0;    /* row in UI_STATES */
static int  s_state_action = 0;   /* 0=Save, 1=Load */
static ui_state_t s_msg_return = UI_SLOT_ACTION; /* page to return to after UI_MESSAGE */
static bool s_dirty       = true;
static char s_msg[96];

/* Which "mount" behaviour to apply when a file is picked. Cartridge
 * slots force a reset; floppy drives don't. Set when entering
 * UI_SELECT_FILE from UI_SLOT_ACTION. */
static bool s_mount_reset_after = false;

extern int InMenu;             /* fMSX flag — no picture drawn meanwhile */

void msx_ui_init(void) {
    mt_install_palette();
    s_state = UI_HIDDEN;
    InMenu  = 0;
}

bool msx_ui_is_visible(void) { return s_state != UI_HIDDEN; }

/* Save-state slot occupancy for the pages that show it. The pages are
 * redrawn every frame; asking the SD card (f_stat) for every slot on every
 * frame keeps the SD bus busy all the time the menu is open. Cache it and
 * refresh only when the menu opens or a slot is saved / deleted. */
static int8_t s_slot_used[MSX_STATE_SLOTS];
static bool   s_slot_cache_valid = false;

static void slot_cache_invalidate(void) { s_slot_cache_valid = false; }

static bool slot_used(int s) {
    if (!s_slot_cache_valid) {
        for (int i = 0; i < MSX_STATE_SLOTS; ++i)
            s_slot_used[i] = msx_state_slot_exists(i) ? 1 : 0;
        s_slot_cache_valid = true;
    }
    return s_slot_used[s] != 0;
}

void msx_ui_show(void) {
    if (s_state != UI_HIDDEN) return;
    msx_rescan();
    slot_cache_invalidate();
    s_state  = UI_SELECT_TARGET;
    s_target = 0;
    s_file   = 0;
    s_scroll = 0;
    s_dirty  = true;
    InMenu   = 1;
}

void msx_ui_show_settings(void) {
    if (s_state != UI_HIDDEN) return;
    msx_settings_init_from_bootstate();
    s_setting_row     = 0;
    s_settings_scroll = 0;
    s_state  = UI_SETTINGS;
    s_dirty  = true;
    InMenu   = 1;
}

extern volatile byte XKeyState[20];

void msx_ui_hide(void) {
    s_state = UI_HIDDEN;
    InMenu  = 0;
    /* Reset both the host-visible shadow matrix and the core-facing
     * KeyState, so Joystick()'s XKeyState→KeyState copy can't re-inject
     * the pre-overlay state (the Enter that confirmed a load-state, held
     * when the MSX comes back). 0xFF = "no keys pressed" in fMSX's matrix. */
    memset((void *)XKeyState, 0xFF, sizeof(XKeyState));
    memset((void *)KeyState,  0xFF, sizeof(KeyState));
}

void msx_ui_toggle(void) {
    if (s_state == UI_HIDDEN) msx_ui_show();
    else                      msx_ui_hide();
}

void msx_ui_toggle_settings(void) {
    if (s_state == UI_HIDDEN) msx_ui_show_settings();
    else                      msx_ui_hide();
}

static void draw_busy(const char *message);

/* Paint a "please wait" box and put it on the screen now: the caller
 * then blocks on SD / PSRAM work for a while. */
void msx_ui_show_busy(const char *message) {
    draw_busy(message);
    msx_video_present((uint8_t)(MSX_UI_PAL + BORDER));
    msx_video_wait_shown();
}

/* ---- helpers ---------------------------------------------------- */

static void clamp_file_scroll(void) {
    if (s_file < 0) s_file = 0;
    if (s_file >= msx_entry_count + 1) s_file = msx_entry_count; /* +1 for ".." */
    int total = msx_entry_count + (strcmp(msx_current_dir, "/") != 0 ? 1 : 0);
    if (s_file >= total) s_file = total - 1;
    if (s_file < 0) s_file = 0;
    if (s_file < s_scroll) s_scroll = s_file;
    else if (s_file >= s_scroll + MAX_ROWS) s_scroll = s_file - MAX_ROWS + 1;
    if (s_scroll < 0) s_scroll = 0;
}

/* Returns the "real" entry index for list row `row`, or -1 for the
 * synthetic ".." entry. */
static int list_row_to_entry(int row, bool *is_parent) {
    bool has_parent = strcmp(msx_current_dir, "/") != 0;
    if (is_parent) *is_parent = false;
    if (has_parent) {
        if (row == 0) { if (is_parent) *is_parent = true; return -1; }
        return row - 1;
    }
    return row;
}

/* Decide which target a filename can be mounted to. */
static bool target_accepts(msx_target_t t, msx_entry_kind_t k) {
    if (t == MSX_TARGET_CART_A || t == MSX_TARGET_CART_B) return k == MSX_ENTRY_ROM;
    if (t == MSX_TARGET_DISK_A || t == MSX_TARGET_DISK_B) return k == MSX_ENTRY_DISK;
    if (t == MSX_TARGET_TAPE) return k == MSX_ENTRY_TAPE;
    return false;
}

/* ---- key handling ---------------------------------------------- */

static bool handle_target_page(unsigned int xk) {
    switch (xk) {
        case XK_Up:
            if (s_target > 0) --s_target; else s_target = TARGET_PAGE_ROWS - 1;
            s_dirty = true; return true;
        case XK_Down:
            if (++s_target >= TARGET_PAGE_ROWS) s_target = 0;
            s_dirty = true; return true;
        case XK_Return:
            if (s_target == TARGET_ROW_SAVE_STATE) {
                s_state_row = 0;
                s_state_action = 0;     /* Save */
                s_state = UI_STATES;
                s_dirty = true;
            } else if (s_target == TARGET_ROW_LOAD_STATE) {
                s_state_row = 0;
                s_state_action = 1;     /* Load */
                s_state = UI_STATES;
                s_dirty = true;
            } else {
                s_state        = UI_SLOT_ACTION;
                s_slot_action  = 0;
                s_dirty        = true;
            }
            return true;
        case XK_Escape:
            msx_ui_hide(); return true;
    }
    return false;
}

/* ---- Slot-action page — context menu for the chosen slot/drive ---- */

/* Dynamic action list. The rows depend on slot type (cart vs disk)
 * and whether something is currently mounted. We build a tiny
 * per-action descriptor so the handler and renderer agree. */
typedef enum {
    SLOT_ACT_INSERT = 0,      /* cart: insert + reset, disk/tape: insert */
    SLOT_ACT_CHANGE,          /* same as INSERT but shown as "Change"    */
    SLOT_ACT_EJECT,
    SLOT_ACT_CREATE_BLANK,    /* disk only */
    SLOT_ACT_SAVE_DSK,        /* disk only */
    SLOT_ACT_SAVE_FDI,        /* disk only */
    SLOT_ACT_REWIND,          /* tape only */
    SLOT_ACT_TURBO_TOGGLE,    /* tape only — toggle waveform generator */
    SLOT_ACT_CANCEL,
} slot_act_kind_t;

typedef struct {
    slot_act_kind_t kind;
    const char     *label;
} slot_act_row_t;

#define MAX_SLOT_ACTS 8

/* Human-friendly noun for the slot-action labels. */
static const char *slot_noun_for(msx_target_t t) {
    switch (t) {
        case MSX_TARGET_DISK_A:
        case MSX_TARGET_DISK_B: return "disk";
        case MSX_TARGET_TAPE:   return "tape";
        default:                return "cartridge";
    }
}

static int build_slot_actions(slot_act_row_t out[MAX_SLOT_ACTS]) {
    msx_target_t t = (msx_target_t)s_target;
    bool is_disk   = (t == MSX_TARGET_DISK_A || t == MSX_TARGET_DISK_B);
    bool is_tape   = (t == MSX_TARGET_TAPE);
    bool loaded    = msx_mounted_name(t) != NULL;
    int n = 0;
    const char *noun = slot_noun_for(t);

    if (loaded) {
        /* "Change <noun>" / "Eject" are common to all three kinds.
         * Disk gets extra save options; tape gets Rewind + turbo. */
        static char change_label[24];
        snprintf(change_label, sizeof(change_label), "Change %s", noun);
        out[n++] = (slot_act_row_t){ SLOT_ACT_CHANGE, change_label };
        out[n++] = (slot_act_row_t){ SLOT_ACT_EJECT,  "Eject" };
        if (is_disk) {
            out[n++] = (slot_act_row_t){ SLOT_ACT_SAVE_DSK, "Save as .DSK" };
            out[n++] = (slot_act_row_t){ SLOT_ACT_SAVE_FDI, "Save as .FDI" };
        }
        if (is_tape) {
            out[n++] = (slot_act_row_t){ SLOT_ACT_REWIND, "Rewind" };
            /* Label is regenerated on every render so it reflects the
             * live waveform-generator state. Points at a static buffer
             * — there's only ever one turbo row on screen at a time. */
            static char turbo_label[32];
            snprintf(turbo_label, sizeof(turbo_label),
                     "Turbo loader: %s",
                     msx_tape_get_waveform_enabled() ? "On" : "Off");
            out[n++] = (slot_act_row_t){ SLOT_ACT_TURBO_TOGGLE, turbo_label };
        }
    } else {
        static char insert_label[24];
        snprintf(insert_label, sizeof(insert_label), "Insert %s", noun);
        out[n++] = (slot_act_row_t){ SLOT_ACT_INSERT, insert_label };
        if (is_disk)
            out[n++] = (slot_act_row_t){ SLOT_ACT_CREATE_BLANK, "Create new blank disk" };
    }
    out[n++] = (slot_act_row_t){ SLOT_ACT_CANCEL, "Cancel" };
    return n;
}

/* If `success_msg` is non-NULL we stay on the UI and pop a Notice;
 * otherwise we hide the overlay (nothing more to tell the user). */
static void report_status(int rc, const char *fail_prefix,
                          const char *success_msg) {
    if (rc == 0) {
        if (success_msg) {
            snprintf(s_msg, sizeof(s_msg), "%s", success_msg);
            s_state = UI_MESSAGE;
            s_dirty = true;
        } else {
            msx_ui_hide();
        }
    } else {
        snprintf(s_msg, sizeof(s_msg), "%s (code %d)",
                 fail_prefix ? fail_prefix : "Failed", rc);
        s_state = UI_MESSAGE;
        s_dirty = true;
    }
}

static void perform_slot_action(slot_act_kind_t k) {
    msx_target_t t  = (msx_target_t)s_target;
    bool is_cart    = (t == MSX_TARGET_CART_A || t == MSX_TARGET_CART_B);

    switch (k) {
        case SLOT_ACT_INSERT:
        case SLOT_ACT_CHANGE:
            /* Hand off to the file picker. Cartridge always resets
             * after mount; disk does not. */
            s_mount_reset_after = is_cart;
            s_state  = UI_SELECT_FILE;
            s_file   = 0;
            s_scroll = 0;
            s_dirty  = true;
            return;
        case SLOT_ACT_EJECT:
            msx_ui_show_busy("Ejecting...");
            report_status(msx_eject(t), "Eject failed", NULL);
            return;
        case SLOT_ACT_CREATE_BLANK:
            msx_ui_show_busy("Creating blank disk image...");
            report_status(msx_create_blank_disk(t), "Create failed",
                          "Blank disk created and mounted.");
            return;
        case SLOT_ACT_SAVE_DSK:
            msx_ui_show_busy("Saving disk as .DSK...");
            report_status(msx_save_disk(t, 7  /* FMT_MSXDSK */),
                          "Save failed",
                          "Saved as .DSK under /MSX/.");
            return;
        case SLOT_ACT_SAVE_FDI:
            msx_ui_show_busy("Saving disk as .FDI...");
            report_status(msx_save_disk(t, 4  /* FMT_FDI */),
                          "Save failed",
                          "Saved as .FDI under /MSX/.");
            return;
        case SLOT_ACT_REWIND:
            /* Only reachable from the tape slot. No SD/PSRAM work — just
             * reset the tape cursor. */
            msx_tape_rewind();
            snprintf(s_msg, sizeof(s_msg), "Tape rewound.");
            s_state = UI_MESSAGE;
            s_msg_return = UI_SLOT_ACTION;
            s_dirty = true;
            return;
        case SLOT_ACT_TURBO_TOGGLE:
            /* Flip the real-time waveform generator. Route through the
             * settings layer so the toggle is persisted to msx.ini and
             * survives a reboot. Stays on the slot-action page so the
             * user can immediately verify the new state in the label. */
            g_settings.turbo_tape = !g_settings.turbo_tape;
            msx_tape_set_waveform_enabled(g_settings.turbo_tape != 0);
            msx_settings_save();
            s_dirty = true;
            return;
        case SLOT_ACT_CANCEL:
            s_state = UI_SELECT_TARGET;
            s_dirty = true;
            return;
    }
}

static bool handle_slot_action_page(unsigned int xk) {
    slot_act_row_t rows[MAX_SLOT_ACTS];
    int n = build_slot_actions(rows);

    switch (xk) {
        case XK_Up:
            if (s_slot_action > 0) --s_slot_action;
            else s_slot_action = n - 1;
            s_dirty = true; return true;
        case XK_Down:
            if (++s_slot_action >= n) s_slot_action = 0;
            s_dirty = true; return true;
        case XK_Escape:
            s_state = UI_SELECT_TARGET;
            s_dirty = true; return true;
        case XK_Return:
            if (s_slot_action >= 0 && s_slot_action < n)
                perform_slot_action(rows[s_slot_action].kind);
            return true;
    }
    return false;
}

/* ---- Settings page ------------------------------------------------ */

/* Row layout: one row per setting, then Apply and "Back to MSX".
 * Restart lives outside the menu on Ctrl+Alt+Del. */
#define SETTINGS_APPLY_ROW   (MSX_SETTING_COUNT)
#define SETTINGS_BACK_ROW    (MSX_SETTING_COUNT + 1)
#define SETTINGS_TOTAL_ROWS  (MSX_SETTING_COUNT + 2)

/* Rows 2..21 of the screen; scroll when the settings grow past them. */
#define SETTINGS_VISIBLE_ROWS 20

static void clamp_settings_scroll(void) {
    if (s_setting_row < s_settings_scroll)
        s_settings_scroll = s_setting_row;
    else if (s_setting_row >= s_settings_scroll + SETTINGS_VISIBLE_ROWS)
        s_settings_scroll = s_setting_row - SETTINGS_VISIBLE_ROWS + 1;
    if (s_settings_scroll < 0) s_settings_scroll = 0;
    if (s_settings_scroll > SETTINGS_TOTAL_ROWS - SETTINGS_VISIBLE_ROWS)
        s_settings_scroll = SETTINGS_TOTAL_ROWS - SETTINGS_VISIBLE_ROWS;
    if (s_settings_scroll < 0) s_settings_scroll = 0;
}

static bool handle_settings_page(unsigned int xk) {
    switch (xk) {
        case XK_Escape:
            /* Settings is a standalone dialog — Esc closes the whole
             * overlay rather than returning to the loader. */
            msx_ui_hide();
            return true;
        case XK_Up:
            if (s_setting_row > 0) --s_setting_row;
            else s_setting_row = SETTINGS_TOTAL_ROWS - 1;
            clamp_settings_scroll();
            s_dirty = true; return true;
        case XK_Down:
            if (++s_setting_row >= SETTINGS_TOTAL_ROWS) s_setting_row = 0;
            clamp_settings_scroll();
            s_dirty = true; return true;
        case XK_Page_Up:
            s_setting_row -= SETTINGS_VISIBLE_ROWS / 2;
            if (s_setting_row < 0) s_setting_row = 0;
            clamp_settings_scroll();
            s_dirty = true; return true;
        case XK_Page_Down:
            s_setting_row += SETTINGS_VISIBLE_ROWS / 2;
            if (s_setting_row >= SETTINGS_TOTAL_ROWS)
                s_setting_row = SETTINGS_TOTAL_ROWS - 1;
            clamp_settings_scroll();
            s_dirty = true; return true;
        case XK_Left:
            if (s_setting_row < MSX_SETTING_COUNT)
                msx_settings_step((msx_setting_id_t)s_setting_row, -1);
            s_dirty = true; return true;
        case XK_Right:
            if (s_setting_row < MSX_SETTING_COUNT)
                msx_settings_step((msx_setting_id_t)s_setting_row, +1);
            s_dirty = true; return true;
        case XK_Return:
            if (s_setting_row == SETTINGS_APPLY_ROW) {
                /* a new CPU clock restarts the board; the rest resets the MSX */
                if (msx_settings_clock_pending()) {
                    msx_ui_show_busy("Restarting...");
                    msx_settings_clock_restart();
                }
                s_state = UI_SETTINGS_CONFIRM;
                s_dirty = true;
            } else if (s_setting_row == SETTINGS_BACK_ROW) {
                msx_ui_hide();
            }
            return true;
    }
    return false;
}

static bool handle_settings_confirm(unsigned int xk) {
    switch (xk) {
        case XK_Escape:
            s_state = UI_SETTINGS;
            s_dirty = true;
            return true;
        case XK_Return:
            /* Hide UI first so PutImage stops overlaying, then reset
             * the MSX. ResetMSX() reallocates RAM/VRAM, reloads the
             * BIOS, and clears cart state if the Model changed. */
            msx_ui_hide();
            msx_settings_apply_and_reset();
            return true;
    }
    return false;
}

/* ---- Save-state slot picker ------------------------------------- */

/* Layout: header = "Save / Load", row per slot = "Slot N  [used/empty]".
 * Reached from the F11 loader target page (Save current state / Load state
 * rows). Esc returns to that target page. */
static bool handle_states_page(unsigned int xk) {
    switch (xk) {
        case XK_Escape:
            s_state = UI_SELECT_TARGET;
            s_dirty = true;
            return true;
        case XK_Up:
            if (s_state_row > 0) --s_state_row;
            else s_state_row = MSX_STATE_SLOTS - 1;
            s_dirty = true; return true;
        case XK_Down:
            if (++s_state_row >= MSX_STATE_SLOTS) s_state_row = 0;
            s_dirty = true; return true;
        case XK_Delete:
            /* Only prompt when the slot actually holds something —
             * deleting an empty slot is a no-op we don't want to
             * confirm for. */
            if (msx_state_slot_exists(s_state_row)) {
                s_state = UI_STATES_CONFIRM_DELETE;
                s_dirty = true;
            }
            return true;
        case XK_Return: {
            int rc;
            if (s_state_action == 0) {
                msx_ui_show_busy("Saving state to PSRAM + SD...");
                rc = msx_state_save(s_state_row);
                slot_cache_invalidate();
                if (rc == 0) {
                    snprintf(s_msg, sizeof(s_msg),
                             "State saved to slot %d.", s_state_row);
                    /* Success notice — dismiss closes the overlay so
                     * the user drops straight back into the game. */
                    s_msg_return = UI_HIDDEN;
                    s_state = UI_MESSAGE; s_dirty = true;
                } else {
                    snprintf(s_msg, sizeof(s_msg),
                             "Save failed (code %d)", rc);
                    s_msg_return = UI_STATES;
                    s_state = UI_MESSAGE; s_dirty = true;
                }
            } else {
                if (!msx_state_slot_exists(s_state_row)) {
                    snprintf(s_msg, sizeof(s_msg),
                             "Slot %d is empty.", s_state_row);
                    s_msg_return = UI_STATES;
                    s_state = UI_MESSAGE; s_dirty = true;
                    return true;
                }
                msx_ui_show_busy("Loading state from SD...");
                rc = msx_state_load(s_state_row);
                if (rc == 0) {
                    /* Hide and resume — the MSX state is now restored. */
                    msx_ui_hide();
                } else {
                    snprintf(s_msg, sizeof(s_msg),
                             "Load failed (code %d)", rc);
                    s_msg_return = UI_STATES;
                    s_state = UI_MESSAGE; s_dirty = true;
                }
            }
            return true;
        }
    }
    return false;
}

static bool handle_states_confirm_delete(unsigned int xk) {
    switch (xk) {
        case XK_Escape:
            s_state = UI_STATES;
            s_dirty = true;
            return true;
        case XK_Return: {
            int rc = msx_state_delete(s_state_row);
            slot_cache_invalidate();
            if (rc == 0) {
                snprintf(s_msg, sizeof(s_msg),
                         "Slot %d deleted.", s_state_row);
            } else {
                snprintf(s_msg, sizeof(s_msg),
                         "Delete failed (code %d)", rc);
            }
            /* Back to the slot picker so the user can see the updated
             * [used/empty] hint and continue working. */
            s_msg_return = UI_STATES;
            s_state = UI_MESSAGE;
            s_dirty = true;
            return true;
        }
    }
    return false;
}

/* ---- Mapper picker (cartridge only) ----------------------------- */

/* MAP_* values from MSX.h: 0=Gen8, 1=Gen16, 2=Konami5, 3=Konami4,
 * 4=ASCII8, 5=ASCII16, 6=GMaster2, 7=FMPAC, 8=GUESS (our default). */
static const struct { int id; const char *label; } MAPPER_CHOICES[] = {
    { 8, "Auto (guess)" },
    { 0, "Generic 8 KB" },
    { 1, "Generic 16 KB" },
    { 2, "Konami (SCC, 5/7/9/B)" },
    { 3, "Konami (4/6/8/A)" },
    { 4, "ASCII 8 KB" },
    { 5, "ASCII 16 KB" },
    { 6, "GameMaster 2" },
    { 7, "FMPAC" },
};
#define MAPPER_CHOICE_COUNT ((int)(sizeof(MAPPER_CHOICES)/sizeof(MAPPER_CHOICES[0])))

static bool handle_mapper_page(unsigned int xk) {
    switch (xk) {
        case XK_Up:
            if (s_mapper_row > 0) --s_mapper_row;
            else s_mapper_row = MAPPER_CHOICE_COUNT - 1;
            s_dirty = true; return true;
        case XK_Down:
            if (++s_mapper_row >= MAPPER_CHOICE_COUNT) s_mapper_row = 0;
            s_dirty = true; return true;
        case XK_Escape:
            s_state = UI_SELECT_FILE;
            s_dirty = true; return true;
        case XK_Return: {
            int mapper = MAPPER_CHOICES[s_mapper_row].id;
            int idx = s_pending_file_idx;
            if (idx < 0) { msx_ui_hide(); return true; }
            s_state = UI_BUSY;
            msx_ui_show_busy("Loading cartridge...");
            int rc = msx_mount_entry_with_mapper(idx, (msx_target_t)s_target,
                                                 mapper, s_mount_reset_after);
            s_pending_file_idx = -1;
            if (rc == 0) msx_ui_hide();
            else {
                snprintf(s_msg, sizeof(s_msg),
                         "Mount failed (code %d)", rc);
                s_state = UI_MESSAGE; s_dirty = true;
            }
            return true;
        }
    }
    return false;
}

static bool handle_file_page(unsigned int xk) {
    bool has_parent = strcmp(msx_current_dir, "/") != 0;
    int total = msx_entry_count + (has_parent ? 1 : 0);

    switch (xk) {
        case XK_Up:
            if (total == 0) return true;
            if (s_file > 0) --s_file; else s_file = total - 1;
            clamp_file_scroll(); s_dirty = true; return true;
        case XK_Down:
            if (total == 0) return true;
            if (++s_file >= total) s_file = 0;
            clamp_file_scroll(); s_dirty = true; return true;
        case XK_Page_Up:
            s_file -= MAX_ROWS / 2;
            clamp_file_scroll(); s_dirty = true; return true;
        case XK_Page_Down:
            s_file += MAX_ROWS / 2;
            clamp_file_scroll(); s_dirty = true; return true;
        case XK_Escape:
            /* Back to the slot's action menu, not all the way to target. */
            s_state = UI_SLOT_ACTION;
            s_dirty = true; return true;
        case XK_Return: {
            if (total == 0) return true;
            bool is_parent;
            int  e = list_row_to_entry(s_file, &is_parent);
            if (is_parent) {
                msx_enter_parent();
                s_file = 0; s_scroll = 0;
                s_dirty = true; return true;
            }
            if (e < 0 || e >= msx_entry_count) return true;
            if (msx_entries[e].kind == MSX_ENTRY_DIR) {
                msx_enter_subdir(msx_entries[e].name);
                s_file = 0; s_scroll = 0;
                s_dirty = true; return true;
            }
            if (!target_accepts((msx_target_t)s_target, msx_entries[e].kind)) {
                snprintf(s_msg, sizeof(s_msg), "Wrong file type for %s",
                         TARGET_LABELS[s_target]);
                s_state = UI_MESSAGE;
                s_dirty = true; return true;
            }

            /* Cartridge: ask for mapper first.
             * Disk: mount immediately (no mapper concept). */
            bool is_cart = (s_target == MSX_TARGET_CART_A ||
                            s_target == MSX_TARGET_CART_B);
            if (is_cart) {
                s_pending_file_idx = e;
                s_mapper_row = 0;       /* default = Auto */
                s_state = UI_SELECT_MAPPER;
                s_dirty = true;
                return true;
            }

            s_state = UI_BUSY;
            s_dirty = true;
            const char *busy_msg = (s_target == MSX_TARGET_TAPE)
                                       ? "Loading tape..."
                                       : "Loading disk image...";
            msx_ui_show_busy(busy_msg);
            int rc = msx_mount_entry(e, (msx_target_t)s_target,
                                     s_mount_reset_after);
            if (rc == 0) {
                msx_ui_hide();
            } else {
                snprintf(s_msg, sizeof(s_msg), "Mount failed (code %d)", rc);
                s_state = UI_MESSAGE;
                s_dirty = true;
            }
            return true;
        }
    }
    return false;
}

bool msx_ui_handle_key(unsigned int xk) {
    if (xk == XK_F11) { msx_ui_toggle(); return true; }
    if (s_state == UI_HIDDEN) return false;
    if (s_state == UI_MESSAGE) {
        if (xk == XK_Return || xk == XK_Escape) {
            /* After dismissing a notice, close the overlay — most
             * messages report the outcome of an action the user just
             * finished (save-state, mount, eject), so returning to
             * the emulator is what they want. The slot-action / other
             * pages that want a different flow should set
             * s_msg_return before raising UI_MESSAGE. */
            if (s_msg_return == UI_HIDDEN) {
                msx_ui_hide();
            } else {
                s_state = s_msg_return;
                s_msg_return = UI_HIDDEN;   /* reset for next time */
                s_dirty = true;
            }
        }
        return true;
    }
    if (s_state == UI_BUSY) return true;
    if (s_state == UI_SELECT_TARGET)    return handle_target_page(xk);
    if (s_state == UI_SLOT_ACTION)      return handle_slot_action_page(xk);
    if (s_state == UI_SELECT_FILE)      return handle_file_page(xk);
    if (s_state == UI_SELECT_MAPPER)    return handle_mapper_page(xk);
    if (s_state == UI_STATES)           return handle_states_page(xk);
    if (s_state == UI_STATES_CONFIRM_DELETE)
                                        return handle_states_confirm_delete(xk);
    if (s_state == UI_SETTINGS)         return handle_settings_page(xk);
    if (s_state == UI_SETTINGS_CONFIRM) return handle_settings_confirm(xk);
    return false;
}

/* ---- renderer --------------------------------------------------- */

/* The page: title line in reverse video, the key line at the bottom */
static void chrome(uint8_t *fb, const char *title, const char *const keys[], int nkeys) {
    mt_begin(fb, FG, BG, BORDER);
    mt_fill(0, ROW_TITLE, MT_COLS, 1, ' ', BG, FG);
    mt_print(1, ROW_TITLE, "FRANK MSX", BG, FG);
    int len = (int)strlen(title);
    if (len > MT_COLS - 12) len = MT_COLS - 12;
    mt_printn(MT_COLS - 1 - len, ROW_TITLE, title, len, BG, FG);
    mt_fkeys(keys, nkeys);
}

static void hint(const char *s) { mt_field(1, ROW_HINT, s, MT_COLS - 2, HINT, BG); }

/* One list row, `sel` in reverse video across the screen */
static void row_text(int row, const char *s, bool sel, int fg) {
    int f = sel ? BG : fg, b = sel ? FG : BG;
    mt_putc(0, row, ' ', f, b);
    mt_field(1, row, s, MT_COLS - 2, f, b);
    mt_putc(MT_COLS - 1, row, ' ', f, b);
}

/* A label and its value on one row, the label's dots running up to it */
static void row_pair(int row, const char *label, const char *value, int vcol, bool sel, int fg) {
    int f = sel ? BG : fg, b = sel ? FG : BG;
    mt_fill(0, row, MT_COLS, 1, ' ', f, b);
    int n = mt_print(2, row, label, f, b);
    for (int c = 2 + n + 1; c < vcol - 1; c++) mt_putc(c, row, '.', sel ? f : DIM, b);
    mt_field(vcol, row, value, MT_COLS - 1 - vcol, f, b);
}

/* A dialog: a frame of MSX graphic characters in the middle */
static int dialog(int w, int h, const char *title) {
    int col = (MT_COLS - w) / 2, row = (MT_ROWS - h) / 2 - 1;
    mt_box(col, row, w, h, title, FG, BG);
    return row + 1;
}

static void scrollbar(int col, int row, int rows, int total, int first) {
    if (total <= rows) return;
    int thumb = rows * rows / total;
    if (thumb < 1) thumb = 1;
    int at = (rows - thumb) * first / (total - rows);
    for (int r = 0; r < rows; r++)
        mt_putc(col, row + r, r >= at && r < at + thumb ? MT_BLOCK : MT_V,
                r >= at && r < at + thumb ? FG : DIM, BG);
}

static const char *base_name(const char *p) {
    const char *s = strrchr(p, '/');
    return s ? s + 1 : p;
}

static const char *const KEYS_TARGET[] = { "Ret Open", "Esc Close", "F12 Setup" };
static const char *const KEYS_ACTION[] = { "Ret Do", "Esc Back" };
static const char *const KEYS_FILE[]   = { "Ret Load", "Esc Back", "PgUp/PgDn" };
static const char *const KEYS_OK[]     = { "Ret Ok" };
static const char *const KEYS_YESNO[]  = { "Ret Yes", "Esc No" };
static const char *const KEYS_SETUP[]  = { "<> Change", "Ret Apply", "Esc Close" };
static const char *const KEYS_SAVE[]   = { "Ret Save", "Del Erase", "Esc Back" };
static const char *const KEYS_LOAD[]   = { "Ret Load", "Del Erase", "Esc Back" };
static const char *const KEYS_WAIT[]   = { "" };

static void render_target_page(uint8_t *fb) {
    chrome(fb, "Files", KEYS_TARGET, 3);
    int row = ROW_FIRST + 1;
    for (int i = 0; i < TARGET_PAGE_ROWS; ++i) {
        char buf[32];
        const char *value;
        int fg = FG;
        if (i < MSX_TARGET_COUNT) {
            const char *mounted = msx_mounted_name((msx_target_t)i);
            value = mounted ? base_name(mounted) : "-";
            if (!mounted) fg = FG;
        } else {
            int used = 0;
            for (int s = 0; s < MSX_STATE_SLOTS; ++s)
                if (slot_used(s)) ++used;
            snprintf(buf, sizeof(buf), "%d of %d slots used", used, MSX_STATE_SLOTS);
            value = i == TARGET_ROW_SAVE_STATE ? buf : "";
        }
        if (i == TARGET_ROW_SAVE_STATE) row++;   /* a gap before the states */
        row_pair(row, TARGET_LABELS[i], value, 17, i == s_target, fg);
        row++;
    }
    row += 1;
    char line[MT_COLS + 1];
    snprintf(line, sizeof(line), "Running: %s %s, %s",
             msx_settings_value_label(MSX_SETTING_MODEL),
             msx_settings_value_label(MSX_SETTING_REGION),
             msx_settings_value_label(MSX_SETTING_RAM));
    mt_print(2, row, line, DIM, BG);
    hint(s_target < MSX_TARGET_COUNT ? "Insert, change or eject" :
         s_target == TARGET_ROW_SAVE_STATE ? "Save the machine as it is now" :
                                             "Go back to a saved moment");
}

/* MSX-DOS's DIR: the directory as A:\..., a line per entry, the size in
 * bytes or <dir> */
static void render_file_page(uint8_t *fb) {
    char title[24];
    snprintf(title, sizeof(title), "%s", TARGET_LABELS[s_target]);
    chrome(fb, title, KEYS_FILE, 3);

    char dir[MT_COLS + 8];
    snprintf(dir, sizeof(dir), "A:%s", msx_current_dir);
    for (char *p = dir; *p; p++) if (*p == '/') *p = '\\';
    char line[MT_COLS + 1];
    const char *shown = dir;
    int max = MT_COLS - 15;
    shown = mt_tail(shown, max);
    snprintf(line, sizeof(line), "Directory of %s", shown);
    mt_print(1, ROW_FIRST, line, FG, BG);

    bool has_parent = strcmp(msx_current_dir, "/") != 0;
    int total = msx_entry_count + (has_parent ? 1 : 0);
    const int top = ROW_FIRST + 2;
    if (total == 0) {
        mt_print(2, top, "File not found", FG, BG);
        mt_print(2, top + 2, "Put ROM, DSK and CAS files", DIM, BG);
        mt_print(2, top + 3, "on the SD card under /MSX.", DIM, BG);
    } else {
        for (int i = 0; i < LIST_ROWS; ++i) {
            int row = s_scroll + i;
            if (row >= total) break;
            bool is_parent;
            int ei = list_row_to_entry(row, &is_parent);
            const char *name = "..";
            char size[12] = "<dir>";
            int fg = FG;
            if (!is_parent) {
                msx_entry_t *e = &msx_entries[ei];
                name = e->name;
                if (e->kind != MSX_ENTRY_DIR) {
                    snprintf(size, sizeof(size), "%lu", (unsigned long)e->size);
                    /* what cannot go into this slot, dimmed */
                    if (!target_accepts((msx_target_t)s_target, e->kind)) fg = DIM;
                }
            }
            bool sel = row == s_file;
            int f = sel ? BG : fg, b = sel ? FG : BG;
            const int y = top + i;
            mt_fill(0, y, MT_COLS - 1, 1, ' ', f, b);
            mt_field(1, y, name, 27, f, b);
            int sl = (int)strlen(size);
            mt_print(MT_COLS - 2 - sl, y, size, f, b);
        }
        scrollbar(MT_COLS - 1, top, LIST_ROWS, total, s_scroll);
        int files = 0, dirs = 0;
        for (int i = 0; i < msx_entry_count; i++)
            if (msx_entries[i].kind == MSX_ENTRY_DIR) dirs++; else files++;
        snprintf(line, sizeof(line), "%5d file%s %5d dir%s", files, files == 1 ? " " : "s",
                 dirs, dirs == 1 ? "" : "s");
        mt_print(1, top + LIST_ROWS, line, FG, BG);
    }
    hint(s_target < MSX_TARGET_COUNT && (s_target == MSX_TARGET_CART_A || s_target == MSX_TARGET_CART_B)
             ? "ROM files; the MSX restarts with it" :
         s_target == MSX_TARGET_TAPE ? "CAS files; then RUN\"CAS:\"" :
                                       "DSK files; the MSX goes on");
}

static void render_slot_action_page(uint8_t *fb) {
    render_target_page(fb);
    mt_fkeys(KEYS_ACTION, 2);

    slot_act_row_t rows[MAX_SLOT_ACTS];
    int n = build_slot_actions(rows);
    if (s_slot_action >= n) s_slot_action = n - 1;
    if (s_slot_action < 0)  s_slot_action = 0;

    const int w = 30;
    int row = dialog(w, n + 4, TARGET_LABELS[s_target]);
    const int col = (MT_COLS - w) / 2 + 1;
    const char *mounted = msx_mounted_name((msx_target_t)s_target);
    mt_field(col + 1, row, mounted ? base_name(mounted) : "(empty)", w - 4, DIM, BG);
    row += 2;
    for (int i = 0; i < n; ++i) {
        bool sel = i == s_slot_action;
        int f = sel ? BG : FG, b = sel ? FG : BG;
        mt_putc(col, row + i, ' ', f, b);
        mt_field(col + 1, row + i, rows[i].label, w - 3, f, b);
    }
    hint("");
}

static void render_mapper_page(uint8_t *fb) {
    render_file_page(fb);
    mt_fkeys(KEYS_FILE, 2);
    const int w = 30;
    int row = dialog(w, MAPPER_CHOICE_COUNT + 4, "MegaROM mapper");
    const int col = (MT_COLS - w) / 2 + 1;
    mt_print(col + 1, row, "Auto works for most", DIM, BG);
    row += 2;
    for (int i = 0; i < MAPPER_CHOICE_COUNT; ++i) {
        bool sel = i == s_mapper_row;
        int f = sel ? BG : FG, b = sel ? FG : BG;
        mt_putc(col, row + i, ' ', f, b);
        mt_field(col + 1, row + i, MAPPER_CHOICES[i].label, w - 3, f, b);
    }
    hint("");
}

static void render_states_page(uint8_t *fb) {
    bool save = s_state_action == 0;
    chrome(fb, save ? "Save state" : "Load state", save ? KEYS_SAVE : KEYS_LOAD, 3);
    mt_print(1, ROW_FIRST, save ? "Save the MSX as it is now to:" : "Go back to the MSX saved in:", FG, BG);
    for (int i = 0; i < MSX_STATE_SLOTS; ++i) {
        char label[16];
        snprintf(label, sizeof(label), "Slot %d", i + 1);
        row_pair(ROW_FIRST + 2 + i, label, slot_used(i) ? "saved" : "empty", 17,
                 i == s_state_row, slot_used(i) ? FG : DIM);
    }
    hint("Saved under /MSX/STATE on the SD card");
}

static void render_states_confirm_delete(uint8_t *fb) {
    render_states_page(fb);
    mt_fkeys(KEYS_YESNO, 2);
    int row = dialog(30, 5, "Erase");
    char line[32];
    snprintf(line, sizeof(line), "Erase slot %d?", s_state_row + 1);
    mt_center(row, line, FG, BG);
    mt_center(row + 1, "It cannot be undone.", DIM, BG);
}

/* Hints for the settings */
static const char *setting_hint(int row) {
    static char buf[MT_COLS + 1];
    if (row == SETTINGS_APPLY_ROW)
        return msx_settings_clock_pending() ? "Saves the clock and restarts the board"
                                            : "Resets the MSX with these settings";
    if (row == SETTINGS_BACK_ROW) return "Settings are saved to /MSX/msx.ini";
    switch ((msx_setting_id_t)row) {
        case MSX_SETTING_CPU:
            if (msx_settings_clock_failed()) {
                snprintf(buf, sizeof(buf), "%d MHz did not start; back to default",
                         msx_settings_clock_failed());
                return buf;
            }
            return "Apply restarts the board at this clock";
        case MSX_SETTING_AUDIO:   return "Plays at once on the chosen output";
        case MSX_SETTING_FRAMESKIP: return "Fewer frames drawn; the MSX keeps pace";
        case MSX_SETTING_FIXEDFONT: return "/MSX/DEFAULT.FNT in place of the BIOS'";
        default:
            return msx_settings_needs_reset((msx_setting_id_t)row)
                       ? "Takes effect with Apply (MSX resets)" : "Takes effect at once";
    }
}

static void render_settings_page(uint8_t *fb) {
    chrome(fb, "Settings", KEYS_SETUP, 3);
    int last = s_settings_scroll + SETTINGS_VISIBLE_ROWS;
    if (last > SETTINGS_TOTAL_ROWS) last = SETTINGS_TOTAL_ROWS;
    for (int i = s_settings_scroll; i < last; ++i) {
        const int row = ROW_FIRST + (i - s_settings_scroll);
        bool sel = i == s_setting_row;
        if (i < MSX_SETTING_COUNT) {
            char value[24];
            const char *v = msx_settings_value_label((msx_setting_id_t)i);
            if (sel) snprintf(value, sizeof(value), "<%s>", v);
            else snprintf(value, sizeof(value), " %s", v);
            row_pair(row, msx_settings_label((msx_setting_id_t)i), value, 21, sel, FG);
        } else if (i == SETTINGS_APPLY_ROW) {
            char label[MT_COLS + 1];
            if (msx_settings_clock_pending())
                snprintf(label, sizeof(label), " Apply: restart at %s",
                         msx_settings_value_label(MSX_SETTING_CPU));
            else
                snprintf(label, sizeof(label), " Apply and reset the MSX");
            row_text(row, label, sel, FG);
        } else {
            row_text(row, " Back to the MSX", sel, FG);
        }
    }
    scrollbar(MT_COLS - 1, ROW_FIRST, SETTINGS_VISIBLE_ROWS, SETTINGS_TOTAL_ROWS, s_settings_scroll);
    hint(setting_hint(s_setting_row));
}

static void render_settings_confirm(uint8_t *fb) {
    render_settings_page(fb);
    mt_fkeys(KEYS_YESNO, 2);
    int row = dialog(32, 6, "Reset");
    mt_center(row, "The MSX restarts with the", FG, BG);
    mt_center(row + 1, "new settings; what it is", FG, BG);
    mt_center(row + 2, "running now is lost. Reset?", FG, BG);
}

static void render_message_page(uint8_t *fb) {
    chrome(fb, "Files", KEYS_OK, 1);
    int len = mt_len(s_msg);
    int w = len + 6 < 24 ? 24 : len + 6;
    if (w > MT_COLS) w = MT_COLS;
    int row = dialog(w, 5, "Notice");
    mt_center(row + 1, s_msg, FG, BG);
}

static void draw_busy(const char *message) {
    uint8_t *fb = msx_video_back();
    chrome(fb, "Working", KEYS_WAIT, 1);
    const char *m = message ? message : "Please wait...";
    int len = mt_len(m);
    int w = len + 6 < 24 ? 24 : len + 6;
    if (w > MT_COLS) w = MT_COLS;
    int row = dialog(w, 5, "Please wait");
    mt_center(row + 1, m, FG, BG);
}

uint8_t msx_ui_render(uint8_t *fb) {
    switch (s_state) {
        case UI_SELECT_TARGET:    render_target_page(fb);      break;
        case UI_SLOT_ACTION:      render_slot_action_page(fb); break;
        case UI_SELECT_FILE:      render_file_page(fb);        break;
        case UI_SELECT_MAPPER:    render_mapper_page(fb);      break;
        case UI_STATES:           render_states_page(fb);      break;
        case UI_STATES_CONFIRM_DELETE:
                                  render_states_confirm_delete(fb); break;
        case UI_SETTINGS:         render_settings_page(fb);    break;
        case UI_SETTINGS_CONFIRM: render_settings_confirm(fb); break;
        case UI_MESSAGE:          render_message_page(fb);     break;
        case UI_BUSY:
        default:                  draw_busy(NULL);             break;
    }
    s_dirty = false;
    return (uint8_t)(MSX_UI_PAL + BORDER);
}
