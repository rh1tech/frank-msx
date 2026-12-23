/*
 * frank-msx — fMSX for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * https://github.com/rh1tech/frank-msx
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * msx_menu.c — the 640x480 menus in the emulator's flow (msx_menu.h), and
 *              the settings they show.
 *
 * While the menus are shown their screen is the emulator's SRAM, its hot
 * code among it (msx_mem.c): nothing of fMSX may run. So the settings are
 * changed in a copy (V), and an eject, a new disk, a file chosen, a state,
 * a reset are written down and done after the emulator is back. When one
 * of them fails the menu comes up again and says so.
 */
#include "msx_menu.h"

#include <stdio.h>
#include <string.h>

#include "MSX.h"
#include "ff.h"
#include "frank/platform.h"
#include "hardware/clocks.h"
#include "hardware/structs/qmi.h"

#include "msx_loader.h"
#include "msx_mem.h"
#include "msx_platform.h"
#include "msx_settings.h"
#include "msx_state.h"
#include "msx_tape.h"
#include "msx_text.h"
#include "msx_video.h"

#include "browser.h"
#include "browser_view.h"
#include "ingame.h"
#include "pixfont.h"
#include "settings_ui.h"
#include "ui_core.h"
#include "welcome.h"

#define BOARD MSX_BOARD_ID
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

_Static_assert((int)BV_CART_A == MSX_TARGET_CART_A && (int)BV_CART_B == MSX_TARGET_CART_B &&
               (int)BV_DISK_A == MSX_TARGET_DISK_A && (int)BV_DISK_B == MSX_TARGET_DISK_B &&
               (int)BV_TAPE == MSX_TARGET_TAPE && (int)BV_PLACES == MSX_TARGET_COUNT, "the browser's places");
_Static_assert(SHOT_W == MSX_FB_WIDTH && SHOT_H == MSX_FB_HEIGHT, "the paused picture");

static bool available, is_open;
static int state_slot;

/* ---- the settings while the menus are shown ---- */

static struct {
    int model, region, ram, vram, joy1, joy2, fmpac;   /* these restart the MSX */
    int color, frameskip, all_sprites, autofire_a, autofire_b, autospace, fixed_font, cheats, turbo_tape, m1_wait, crt,
        crt_strength;
    int audio, volume, welcome, mhz;
} V;

#define EACH(F) \
    F(model) F(region) F(ram) F(vram) F(joy1) F(joy2) F(fmpac) F(color) F(frameskip) F(all_sprites) F(autofire_a) \
    F(autofire_b) F(autospace) F(fixed_font) F(cheats) F(turbo_tape) F(m1_wait) F(crt) F(crt_strength) F(volume) F(welcome)

static void settings_out(void) {
#define F(f) V.f = g_settings.f;
    EACH(F)
#undef F
    V.audio = g_settings.audio_mode;
    V.mhz = msx_settings_clock_pick();
}

static void settings_in(void) {
#define F(f) g_settings.f = (uint8_t)V.f;
    EACH(F)
#undef F
    g_settings.audio_mode = (uint8_t)V.audio;
    msx_settings_set_clock_pick(V.mhz);
}

/* ---- what is to be done once the emulator is back ---- */

static struct {
    bool eject[MSX_TARGET_COUNT], blank[2], dsk[2], fdi[2], rewind;
    int mapper;                       /* for the next cartridge */
} todo;

/* ---- texts ---- */

static const char *const model_opts[] = {"MSX1", "MSX2", "MSX2+"};
static const char *const ram_opts[] = {"64K", "128K", "256K", "512K"};
static const char *const vram_opts[] = {"32K", "64K", "128K", "256K", "512K"};

static const char *clocks_text(void) {
    static char buf[48];
    const unsigned sys = (unsigned)(clock_get_hz(clk_sys) / 1000000);
    const unsigned m1 = (qmi_hw->m[1].timing & QMI_M1_TIMING_CLKDIV_BITS) >> QMI_M1_TIMING_CLKDIV_LSB;
    const unsigned m0 = (qmi_hw->m[0].timing & QMI_M0_TIMING_CLKDIV_BITS) >> QMI_M0_TIMING_CLKDIV_LSB;
    snprintf(buf, sizeof buf, "%u / %u / %u MHz", sys, m1 && frank_psram_size() ? sys / m1 : 0, m0 ? sys / m0 : 0);
    return buf;
}

