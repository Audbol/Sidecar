//! C ABI for the Sidecar engine. The C++ mirror is `include/livedaw_engine.h`.
//!
//! Conventions:
//! * every function is panic-safe: a panic is caught and a neutral value returned;
//! * strip pointers stay valid until the strip is removed (or the engine reset)
//!   *and* `ld_engine_collect` has run - the host drops its references first;
//! * functions marked "message thread" must not be called from the audio thread.

#![allow(clippy::missing_safety_doc)]

pub mod ahmidi;
pub mod analysis;
pub mod chain;
pub mod codec;
pub mod console;
pub mod dm2000;
pub mod models;
pub mod monitor;
pub mod pro2;
pub mod promix;
pub mod recorder;
pub mod session;
pub mod sq;
pub mod ufx;
pub mod usb;
pub mod web;
pub mod wing;
pub mod x32;
pub mod y01v;
pub mod y02r;

use livedaw_dsp::fader::FaderLaw;
use livedaw_dsp::wing::fx::FX_READOUTS;
use livedaw_engine::blocks::{BlockMeters, DelayParams};
use livedaw_engine::fx::FX_LEVELS;
use livedaw_engine::monitor::{MonitorControls, MonitorDspParams};
use livedaw_engine::params::{
    DcaParams, DynSlotParams, EqBlockParams, FilterParams, FxParams, InputParams, InsertParams, MainSendParams, MatrixSendParams,
    TapEqParams,
};
use livedaw_engine::params::{MonitorPathParams, MonitorSourceParams};
use livedaw_engine::sources::{SourceParams, UserPatchParams, UserSignalParams};
use livedaw_engine::talk::{TalkParams, TalkPathParams};
use livedaw_engine::{
    pdc_tap, AtomicGroupSet, ConsoleConfig, Counts, Engine, EngineControls, InsertCallbacks, PortGroup, Profile, SendParams,
    Strip, StripKind, StripMeters, StripParams,
};
use std::mem::{offset_of, size_of};
use std::panic::{catch_unwind, AssertUnwindSafe};
use std::sync::Arc;

// ABI 14: LdFaderRef kind 8 = a blank layer slot.
// ABI 15: ld_layers_remove_from_user takes the slot (a user layer can hold a
// fader twice); ld_layers_add_to_user returns whether it had room.
// ABI 16: the console model (ld_console_model_info, ld_layers_set_model, ld_wing_set_model).
// ABI 17: ld_wing_set_black_finish ("wing-bk"); LdSpill kind 5 = a main's sources.
// ABI 18: show items (ld_scene_item_*, ld_show_add_item, ld_show_add_snippet_scene,
// ld_show_take_clips, ld_show_apply_library) and ld_rec_set_range (MODE A->B).
// ABI 19: routing: StripParams loses direct_pre and direct_source is the
// matrix DIRECT IN choice; the USR sources (UserSignalParams, UserPatchParams,
// ld_engine_user_signals ...), the output patch (ld_engine_output_patch,
// ld_engine_route_output_source, ld_engine_clear_output), strip sources
// (ld_strip_source_input); kNumSources grows by the 56 USR sources.
// ABI 20: LdFaderRef gains `flags` (bit 0: BUS CUSTOMIZATION of a send fader)
// and kind 9 = the selected channel's send; the layout info checks its size.
// ABI 21: FxParams::send_left / send_right (the EXT device's outboard insert:
// FX SEND outputs), ld_engine_set_io_latency, source and output recall safes
// (ld_engine_io_safe, ld_engine_set_io_safe).
// ABI 24: 64 FX slots (EngineControls::fx), of which ld_engine_num_fx are in
// use (ld_engine_set_num_fx); LdScope::fx is a 64-bit mask.
// ABI 25 (the Universal core, Phase 1 step 1): strip DCA and mute group
// memberships, the engaged mute groups and a source's mute groups are group
// sets of up to 256 (`ld::GroupMask`), EngineControls holds 256 DCAs, of
// which ld_engine_counts().dcas are in use; LdScope's DCAs and mute groups
// are group sets; the console's counts (ld_engine_counts, ld_engine_configure,
// ld_engine_set_num_dcas, ld_engine_set_num_mute_groups).
// ABI 26 (Phase 1 step 2): sends to mains and matrices left StripParams for
// paged banks on the strip, by the destination's index, as many as the
// console has (ld_strip_main_send, ld_strip_matrix_send); MainSendParams and
// MatrixSendParams end with their ramp state (lastGain_).
// ABI 27 (Phase 1 step 3c): sends to buses, mains and matrices have a `tap`
// (a user tap of the source strip, `livedaw_engine::taps`; -1 = none).
// ABI 28 (the Universal Mixer, Phase 2 step 2): a strip's chain (`chain.rs`:
// ld_strip_chain and LdChainStep; the extra blocks with ld_strip_block,
// LdBlock, BlockMeters and blocks::DelayParams, ld_engine_insert_block,
// ld_engine_move_block, ld_engine_remove_block, ld_engine_clear_chain,
// ld_strip_set_block_model, ld_strip_block_response; the user taps with
// ld_engine_insert_tap, ld_engine_move_tap, ld_engine_remove_tap) and
// ld_engine_set_config.
// ABI 29 (Phase 2 step 6): the configuration without a reset
// (ld_engine_set_num_strips: aux, buses, mains, matrices).
// ABI 30 (Phase 3 step 1): the console's profile (ld_engine_profile).
// ABI 31 (Phase 3 step 3): the profile's fader law (ld_engine_fader_law, LdFaderLaw)
// and port groups (ld_engine_port_groups, LdPortGroup).
// ABI 32 (Phase 3 step 5): the strip's own blocks are chain blocks; StripParams
// points to their parameters (OwnBlocks).
// ABI 33 (Phase 3 step 6): the profile's remote protocols (ld_engine_remotes, LdRemotes).
// ABI 34 (Phase 3 step 7): a profile's port groups, colours and strip labels without
// an engine (ld_profile_port_groups, ld_profile_colour_*, ld_profile_strip_label).
// ABI 35 (Phase 4 steps 1-2): the X32 profile (2), ld_engine_configure_profile,
// ld_profile_slot_ranges (LdSlotRange).
// ABI 36 (Phase 4 step 3b): DynSlotParams and EqBlockParams end with their model table.
// ABI 37 (Phase 4 step 3b): the model calls describe the shown profile's (ld_models_show_profile).
// ABI 38 (Phase 4 step 5): the X32 OSC server (ld_x32_*).
// ABI 39 (Phase 4 step 7): X32 scene files (ld_x32_scene_write/read).
// ABI 40 (Phase 4 step 9a): 64 parameters per FX slot (the X32's dual GEQ).
// ABI 41 (Phase 4 step 9c): FxParams::source_left / source_right (send effects).
// ABI 43 (Phase 5 step 1): the ProMix 01 profile (3).
// ABI 44 (Phase 5 step 5): the ProMix 01's MIDI (ld_promix_*, RemotesC::midi 2).
// ABI 45 (Phase 6 step 1): the 02R profile (4); a strip kind's fader law
// (ld_engine_fader_law_of: the 02R's STEREO has its own).
// ABI 46 (Phase 6 step 5): the 02R's MIDI (ld_y02r_*, RemotesC::midi 3).
// ABI 52: X32 channel presets (ld_x32_channel_write/read); the 02R around a
// scene recall (ld_y02r_before_recall / after_recall).
// ABI 53: the SQ-5 profile (5), its MIDI (ld_sq_*, RemotesC::midi 4).
// ABI 54: the 01V profile (6).
// ABI 55: the dLive profile (7); strip sources for buses 17-64; 16 FX returns.
// ABI 57: the DM2000 profile (8). Its MIDI (ld_dm2000_*, RemotesC::midi 6) adds
// functions only.
// ABI 59: InputParams::delay_mix and delay_fb (a DM2000 Input Channel's delay MIX and FB.GAIN).
// (Not a bump: the PRO2 profile is 9, a new value of the same enum.)
// (Not a bump either: Pro2StripParams, ld_strip_pro2 and ld_engine_pro2_* are new; nothing changed.)
// (Nor Pro2StripParams::flags, in the byte after directMute that was padding, nor
// ld_engine_pro2_vca_safes: nothing moved.)
// (Nor the DM2000's Automix, ld_dm2000_automix_*: new functions only.)
// (Nor a PRO2's monitors: Pro2MonitorParams, ld_engine_pro2_monitor and the other
// ld_engine_pro2_* solo, talk and source calls are new; the PRO2's port groups gain PHONES OUT
// and TALK OUT at the end of its list; nothing moved.)
// (Nor the 02R's library UNDO: ld_y02r_clear_program and ld_y02r_program_values are
// new; ld_y02r_program_name and ld_y02r_recall take program 128, nothing before.)
// (Nor the 02R's AUTOMIX: ld_y02r_automix_* and its two structs are new; the
// engine's console data, which shows keep, is the Rust side's alone.)
// ABI 56, among others: a dLive input channel's preamp block (ld_strip_preamp_block),
// which dynamics models a slot may hold (ld_dyn_model_allowed).
pub const LD_ABI_VERSION: i32 = 61;

fn guard<T>(default: T, f: impl FnOnce() -> T) -> T {
    catch_unwind(AssertUnwindSafe(f)).unwrap_or(default)
}

unsafe fn engine<'a>(e: *const Engine) -> Option<&'a Engine> {
    e.as_ref()
}

unsafe fn strip<'a>(s: *const Strip) -> Option<&'a Strip> {
    s.as_ref()
}

fn ptr(s: Option<Arc<Strip>>) -> *const Strip {
    // The engine's own Arc keeps the strip alive; see the module docs.
    s.map_or(std::ptr::null(), |a| Arc::as_ptr(&a))
}

// ---- layout verification -----------------------------------------------------

