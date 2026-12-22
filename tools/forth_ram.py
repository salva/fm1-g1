"""Inventory a packed G1 device ELF. See docs/FORTH_OWNERS.md for pin evidence."""

import argparse
from collections import Counter
import os
import re
import subprocess


# Key locals by ELF FILE as well as name. Globals do not inherit the last
# FILE record. Unity includes both the device platform and the application.
UNITY = "base/device/unity.c"
OWNERS = {}


def register(unit, owner, path, names):
    for symbol in names.split():
        key = unit, symbol
        if key in OWNERS:
            raise ValueError(f"duplicate ownership: {key}")
        OWNERS[key] = owner, path


register(UNITY, "platform", "base/bsp/chip/fm1_flash.h",
         "fl_jedec_ram fl_uid_ram fl_status_ram fl_erase4k_ram fl_erase4k_begin_ram "
         "fl_erase4k_end_ram fl_prog_ram fl_read_ram")
register(UNITY, "platform", "base/bsp/chip/fm1_clock.h", "fm1_clock_set_stock_ram fm1_clock_pll1_ram")
register(UNITY, "platform", "base/bsp/chip/fm1_cpu1.h",
         "fm1_cpu1_mb fm1_cpu1_fault fm1_cpu1_gave_up fm1_cpu1_on")
register(UNITY, "platform", "base/bsp/chip/fm1_flash_access.h", "fm1_flash_cpu1_idle")
register(UNITY, "platform", "base/bsp/chip/fm1_irq.h", "fm1_fault_c.in_fault")
register(UNITY, "platform", "base/bsp/chip/fm1_sys.h", "fm1_p33_timeouts fm1_boot")
register(UNITY, "platform", "base/bsp/boards/fm1/fm1_input.h",
         "fm1_in fm1_in_stat fm1__br_d fm1__br_lit fm1__br_lv fm1__br_on fm1__br_ph "
         "fm1__br_sel fm1__dim_k fm1__dim_t fm1__mid_n fm1__mid_ph fm1__tick_col "
         "fm1_an fm1_led fm1_led_dim fm1_led_mid")
register(UNITY, "platform", "base/bsp/boards/fm1/fm1_lcd_hw.h", "fm1_lcd_timeouts")
register(UNITY, "platform", "base/bsp/chip/usb.c",
         "ua_ring ep4tx sx_frame sx_out_q midi_in_q midi_out_q ep0_service.alt ep0buf ep1rx ep1tx "
         "mi_r mi_w midi_in_overflow midi_usb_lost mo_r mo_w sx_at sx_busy sx_collect sx_ep sx_epoch "
         "sx_from0 sx_made sx_moved sx_pos sx_r sx_taken sx_top sx_w tx_deaf tx_tried tx_wait "
         "ua_last ua_r ua_w uac usb_poll.tick usb_retry_ms usb_str_buf usb so_r so_w midi_links")
register(UNITY, "platform", "base/bsp/chip/usb_host.c", "uh_cfg uh uh_name uh_rx")
register(UNITY, "platform", "base/bsp/chip/ota.c",
         "ota_dec ota_stage.hdr ota_stage.b ota_deadline ota_msg ota_session.parm ota_try_ms ota_wire")
register(UNITY, "platform", "base/device/main_fm1.c",
         "abuf wdt_stage clock_boot fm1_timer5_irq.sub fm1_timer5_irq.t5_prev fm1_timer5_irq.last "
         "fm1_timer5_irq.acc power_boot power_fix rails_boot rails_tries remote_frame.ack safe_mode "
         "t5_gap_max t5_late t5_run_max usb_due")
register(UNITY, "platform", UNITY, "fm1_ms flash_ok flash_uid")
register(UNITY, "platform", "base/device/plat_fm1.c",
         "audio_cpu_pct audio_xruns batt_bars batt_raw glow_on in_tick led_pos master_pos midi_in_from "
         "midi_n midi_t plat_lights.level play_red remote sxs uac_full usb_play_q12 fm1_usb_serial.sn")