static const char *version_text(void) {
    static char buf[48];
    snprintf(buf, sizeof buf, "v%s  \xC2\xB7  %s", FRANK_MSX_VERSION, BOARD);
    return buf;
}

static const char *machine_text(void) {
    static char buf[24];
    snprintf(buf, sizeof buf, "%s %s", model_opts[g_settings.model], ram_opts[g_settings.ram]);
    return buf;
}

/* the file in a slot, a drive or the recorder, or NULL */
static const char *in_place(int t) {
    const char *p = msx_mounted_name((msx_target_t)t);
    if (!p) return NULL;
    const char *s = strrchr(p, '/');
    return s ? s + 1 : p;
}

static const char *place_text(int t) {
    if ((t == MSX_TARGET_DISK_A || t == MSX_TARGET_DISK_B) && todo.blank[t - MSX_TARGET_DISK_A]) return "a new disk";
    const char *n = in_place(t);
    return !n ? "empty" : todo.eject[t] ? "comes out" : n;
}

/* ---- the items ---- */

#define PLACE(fn, t) \
    static const char *fn##_text(void) { return place_text(t); } \
    static bool fn##_in(void) { return in_place(t) && !todo.eject[t]; } \
    static void fn##_eject(void) { todo.eject[t] = true; }
PLACE(slot_a, MSX_TARGET_CART_A)
PLACE(slot_b, MSX_TARGET_CART_B)
PLACE(drive_a, MSX_TARGET_DISK_A)
PLACE(drive_b, MSX_TARGET_DISK_B)
PLACE(tape, MSX_TARGET_TAPE)

static void blank_a(void) { todo.blank[0] = true; }
static void blank_b(void) { todo.blank[1] = true; }
static bool can_blank_a(void) { return !todo.blank[0]; }
static bool can_blank_b(void) { return !todo.blank[1]; }
static void dsk_a(void) { todo.dsk[0] = true; }
static void dsk_b(void) { todo.dsk[1] = true; }
static void fdi_a(void) { todo.fdi[0] = true; }
static void fdi_b(void) { todo.fdi[1] = true; }
static bool can_dsk_a(void) { return in_place(MSX_TARGET_DISK_A) && !todo.dsk[0]; }
static bool can_dsk_b(void) { return in_place(MSX_TARGET_DISK_B) && !todo.dsk[1]; }
static bool can_fdi_a(void) { return in_place(MSX_TARGET_DISK_A) && !todo.fdi[0]; }
static bool can_fdi_b(void) { return in_place(MSX_TARGET_DISK_B) && !todo.fdi[1]; }
static void tape_rewind(void) { todo.rewind = true; }
static bool can_rewind(void) { return tape_in() && !todo.rewind; }

/* the outputs in the order they are offered */
static const uint8_t audio_order[] = {MSX_AUDIO_AUTO, MSX_AUDIO_HDMI, MSX_AUDIO_I2S, MSX_AUDIO_PWM, MSX_AUDIO_SPEAKER,
                                      MSX_AUDIO_HEADPHONES, MSX_AUDIO_HAT, MSX_AUDIO_DISABLED};
static const char *const audio_opts[] = {"Board", "HDMI", "I2S DAC", "PWM", "Speaker", "Headphones", "DAC HAT", "Off"};
static bool audio_ok(int v) { return msx_settings_audio_available(audio_order[v]); }
static int get_audio(void) {
    for (int i = 0; i < COUNT(audio_order); i++)
        if (audio_order[i] == V.audio) return i;
    return 0;
}
static void set_audio(int v) { V.audio = audio_order[v]; }

static const int cpu_mhz[] = {378, 504};
static const char *const cpu_opts[] = {"378 MHz", "504 MHz"};
static bool cpu_ok(int v) { return msx_settings_clock_fits(cpu_mhz[v]); }
static bool cpu_offered(void) { return cpu_ok(0) + cpu_ok(1) > 1; }
static int get_cpu(void) { return V.mhz >= 500 ? 1 : 0; }
static void set_cpu(int v) { V.mhz = cpu_mhz[v]; }