/// Sizes and offsets of the shared structs, compared with the C++ side at startup.
#[repr(C)]
#[derive(Default)]
pub struct LdLayoutInfo {
    pub abi_version: i32,
    pub strip_params: i32,
    pub input: i32,
    pub filter: i32,
    pub dyn_slot: i32,
    pub eq_block: i32,
    pub insert: i32,
    pub main_send: i32,
    pub matrix_send: i32,
    pub meters: i32,
    pub send: i32,
    pub dca: i32,
    pub fx: i32,
    pub controls: i32,
    pub off_filter: i32,
    pub off_gate: i32,
    pub off_eq: i32,
    pub off_dynamics: i32,
    pub off_post_insert: i32,
    pub off_fader: i32,
    pub off_stereo: i32,
    // ABI 26: main and matrix sends left StripParams (Strip::mains, Strip::matrices)
    pub off_main_send_level: i32,
    pub off_matrix_send_pan: i32,
    pub off_dca_mask: i32,
    pub off_direct_level: i32,
    pub off_colour: i32,
    pub off_recall_safe: i32,
    pub off_dyn_values: i32,
    pub off_dyn_xo_depth: i32,
    pub off_eq_values: i32,
    pub off_send_pan: i32,
    pub off_meters_automix: i32,
    pub off_controls_dcas: i32,
    pub off_controls_fx: i32,
    pub off_fx_values: i32,
    // ABI 5
    pub off_send_mode: i32,
    pub off_matrix_send_level: i32,
    pub off_meters_trim_peak: i32,
    pub off_meters_pfl_peak: i32,
    pub off_controls_bus_solo_afl: i32,
    pub off_controls_automix_enable: i32,
    pub off_controls_dim_db: i32,
    pub off_controls_main_link: i32,
    // ABI 6
    pub off_alt_input_left: i32,
    pub off_alt_selected: i32,
    pub off_controls_input_select_override: i32,
    pub off_controls_global_alt: i32,
    pub rec_clip: i32,
    pub rec_playback_track: i32,
    pub rec_record_track: i32,
    pub rec_take: i32,
    // ABI 7: TAP WIDTH / TAP EQ, the analysis controls (RTA, scope, LISTEN)
    pub off_tap_width: i32,
    pub off_tap_eq: i32,
    pub tap_eq: i32,
    pub analysis: i32,
    pub off_analysis_eq: i32,
    pub off_analysis_filter_tap: i32,
    // ABI 7: console level (solo modes, talkback, monitor paths, sources)
    pub talk: i32,
    pub talk_path: i32,
    pub monitor_source: i32,
    pub monitor_path: i32,
    pub source: i32,
    pub off_controls_solo_mode: i32,
    pub off_controls_talk: i32,
    pub off_controls_speakers: i32,
    pub off_controls_phones: i32,
    pub off_talk_paths: i32,
    pub off_monitor_path_peak: i32,
    pub off_source_peak: i32,
    // ABI 8: monitor path processing, SOURCE SOLO, source tags
    pub monitor_dsp: i32,
    pub monitor_controls: i32,
    pub off_controls_monitor: i32,
    pub off_monitor_dsp_eq: i32,
    pub off_monitor_dsp_pan: i32,
    pub off_monitor_controls_source_solo: i32,
    pub off_source_mute_groups: i32,
    // ABI 11: matrix send PAN LINK, DCA icon and light
    pub off_matrix_send_pan_reversed: i32,
    pub off_dca_icon: i32,
    // ABI 12: LINK CUSTOMIZATION TO SOURCE
    pub off_cust_link: i32,
    // ABI 13: DCA SOLO BUS
    pub off_dca_mon: i32,
    // ABI 16: the console model (ld_console_model_info, ld_layers_set_model, ld_wing_set_model)
    pub console_model_info: i32,
    // ABI 19: routing (matrix DIRECT IN, USR sources)
    pub off_direct_source: i32,
    pub user_signal: i32,
    pub off_user_signal_post: i32,
    pub user_patch: i32,
    // ABI 20: send faders with BUS CUSTOMIZATION, the selected channel's send
    pub fader_ref: i32,
    // ABI 21: an FX slot's FX SEND outputs
    pub off_fx_send_left: i32,
    // ABI 22: GLOBAL INPUT SELECT ENABLE
    pub off_src_auto: i32,
    // ABI 25: DCA and mute group sets (up to 256 each), the console's counts
    pub group_set: i32,
    pub off_mute_group_mask: i32,
    pub scope: i32,
    pub off_scope_fx: i32,
    pub counts: i32,
    // ABI 28: a strip's chain
    pub chain_step: i32,
    pub block: i32,
    pub off_block_meters: i32,
    pub block_meters: i32,
    pub off_block_meters_out_peak: i32,
    pub delay_block: i32,
    // ABI 56: a dLive's AMM
    pub amm: i32,
    pub amm_strip: i32,
}

#[no_mangle]
pub unsafe extern "C" fn ld_layout_info(out: *mut LdLayoutInfo) {
    let Some(out) = out.as_mut() else { return };
    *out = LdLayoutInfo {
        abi_version: LD_ABI_VERSION,
        strip_params: size_of::<StripParams>() as i32,
        input: size_of::<InputParams>() as i32,
        filter: size_of::<FilterParams>() as i32,
        dyn_slot: size_of::<DynSlotParams>() as i32,
        eq_block: size_of::<EqBlockParams>() as i32,
        insert: size_of::<InsertParams>() as i32,
        main_send: size_of::<MainSendParams>() as i32,
        matrix_send: size_of::<MatrixSendParams>() as i32,
        meters: size_of::<StripMeters>() as i32,
        send: size_of::<SendParams>() as i32,
        dca: size_of::<DcaParams>() as i32,
        fx: size_of::<FxParams>() as i32,
        controls: size_of::<EngineControls>() as i32,
        off_filter: StripParams::OFFSET_FILTER as i32,
        off_gate: StripParams::OFFSET_GATE as i32,
        off_eq: StripParams::OFFSET_EQ as i32,
        off_dynamics: StripParams::OFFSET_DYNAMICS as i32,
        off_post_insert: StripParams::OFFSET_POST_INSERT as i32,
        off_fader: offset_of!(StripParams, fader_db) as i32,
        off_stereo: offset_of!(StripParams, stereo) as i32,
        off_main_send_level: offset_of!(MainSendParams, level_db) as i32,
        off_matrix_send_pan: offset_of!(MatrixSendParams, pan) as i32,
        off_dca_mask: offset_of!(StripParams, dca_mask) as i32,
        off_direct_level: offset_of!(StripParams, direct_level_db) as i32,
        off_colour: offset_of!(StripParams, colour) as i32,
        off_recall_safe: offset_of!(StripParams, recall_safe) as i32,
        off_dyn_values: offset_of!(DynSlotParams, values) as i32,
        off_dyn_xo_depth: offset_of!(DynSlotParams, xo_depth) as i32,
        off_eq_values: offset_of!(EqBlockParams, values) as i32,
        off_send_pan: offset_of!(SendParams, pan) as i32,
        off_meters_automix: offset_of!(StripMeters, automix_db) as i32,
        off_controls_dcas: offset_of!(EngineControls, dcas) as i32,
        off_controls_fx: offset_of!(EngineControls, fx) as i32,
        off_fx_values: offset_of!(FxParams, values) as i32,
        off_send_mode: offset_of!(SendParams, mode) as i32,
        off_matrix_send_level: offset_of!(MatrixSendParams, level_db) as i32,
        off_meters_trim_peak: offset_of!(StripMeters, trim_peak) as i32,
        off_meters_pfl_peak: offset_of!(StripMeters, pfl_peak) as i32,
        off_controls_bus_solo_afl: offset_of!(EngineControls, bus_solo_afl) as i32,
        off_controls_automix_enable: offset_of!(EngineControls, automix_enable) as i32,
        off_controls_dim_db: offset_of!(EngineControls, monitor_dim_db) as i32,
        off_controls_main_link: offset_of!(EngineControls, main_link) as i32,
        off_alt_input_left: offset_of!(StripParams, alt_input_left) as i32,
        off_alt_selected: offset_of!(StripParams, alt_selected) as i32,
        off_controls_input_select_override: offset_of!(EngineControls, input_select_override) as i32,
        off_controls_global_alt: offset_of!(EngineControls, global_alt) as i32,
        rec_clip: size_of::<recorder::LdRecClip>() as i32,
        rec_playback_track: size_of::<recorder::LdRecPlaybackTrack>() as i32,
        rec_record_track: size_of::<recorder::LdRecRecordTrack>() as i32,
        rec_take: size_of::<recorder::LdRecTake>() as i32,
        off_tap_width: offset_of!(StripParams, tap_width) as i32,
        off_tap_eq: offset_of!(StripParams, tap_eq) as i32,
        tap_eq: size_of::<TapEqParams>() as i32,
        analysis: size_of::<livedaw_engine::AnalysisControls>() as i32,
        off_analysis_eq: offset_of!(livedaw_engine::AnalysisControls, eq) as i32,
        off_analysis_filter_tap: offset_of!(livedaw_engine::AnalysisControls, filter_tap) as i32,
        talk: size_of::<TalkParams>() as i32,
        talk_path: size_of::<TalkPathParams>() as i32,
        monitor_source: size_of::<MonitorSourceParams>() as i32,
        monitor_path: size_of::<MonitorPathParams>() as i32,
        source: size_of::<SourceParams>() as i32,
        off_controls_solo_mode: offset_of!(EngineControls, solo_mode) as i32,
        off_controls_talk: offset_of!(EngineControls, talk) as i32,
        off_controls_speakers: offset_of!(EngineControls, speakers) as i32,
        off_controls_phones: offset_of!(EngineControls, phones) as i32,
        off_talk_paths: offset_of!(TalkParams, paths) as i32,
        off_monitor_path_peak: offset_of!(MonitorPathParams, peak) as i32,
        off_source_peak: offset_of!(SourceParams, peak) as i32,
        monitor_dsp: size_of::<MonitorDspParams>() as i32,
        monitor_controls: size_of::<MonitorControls>() as i32,
        off_controls_monitor: offset_of!(EngineControls, monitor) as i32,
        off_monitor_dsp_eq: offset_of!(MonitorDspParams, eq) as i32,
        off_monitor_dsp_pan: offset_of!(MonitorDspParams, pan) as i32,
        off_monitor_controls_source_solo: offset_of!(MonitorControls, source_solo) as i32,
        off_source_mute_groups: offset_of!(SourceParams, mute_groups) as i32,
        off_matrix_send_pan_reversed: offset_of!(MatrixSendParams, pan_reversed) as i32,
        off_dca_icon: offset_of!(DcaParams, icon) as i32,
        off_cust_link: offset_of!(StripParams, cust_link) as i32,
        off_dca_mon: offset_of!(DcaParams, mon) as i32,
        console_model_info: size_of::<session::LdConsoleModelInfo>() as i32,
        off_direct_source: offset_of!(StripParams, direct_source) as i32,
        user_signal: size_of::<UserSignalParams>() as i32,
        off_user_signal_post: offset_of!(UserSignalParams, post) as i32,
        user_patch: size_of::<UserPatchParams>() as i32,
        fader_ref: size_of::<session::LdFaderRef>() as i32,
        off_fx_send_left: offset_of!(FxParams, send_left) as i32,
        off_src_auto: offset_of!(StripParams, src_auto) as i32,
        group_set: size_of::<AtomicGroupSet>() as i32,
        off_mute_group_mask: offset_of!(StripParams, mute_group_mask) as i32,
        scope: size_of::<session::LdScope>() as i32,
        off_scope_fx: offset_of!(session::LdScope, fx) as i32,
        counts: size_of::<LdCounts>() as i32,
        chain_step: size_of::<chain::LdChainStep>() as i32,
        block: size_of::<chain::LdBlock>() as i32,
        off_block_meters: offset_of!(chain::LdBlock, meters) as i32,
        block_meters: size_of::<BlockMeters>() as i32,
        off_block_meters_out_peak: offset_of!(BlockMeters, out_peak) as i32,
        delay_block: size_of::<DelayParams>() as i32,
        amm: size_of::<livedaw_engine::amm::AmmParams>() as i32,
        amm_strip: size_of::<livedaw_engine::amm::AmmStripParams>() as i32,
    };
}