register(UNITY, "platform", "base/device/plat_lock.c", "lock_depth lock_ra lock_t0")
register(UNITY, "platform", "base/device/cpu2.c", "cpu2_booting cpu2_painted")
register(UNITY, "platform", "base/device/stacks.c", "pst_crash pst_painted")
register(UNITY, "platform", "base/device/announce.c", "ann")
register(UNITY, "platform", "base/device/storage.c", "st_buf")
register(UNITY, "platform", "base/device/midi_uart.c", "um_ring um")
register(UNITY, "platform", "base/device/uac_mix.h", "uac_mix.last")
register(UNITY, "frame", "base/device/gfx.c", "cv_px cv_h cv_w cv_y1 pal")
register(UNITY, "frame", "base/device/lcd.c", "lcd_fillbuf lcd_busy lcd_small")
register(UNITY, "frame", "app/display.h", "bands tx")
register(UNITY, "frame", "app/rtos/lcd.h", "lcd_owned")
register(UNITY, "frame", "app/rtos/render.h", "picture")
register(UNITY, "storage", "app/rtos/storage.h", "storage")
register(UNITY, "storage", "app/g1fs.h", "fs fs_io fs_pack.last")
register(UNITY, "storage", "app/catalogue.h", "fs_cat")
register(UNITY, "storage", "app/fs_extent.h", "fs_pins fs_extent_lz")
register(UNITY, "control", "app/fs_system_files.h", "startup_size launch panel_programs")
register(UNITY, "control", "app/ctl.h", "ctl_image ctl_offset")
register(UNITY, "control", "app/control.h", "turn")
register(UNITY, "storage", "app/rtos/storage.h", "control_result control_store")
register(UNITY, "platform", "tools/build_freertos.py", "startup_recovery")
register(UNITY, "comms", "tools/mtp_usb.h", "mtpu mtpu_intr mtpu_bulk mtpu_recv")
register(UNITY, "comms", "app/mtp.h", "mtp_catalog")
register(UNITY, "comms", "app/mtp_protocol.h", "mtp")
register(UNITY, "comms", "app/mtp_store.h",
         "mtp_read_extent.next mtp_read_extent.active mtp_read_extent.token mtp_read_extent.cursor")
register("core/sound_library.c", "sound", "core/sound_library.c", "moon_module moon_program")
register(UNITY, "storage", "app/layout.h", "g1_first")
register(UNITY, "storage", "tools/dynamic.py", "g1_floor")
register(UNITY, "storage", "app/work.h",
         "work_image confirm confirm_at project project_save wait_release work_gen work_pending work_wait")
register(UNITY, "comms", "app/g1.h", "g1")
register(UNITY, "comms", "app/comms.h", "ex_frame comms_notice ex incoming")
register(UNITY, "control", "app/rtos/control.h", "control")
register(UNITY, "control", "app/rtos/usb_retry.h", "control_usb_retry.resetting")
register(UNITY, "engine", "app/app.c", "gain_now")
register(UNITY, "storage", "app/app.c", "saved_panel")
register(UNITY, "frame", "app/app.c", "scr_speed")
register(UNITY, "control", "app/app.c",
         "btn_was g1_activity host_was input_ms keys_was last_usb scan "
         "speak.inst_was speak.algo_was speak.page_was speak.lay_was speak.val_was stale_usb")
register(UNITY, "metrics", "app/app.c", "sent pf pf_ask pf_audio pf_audio_max pf_block_us pf_blocks")
register(UNITY, "art", "app/g1fs_system.h", "active_art art_owner")
register(UNITY, "panel", "app/g1fs_system.h",
         "forth_lookup.transport forth_lookup.buttons forth_lookup.policy "
         "forth_lookup.have_transport forth_lookup.have_buttons forth_lookup.have_policy")

register("?", "platform", "base/bsp/chip/fm1_cpu1.h", "fm1_cpu1_main fm1_cpu1_bar")
register("?", "platform", "base/bsp/chip/fm1_irq.h", "fm1_crash fm1_crash_ctx")
register("?", "platform", "base/device/main_fm1.c", "bootguard fm1b_dbg clock_fix")
register("?", "platform", "base/device/plat_lock.c", "lock_max lock_from")
register("?", "platform", "base/device/panel.c", "panel")
register("?", "rtos", "app/rtos/kernel/tasks.c", "pxCurrentTCB")
register("?", "engine", "core/synth.c",
         "ks_line st voices sin_tab eng_bend eng_rng eng_wheel eng_midi_fn songp")
register("?", "control", "core/h1.c", "opt")
register("?", "frame", "core/gfx.c", "g_frames g_draw g_previous g_poll_fn")
register("?", "sound", "core/sound_library.c", "sound_window sound_drums sound_count sound_library sound_samples")
register("?", "art", "core/artmemory.c", "art_storage")
register("?", "art", "core/artforth.c", "art_frames")
register("?", "art", "core/artpath.c", "art_scratch")
register("?", "art", "core/ui.c", "art_cancelled")

UNITS = {
    "base/bsp/chip/fm1_cpu1.S": "platform",
    "app/rtos/kernel/tasks.c": "rtos",
    "app/rtos/scheduler.c": "rtos",
    "core/synth.c": "engine",
    "core/fx.c": "engine",
    "core/gfx.c": "frame",
    "core/artpath.c": "art",
    "core/h1.c": "storage",
}