/* fMSX's MAP_* numbers, Auto (MAP_GUESS) first */
static const uint8_t mapper_id[] = {MAP_GUESS, 0, 1, 2, 3, 4, 5, 6, 7};
static const char *const mapper_opts[] = {"Auto", "Generic 8K", "Generic 16K", "Konami SCC", "Konami", "ASCII 8K",
                                          "ASCII 16K", "GameMaster 2", "FM-PAC"};

static const char *const region_opts[] = {"NTSC, 60 Hz", "PAL, 50 Hz"};
static const char *const joy_opts[] = {"Empty", "Joystick", "Mouse, as a stick", "Mouse"};
static const char *const color_opts[] = {"Colour", "Black and white", "Sepia", "Green screen", "Amber"};
static const char *const skip_opts[] = {"None", "1 of 2", "2 of 3", "3 of 4", "4 of 5"};
static const char *const crt_opts[] = {"Off", "Scanlines", "Aperture grille"};
static bool crt_on(void) { return msx_video_crt_available() && V.crt; }

#define RESTARTS " The MSX restarts on leaving."

static const si_item_t machine[] = {
    {"Model", SI_RADIO, 0, 2, model_opts, .var = &V.model,
     .help = "MSX1, MSX2 or MSX2+, each with its BIOS from /MSX on the card." RESTARTS},
    {"Region", SI_RADIO, 0, 1, region_opts, .var = &V.region, .help = "The video chip's frames a second." RESTARTS},
    {"RAM", SI_RADIO, 0, 3, ram_opts, .var = &V.ram, .help = "The memory mapper's size." RESTARTS},
    {"Video RAM", SI_RADIO, 0, 4, vram_opts, .var = &V.vram,
     .help = "128K is an MSX2's; SCREEN 7 and 8 need it." RESTARTS},
    {"MSX-MUSIC", SI_BOOL, .var = &V.fmpac, .help = "FM sound, with FMPAC.ROM in /MSX." RESTARTS},
#if MSX_Z80_CORE
    {"M1 wait state", SI_BOOL, .var = &V.m1_wait,
     .help = "A real MSX's processor waits on every opcode: some 15% slower. Off as in fMSX."},
#endif
};

static const si_item_t carts[] = {
    {"Slot A", SI_INFO, .text = slot_a_text, .help = "The cartridge in slot A. F11 chooses one."},
    {"Slot B", SI_INFO, .text = slot_b_text, .help = "The cartridge in slot B. F11 chooses one (X or Insert asks where)."},
    {"Take out slot A", SI_ACTION, .visible = slot_a_in, .run = slot_a_eject, .help = "The cartridge out." RESTARTS},
    {"Take out slot B", SI_ACTION, .visible = slot_b_in, .run = slot_b_eject, .help = "The cartridge out." RESTARTS},
    {"Mapper", SI_RADIO, 0, COUNT(mapper_opts) - 1, mapper_opts, .var = &todo.mapper,
     .help = "How the next cartridge chosen switches its ROM's pages. Auto finds it for most; not kept."},
};

static const si_item_t disks[] = {
    {"Drive A", SI_INFO, .text = drive_a_text, .help = "The disk in drive A. F11 chooses one; X or Insert asks where."},
    {"Drive B", SI_INFO, .text = drive_b_text, .help = "The disk in drive B. F11 chooses one; X or Insert asks where."},
    {"Take out drive A", SI_ACTION, .visible = drive_a_in, .run = drive_a_eject, .help = "What was written to it is saved."},
    {"Take out drive B", SI_ACTION, .visible = drive_b_in, .run = drive_b_eject, .help = "What was written to it is saved."},
    {"New disk in drive A", SI_ACTION, .visible = can_blank_a, .run = blank_a, .help = "Empty, formatted, 720K: NEWnnn.DSK in /MSX."},
    {"New disk in drive B", SI_ACTION, .visible = can_blank_b, .run = blank_b, .help = "Empty, formatted, 720K: NEWnnn.DSK in /MSX."},
    {"Copy drive A to a .DSK", SI_ACTION, .visible = can_dsk_a, .run = dsk_a, .help = "As it is now: SAVEnnn.DSK in /MSX."},
    {"Copy drive B to a .DSK", SI_ACTION, .visible = can_dsk_b, .run = dsk_b, .help = "As it is now: SAVEnnn.DSK in /MSX."},
    {"Copy drive A to an .FDI", SI_ACTION, .visible = can_fdi_a, .run = fdi_a, .help = "As it is now: SAVEnnn.FDI in /MSX."},
    {"Copy drive B to an .FDI", SI_ACTION, .visible = can_fdi_b, .run = fdi_b, .help = "As it is now: SAVEnnn.FDI in /MSX."},
};