// ---- engine lifetime ----------------------------------------------------------

/// Panics are caught (the audio thread and its workers pass the block through), but the
/// default hook formats and prints each one: a bug that panics every block would print a
/// thousand times a second from the audio thread. The first few still print.
fn quiet_repeated_panics() {
    static ONCE: std::sync::Once = std::sync::Once::new();
    ONCE.call_once(|| {
        let previous = std::panic::take_hook();
        static PRINTED: std::sync::atomic::AtomicU32 = std::sync::atomic::AtomicU32::new(0);
        std::panic::set_hook(Box::new(move |info| {
            if PRINTED.fetch_add(1, std::sync::atomic::Ordering::Relaxed) < 20 {
                previous(info);
            }
        }));
    });
}

/// Creates an engine. `num_workers` < 0 picks a default for this machine.
#[no_mangle]
pub extern "C" fn ld_engine_create(num_workers: i32) -> *mut Engine {
    guard(std::ptr::null_mut(), || {
        quiet_repeated_panics();
        let n = if num_workers < 0 { Engine::default_num_workers() } else { num_workers as usize };
        let e = Engine::new(n);
        e.set_console_hook(Some(console_hook));
        Box::into_raw(Box::new(e))
    })
}

/// The console text's hook (`Engine::set_console_hook`): a ProMix 01's, an
/// 02R's or an X32's own state sets what the engine plays for it (its
/// oscillator; the 01V's its output delays, cascade and monitor sources),
/// however the text changed (the panel, MIDI, OSC, a show, a scene).
pub fn console_hook(e: &Engine, text: &str) {
    match e.profile() {
        Profile::X32 => livedaw_x32::oscillator::apply(e, text),
        Profile::ProMix01 => livedaw_promix::console::apply_oscillator(e, &livedaw_promix::State::from_text(text)),
        Profile::Yamaha02R => livedaw_02r::console::apply_oscillator(e, &livedaw_02r::State::from_text(text)),
        // The 01V's text is its surface's groups and pairs, then its OMNI OUT delays, STEREO
        // CASCADE and monitor sources (`livedaw_01v::console`); its oscillator is the surface's.
        Profile::Yamaha01V => livedaw_01v::console::apply(e, text),
        // The DM2000's text is a surface's groups and pairs; its oscillator is the surface's.
        // A PRO2's is its signal generator, which the engine sets each block (`pro2.rs`).
        Profile::Dm2000 | Profile::MidasPro2 => {}
        _ => e.oscillator.clear(),
    }
}

/// Destroys the engine. Worker threads must have returned from `ld_engine_run_worker`.
#[no_mangle]
pub unsafe extern "C" fn ld_engine_destroy(e: *mut Engine) {
    if !e.is_null() {
        guard((), || drop(Box::from_raw(e)));
    }
}

#[no_mangle]
pub unsafe extern "C" fn ld_engine_num_workers(e: *const Engine) -> i32 {
    engine(e).map_or(0, |e| e.pool().num_workers() as i32)
}

/// Worker thread body (call from a host realtime thread); returns after shutdown.
#[no_mangle]
pub unsafe extern "C" fn ld_engine_run_worker(e: *const Engine, index: i32) {
    if let Some(e) = engine(e) {
        guard((), || e.pool().run_worker(index.max(0) as usize));
    }
}

#[no_mangle]
pub unsafe extern "C" fn ld_engine_shutdown_workers(e: *const Engine) {
    if let Some(e) = engine(e) {
        e.pool().shutdown();
    }
}

// ---- device -------------------------------------------------------------------

/// Device-stopped only. Maps give, per hardware channel, its index in the
/// process() buffers (-1 = inactive).
#[no_mangle]
pub unsafe extern "C" fn ld_engine_prepare(
    e: *const Engine,
    sample_rate: f64,
    block_size: i32,
    in_map: *const i32,
    num_hw_inputs: i32,
    out_map: *const i32,
    num_hw_outputs: i32,
) {
    let Some(e) = engine(e) else { return };
    let ins = if in_map.is_null() { &[][..] } else { std::slice::from_raw_parts(in_map, num_hw_inputs.max(0) as usize) };
    let outs = if out_map.is_null() { &[][..] } else { std::slice::from_raw_parts(out_map, num_hw_outputs.max(0) as usize) };
    guard((), || e.prepare(sample_rate, block_size.max(1) as usize, ins, outs));
}

/// [`ld_engine_prepare`] for a device whose first `virgil_ins` inputs and
/// `virgil_outs` outputs are Virgil's (`Engine::prepare_devices`, ABI 60).
#[no_mangle]
#[allow(clippy::too_many_arguments)]
pub unsafe extern "C" fn ld_engine_prepare_devices(
    e: *const Engine,
    sample_rate: f64,
    block_size: i32,
    in_map: *const i32,
    num_hw_inputs: i32,
    out_map: *const i32,
    num_hw_outputs: i32,
    virgil_ins: i32,
    virgil_outs: i32,
) {
    let Some(e) = engine(e) else { return };
    let ins = if in_map.is_null() { &[][..] } else { std::slice::from_raw_parts(in_map, num_hw_inputs.max(0) as usize) };
    let outs = if out_map.is_null() { &[][..] } else { std::slice::from_raw_parts(out_map, num_hw_outputs.max(0) as usize) };
    let (vi, vo) = (virgil_ins.max(0) as usize, virgil_outs.max(0) as usize);
    guard((), || e.prepare_devices(sample_rate, block_size.max(1) as usize, ins, outs, vi, vo));
}

/// Whether the console's own ports carry the device's channels (ABI 60): its
/// profile has no VIRGIL and INTERFACE groups.
#[no_mangle]
pub unsafe extern "C" fn ld_engine_console_ports_carry_device(e: *const Engine) -> bool {
    engine(e).is_some_and(|e| e.board_ports())
}

/// How the interface fed a console's own ports before the devices had groups
/// (`Engine::set_legacy_cabling`, ABI 60). Null tables: straight through.
#[no_mangle]
pub unsafe extern "C" fn ld_engine_set_legacy_cabling(
    e: *const Engine,
    inputs: *const i32,
    num_inputs: i32,
    outputs: *const i32,
    num_outputs: i32,
) {
    let Some(e) = engine(e) else { return };
    let table =
        |p: *const i32, n: i32| if p.is_null() { Vec::new() } else { std::slice::from_raw_parts(p, n.max(0) as usize).to_vec() };
    e.set_legacy_cabling(livedaw_engine::LegacyCabling {
        inputs: table(inputs, num_inputs),
        outputs: table(outputs, num_outputs),
    });
}

#[no_mangle]
pub unsafe extern "C" fn ld_engine_set_device_running(e: *const Engine, running: bool) {
    if let Some(e) = engine(e) {
        e.set_device_running(running);
    }
}

/// Audio thread. `ins`/`outs` are the active device channels.
#[no_mangle]
pub unsafe extern "C" fn ld_engine_process(
    e: *const Engine,
    ins: *const *const f32,
    num_ins: i32,
    outs: *const *mut f32,
    num_outs: i32,
    num_samples: i32,
) {
    let Some(e) = engine(e) else { return };
    let ins = if ins.is_null() { &[][..] } else { std::slice::from_raw_parts(ins, num_ins.max(0) as usize) };
    let outs = if outs.is_null() { &[][..] } else { std::slice::from_raw_parts(outs, num_outs.max(0) as usize) };
    e.process(ins, outs, num_samples.max(0) as usize); // panic-safe internally
}

#[no_mangle]
pub unsafe extern "C" fn ld_engine_sample_rate(e: *const Engine) -> f64 {
    engine(e).map_or(48000.0, |e| e.sample_rate())
}

#[no_mangle]
pub unsafe extern "C" fn ld_engine_block_size(e: *const Engine) -> i32 {
    engine(e).map_or(512, |e| e.block_size() as i32)
}

#[no_mangle]
pub unsafe extern "C" fn ld_engine_controls(e: *const Engine) -> *const EngineControls {
    engine(e).map_or(std::ptr::null(), |e| &e.controls as *const _)
}

/// Message thread, once at start-up: STARTUP MAIN MUTE mutes every main if the
/// preference is on. Returns whether it did.
#[no_mangle]
pub unsafe extern "C" fn ld_engine_apply_startup_main_mute(e: *const Engine) -> bool {
    engine(e).is_some_and(|e| guard(false, || e.apply_startup_main_mute()))
}

// ---- garbage -----------------------------------------------------------------

/// Message thread: frees removed strips/processors the audio thread can no longer see.
#[no_mangle]
pub unsafe extern "C" fn ld_engine_collect(e: *const Engine) {
    if let Some(e) = engine(e) {
        guard((), || e.collect());
    }
}

/// Frees all pending garbage now (the audio thread must be stopped).
#[no_mangle]
pub unsafe extern "C" fn ld_engine_collect_all_now(e: *const Engine) {
    if let Some(e) = engine(e) {
        guard((), || e.garbage().collect_all_now());
    }
}

#[no_mangle]
pub unsafe extern "C" fn ld_engine_pending_garbage(e: *const Engine) -> i32 {
    engine(e).map_or(0, |e| e.garbage().num_pending() as i32)
}

// ---- structure (message thread) ---------------------------------------------------

#[no_mangle]
pub unsafe extern "C" fn ld_engine_num_strips(e: *const Engine, kind: i32) -> i32 {
    let (Some(e), Some(kind)) = (engine(e), StripKind::from_i32(kind)) else { return 0 };
    e.num_strips(kind) as i32
}

#[no_mangle]
pub unsafe extern "C" fn ld_engine_strip_at(e: *const Engine, kind: i32, index: i32) -> *const Strip {
    let (Some(e), Some(kind)) = (engine(e), StripKind::from_i32(kind)) else { return std::ptr::null() };
    if index < 0 {
        return std::ptr::null();
    }
    ptr(e.strip_at(kind, index as usize))
}

#[no_mangle]
pub unsafe extern "C" fn ld_engine_add_channel(e: *const Engine, requested_id: i32) -> *const Strip {
    engine(e).map_or(std::ptr::null(), |e| guard(std::ptr::null(), || ptr(Some(e.add_channel(requested_id)))))
}