# Mixed units: list both sides explicitly. Numeric suffixes are compiler
# fragments of the same declaration, e.g. K.0 in several different engines.
for unit, domain, names in [
    ("core/ui.c", "frame", "queued frame_ready force_full rects rects_left present_bytes"),
    ("core/ui.c", "storage", "dirty save_asked dirty_ms"),
    ("core/ui.c", "art", "vis art_pending drawing art_checkpoint art_step"),
    ("core/ui.c", "ui", "ring_t glob_held edit_at master_raw vol_seen vol_t lv_key toast_t toast_pips "
     "vrng page_t ring_up knob_touch preset page ring_kind btn_held lv_defer lv_used now lv_play name_t "
     "clear_all usb_fn usb_host control_clock last_frame_ms frame_n tsec seq_write_was layer_rec_was "
     "layers_n loop_full_was selection active_col ring_v ring_x lv_key_ms clear_all_ms lv_key_fired "
     "palette_keys btn_fired vk vkv col_vv col_v toast_s key_down key_note enc_ms seq btn_ms h1_control.buf"),
    ("core/sound_library.c", "art", "display loaded ready frame"),
]:
    register(unit, domain, unit, names)

for instrument, audio, visual in [
    ("bard", "B sounding drone_f nose_f drone_r drone_s drone_lv drone_hold wheel_ph",
     "bud cr ears nm_w seen_s cur_staff cur_x last_t pagel drone_vis last_y"),
    ("bonk", "K hat_gen", "grain_seed seen_serial grain_t jit"),
    ("cozy", "C dust_rng wow_ph flut_ph wander_t wander trem_ph sounding hum_ph act pop_e pop_lp "
     "hiss_lp radio_s lp_l lp_r", "bolt bolt_x bolt_seed pot_seen pot_idle pot_done pot_p pot_v pot_x "
     "pot_y pot_t ear lamp_a seen cur_c steam tail_ph rec_ph lamp_v"),
    ("haunt", "H hum_ph", "jitter_seed wisp_x wisp_y tri_t eyes_done eyes seen_g lev_h thin flick twist"),
    ("ink", "I ink_last ink_pitch", "pen_y seen_i pen_v beat_x splay scroll head col_n cur_id cur_w cur_y"),
    ("knot", "N", "idle ref_p e1s e2s scale_s seen pop popv ref_v flow rot"),
    ("koi", "K sink_l sink_r", "rip_i pad_kick frog_done frog kR vser bloom drop_acc drop_i"),
    ("lava", "V wob_ph pwm_ph", "seen_s lev_s hoov_turn lean_s boil"),
    ("orbit", "O spin_ph rise_ph", "ufo_last ping ping_a ufo_done ufo ready seen pop popv idle_t lens "
     "big turn roll comet_t"),
    ("pip", "B wt wt_ready pwm_ph cr_acc cr_l cr_r", "hop zflash strv str seen dance look_x look_v blink "
     "up_t mouth_o hopv run_n run_seen wob_ph run_t run_p"),
    ("plunk", "K dice", "glow nod nod_v seen_serial bolt_t bolt_seed next_ring next_drop"),
    ("tide", "D", "hz_y lev bolt_t rain_lean bolt_x bolt_seed comet_u seen hz_v comet_v eye_x eye_xv "
     "eye_o gyre hole_ey hole_tw sea_ph swell swx"),
    ("tilt", "K hat_gen", "M seen_serial beat_prev PX PY PS nseg"),
    ("turbo", "T wow_ph flut_ph step_ph", "tear_y curve cop_seen fast_t cop_done fast cop seen flash "
     "bouncev bounce steerv steer curvev dist slat"),
    ("twang", "T dc_y", "pk_side seen pk_str pk_x pk_y motion hit pk_off pk_offv pk_vx pk_vy pk_ang"),
    ("urchin", "B", "spin_dir blink look seen rotv kickv since lookv phase2 lev kick rot bump"),
]:
    unit = f"core/inst_{instrument}.c"
    register(unit, "engine", unit, audio)
    register(unit, "art", unit, visual)


def classify(symbol, source):
    if symbol.startswith(".L_MergedGlobals"):
        return "container", source
    if source in UNITS:
        return UNITS[source], source
    key = source, re.sub(r"\.\d+$", "", symbol)
    return OWNERS.get(key, ("unresolved", source))


ALIGNED = {"sound_window": 32, "um_ring": 16, "stacks": 8, "bands": 4,
           "abuf": 4, "ua_ring": 4, "ep4tx": 4, "st_buf": 4,
           "fm1_cpu1_mb": 32, "fm1_cpu1_ustack..fm1_cpu1_sstack_top": 8}


def readelf(flag, elf):
    return subprocess.check_output(["readelf", flag, "--", elf], text=True,
                                   env=dict(os.environ, LC_ALL="C")).splitlines()