static const si_item_t tapes[] = {
    {"Tape", SI_INFO, .text = tape_text, .help = "The cassette in the recorder. F11 chooses one and shows what loads it."},
    {"Take it out", SI_ACTION, .visible = tape_in, .run = tape_eject, .help = "The cassette out."},
    {"Rewind", SI_ACTION, .visible = can_rewind, .run = tape_rewind, .help = "To its start."},
    {"Turbo loaders", SI_BOOL, .var = &V.turbo_tape,
     .help = "The tape's sound itself, for the few games that load without the BIOS. Off for the rest."},
};

static const si_item_t picture[] = {
    {"Monitor", SI_RADIO, 0, MSX_COLOR_COUNT - 1, color_opts, .var = &V.color,
     .help = "Colour, or a screen of one colour."},
    {"CRT effect", SI_RADIO, 0, 2, crt_opts, msx_video_crt_available, .var = &V.crt,
     .help = "A tube's look on the MSX's picture: dark lines between its lines, and with the grille its red, green "
             "and blue stripes."},
    {"Scanlines", SI_INT, 0, 10, .visible = crt_on, .var = &V.crt_strength,
     .help = "How dark the lines between the picture's lines are."},
    {"Frames skipped", SI_RADIO, 0, 4, skip_opts, .var = &V.frameskip,
     .help = "Fewer frames drawn for a slower CPU clock; the MSX keeps its pace."},
    {"All sprites", SI_BOOL, .var = &V.all_sprites,
     .help = "More of them on a line than the video chip shows: no flicker, but some games hide things that way."},
    {"Fixed font", SI_BOOL, .var = &V.fixed_font, .help = "The text screens in DEFAULT.FNT's letters, from /MSX."},
};

static const si_item_t sound[] = {
    {"Output", SI_RADIO, 0, COUNT(audio_opts) - 1, audio_opts, NULL, audio_ok, .get = get_audio, .set = set_audio,
     .help = "HDMI: in the cable; the others: on the board, the picture plain DVI. DEL held at power-on: on the board."},
    {"Volume", SI_INT, 0, 16, .var = &V.volume, .help = "The level of the PSG, the SCC and MSX-MUSIC together."},
};

static const si_item_t controls[] = {
    {"Port 1", SI_RADIO, 0, 3, joy_opts, .var = &V.joy1, .help = "What the first pad, or the mouse, is to the MSX." RESTARTS},
    {"Port 2", SI_RADIO, 0, 3, joy_opts, .var = &V.joy2, .help = "The second pad's port." RESTARTS},
    {"Autofire, button A", SI_BOOL, .var = &V.autofire_a, .help = "Held, it fires again and again."},
    {"Autofire, button B", SI_BOOL, .var = &V.autofire_b, .help = "Held, it fires again and again."},
    {"Autofire, SPACE", SI_BOOL, .var = &V.autospace, .help = "Held, it fires again and again."},
};

static const si_item_t system_items[] = {
    {"CPU clock", SI_RADIO, 0, 1, cpu_opts, cpu_offered, cpu_ok, .get = get_cpu, .set = set_cpu,
     .help = "The board restarts at it on leaving. If it fails to start, the build's comes back."},
    {"Cheats", SI_BOOL, .var = &V.cheats, .help = "A game's cheats from /MSX/CHEATS, its name with .mcf."},
    {"Welcome screen", SI_BOOL, .var = &V.welcome, .help = "The turning MSX when the board starts."},
    {"Clocks now", SI_INFO, .text = clocks_text, .help = "CPU, PSRAM and flash, as they run."},
    {"Version", SI_INFO, .text = version_text, .help = "FRANK MSX: the MSX for the FRANK boards. rh1.tech"},
};