#[no_mangle]
pub unsafe extern "C" fn ld_engine_set_num_channels(e: *const Engine, count: i32) {
    if let Some(e) = engine(e) {
        guard((), || e.set_num_channels(count.max(0) as usize));
    }
}

/// Message thread: the number of aux channels, buses, mains or matrices
/// (`kind`), changed without a reset: new strips at the end, strips removed
/// from the end but never a bus, main or matrix that something feeds (nor
/// those before it). Returns the number set (a channel kind: the channels,
/// unchanged; see ld_engine_set_num_channels).
#[no_mangle]
pub unsafe extern "C" fn ld_engine_set_num_strips(e: *const Engine, kind: i32, count: i32) -> i32 {
    let (Some(e), Some(kind)) = (engine(e), StripKind::from_i32(kind)) else { return 0 };
    guard(0, || e.set_num_strips(kind, count.max(0) as usize) as i32)
}

/// How many of each kind a console has (`livedaw_engine::Counts`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct LdCounts {
    pub channels: i32,
    pub aux: i32,
    pub buses: i32,
    pub mains: i32,
    pub matrices: i32,
    pub dcas: i32,
    pub mute_groups: i32,
    pub fx: i32,
}

impl From<Counts> for LdCounts {
    fn from(c: Counts) -> Self {
        let n = |v: usize| v.min(i32::MAX as usize) as i32;
        Self {
            channels: n(c.channels),
            aux: n(c.aux),
            buses: n(c.buses),
            mains: n(c.mains),
            matrices: n(c.matrices),
            dcas: n(c.dcas),
            mute_groups: n(c.mute_groups),
            fx: n(c.fx),
        }
    }
}

impl From<LdCounts> for Counts {
    fn from(c: LdCounts) -> Self {
        let n = |v: i32| v.max(0) as usize;
        Self {
            channels: n(c.channels),
            aux: n(c.aux),
            buses: n(c.buses),
            mains: n(c.mains),
            matrices: n(c.matrices),
            dcas: n(c.dcas),
            mute_groups: n(c.mute_groups),
            fx: n(c.fx),
        }
    }
}

/// What the console has now: strips by kind, DCAs, mute groups and FX slots in use.
#[no_mangle]
pub unsafe extern "C" fn ld_engine_counts(e: *const Engine, out: *mut LdCounts) {
    if let (Some(e), Some(out)) = (engine(e), out.as_mut()) {
        *out = guard(LdCounts::default(), || e.counts().into());
    }
}

/// The counts the console was configured with (`ld_engine_configure`; the WING's by default).
#[no_mangle]
pub unsafe extern "C" fn ld_engine_configured_counts(e: *const Engine, out: *mut LdCounts) {
    if let (Some(e), Some(out)) = (engine(e), out.as_mut()) {
        *out = guard(LdCounts::default(), || e.config().counts.into());
    }
}

/// The configuration `counts` describe (null: the WING): a WING if they
/// are the WING's, else the Universal.
unsafe fn config_of(counts: *const LdCounts) -> ConsoleConfig {
    counts.as_ref().map_or_else(ConsoleConfig::wing, |c| ConsoleConfig::of_counts((*c).into()))
}

/// The console emulated (`ProfileId`: 0 the Universal, 1 the WING).
#[no_mangle]
pub unsafe extern "C" fn ld_engine_profile(e: *const Engine) -> i32 {
    engine(e).map_or(1, |e| guard(1, || profile_id(e.profile())))
}

/// The remote protocols a console speaks (`profile::Remotes`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct LdRemotes {
    /// Its MIDI protocol: -1 none, 0 the WING's, 1 the X32's, 2 the ProMix 01's, 3 the 02R's, 4 the SQ's, 5 the 01V's.
    pub midi: i32,
    /// Its network protocols: `NetworkProtocol::bit`s (1 WING discovery, 2 WING
    /// OSC, 4 WING native).
    pub network: u32,
}

/// ABI 33: the console's remote protocols (its profile's).
///
/// # Safety
/// `e` is an engine or null; `out` is writable or null.
#[no_mangle]
pub unsafe extern "C" fn ld_engine_remotes(e: *const Engine, out: *mut LdRemotes) {
    let (Some(e), Some(out)) = (engine(e), out.as_mut()) else { return };
    guard((), || {
        let r = e.profile().spec().remotes;
        *out = LdRemotes {
            midi: match r.midi {
                None => -1,
                Some(livedaw_engine::MidiProtocol::Wing) => 0,
                Some(livedaw_engine::MidiProtocol::X32) => 1,
                Some(livedaw_engine::MidiProtocol::ProMix01) => 2,
                Some(livedaw_engine::MidiProtocol::Yamaha02R) => 3,
                Some(livedaw_engine::MidiProtocol::AhSq) => 4,
                Some(livedaw_engine::MidiProtocol::Dm2000) => 6,
                Some(livedaw_engine::MidiProtocol::Yamaha01V) => 5,
            },
            network: r.network_bits(),
        };
    });
}

fn profile_id(p: Profile) -> i32 {
    match p {
        Profile::Universal => 0,
        Profile::Wing => 1,
        Profile::X32 => 2,
        Profile::ProMix01 => 3,
        Profile::Yamaha02R => 4,
        Profile::AhSq5 => 5,
        Profile::Yamaha01V => 6,
        Profile::AhDLive(_) => 7,
        Profile::Dm2000 => 8,
        Profile::MidasPro2 => 9,
        Profile::Xenyx1202 => 10,
        Profile::PluginHost(_) => 11,
    }
}

/// A fader law (`livedaw_dsp::fader::FaderLaw`): its breakpoints, (position,
/// dB) rising, and its steps (0: continuous).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct LdFaderLaw {
    pub num_points: i32,
    pub steps: i32,
    pub position: [f32; FaderLaw::MAX_POINTS],
    pub db: [f32; FaderLaw::MAX_POINTS],
}

impl From<&FaderLaw> for LdFaderLaw {
    fn from(law: &FaderLaw) -> Self {
        let mut out = LdFaderLaw { steps: law.steps as i32, ..Default::default() };
        for (i, &(p, db)) in law.points.iter().take(FaderLaw::MAX_POINTS).enumerate() {
            out.position[i] = p;
            out.db[i] = db;
            out.num_points = i as i32 + 1;
        }
        out
    }
}

/// The console's fader law (its profile's): the interface draws faders and
/// the remotes move them along it.
#[no_mangle]
pub unsafe extern "C" fn ld_engine_fader_law(e: *const Engine, out: *mut LdFaderLaw) {
    if let (Some(e), Some(out)) = (engine(e), out.as_mut()) {
        *out = guard(LdFaderLaw::from(&FaderLaw::WING), || (&e.profile().spec().fader).into());
    }
}

/// The fader law of a strip of `kind` (`ProfileSpec::fader_for`): the 02R's
/// STEREO has its own; else the console's (`ld_engine_fader_law`).
#[no_mangle]
pub unsafe extern "C" fn ld_engine_fader_law_of(e: *const Engine, kind: i32, out: *mut LdFaderLaw) {
    if let (Some(e), Some(out)) = (engine(e), out.as_mut()) {
        *out = guard(LdFaderLaw::from(&FaderLaw::WING), || {
            let spec = e.profile().spec();
            (&StripKind::from_i32(kind).map_or(spec.fader, |k| spec.fader_for(k))).into()
        });
    }
}

/// A port group (`livedaw_engine::PortGroup`): names NUL-terminated (cut to
/// fit), `first` -1 when the engine has no such ports.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct LdPortGroup {
    pub name: [u8; 24],
    pub prefix: [u8; 8],
    pub input: i32,
    pub output: i32,
    pub first: i32,
    pub size: i32,
    pub max_size: i32,
}

impl From<&PortGroup> for LdPortGroup {
    fn from(g: &PortGroup) -> Self {
        fn copy<const N: usize>(s: &str) -> [u8; N] {
            let mut out = [0u8; N];
            let n = s.len().min(N - 1);
            out[..n].copy_from_slice(&s.as_bytes()[..n]);
            out
        }
        LdPortGroup {
            name: copy(g.name),
            prefix: copy(g.prefix),
            input: g.input as i32,
            output: g.output as i32,
            first: g.first.unwrap_or(-1),
            size: g.size,
            max_size: g.max_size,
        }
    }
}

/// The console's port groups (its profile's), in its menus' order: writes up
/// to `max` to `out` (may be null) and returns how many there are.
#[no_mangle]
pub unsafe extern "C" fn ld_engine_port_groups(e: *const Engine, out: *mut LdPortGroup, max: i32) -> i32 {
    let Some(e) = engine(e) else { return 0 };
    guard(0, || write_port_groups(e.profile(), out, max))
}

/// ABI 34: profile `profile`'s port groups (`ld_engine_profile`'s numbers; an
/// unknown one: the WING's), as `ld_engine_port_groups` writes them: the
/// interface's routing pages read them before there is an engine.
///
/// # Safety
/// `out` holds `max` groups, or is null.
#[no_mangle]
pub unsafe extern "C" fn ld_profile_port_groups(profile: i32, out: *mut LdPortGroup, max: i32) -> i32 {
    guard(0, || write_port_groups(profile_of(profile), out, max))
}

pub(crate) fn profile_of(id: i32) -> Profile {
    Profile::ALL.into_iter().find(|&p| profile_id(p) == id).unwrap_or(Profile::Wing)
}

/// ABI 34: how many colours profile `profile` has (`ld_engine_profile`'s numbers;
/// an unknown one: the WING's).
#[no_mangle]
pub extern "C" fn ld_profile_colour_count(profile: i32) -> i32 {
    profile_of(profile).spec().palette.colours.len() as i32
}

/// ABI 34: colour `index` (1-based) of profile `profile` as 0xRRGGBB (grey for one
/// it hasn't).
#[no_mangle]
pub extern "C" fn ld_profile_colour_rgb(profile: i32, index: i32) -> u32 {
    profile_of(profile).spec().palette.colour(index).map_or(0x9a9a9a, |c| c.1)
}

/// ABI 34: the name of colour `index` of profile `profile` (empty for one it
/// hasn't). Free with `ld_string_free`.
#[no_mangle]
pub extern "C" fn ld_profile_colour_name(profile: i32, index: i32) -> *mut session::LdString {
    session::LdString::new(profile_of(profile).spec().palette.colour(index).map_or("", |c| c.0).to_string())
}