def load(elf):
    sections, labels = {}, {}
    for line in readelf("-SW", elf):
        match = re.match(r"\s*\[\s*(\d+)\]\s+(\..*)", line)
        if match:
            name, _, addr, _, size, _, flags, *rest = match[2].split()
            if "A" in flags and int(size, 16):
                start = int(addr, 16)
                sections[match[1]] = (start, start + int(size, 16), name, int(rest[-1]), [])
    source = "<no FILE>"
    for line in readelf("-sW", elf):
        fields = line.split(maxsplit=7)
        if len(fields) != 8 or not re.fullmatch(r"\d+:", fields[0]):
            continue
        _, value, size, kind, bind, _, index, name = fields
        start, length = int(value, 16), int(size, 0)
        if kind == "FILE":
            source = name
        if name in ("_sram_start", "_pool_end", "_sram_end", "fm1_cpu1_ustack",
                    "fm1_cpu1_ustack_top", "fm1_cpu1_sstack_top"):
            labels[name] = start
        if length and index in sections:
            sections[index][-1].append((start, start + length, name, source if bind == "LOCAL" else "?"))
    # The assembly uses three zero-sized labels for two consecutive stacks.
    if "fm1_cpu1_ustack" in labels:
        lo = labels["fm1_cpu1_ustack"]
        hi = labels["fm1_cpu1_sstack_top"]
        if not lo < labels["fm1_cpu1_ustack_top"] == hi - 256:
            raise ValueError("unexpected CPU1 stack layout")
        bss = next(s for s in sections.values() if s[2] == ".bss")
        bss[-1].append((lo, hi, "fm1_cpu1_ustack..fm1_cpu1_sstack_top", "base/bsp/chip/fm1_cpu1.S"))
    return sorted(sections.values()), labels


def inventory(section, totals):
    lo, hi, name, align, symbols = section
    print(f"\n{name} {lo:08x}..{hi:08x} bytes={hi-lo} section_align={align}")
    if not symbols:
        raise ValueError(f"missing symbols in {name}")
    points = {lo, hi}
    for a, b, symbol, source in sorted(symbols):
        if not lo <= a < b <= hi:
            raise ValueError(f"{symbol} outside {name}")
        points.update((a, b))
        owner, path = classify(symbol, source)
        required = ALIGNED.get(symbol)
        if required and a % required:
            raise ValueError(f"{symbol} violates aligned({required})")
        print(f"{a:08x} {b-a:6} actual={a & -a:7} explicit={required or '?':>2} "
              f"{symbol} {owner} {path}")

    # Partition at every endpoint: also handles partial overlaps and aliases
    # of identical extent, regardless of symbol-table order.
    points = sorted(points)
    for a, b in zip(points, points[1:]):
        covering = [(s, f) for x, y, s, f in symbols if x <= a < y]
        leaves = [(s, f) for s, f in covering if not s.startswith(".L_MergedGlobals")]
        if len(leaves) == 1:
            owner, _ = classify(*leaves[0])
        elif leaves:
            owner = "alias/overlap"
            print(f"  {a:08x} +{b-a} {owner}: {' '.join(s for s, _ in leaves)}")
        else:
            owner = "container-only" if covering else "unnamed"
            print(f"  {a:08x} +{b-a} {owner} {' '.join(s for s, _ in covering)}")
        totals[owner] += b - a


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf")
    args = parser.parse_args()
    sections, labels = load(args.elf)
    start, end, limit = (labels[k] for k in ("_sram_start", "_pool_end", "_sram_end"))
    cursor = start
    totals, retained = Counter(), Counter()
    for section in sections:
        a, b, name, _, _ = section
        if name == ".noinit":
            if a < limit:
                raise ValueError("unexpected .noinit placement")
            inventory(section, retained)
        elif a < limit and b > start:
            if a < cursor or b > end:
                raise ValueError(f"unexpected placement or overlap: {name}")
            if a > cursor:
                print(f"{cursor:08x} +{a-cursor} inter-section padding")
                totals["padding"] += a - cursor
            inventory(section, totals)
            cursor = b
    if cursor != end or sum(totals.values()) != end - start or end > limit or not retained:
        raise ValueError("packed SRAM bounds do not reconcile")
    counts = Counter(classify(s, f)[0] for a, b, name, _, symbols in sections
                     if start <= a < end or name == ".noinit" for _, _, s, f in symbols)
    print("\nrecords (including .noinit)", dict(counts))
    print(f"non-container={sum(counts.values()) - counts['container']} unresolved={counts['unresolved']}")
    print("packed", dict(totals))
    print(f"occupied={end-start} free={limit-end} capacity={limit-start}")
    print(f"separate .noinit={sum(retained.values())}", dict(retained))
    if counts["unresolved"]:
        raise SystemExit(f"{counts['unresolved']} unresolved RAM symbols")


if __name__ == "__main__":
    main()