static const si_cat_t cats[] = {
    {"Machine", machine, COUNT(machine), NULL}, {"Cartridges", carts, COUNT(carts), NULL},
    {"Disks", disks, COUNT(disks), NULL}, {"Tape", tapes, COUNT(tapes), NULL},
    {"Picture", picture, COUNT(picture), NULL}, {"Sound", sound, COUNT(sound), NULL},
    {"Controls", controls, COUNT(controls), NULL}, {"System", system_items, COUNT(system_items), NULL},
};

static void run_settings(void) {
    static const settings_ui_ctx_t ctx = {.board = BOARD, .version = FRANK_MSX_VERSION, .cats = cats, .ncats = COUNT(cats)};
    settings_ui_run(&ctx);
}

/* ---- the screen ---- */

bool msx_menu_init(void) {
    if (!frank_psram_size()) return false;
    msx_mem_init();
    ui_init();
    pix_set_font(mt_font());
    return available = true;
}

bool msx_menu_available(void) { return available; }
bool msx_menu_is_open(void) { return is_open; }

static bool screen_on(void) {
    platform_set_ui_mode(true);
    ui_hal_reset_keys();
    if (!msx_mem_out()) {
        platform_set_ui_mode(false);
        return false;
    }
    if (!msx_video_set_menus(true)) {
        printf("menus: no 640x480 on this output\n");
        msx_mem_in();
        platform_set_ui_mode(false);
        return false;
    }
    return is_open = true;
}

static void screen_off(void) {
    msx_video_set_menus(false);
    msx_mem_in();
    platform_set_ui_mode(false);
    is_open = false;
}

void msx_menu_welcome(void) {
    if (!g_settings.welcome || !screen_on()) return;
    char notice[40];
    const int failed = msx_settings_clock_failed();
    snprintf(notice, sizeof notice, "%d MHz DID NOT START", failed);
    const welcome_ctx_t c = {.board = BOARD, .version = FRANK_MSX_VERSION, .clocks = clocks_text(),
                             .machine = machine_text(), .notice = failed ? notice : NULL};
    welcome_run(&c);
    screen_off();
}

/* ---- over the MSX ---- */

static uint32_t used_slots(void) {
    uint32_t m = 0;
    for (int i = 0; i < MSX_STATE_SLOTS; i++)
        if (msx_state_slot_exists(i)) m |= 1u << i;
    return m;
}

/* what the menu is over: the cartridge, the disk, the tape, or the MSX */
static void title_text(char *out, int n) {
    for (int t = 0; t < MSX_TARGET_COUNT; t++)
        if (in_place(t)) {
            bv_clean_name(in_place(t), out, n);
            return;
        }
    snprintf(out, (size_t)n, "%s", machine_text());
}

/* the emulator is back: the ejects, disks and tapes asked for in the settings */
static const char *do_media(void) {
    const char *bad = NULL;
    for (int d = 0; d < 2; d++) {
        const msx_target_t t = d ? MSX_TARGET_DISK_B : MSX_TARGET_DISK_A;
        if (todo.dsk[d] && msx_save_disk(t, FMT_MSXDSK)) bad = "The disk cannot be copied";
        if (todo.fdi[d] && msx_save_disk(t, FMT_FDI)) bad = "The disk cannot be copied";
    }
    for (int t = 0; t < MSX_TARGET_COUNT; t++)
        if (todo.eject[t]) msx_eject((msx_target_t)t);
    for (int d = 0; d < 2; d++) {
        if (!todo.blank[d]) continue;
        const msx_target_t t = d ? MSX_TARGET_DISK_B : MSX_TARGET_DISK_A;
        if (in_place(t)) msx_eject(t);   /* what was written to it saved */
        if (msx_create_blank_disk(t)) bad = "The new disk cannot be made";
    }
    if (todo.rewind) msx_tape_rewind();
    const int mapper = todo.mapper;
    memset(&todo, 0, sizeof todo);
    todo.mapper = mapper;
    return bad;
}

/* the file chosen, in; a disk to start: without the cartridges, which
 * would start before it */