/// ABI 34: the colour index at place `position` of profile `profile`'s colour
/// picker (0 outside it).
#[no_mangle]
pub extern "C" fn ld_profile_colour_at_grid(profile: i32, position: i32) -> i32 {
    let grid = profile_of(profile).spec().palette.grid;
    usize::try_from(position).ok().and_then(|i| grid.get(i)).copied().unwrap_or(0)
}

/// A profile's slot range (`profile::SlotRange`): strips of `kind` from slot
/// `first` (0-based) for `count` go by `label` (NUL-terminated), numbered from 1.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct LdSlotRange {
    pub kind: i32,
    pub first: i32,
    pub count: i32,
    pub label: [u8; 8],
}

/// ABI 35: profile `profile`'s slot ranges: writes up to `max` to `out` (may be
/// null) and returns how many there are.
///
/// # Safety
/// `out` holds `max` ranges, or is null.
#[no_mangle]
pub unsafe extern "C" fn ld_profile_slot_ranges(profile: i32, out: *mut LdSlotRange, max: i32) -> i32 {
    guard(0, || write_slot_ranges(profile_of(profile).spec().slots, out, max))
}

/// ABI 56: the slot ranges of the console `e` is (a dLive's follow its Mixer Config).
///
/// # Safety
/// `e` is a valid engine; `out` holds `max` ranges, or is null.
#[no_mangle]
pub unsafe extern "C" fn ld_engine_slot_ranges(e: *const Engine, out: *mut LdSlotRange, max: i32) -> i32 {
    guard(0, || write_slot_ranges((*e).profile().spec().slots, out, max))
}

/// ABI 56: a dLive's Mixer Config: eight numbers (Groups, stereo Groups, Aux, stereo
/// Aux, FX sends, stereo FX sends, Matrices, stereo Matrices). False: not a dLive.
///
/// # Safety
/// `e` is a valid engine; `out` holds eight.
#[no_mangle]
pub unsafe extern "C" fn ld_engine_dlive_layout(e: *const Engine, out: *mut i32) -> bool {
    guard(false, || {
        let livedaw_engine::Profile::AhDLive(layout) = (*e).profile() else { return false };
        std::ptr::copy_nonoverlapping(layout.values().as_ptr(), out, 8);
        true
    })
}

/// A dLive's stereo PAFL busses and Main mode (`MainMode::index`). False: not a dLive.
///
/// # Safety
/// `e` is a valid engine; `pafl` and `main` are written.
#[no_mangle]
pub unsafe extern "C" fn ld_engine_dlive_structure(e: *const Engine, pafl: *mut i32, main: *mut i32) -> bool {
    guard(false, || {
        let livedaw_engine::Profile::AhDLive(layout) = (*e).profile() else { return false };
        *pafl = i32::from(layout.pafl);
        *main = layout.main.index();
        true
    })
}

/// What a Mixer Config would leave of the 64 busses (the screen's Mixes Remaining;
/// negative if too many): eight numbers as `ld_engine_dlive_layout`, PAFL busses and Main
/// mode. i32::MIN: out of range.
///
/// # Safety
/// `layout` holds eight.
#[no_mangle]
pub unsafe extern "C" fn ld_dlive_busses_remaining(layout: *const i32, pafl: i32, main: i32) -> i32 {
    guard(i32::MIN, || {
        let mut values = [0i32; 8];
        std::ptr::copy_nonoverlapping(layout, values.as_mut_ptr(), 8);
        let main = livedaw_engine::profile::MainMode::from_index(main);
        match (livedaw_engine::profile::DLiveLayout::from_values(values, 0), main, u8::try_from(pafl)) {
            (Some(layout), Some(main), Ok(pafl)) => {
                livedaw_engine::profile::DLiveLayout { pafl, main, ..layout }.busses_remaining()
            }
            _ => i32::MIN,
        }
    })
}

/// ABI 56: a dLive's IP Stereo Config (bit n: inputs 2n+1 and 2n+2 are one stereo
/// channel); 0 on any other console.
///
/// # Safety
/// `e` is a valid engine.
#[no_mangle]
pub unsafe extern "C" fn ld_engine_dlive_stereo_inputs(e: *const Engine) -> u64 {
    guard(0, || match (*e).profile() {
        livedaw_engine::Profile::AhDLive(layout) => layout.stereo_inputs,
        _ => 0,
    })
}

unsafe fn write_slot_ranges(slots: &[livedaw_engine::profile::SlotRange], out: *mut LdSlotRange, max: i32) -> i32 {
    if !out.is_null() {
        for (i, r) in slots.iter().take(max.max(0) as usize).enumerate() {
            let mut label = [0u8; 8];
            let n = r.label.len().min(7);
            label[..n].copy_from_slice(&r.label.as_bytes()[..n]);
            *out.add(i) = LdSlotRange {
                kind: StripKind::ALL.iter().position(|&k| k == r.kind).unwrap_or(0) as i32,
                first: r.first as i32,
                count: r.count as i32,
                label,
            };
        }
    }
    slots.len() as i32
}

/// ABI 34: what profile `profile` calls a strip of `kind` (`StripKind` numbers),
/// before its number ("CH" for "CH 1"). Free with `ld_string_free`.
#[no_mangle]
pub extern "C" fn ld_profile_strip_label(profile: i32, kind: i32) -> *mut session::LdString {
    let kind = usize::try_from(kind).ok().and_then(|k| StripKind::ALL.get(k)).copied().unwrap_or(StripKind::Channel);
    session::LdString::new(profile_of(profile).spec().label(kind).to_string())
}

unsafe fn write_port_groups(p: Profile, out: *mut LdPortGroup, max: i32) -> i32 {
    let groups = p.spec().port_groups;
    if !out.is_null() {
        for (i, g) in groups.iter().take(max.max(0) as usize).enumerate() {
            *out.add(i) = g.into();
        }
    }
    groups.len() as i32
}

/// ABI 35: makes the engine a fresh console of profile `profile` (as
/// `ld_engine_profile` numbers them; an unknown one: the WING) with its counts.
#[no_mangle]
pub unsafe extern "C" fn ld_engine_configure_profile(e: *const Engine, profile: i32) {
    if let Some(e) = engine(e) {
        let profile = profile_of(profile);
        guard((), || e.configure(&livedaw_engine::config::ConsoleConfig { profile, counts: profile.spec().counts }));
    }
}

/// Makes the engine a fresh plug-in host of `channels` channels (16, 32 or 64; any other: 16).
#[no_mangle]
pub unsafe extern "C" fn ld_engine_configure_plugin_host(e: *const Engine, channels: i32) {
    if let Some(e) = engine(e) {
        let size = usize::try_from(channels).ok().and_then(livedaw_engine::profile::HostSize::from_channels).unwrap_or_default();
        let profile = Profile::PluginHost(size);
        guard((), || e.configure(&livedaw_engine::config::ConsoleConfig { profile, counts: profile.spec().counts }));
    }
}

/// Gives a plug-in host `channels` channels (16, 32 or 64) without a reset: the channels that remain
/// keep their racks and settings. False: not a plug-in host, or not one of those sizes.
#[no_mangle]
pub unsafe extern "C" fn ld_engine_resize_plugin_host(e: *const Engine, channels: i32) -> bool {
    let Some(e) = engine(e) else { return false };
    let Some(size) = usize::try_from(channels).ok().and_then(livedaw_engine::profile::HostSize::from_channels) else {
        return false;
    };
    guard(false, || e.resize_plugin_host(size))
}

/// Makes the engine a fresh console of `counts` (null: the WING).
#[no_mangle]
pub unsafe extern "C" fn ld_engine_configure(e: *const Engine, counts: *const LdCounts) {
    if let Some(e) = engine(e) {
        let config = config_of(counts);
        guard((), || e.configure(&config));
    }
}

/// Makes the engine a fresh console of the structure of `counts` (null: the
/// WING's) without its channels or FX slot count, as a show load does before
/// it adds the channels; writes the counts configured (within what the engine
/// holds) to `out` (may be null).
#[no_mangle]
pub unsafe extern "C" fn ld_engine_set_config(e: *const Engine, counts: *const LdCounts, out: *mut LdCounts) {
    let Some(e) = engine(e) else { return };
    let config = config_of(counts);
    let used = guard(LdCounts::default(), || e.set_config(&config).into());
    if let Some(out) = out.as_mut() {
        *out = used;
    }
}

/// Sets the DCAs in use (never below a DCA with a member); returns the number set.
#[no_mangle]
pub unsafe extern "C" fn ld_engine_set_num_dcas(e: *const Engine, count: i32) -> i32 {
    engine(e).map_or(0, |e| guard(0, || e.set_num_dcas(count.max(0) as usize) as i32))
}

/// Sets the mute groups in use (never below one engaged or with a member); returns the number set.
#[no_mangle]
pub unsafe extern "C" fn ld_engine_set_num_mute_groups(e: *const Engine, count: i32) -> i32 {
    engine(e).map_or(0, |e| guard(0, || e.set_num_mute_groups(count.max(0) as usize) as i32))
}

/// The console's own state text (`Engine::console_text`: groups and pairs a surface keeps; it
/// goes with shows and scenes); caller frees.
#[no_mangle]
pub unsafe extern "C" fn ld_engine_console_text(e: *const Engine) -> *mut session::LdString {
    session::LdString::new(engine(e).map(|e| e.console_text().0).unwrap_or_default())
}

/// The console text's version (it changes whenever the text does).
#[no_mangle]
pub unsafe extern "C" fn ld_engine_console_version(e: *const Engine) -> u64 {
    engine(e).map_or(0, |e| e.console_text_version())
}

/// Sets the console text; returns its version.
#[no_mangle]
pub unsafe extern "C" fn ld_engine_set_console_text(e: *const Engine, utf8: *const u8, len: usize) -> u64 {
    let text = session::str_arg(utf8, len);
    engine(e).map_or(0, |e| guard(0, || e.set_console_text(&text)))
}

/// The console's own data a show keeps and its scenes don't (`Engine::console_data`: a
/// dLive's SigGen and talkback settings).
#[no_mangle]
pub unsafe extern "C" fn ld_engine_console_data(e: *const Engine) -> *mut session::LdString {
    session::LdString::new(engine(e).map(|e| e.console_data().0).unwrap_or_default())
}

/// The console data's version (it changes whenever the data does).
#[no_mangle]
pub unsafe extern "C" fn ld_engine_console_data_version(e: *const Engine) -> u64 {
    engine(e).map_or(0, |e| e.console_data_version())
}

/// Sets the console data; returns its version.
#[no_mangle]
pub unsafe extern "C" fn ld_engine_set_console_data(e: *const Engine, utf8: *const u8, len: usize) -> u64 {
    let text = session::str_arg(utf8, len);
    engine(e).map_or(0, |e| guard(0, || e.set_console_data(&text)))
}

/// The FX slots in use (16, the WING's, to kMaxFx).
#[no_mangle]
pub unsafe extern "C" fn ld_engine_num_fx(e: *const Engine) -> i32 {
    engine(e).map_or(0, |e| guard(0, || e.num_fx() as i32))
}

/// Sets the FX slots in use (clamped to 16..kMaxFx, and never below a slot in
/// use); returns the number set.
#[no_mangle]
pub unsafe extern "C" fn ld_engine_set_num_fx(e: *const Engine, count: i32) -> i32 {
    engine(e).map_or(0, |e| guard(0, || e.set_num_fx(count.max(0) as usize) as i32))
}

/// FX slot `slot` holds something or a strip's insert is assigned to it.
#[no_mangle]
pub unsafe extern "C" fn ld_engine_fx_in_use(e: *const Engine, slot: i32) -> bool {
    engine(e).is_some_and(|e| slot >= 0 && guard(false, || e.fx_in_use(slot as usize)))
}

/// Adds a bus beyond the console's 16 (null if no slot is free).
#[no_mangle]
pub unsafe extern "C" fn ld_engine_add_bus(e: *const Engine, requested_slot: i32) -> *const Strip {
    engine(e).map_or(std::ptr::null(), |e| guard(std::ptr::null(), || ptr(e.add_bus(requested_slot))))
}

#[no_mangle]
pub unsafe extern "C" fn ld_engine_bus_in_slot(e: *const Engine, slot: i32) -> *const Strip {
    engine(e).map_or(std::ptr::null(), |e| ptr(e.bus_in_slot(slot)))
}

/// Removes a channel or an added bus (the console's 16 buses stay).
#[no_mangle]
pub unsafe extern "C" fn ld_engine_remove_strip(e: *const Engine, s: *const Strip) -> bool {
    engine(e).is_some_and(|e| guard(false, || e.remove_strip(s)))
}

#[no_mangle]
pub unsafe extern "C" fn ld_engine_reset(e: *const Engine) {
    if let Some(e) = engine(e) {
        guard((), || e.reset());
    }
}

#[no_mangle]
pub unsafe extern "C" fn ld_engine_total_dsp_faults(e: *const Engine) -> i32 {
    engine(e).map_or(0, |e| e.total_dsp_faults())
}

#[no_mangle]
pub unsafe extern "C" fn ld_engine_num_faulted_fx(e: *const Engine) -> i32 {
    engine(e).map_or(0, |e| e.num_faulted_fx() as i32)
}

/// group: 0 = DCA, 1 = mute group.
#[no_mangle]
pub unsafe extern "C" fn ld_engine_group_name(e: *const Engine, group: i32, index: i32) -> *mut session::LdString {
    let name =
        engine(e).map(|e| if group == 0 { e.dca_name(index.max(0) as usize) } else { e.mute_group_name(index.max(0) as usize) });
    session::LdString::new(name.unwrap_or_default())
}

#[no_mangle]
pub unsafe extern "C" fn ld_engine_set_group_name(e: *const Engine, group: i32, index: i32, utf8: *const u8, len: usize) {
    let Some(e) = engine(e) else { return };
    let name = session::str_arg(utf8, len);
    if group == 0 {
        e.set_dca_name(index.max(0) as usize, &name);
    } else {
        e.set_mute_group_name(index.max(0) as usize, &name);
    }
}

// ---- FX slots ---------------------------------------------------------------------

/// Message thread: installs a processor in FX slot `slot` (or clears it when
/// `callbacks` is null). The engine calls `release(ctx)` on the message thread
/// once it can no longer call `process`.
#[no_mangle]
pub unsafe extern "C" fn ld_fx_set(e: *const Engine, slot: i32, callbacks: *const InsertCallbacks) {
    let Some(e) = engine(e) else { return };
    if slot < 0 || e.fx(slot as usize).is_none() {
        return;
    }
    let cb = callbacks.as_ref().copied();
    guard((), || e.set_fx_plugin(slot as usize, cb));
}

/// Message thread: as `ld_fx_set` with a processor holding the same plugins as
/// the slot's current one (a plugin chain rearranged): a faulted (auto-bypassed)
/// slot stays faulted.
#[no_mangle]
pub unsafe extern "C" fn ld_fx_replace(e: *const Engine, slot: i32, callbacks: *const InsertCallbacks) {
    let Some(e) = engine(e) else { return };
    if slot < 0 || e.fx(slot as usize).is_none() {
        return;
    }
    let Some(cb) = callbacks.as_ref().copied() else { return };
    guard((), || e.replace_fx_plugin(slot as usize, cb));
}

/// Message thread: selects the device of a slot (index into the FX table,
/// model table 4), creating it now; `defaults` resets its settings. Returns
/// false if the device isn't allowed there (premium devices need slots 1-8).
#[no_mangle]
pub unsafe extern "C" fn ld_fx_set_model(e: *const Engine, slot: i32, model: i32, defaults: bool) -> bool {
    let Some(e) = engine(e) else { return false };
    if slot < 0 || model < 0 {
        return false;
    }
    guard(false, || models::fx_may_hold(e, model as usize) && e.set_fx_model(slot as usize, model as usize, defaults))
}

/// The meter of a slot's built-in device: gain reduction in dB (<= 0).
#[no_mangle]
pub unsafe extern "C" fn ld_fx_meter(e: *const Engine, slot: i32) -> f32 {
    engine(e).and_then(|e| e.fx(slot.max(0) as usize).filter(|_| slot >= 0)).map_or(0.0, |r| r.meter())
}

/// A dynamic band's live gain of a slot's built-in device (TRIPLE DEQ bands
/// 0-2), in dB, signed: cut < 0, boost > 0. 0 for other devices.
#[no_mangle]
pub unsafe extern "C" fn ld_fx_band_gain(e: *const Engine, slot: i32, band: i32) -> f32 {
    let Ok(band) = usize::try_from(band) else { return 0.0 };
    engine(e).and_then(|e| e.fx(slot.max(0) as usize).filter(|_| slot >= 0)).map_or(0.0, |r| r.band_gain(band))
}

/// Any thread (ABI 23): a slot's live meters for its device's screen, into
/// `out` (up to `n` values; returns how many were written): first its
/// levels (input L, input R, output L, output R: what its device or plugin
/// gets and gives back before FX MIX, or the outboard insert's FX SEND after
/// TRIM and its RETURN; linear peaks falling at 60 dB/s), then its device's
/// readouts (`FxAlgo::readouts`, LD_FX_READOUTS of them, laid out per device:
/// gain reductions in dB, band levels, a scope...; 0 = idle).
#[no_mangle]
pub unsafe extern "C" fn ld_fx_readouts(e: *const Engine, slot: i32, out: *mut f32, n: i32) -> i32 {
    let Some(rack) = engine(e).and_then(|e| e.fx(slot.max(0) as usize).filter(|_| slot >= 0)) else { return 0 };
    if out.is_null() || n <= 0 {
        return 0;
    }
    let total = (FX_LEVELS + FX_READOUTS).min(n as usize);
    // SAFETY: the caller provides `n` floats at `out`.
    let out = std::slice::from_raw_parts_mut(out, total);
    for (i, o) in out.iter_mut().enumerate() {
        *o = if i < FX_LEVELS { rack.level(i) } else { rack.readout(i - FX_LEVELS) };
    }
    total as i32
}

/// Message thread: the host context of slot `slot` (null if empty).
#[no_mangle]
pub unsafe extern "C" fn ld_fx_ctx(e: *const Engine, slot: i32) -> *mut std::ffi::c_void {
    engine(e).and_then(|e| e.fx(slot.max(0) as usize).filter(|_| slot >= 0)).map_or(std::ptr::null_mut(), |r| r.ctx())
}

/// what: 0 = a plugin is loaded, 1 = faulted, 2 = double-assigned, 3 = a
/// built-in device is running, 4 = an outboard insert (EXT, SOURCE OUTBOARD,
/// no plugin), 5 = an outboard insert with a RETURN.
#[no_mangle]
pub unsafe extern "C" fn ld_fx_state(e: *const Engine, slot: i32, what: i32) -> bool {
    let Some(e) = engine(e) else { return false };
    let (Some(r), Some(p)) = (e.fx(slot.max(0) as usize).filter(|_| slot >= 0), e.fx_params(slot.max(0) as usize)) else {
        return false;
    };
    match what {
        0 => r.is_loaded(),
        1 => r.is_faulted(),
        2 => r.is_double_assigned(),
        4 => r.is_outboard(p),
        5 => r.outboard_returns(p),
        _ => r.has_device(),
    }
}

/// Clears the fault (auto-bypass) and double-assignment flags of a slot.
#[no_mangle]
pub unsafe extern "C" fn ld_fx_clear_flags(e: *const Engine, slot: i32) {
    if let Some(r) = engine(e).and_then(|e| e.fx(slot.max(0) as usize).filter(|_| slot >= 0)) {
        r.clear_fault();
        r.clear_double_assigned();
    }
}

#[no_mangle]
pub unsafe extern "C" fn ld_fx_load(e: *const Engine, slot: i32) -> f32 {
    engine(e).and_then(|e| e.fx(slot.max(0) as usize).filter(|_| slot >= 0)).map_or(0.0, |r| r.slot_load())
}

/// Number of strip inserts currently pointing at slot `slot`.
#[no_mangle]
pub unsafe extern "C" fn ld_fx_num_users(e: *const Engine, slot: i32) -> i32 {
    engine(e).map_or(0, |e| if slot >= 0 { e.fx_users(slot as usize).len() as i32 } else { 0 })
}

// ---- plugin delay compensation (ABI 10) -------------------------------------------

/// Any thread: the latency (samples) the plugin in slot `slot` reports
/// (`AudioProcessor::getLatencySamples`). Reset when a plugin is installed.
#[no_mangle]
pub unsafe extern "C" fn ld_fx_set_latency(e: *const Engine, slot: i32, samples: i32) {
    if let Some(r) = engine(e).and_then(|e| e.fx(slot.max(0) as usize).filter(|_| slot >= 0)) {
        r.set_latency(samples.max(0) as u32);
    }
}

/// The latency of slot `slot`: its plugin's as reported, its outboard
/// insert's round trip plus LATENCY, or its built-in device's (ABI 23: the
/// PRECISION LIMITER's look-ahead; 0 otherwise).
#[no_mangle]
pub unsafe extern "C" fn ld_fx_latency(e: *const Engine, slot: i32) -> i32 {
    let Some(e) = engine(e) else { return 0 };
    match (e.fx(slot.max(0) as usize).filter(|_| slot >= 0), e.fx_params(slot.max(0) as usize)) {
        (Some(r), Some(p)) => r.latency(p) as i32,
        _ => 0,
    }
}