static const char *do_mount(const browser_pick_t *p) {
    const bool disk = p->place == BV_DISK_A || p->place == BV_DISK_B, cart = p->place == BV_CART_A || p->place == BV_CART_B;
    FILINFO fi;
    if (disk && f_stat("/MSX/DISK.ROM", &fi) != FR_OK) return "Disks need DISK.ROM in /MSX";
    if (disk && p->start)
        for (int t = MSX_TARGET_CART_A; t <= MSX_TARGET_CART_B; t++)
            if (in_place(t)) msx_eject((msx_target_t)t);
    if (cart) msx_settings_flush_all();   /* the battery memory of the one that comes out */
    const int rc = msx_mount_path(p->path, (msx_target_t)p->place, mapper_id[todo.mapper], cart);
    printf("menu: %s: %d\n", p->path, rc);
    if (rc) return cart ? "The MSX cannot run this cartridge" : disk ? "This disk cannot be read" : "This tape cannot be read";
    todo.mapper = 0;
    if (disk && p->start) msx_settings_request_reset_current();
    return NULL;
}

static const char *do_state_load(void) {
    const int rc = msx_state_load(state_slot);
    if (!rc) return NULL;
    printf("menu: state %d: %d\n", state_slot, rc);
    return rc == -5 ? "Saved with other cartridges in" : rc == -6 ? "Saved with another size of RAM" : "The state cannot be loaded";
}

/* the menu once, and what was chosen; a line for the next time when that
 * failed */
static const char *menu_once(bool files, const char *note) {
    static browser_pick_t pick UI_PSRAM_BSS;
    static uint8_t rgb[256][3] UI_PSRAM_BSS;
    static char title[256] UI_PSRAM_BSS;   /* a file's whole name: its tags go from the end */
    const uint32_t used = used_slots();
    title_text(title, sizeof title);
    settings_out();
    const uint8_t was_audio = g_settings.audio_mode;
    const msx_settings_t before = g_settings;
    msx_tape_hold(true);
    if (!screen_on()) {
        msx_tape_hold(false);
        return NULL;
    }
    uint8_t border;
    const uint8_t *shot = msx_video_shot(&border);
    memcpy(rgb, msx_video_rgb(), sizeof rgb);

    bool picked = false, from_menu = false;
    ig_result_t action = IG_RESUME;
    for (;;) {
        if (files) {
            browser_ctx_t bc = {.board = BOARD, .version = FRANK_MSX_VERSION, .dir = msx_current_dir,
                                .dir_size = sizeof msx_current_dir};
            for (int t = 0; t < BV_PLACES; t++) bc.in[t] = todo.eject[t] ? NULL : in_place(t);
            const browser_result_t r = browser_run(&bc, &pick);
            picked = r == BROWSER_PICKED;
            if (picked || (r == BROWSER_BACK && !from_menu)) break;
            files = false;
            continue;
        }
        const ingame_ctx_t ic = {.shot = shot, .border = border, .rgb = (const uint8_t (*)[3])rgb, .title = title,
                                 .note = note, .slots = MSX_STATE_SLOTS, .used = used, .slot = &state_slot};
        action = ingame_menu(&ic);
        note = NULL;
        if (action == IG_SETTINGS) {
            run_settings();
        } else if (action == IG_FILES) {
            files = from_menu = true;
        } else {
            break;
        }
    }
    screen_off();
    msx_tape_hold(false);

    /* the emulator is back: what changed, to work */
    settings_in();
    if (g_settings.audio_mode != was_audio || g_settings.volume != before.volume) msx_settings_audio_switch();
    const bool changed = memcmp(&g_settings, &before, sizeof before) != 0;
    const char *bad = do_media();
#define F(f) || g_settings.f != before.f
    if (false F(model) F(region) F(ram) F(vram) F(joy1) F(joy2) F(fmpac)) msx_settings_apply_and_reset();
#undef F
    else if (changed) msx_settings_apply_visual();
    if (changed) msx_settings_save();
    if (msx_settings_clock_pending()) msx_settings_clock_restart();   /* does not return */

    const char *failed = NULL;
    if (picked) failed = do_mount(&pick);
    else if (action == IG_SAVE) failed = msx_state_save(state_slot) ? "The state cannot be saved" : NULL;
    else if (action == IG_LOAD) failed = do_state_load();
    else if (action == IG_RESET) msx_settings_request_reset_current();
    return failed ? failed : bad;
}

void msx_menu_run(bool files) {
    const char *note = menu_once(files, NULL);
    while (note) note = menu_once(false, note);
}