/// Any thread (ABI 21): the audio interface's reported input + output latency
/// in samples, part of an outboard insert's round trip (with one block).
#[no_mangle]
pub unsafe extern "C" fn ld_engine_set_io_latency(e: *const Engine, samples: i32) {
    if let Some(e) = engine(e) {
        e.set_io_latency(samples.max(0) as u32);
    }
}

/// Recall safes of sources and outputs (ABI 21, GLOBAL SAFE): `kind` 0 = a
/// source (its table index, `sources::source_index`), 1 = a hardware output
/// port (a console's, or a device channel's). -1 as the index: any of that
/// kind is safe.
#[no_mangle]
pub unsafe extern "C" fn ld_engine_io_safe(e: *const Engine, kind: i32, index: i32) -> bool {
    let Some(e) = engine(e) else { return false };
    let s = e.io_safes();
    match (kind, usize::try_from(index)) {
        (0, Ok(i)) => s.sources.get(i),
        (1, Ok(_)) => livedaw_engine::sources::hw_slot(index).is_some_and(|slot| s.outputs.get(slot)),
        (0, Err(_)) => s.sources.any(),
        (1, Err(_)) => s.outputs.any(),
        _ => false,
    }
}

#[no_mangle]
pub unsafe extern "C" fn ld_engine_set_io_safe(e: *const Engine, kind: i32, index: i32, safe: bool) {
    let (Some(e), Ok(i)) = (engine(e), usize::try_from(index)) else { return };
    match kind {
        0 => e.io_safes().sources.set(i, safe),
        1 => {
            if let Some(slot) = livedaw_engine::sources::hw_slot(index) {
                e.io_safes().outputs.set(slot, safe);
            }
        }
        _ => {}
    }
}

/// DELAY COMPENSATION on / off (default on); takes effect with the next plan.
#[no_mangle]
pub unsafe extern "C" fn ld_engine_set_pdc(e: *const Engine, on: bool) {
    if let Some(e) = engine(e) {
        e.pdc().enabled.store(on, std::sync::atomic::Ordering::Relaxed);
    }
}

#[no_mangle]
pub unsafe extern "C" fn ld_engine_pdc(e: *const Engine) -> bool {
    engine(e).is_some_and(|e| e.pdc().enabled.load(std::sync::atomic::Ordering::Relaxed))
}

/// GAIN BYPASS (#28): every source's GAIN counts as 0 dB; TRIM, mute and
/// polarity still apply. An app setting, not part of the show.
#[no_mangle]
pub unsafe extern "C" fn ld_engine_set_gain_bypass(e: *const Engine, on: bool) {
    if let Some(e) = engine(e) {
        e.sources().set_gain_bypass(on);
    }
}

#[no_mangle]
pub unsafe extern "C" fn ld_engine_gain_bypass(e: *const Engine) -> bool {
    engine(e).is_some_and(|e| e.sources().gain_bypass())
}

/// Message thread: works out the compensation plan now (`ld_engine_collect`
/// also does).
#[no_mangle]
pub unsafe extern "C" fn ld_engine_update_pdc(e: *const Engine) {
    if let Some(e) = engine(e) {
        guard((), || e.update_pdc());
    }
}

/// The plan's longest path latency (samples): what the compensation aligns to.
#[no_mangle]
pub unsafe extern "C" fn ld_engine_pdc_total(e: *const Engine) -> i32 {
    engine(e).map_or(0, |e| e.pdc().total.load(std::sync::atomic::Ordering::Relaxed) as i32)
}

/// A path needs more compensation than `kMaxPdc` samples (it stays late by the rest).
#[no_mangle]
pub unsafe extern "C" fn ld_engine_pdc_limited(e: *const Engine) -> bool {
    engine(e).is_some_and(|e| e.pdc().limited.load(std::sync::atomic::Ordering::Relaxed))
}

/// The plugin latency of a strip's output (its inserts plus what it was aligned to).
#[no_mangle]
pub unsafe extern "C" fn ld_strip_latency(s: *const Strip) -> i32 {
    strip(s).map_or(0, |s| s.pdc.latency(pdc_tap::OUT) as i32)
}

// ---- strips ---------------------------------------------------------------------

#[no_mangle]
pub unsafe extern "C" fn ld_strip_kind(s: *const Strip) -> i32 {
    strip(s).map_or(0, |s| s.kind() as i32)
}

#[no_mangle]
pub unsafe extern "C" fn ld_strip_id(s: *const Strip) -> i32 {
    strip(s).map_or(-1, |s| s.id())
}

#[no_mangle]
pub unsafe extern "C" fn ld_strip_params(s: *const Strip) -> *const StripParams {
    strip(s).map_or(std::ptr::null(), |s| &s.params as *const _)
}

#[no_mangle]
pub unsafe extern "C" fn ld_strip_meters(s: *const Strip) -> *const StripMeters {
    strip(s).map_or(std::ptr::null(), |s| &s.meters as *const _)
}

/// The live gain of band `band` (0-1) of the GATE (`gate`) or DYNAMICS slot's
/// dynamic EQ (DEQ, DEQ2), in dB, signed: cut < 0, boost > 0. 0 for other models.
#[no_mangle]
pub unsafe extern "C" fn ld_strip_dyn_band_gain(s: *const Strip, gate: bool, band: i32) -> f32 {
    let Ok(band) = usize::try_from(band) else { return 0.0 };
    strip(s).map_or(0.0, |s| s.band_meters.get(gate, band))
}

#[no_mangle]
pub unsafe extern "C" fn ld_strip_num_channels(s: *const Strip) -> i32 {
    strip(s).map_or(1, |s| s.num_channels() as i32)
}

#[no_mangle]
pub unsafe extern "C" fn ld_strip_is_idle(s: *const Strip) -> bool {
    strip(s).is_some_and(|s| s.is_idle())
}

/// Message thread: the send to bus `slot`, allocated if needed (null if out of range).
#[no_mangle]
pub unsafe extern "C" fn ld_strip_send(s: *const Strip, slot: i32) -> *const SendParams {
    let Some(s) = strip(s) else { return std::ptr::null() };
    if slot < 0 {
        return std::ptr::null();
    }
    guard(std::ptr::null(), || s.sends.get_or_create(slot as usize).map_or(std::ptr::null(), |p| p as *const _))
}

/// Any thread: the send to bus `slot` if it was ever configured, else null.
/// Message thread: the send to main `index` (created if needed); null past `MAX_MAINS`.
#[no_mangle]
pub unsafe extern "C" fn ld_strip_main_send(s: *const Strip, index: i32) -> *const MainSendParams {
    let (Some(s), Ok(i)) = (strip(s), usize::try_from(index)) else { return std::ptr::null() };
    guard(std::ptr::null(), || s.mains.get_or_create(i).map_or(std::ptr::null(), |p| p as *const _))
}

/// Message thread: the send to matrix `index` (created if needed); null past `MAX_MATRICES`.
#[no_mangle]
pub unsafe extern "C" fn ld_strip_matrix_send(s: *const Strip, index: i32) -> *const MatrixSendParams {
    let (Some(s), Ok(i)) = (strip(s), usize::try_from(index)) else { return std::ptr::null() };
    guard(std::ptr::null(), || s.matrices.get_or_create(i).map_or(std::ptr::null(), |p| p as *const _))
}

#[no_mangle]
pub unsafe extern "C" fn ld_strip_find_send(s: *const Strip, slot: i32) -> *const SendParams {
    let Some(s) = strip(s) else { return std::ptr::null() };
    if slot < 0 {
        return std::ptr::null();
    }
    s.sends.find(slot as usize).map_or(std::ptr::null(), |p| p as *const _)
}

/// Message thread: the strip's name (free with `ld_string_free`).
#[no_mangle]
pub unsafe extern "C" fn ld_strip_name(s: *const Strip) -> *mut session::LdString {
    session::LdString::new(strip(s).map(|s| s.name()).unwrap_or_default())
}

#[no_mangle]
pub unsafe extern "C" fn ld_strip_set_name(s: *const Strip, utf8: *const u8, len: usize) {
    if let Some(s) = strip(s) {
        guard((), || s.set_name(&session::str_arg(utf8, len)));
    }
}

/// Message thread: the strip's free tags, comma-separated (free with `ld_string_free`).
#[no_mangle]
pub unsafe extern "C" fn ld_strip_tags(s: *const Strip) -> *mut session::LdString {
    session::LdString::new(strip(s).map(|s| s.tags()).unwrap_or_default())
}

#[no_mangle]
pub unsafe extern "C" fn ld_strip_set_tags(s: *const Strip, utf8: *const u8, len: usize) {
    if let Some(s) = strip(s) {
        guard((), || s.set_tags(&session::str_arg(utf8, len)));
    }
}

/// Blocks with a model: 0 = gate slot, 1 = EQ, 2 = dynamics slot, 3 = filter tool.
/// A dynamics model the slot may not hold (`ld_dyn_model_allowed`) changes nothing.
#[no_mangle]
pub unsafe extern "C" fn ld_strip_set_model(s: *const Strip, block: i32, model: i32) {
    use livedaw_engine::profile::DynSlot;
    let Some(s) = strip(s) else { return };
    let m = model.max(0) as usize;
    guard((), || match block {
        0 if models::dyn_slot_may_hold(s, s.params.gate(), DynSlot::Gate, m) => s.params.gate().set_model(m),
        1 if models::eq_may_hold(s, m) => s.params.eq().set_model(m),
        2 if models::dyn_slot_may_hold(s, s.params.dynamics(), DynSlot::Dynamics, m) => s.params.dynamics().set_model(m),
        0..=2 => {}
        _ if models::tool_may_hold(s, m) => s.params.filter().set_tool_model(m),
        _ => {}
    });
}

/// Writes the response (dB) of a strip's EQ (block 1), FILTER (block 3), TAP EQ
/// (block 4), GATE / DYNAMICS key filter (5 / 6) or DYNAMICS crossover (7) at
/// `count` frequencies - the same filters the engine runs.
#[no_mangle]
pub unsafe extern "C" fn ld_strip_response(
    s: *const Strip,
    block: i32,
    freqs: *const f64,
    out_db: *mut f64,
    count: i32,
    sample_rate: f64,
) {
    let Some(s) = strip(s) else { return };
    if freqs.is_null() || out_db.is_null() || count <= 0 {
        return;
    }
    let freqs = std::slice::from_raw_parts(freqs, count as usize);
    let out = std::slice::from_raw_parts_mut(out_db, count as usize);
    guard((), || models::strip_response(s, block, freqs, out, sample_rate));
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_dlive_busses_remaining_count_the_main_and_pafl() {
        let foh = livedaw_engine::profile::DLiveLayout::FOH.values();
        unsafe {
            assert_eq!(ld_dlive_busses_remaining(foh.as_ptr(), 1, 1), 4, "LR and one PAFL");
            assert_eq!(ld_dlive_busses_remaining(foh.as_ptr(), 0, 0), 8, "no Main, no PAFL");
            assert_eq!(ld_dlive_busses_remaining(foh.as_ptr(), 1, 6), 0, "5.1");
            assert_eq!(ld_dlive_busses_remaining(foh.as_ptr(), 1, 7), i32::MIN);
        }
    }

    #[test]
    fn layout_is_reported() {
        let mut info = LdLayoutInfo::default();
        unsafe { ld_layout_info(&mut info) };
        assert_eq!(info.abi_version, LD_ABI_VERSION);
        assert!(info.strip_params > 0 && info.send == 28, "SendParams: 28 bytes since ABI 27 (`tap`)");
    }

    /// `EqBlockParams` in `livedaw_engine.h`: the same limit and layout as here.
    #[test]
    fn the_eq_block_matches_the_header() {
        use livedaw_dsp::wing::MAX_EQ_PARAMS;
        let header = include_str!("../include/livedaw_engine.h");
        let line = header.lines().find(|l| l.contains("constexpr int kMaxEqParams")).expect("kMaxEqParams in the header");
        assert!(line.contains(&format!("= {MAX_EQ_PARAMS};")), "the header says {line:?}");
        let mut info = LdLayoutInfo::default();
        unsafe { ld_layout_info(&mut info) };
        assert_eq!(info.off_eq_values, 12);
        // on, model, mix; the values; padding to the two words of the model table.
        assert_eq!(info.eq_block as usize, (12 + 4 * MAX_EQ_PARAMS).div_ceil(8) * 8 + 16);
    }

    #[test]
    fn the_amm_is_reachable_through_the_c_abi() {
        let mut info = LdLayoutInfo::default();
        unsafe { ld_layout_info(&mut info) };
        assert_eq!(info.amm, 44, "AmmParams: as in livedaw_engine.h");
        assert_eq!(info.amm_strip, 20, "AmmStripParams: as in livedaw_engine.h");
        {
            use livedaw_engine::amm::{AmmParams as P, AmmStripParams as S};
            assert_eq!((offset_of!(P, key_lpf_hz), offset_of!(P, best_mic), offset_of!(P, solo)), (32, 36, 40));
            assert_eq!((offset_of!(S, priority_db), offset_of!(S, gain_db), offset_of!(S, open)), (8, 12, 16));
        }
        unsafe {
            let e = ld_engine_create(0);
            ld_engine_set_num_channels(e, 1);
            assert_eq!((*console::ld_engine_amm(e)).count.load(std::sync::atomic::Ordering::Relaxed), 1);
            let ch = ld_engine_strip_at(e, 0, 0);
            assert_eq!((*console::ld_strip_amm(ch)).amm.load(std::sync::atomic::Ordering::Relaxed), -1);
            ld_engine_destroy(e);
        }
    }

    #[test]
    fn engine_round_trip_through_the_c_abi() {
        unsafe {
            let e = ld_engine_create(0);
            ld_engine_set_num_channels(e, 4);
            assert_eq!(ld_engine_num_strips(e, 0), 4);
            assert_eq!(ld_engine_num_strips(e, StripKind::Bus as i32), 16);
            let bus = ld_engine_add_bus(e, -1);
            assert!(!bus.is_null());
            let ch = ld_engine_strip_at(e, 0, 0);
            ld_strip_send(ch, ld_strip_id(bus));
            assert!(!ld_strip_find_send(ch, ld_strip_id(bus)).is_null());
            assert!(ld_engine_remove_strip(e, bus));
            ld_strip_set_model(ch, 2, 3);
            assert_eq!((*ld_strip_params(ch)).dynamics().model_index(), 3);
            let freqs = [100.0, 1000.0];
            let mut out = [1.0; 2];
            ld_strip_response(ch, 1, freqs.as_ptr(), out.as_mut_ptr(), 2, 48000.0);
            assert!(out[0].abs() < 0.01 && out[1].abs() < 0.01);
            // The key filters and the crossover: flat until a filter type is chosen.
            for block in 5..=7 {
                ld_strip_response(ch, block, freqs.as_ptr(), out.as_mut_ptr(), 2, 48000.0);
                assert!(out[0].abs() < 1e-6 && out[1].abs() < 1e-6, "block {block}");
            }
            let p = &*ld_strip_params(ch);
            p.gate().sc_filter.store(1, std::sync::atomic::Ordering::Relaxed); // LOWPASS at 1 kHz
            ld_strip_response(ch, 5, freqs.as_ptr(), out.as_mut_ptr(), 2, 48000.0);
            assert!(out[0].abs() < 0.1 && (out[1] + 3.0).abs() < 0.2, "{out:?}");
            p.dynamics().xo_kind.store(2, std::sync::atomic::Ordering::Relaxed); // HIGH at 1 kHz
            ld_strip_response(ch, 7, freqs.as_ptr(), out.as_mut_ptr(), 2, 48000.0);
            assert!(out[0] < -30.0 && (out[1] + 3.0).abs() < 0.2, "{out:?}");
            ld_engine_collect(e);
            ld_engine_destroy(e);
        }
    }

    #[test]
    fn the_configuration_changes_through_the_c_abi() {
        unsafe {
            let e = ld_engine_create(0);
            assert_eq!(ld_engine_set_num_strips(e, StripKind::Main as i32, 6), 6);
            assert_eq!(ld_engine_num_strips(e, StripKind::Main as i32), 6);
            assert_eq!(ld_engine_set_num_strips(e, StripKind::Matrix as i32, 2), 2);
            assert_eq!(ld_engine_set_num_strips(e, 99, 2), 0, "no such kind");
            let mut c = LdCounts::default();
            ld_engine_configured_counts(e, &mut c);
            assert_eq!((c.mains, c.matrices), (6, 2), "the configuration follows");
            assert_eq!(ld_engine_profile(e), 0, "six mains: the Universal");
            let mut law = LdFaderLaw::default();
            ld_engine_fader_law(e, &mut law);
            assert_eq!(law, LdFaderLaw::from(&FaderLaw::WING), "the Universal's faders are the WING's");
            assert_eq!((law.num_points, law.steps, law.position[1], law.db[4]), (5, 0, 0.0625, 10.0));
            let n = ld_engine_port_groups(e, std::ptr::null_mut(), 0);
            assert_eq!(n, 27, "the WING's 25, VIRGIL and INTERFACE");
            let mut groups = vec![LdPortGroup::default(); n as usize];
            assert_eq!(ld_engine_port_groups(e, groups.as_mut_ptr(), 2), 27, "writes 2, says 27");
            assert_eq!(&groups[0].name[..9], b"LOCAL IN\0");
            assert_eq!((groups[1].first, groups[0].max_size), (-1, 48));
            assert_eq!(groups[2], LdPortGroup::default(), "not written");
            ld_engine_collect(e);
            ld_engine_destroy(e);
        }
    }

    unsafe extern "C" fn pass(_: *mut std::ffi::c_void, _: *const *mut f32, _: i32, _: i32) -> i32 {
        0
    }

    #[test]
    fn delay_compensation_through_the_c_abi() {
        unsafe {
            let e = ld_engine_create(0);
            ld_engine_set_num_channels(e, 2);
            assert!(ld_engine_pdc(e));
            let cb = InsertCallbacks { process: pass, release: None, ctx: std::ptr::null_mut() };
            ld_fx_set(e, 2, &cb);
            ld_fx_set_latency(e, 2, 256);
            assert_eq!(ld_fx_latency(e, 2), 256);
            // An outboard insert: a block (512 here) plus the interface's latency
            // plus LATENCY (a new EXT starts at the console's 45).
            let fx3 = &(*ld_engine_controls(e)).fx[3];
            assert!(ld_fx_set_model(e, 3, 1, true));
            fx3.values[livedaw_engine::params::ext::SOURCE].store(1.0);
            assert!(ld_fx_state(e, 3, 4) && !ld_fx_state(e, 3, 5));
            assert_eq!(ld_fx_latency(e, 3), 0, "no RETURN");
            fx3.values[livedaw_engine::params::ext::GROUP].store(1.0); // LCL
            ld_engine_set_io_latency(e, 30);
            assert!(ld_fx_state(e, 3, 5));
            assert_eq!(ld_fx_latency(e, 3), 512 + 30 + 45);
            ld_engine_set_io_safe(e, 1, 7, true);
            assert!(ld_engine_io_safe(e, 1, 7) && ld_engine_io_safe(e, 1, -1) && !ld_engine_io_safe(e, 0, -1));
            let ch = ld_engine_strip_at(e, 0, 0);
            let p = &*ld_strip_params(ch);
            p.pre_insert().on.store(true, std::sync::atomic::Ordering::Relaxed);
            p.pre_insert().fx.store(2, std::sync::atomic::Ordering::Relaxed);
            ld_engine_update_pdc(e);
            assert_eq!(ld_strip_latency(ch), 256);
            assert_eq!(ld_strip_latency(ld_engine_strip_at(e, StripKind::Main as i32, 0)), 256);
            assert_eq!(ld_engine_pdc_total(e), 256);
            assert!(!ld_engine_pdc_limited(e));
            ld_engine_set_pdc(e, false);
            ld_engine_collect(e);
            assert_eq!(ld_engine_pdc_total(e), 0);
            ld_fx_set(e, 2, std::ptr::null());
            assert_eq!(ld_fx_latency(e, 2), 0);
            // A built-in device's own latency (ABI 23): the PRECISION LIMITER's 1 ms look-ahead.
            let lim = livedaw_dsp::model::model_index(livedaw_dsp::wing::FX_MODELS, "LIMITER").unwrap();
            assert!(ld_fx_set_model(e, 4, lim as i32, true));
            assert_eq!(ld_fx_latency(e, 4), (ld_engine_sample_rate(e) / 1000.0).ceil() as i32);
            // Its meters (ABI 23): 4 levels, then the readouts; idle before it runs.
            let mut m = [1.0f32; 64];
            assert_eq!(ld_fx_readouts(e, 4, m.as_mut_ptr(), 64), (FX_LEVELS + FX_READOUTS) as i32);
            assert!(m[..FX_LEVELS + FX_READOUTS].iter().all(|v| *v == 0.0) && m[FX_LEVELS + FX_READOUTS] == 1.0);
            assert_eq!(ld_fx_readouts(e, 4, m.as_mut_ptr(), 2), 2);
            assert_eq!(ld_fx_readouts(e, 99, m.as_mut_ptr(), 64), 0);
            assert_eq!(ld_fx_readouts(e, 4, std::ptr::null_mut(), 64), 0);
            ld_engine_destroy(e);
        }
    }
}
