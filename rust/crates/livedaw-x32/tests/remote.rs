//! The X32 OSC server over a real socket (a free port on localhost), replaying
//! the traffic of P.-G. Maillot's protocol document and the replies of a real
//! X32 (firmware 4.09) to read-only requests.

use livedaw_engine::{ConsoleConfig, Counts, Engine, Profile, StripKind};
use livedaw_wing::osc::{self, Arg, Message};
use livedaw_wing::server::EngineHandle;
use livedaw_x32::{Config, Identity, X32Server};
use std::net::{IpAddr, Ipv4Addr, SocketAddr, UdpSocket};
use std::sync::atomic::Ordering::Relaxed;
use std::sync::Arc;
use std::time::{Duration, Instant};

/// How long a client waits for a reply it expects: long, for a busy machine
/// running a debug build (a reply that never comes is checked with `quiet`).
const REPLY_WAIT: Duration = Duration::from_secs(2);

fn start_with(life: Duration) -> (Arc<Engine>, X32Server) {
    // The OSC tree is built once, by whoever asks first: here, not inside the
    // first request a client times.
    livedaw_x32::map::Tree::get();
    let engine = Arc::new(Engine::new(0));
    engine.configure(&ConsoleConfig { profile: Profile::X32, counts: Counts::X32 });
    assert_eq!(engine.profile(), Profile::X32);
    let config = Config {
        identity: Identity { name: "TEST-X32".into(), model: "X32C".into(), firmware: "4.09".into() },
        bind: IpAddr::V4(Ipv4Addr::LOCALHOST),
        port: 0,
        xremote_life: life,
        meter_life: life,
    };
    let handle: Arc<dyn EngineHandle> = Arc::new(engine.clone());
    let server = X32Server::start(handle, &config);
    assert!(server.status().errors.is_empty(), "{:?}", server.status().errors);
    (engine, server)
}

fn start() -> (Arc<Engine>, X32Server) {
    start_with(Duration::from_secs(10))
}

struct Client {
    sock: UdpSocket,
    to: SocketAddr,
}

impl Client {
    fn new(server: &X32Server) -> Self {
        let sock = UdpSocket::bind("127.0.0.1:0").unwrap();
        sock.set_read_timeout(Some(REPLY_WAIT)).unwrap();
        Self { sock, to: server.status().osc.unwrap() }
    }

    fn send(&self, addr: &str, args: Vec<Arg>) {
        self.sock.send_to(&osc::encode(&Message::new(addr, args)), self.to).unwrap();
    }

    /// Sends and waits until the server has handled it (it answers in order),
    /// so that the engine can be checked.
    fn set(&self, addr: &str, args: Vec<Arg>) {
        self.send(addr, args);
        self.send("/status", vec![]);
        while self.recv().expect("the server answers").addr != "/status" {}
    }

    /// Sends raw bytes (the document's hex dumps).
    fn send_raw(&self, bytes: &[u8]) {
        self.sock.send_to(bytes, self.to).unwrap();
    }

    fn recv(&self) -> Option<Message> {
        let mut buf = [0u8; 65536];
        let (n, _) = self.sock.recv_from(&mut buf).ok()?;
        osc::decode(&buf[..n])
    }

    fn quiet(&self, wait: Duration) -> Option<Message> {
        self.sock.set_read_timeout(Some(wait)).unwrap();
        let m = self.recv();
        self.sock.set_read_timeout(Some(REPLY_WAIT)).unwrap();
        m
    }

    fn get(&self, addr: &str) -> Message {
        self.send(addr, vec![]);
        self.recv().unwrap_or_else(|| panic!("no reply for {addr}"))
    }

    fn get_f(&self, addr: &str) -> f32 {
        match self.get(addr).args[..] {
            [Arg::Float(f)] => f,
            ref a => panic!("{addr}: {a:?}"),
        }
    }

    fn get_i(&self, addr: &str) -> i32 {
        match self.get(addr).args[..] {
            [Arg::Int(i)] => i,
            ref a => panic!("{addr}: {a:?}"),
        }
    }

    /// The `/node` reply: "node~~~~,s~~<text>" (its address has no `/`, so
    /// it is read here by hand).
    fn node(&self, path: &str) -> String {
        self.send("/node", vec![Arg::Str(path.into())]);
        let mut buf = [0u8; 65536];
        let (n, _) = self.sock.recv_from(&mut buf).unwrap_or_else(|_| panic!("no node for {path}"));
        assert_eq!(&buf[..12], b"node\0\0\0\0,s\0\0", "{path}");
        let text = &buf[12..n];
        let end = text.iter().position(|&c| c == 0).expect("a null-terminated string");
        assert_eq!(n, 12 + (end + 4) / 4 * 4, "padded to 4 bytes");
        String::from_utf8(text[..end].to_vec()).unwrap()
    }

    fn set_text(&self, text: &str) {
        self.send("/", vec![Arg::Str(text.into())]);
        let echo = self.recv().expect("the console echoes a / command");
        assert_eq!((echo.addr.as_str(), &echo.args[..]), ("/", &[Arg::Str(text.into())][..]));
    }
}

fn s(t: &str) -> Arg {
    Arg::Str(t.into())
}

#[test]
fn info_xinfo_and_status() {
    let (_e, server) = start();
    let c = Client::new(&server);
    // "/info~~~,~~~" (an empty type tag string) and the bare address both work.
    c.send_raw(b"/info\0\0\0,\0\0\0");
    let info = c.recv().unwrap();
    assert_eq!((info.addr.as_str(), info.args), ("/info", vec![s("V2.07"), s("osc-server"), s("X32C"), s("4.09")]));
    assert_eq!(c.get("/xinfo").args, vec![s("127.0.0.1"), s("TEST-X32"), s("X32C"), s("4.09")]);
    assert_eq!(c.get("/status").args, vec![s("active"), s("127.0.0.1"), s("TEST-X32")]);
}

#[test]
fn faders_mutes_pans_and_sends_on_the_consoles_steps() {
    let (e, server) = start();
    let c = Client::new(&server);
    let ch = |i: usize| e.channel_at(i).unwrap();

    // The document's +3 dB: "/ch/01/mix/fader~~~~,f~~[0.8250]", as hex.
    let hex = "2f63682f30312f6d69782f6661646572000000002c6600003f5334cd";
    let bytes: Vec<u8> = (0..hex.len()).step_by(2).map(|i| u8::from_str_radix(&hex[i..i + 2], 16).unwrap()).collect();
    c.send_raw(&bytes);
    assert_eq!(c.get_f("/ch/01/mix/fader"), 844.0 / 1023.0, "on one of 1024 steps");
    assert!((ch(0).params.fader_db.load() - 3.0).abs() < 0.03);
    // A fader set to 0 dB answers step 767, as an X32 does (0.7497556).
    e.controls.dcas[0].fader_db.store(0.0);
    assert_eq!(c.get_f("/dca/1/fader"), 767.0 / 1023.0);

    // Mute is inverted: mix/on 1 passes audio.
    assert_eq!(c.get_i("/ch/01/mix/on"), 1);
    c.set("/ch/01/mix/on", vec![Arg::Int(0)]);
    assert_eq!(c.get_i("/ch/01/mix/on"), 0);
    assert!(ch(0).params.mute.load(Relaxed));
    c.set("/ch/01/mix/on", vec![s("ON")]);
    assert!(!ch(0).params.mute.load(Relaxed));

    // Half right: "/ch/02/mix/pan~~,f~~[0.7500]".
    c.set("/ch/02/mix/pan", vec![Arg::Float(0.75)]);
    assert_eq!(ch(1).params.pan.load(), 50.0);
    assert_eq!(c.get_f("/ch/02/mix/pan"), 0.75);

    // Sends: 161 steps (0.5 is -10 dB); LR and M/C are mains 1 and 2.
    c.set("/ch/01/mix/03/level", vec![Arg::Float(0.5)]);
    c.set("/ch/01/mix/03/on", vec![Arg::Int(1)]);
    let first = ch(0);
    let send = first.sends.find(2).unwrap();
    assert_eq!((send.level_db.load(), send.enabled.load(Relaxed)), (-10.0, true));
    c.set("/ch/01/mix/mlevel", vec![Arg::Float(0.3)]);
    assert_eq!(c.get_f("/ch/01/mix/mlevel"), 48.0 / 160.0);
    c.set("/ch/01/mix/mono", vec![Arg::Int(1)]);
    c.set("/ch/01/mix/st", vec![Arg::Int(0)]);
    assert!(ch(0).mains.find(1).unwrap().on.load(Relaxed) && !ch(0).mains.find(0).unwrap().on.load(Relaxed));

    // Every strip kind reaches its engine strip.
    for (addr, kind, index) in [
        ("/auxin/02/mix/fader", StripKind::Aux, 1),
        ("/fxrtn/01/mix/fader", StripKind::Aux, 8),
        ("/bus/03/mix/fader", StripKind::Bus, 2),
        ("/mtx/02/mix/fader", StripKind::Matrix, 1),
        ("/main/st/mix/fader", StripKind::Main, 0),
        ("/main/m/mix/fader", StripKind::Main, 1),
    ] {
        c.set(addr, vec![Arg::Float(0.5)]);
        let strip = e.strip_at(kind, index).unwrap();
        assert!((strip.params.fader_db.load() + 10.0).abs() < 0.05, "{addr}");
    }
    c.set("/bus/03/mix/02/level", vec![Arg::Float(0.75)]);
    assert!((e.strip_at(StripKind::Bus, 2).unwrap().matrices.find(1).unwrap().level_db.load()).abs() < 0.2, "bus to matrix 2");
    c.set("/dca/2/on", vec![Arg::Int(0)]);
    assert!(e.controls.dcas[1].mute.load(Relaxed));

    // Names, colours (X32 0-15 are palette 1-16), DCA and mute group bitmaps.
    c.set("/ch/01/config/name", vec![s("Kick")]);
    assert_eq!((ch(0).name(), c.get("/ch/01/config/name").args), ("Kick".into(), vec![s("Kick")]));
    c.set("/ch/05/config/color", vec![s("BL")]);
    assert_eq!((ch(4).params.colour.load(Relaxed), c.get_i("/ch/05/config/color")), (5, 4));
    c.set("/ch/05/grp/dca", vec![Arg::Int(5)]);
    assert!(ch(4).params.dca_mask.contains(0) && ch(4).params.dca_mask.contains(2) && !ch(4).params.dca_mask.contains(1));
    c.set("/ch/05/grp/mute", vec![Arg::Int(0b100000)]);
    assert!(ch(4).params.mute_group_mask.contains(5));
    c.set("/config/mute/2", vec![Arg::Int(1)]);
    assert!(e.controls.mute_groups.contains(1));
    c.set("/dca/3/config/name", vec![s("Drums")]);
    assert_eq!(e.dca_name(2), "Drums");
}

#[test]
fn enums_by_name_or_number_and_the_x32_models() {
    let (e, server) = start();
    let c = Client::new(&server);
    let p = &e.channel_at(0).unwrap().params;

    // "/ch/01/gate/mode~~~~,s~~GATE~~~~" and ",i~~[3]" are the same.
    c.set("/ch/01/gate/thr", vec![Arg::Float(0.5)]);
    c.set("/ch/01/gate/mode", vec![s("EXP3")]);
    assert_eq!(p.gate().model_spec().unwrap().token, "X32EXP3");
    assert_eq!(p.gate().param("thr").unwrap().load(), -40.0, "a mode keeps the gate's settings");
    c.set("/ch/01/gate/mode", vec![Arg::Int(3)]);
    assert_eq!((p.gate().model_spec().unwrap().token, c.get_i("/ch/01/gate/mode")), ("X32GATE", 3));
    c.set("/ch/01/gate/range", vec![Arg::Float(1.0)]);
    assert_eq!(p.gate().param("range").unwrap().load(), 60.0);

    c.set("/ch/01/dyn/mode", vec![s("EXP")]);
    assert_eq!(p.dynamics().model_spec().unwrap().token, "X32EXP");
    c.set("/ch/01/dyn/ratio", vec![s("3.0")]);
    assert_eq!(p.dynamics().param("ratio").unwrap().load(), 5.0);
    c.set("/ch/01/dyn/knee", vec![Arg::Float(0.2)]);
    assert_eq!((p.dynamics().param("knee").unwrap().load(), c.get_f("/ch/01/dyn/knee")), (1.0, 0.2));
    c.set("/ch/01/dyn/mix", vec![Arg::Float(0.5)]);
    assert_eq!(p.dynamics().mix.load(), 50.0);
    c.set("/ch/01/dyn/det", vec![Arg::Int(1)]);
    assert_eq!(c.get_i("/ch/01/dyn/det"), 1);
    // keysrc takes only an int.
    c.set("/ch/01/dyn/keysrc", vec![s("5")]);
    assert_eq!(c.get_i("/ch/01/dyn/keysrc"), 0);

    // "/ch/01/eq/1 ,ifff [2] [0.2650] [0.5000] [0.4648]": a node set.
    c.set("/ch/01/eq/1", vec![Arg::Int(2), Arg::Float(0.265), Arg::Float(0.5), Arg::Float(0.4648)]);
    let eq = p.eq();
    assert_eq!(eq.param("1t").unwrap().load(), 2.0);
    assert!((eq.param("1f").unwrap().load() - 124.7).abs() < 0.1);
    assert_eq!(eq.param("1g").unwrap().load(), 0.0);
    assert!((eq.param("1q").unwrap().load() - 1.96).abs() < 0.01);
    // The same four as single commands, and the console's float for Q 2.0.
    assert_eq!(c.get_i("/ch/01/eq/1/type"), 2);
    assert_eq!(c.get_f("/ch/01/eq/1/f"), 53.0 / 200.0);
    assert_eq!(c.get_f("/ch/01/eq/1/q"), 33.0 / 71.0);
    // A bus has six bands.
    c.set("/bus/01/eq/6/g", vec![Arg::Float(1.0)]);
    assert_eq!(e.strip_at(StripKind::Bus, 0).unwrap().params.eq().param("6g").unwrap().load(), 15.0);

    // The low cut: the X32's slopes are 12, 18 and 24.
    c.set("/ch/01/preamp/hpslope", vec![s("24")]);
    assert_eq!(p.filter().low_cut_slope.load(Relaxed), 3);
    c.set("/ch/01/preamp/hpf", vec![Arg::Float(1.0)]);
    assert!((p.filter().low_cut_freq.load() - 400.0).abs() < 0.01);
    c.set("/ch/01/preamp/trim", vec![Arg::Float(0.75)]);
    assert_eq!(p.input.trim_db.load(), 9.0);
    // Delay in ms (0.3 to 500 in 0.1 ms steps).
    c.set("/ch/01/delay/time", vec![Arg::Float(1.0)]);
    assert!((c.get_f("/ch/01/delay/time") - 1.0).abs() < 1e-6);
    assert!(c.node("ch/01/delay").ends_with("500.0\n"));
}

#[test]
fn node_text_and_sets_from_text() {
    let (e, server) = start();
    let c = Client::new(&server);
    let ch = |i: usize| e.channel_at(i).unwrap();

    // The document's examples: "/~~~,s~~/ch/01/mix/fader 3", 10, 0, -5, -90, -20.5.
    for (text, db) in [("3", 3.0), ("10", 10.0), ("0", 0.0), ("-5", -5.0), ("-20.5", -20.5)] {
        c.set_text(&format!("/ch/01/mix/fader {text}"));
        assert!((ch(0).params.fader_db.load() - db).abs() < 0.03, "{text}");
    }
    c.set_text("/ch/01/mix/fader -90");
    assert_eq!(c.get_f("/ch/01/mix/fader"), 0.0, "-90 is the bottom");
    c.set_text("/ch/02/mix/pan 50");
    assert_eq!(ch(1).params.pan.load(), 50.0);

    // A node's values in order; fewer than all set the first ones.
    c.set_text("/ch/03/mix OFF -10 OFF -50");
    let p = &ch(2).params;
    assert!(p.mute.load(Relaxed) && !ch(2).mains.find(0).unwrap().on.load(Relaxed));
    // -10 dB is between two of the 1024 steps.
    assert!((p.fader_db.load() + 10.0).abs() < 0.03 && p.pan.load() == -50.0);
    c.set_text("ch/03/mix ON -20.5 ON +0 OFF -oo");
    assert_eq!(c.node("ch/03/mix"), "/ch/03/mix ON -20.5 ON +0 OFF   -oo\n");
    c.set_text("/ch/03/config \"Lead Vox\" 12 RD 7");
    assert_eq!(c.node("/ch/03/config"), "/ch/03/config \"Lead Vox\" 12 RD 7\n");
    assert_eq!(ch(2).name(), "Lead Vox");

    // Lines as an X32 writes them (fw 4.09, its factory values where Sidecar's
    // engine starts the same).
    c.set_text("/ch/01/gate OFF GATE -80.0 60.0 10 50.2 258 0");
    assert_eq!(c.node("ch/01/gate"), "/ch/01/gate OFF GATE -80.0 60.0 10 50.2  258 0\n");
    c.set_text("/ch/01/dyn OFF COMP PEAK LOG 0.0 3.0 1 0.00 10 10.0 151 POST 0 100 OFF");
    assert_eq!(c.node("ch/01/dyn"), "/ch/01/dyn OFF COMP PEAK LOG 0.0 3.0 1 0.00 10 10.0  151 POST 0 100 OFF\n");
    assert_eq!(c.node("ch/01/gate/filter"), "/ch/01/gate/filter OFF 3.0 990.9\n");
    c.set_text("/ch/01/eq/1 PEQ 124.7 +0.00 2.0");
    assert_eq!(c.node("ch/01/eq/1"), "/ch/01/eq/1 PEQ 124.7 +0.00 2.0\n");
    c.set_text("/ch/01/eq/3 PEQ 1k97 -4.25 2.0");
    assert_eq!(c.node("ch/01/eq/3"), "/ch/01/eq/3 PEQ 1k97 -4.25 2.0\n");
    c.set_text("/ch/01/preamp +0.0 OFF OFF 24 20");
    assert_eq!(c.node("ch/01/preamp"), "/ch/01/preamp +0.0 OFF OFF 24  20\n");
    c.set_text("/ch/01/delay OFF 0.3");
    assert_eq!(c.node("ch/01/delay"), "/ch/01/delay OFF   0.3\n");
    assert_eq!(c.node("ch/01/insert"), "/ch/01/insert OFF POST OFF\n");
    c.set_text("/ch/01/mix/01 ON -oo +0 EQ-> 0");
    assert_eq!(c.node("ch/01/mix/01"), "/ch/01/mix/01 ON   -oo +0 EQ-> 0\n");
    c.set_text("/ch/01/mix/02 ON -oo");
    assert_eq!(c.node("ch/01/mix/02"), "/ch/01/mix/02 ON   -oo\n");
    assert_eq!(c.node("ch/01/grp"), "/ch/01/grp %00000000 %000000\n");
    assert_eq!(c.node("ch/01/automix"), "/ch/01/automix OFF  +0.0\n");
    // As the real X32 prints them: a bus lists its key source, a matrix doesn't.
    c.set_text("/bus/01/dyn OFF COMP RMS LOG 0.0 3.0 1 0.00 10 10.0 151 POST 0 100 OFF");
    assert_eq!(c.node("bus/01/dyn"), "/bus/01/dyn OFF COMP RMS LOG 0.0 3.0 1 0.00 10 10.0  151 POST 0 100 OFF\n");
    c.set_text("/mtx/01/dyn OFF COMP RMS LOG 0.0 3.0 1 0.00 10 10.0 151 POST 100 OFF");
    assert_eq!(c.node("mtx/01/dyn"), "/mtx/01/dyn OFF COMP RMS LOG 0.0 3.0 1 0.00 10 10.0  151 POST 100 OFF\n");
    c.set_text("/bus/01/mix/01 ON -oo +0 POST 0");
    assert_eq!(c.node("bus/01/mix/01"), "/bus/01/mix/01 ON   -oo +0 POST 0\n");
    c.set_text("/main/st/mix ON -oo +0");
    assert_eq!(c.node("main/st/mix"), "/main/st/mix ON   -oo +0\n");
    c.set_text("/dca/1 ON 0");
    assert_eq!(c.node("dca/1"), "/dca/1 ON   0.0\n");
    c.set_text("/dca/1/config \"DCA 1\" 70 WH");
    assert_eq!(c.node("dca/1/config"), "/dca/1/config \"DCA 1\" 70 WH\n");
    assert_eq!(e.controls.dcas[0].colour.load(Relaxed), 8);
    assert_eq!(c.node("config/fxlink"), "/config/fxlink ON ON ON ON\n");

    // A leaf has a line too; a node of nodes answers its first; a get of a
    // node answers its first value.
    assert_eq!(c.node("ch/01/mix/fader"), "/ch/01/mix/fader   -oo\n");
    assert_eq!(c.node("ch/03"), "/ch/03/config \"Lead Vox\" 12 RD 7\n");
    let m = c.get("/ch/03/mix");
    assert_eq!((m.addr.as_str(), &m.args[..]), ("/ch/03/mix/on", &[Arg::Int(1)][..]));

    // What doesn't exist gets no reply.
    c.set("/node", vec![s("ch/99/mix")]);
    assert!(c.quiet(Duration::from_millis(200)).is_none());
}

#[test]
fn the_usb_recorders_trim_is_the_engines() {
    let (e, server) = start();
    let c = Client::new(&server);
    // -6..+24 dB in 0.5 dB steps; 0 dB at first.
    assert!((c.get_f("/config/tape/gainL") - 0.2).abs() < 1e-6);
    c.set("/config/tape/gainL", vec![Arg::Float(0.4)]);
    assert_eq!(e.usb().rec_trim(0), 6.0, "the recorder's left side");
    assert_eq!(e.usb().rec_trim(1), 0.0);
    c.set_text("/config/tape/gainR -3.5");
    assert_eq!(e.usb().rec_trim(1), -3.5);
    // Set around the server (the screen, a saved setting): read back from the engine.
    e.usb().set_rec_trim(0, 12.0);
    assert!((c.get_f("/config/tape/gainL") - 0.6).abs() < 1e-6);
    assert_eq!(c.node("config/tape"), "/config/tape +12.0 -3.5 ON\n");
}

#[test]
fn automix_on_channels_1_to_8_is_the_engines() {
    let (e, server) = start();
    let c = Client::new(&server);
    let ch = |n: usize| e.channel_at(n).unwrap();
    // The groups' enables.
    assert_eq!(c.get_i("/config/amixenable/X"), 1);
    c.set("/config/amixenable/Y", vec![s("OFF")]);
    assert!(!e.controls.automix_enable[1].load(Relaxed));
    assert!(e.controls.automix_enable[0].load(Relaxed));
    // A channel's group is the engine's INS 2 in AUTO X / AUTO Y; its weight the insert's.
    c.set("/ch/03/automix/group", vec![s("Y")]);
    assert_eq!(ch(2).automix_group(), Some(1));
    c.set_text("/ch/03/automix/weight 4.5");
    assert_eq!(ch(2).params.post_insert().weight.load(), 4.5);
    c.set("/ch/03/automix/group", vec![s("OFF")]);
    assert_eq!(ch(2).automix_group(), None);
    // Set around the server: read back from the engine.
    let ch8 = ch(7);
    let ins = ch8.params.post_insert();
    ins.mode.store(1, Relaxed);
    ins.on.store(true, Relaxed);
    assert_eq!(c.node("ch/08/automix"), "/ch/08/automix X  +0.0\n");
    // Channel 9 on: kept, not the engine's.
    c.set("/ch/09/automix/group", vec![s("X")]);
    assert_eq!(c.get_i("/ch/09/automix/group"), 1);
    assert_eq!(ch(8).automix_group(), None);
}

#[test]
fn values_without_an_engine_equivalent_answer_back() {
    let (e, server) = start();
    let c = Client::new(&server);
    let p = &e.channel_at(0).unwrap().params;

    // The insert's FX slot is the engine's; its side and the AUX loops are kept.
    c.set("/ch/01/insert/sel", vec![s("FX3R")]);
    assert_eq!((p.pre_insert().fx.load(Relaxed), c.get_i("/ch/01/insert/sel")), (2, 6));
    c.set("/ch/01/insert/sel", vec![s("AUX2")]);
    assert_eq!((p.pre_insert().fx.load(Relaxed), c.get_i("/ch/01/insert/sel")), (-1, 18));
    // The interface picking slot 5 shows as FX5L.
    p.pre_insert().fx.store(4, Relaxed);
    assert_eq!(c.get_i("/ch/01/insert/sel"), 9);

    for (addr, value, back) in [
        ("/ch/01/insert/pos", s("PRE"), Arg::Int(0)),
        ("/ch/01/dyn/pos", Arg::Int(0), Arg::Int(0)),
        ("/ch/01/mix/01/type", s("PRE"), Arg::Int(3)),
        ("/ch/01/config/icon", Arg::Int(42), Arg::Int(42)),
        ("/ch/01/config/source", Arg::Int(33), Arg::Int(33)),
        ("/config/chlink/1-2", s("ON"), Arg::Int(1)),
        ("/ch/01/gate/filter/f", Arg::Float(0.5), Arg::Float(0.5)),
    ] {
        c.set(addr, vec![value]);
        assert_eq!(c.get(addr).args, vec![back], "{addr}");
    }
    // The X32's factory values until set.
    assert_eq!(c.get_i("/ch/07/config/source"), 7);
    assert_eq!(c.get_i("/auxin/07/config/source"), 39);
    assert_eq!(c.get_i("/dca/4/config/icon"), 70);
    assert_eq!(c.get_i("/ch/02/mix/01/type"), 2, "EQ->");
}

#[test]
fn xremote_pushes_changes_to_up_to_four_clients() {
    let (e, server) = start_with(Duration::from_millis(1500));
    let a = Client::new(&server);
    let b = Client::new(&server);
    a.send("/xremote", vec![]);
    b.send("/xremote", vec![]);
    let me = |c: &Client| c.sock.local_addr().unwrap();
    // The server takes each request in its own time (slower under load).
    let settled = |want: &dyn Fn(&[SocketAddr]) -> bool| {
        let deadline = Instant::now() + REPLY_WAIT;
        while !want(&server.status().xremote) && Instant::now() < deadline {
            std::thread::sleep(Duration::from_millis(5));
        }
        server.status().xremote
    };
    assert_eq!(settled(&|s| s.len() == 2).len(), 2);

    // A client's change reaches the others, not itself, on the console's step
    // (0.5 is step 511).
    b.send("/ch/01/mix/fader", vec![Arg::Float(0.5)]);
    let m = a.recv().expect("pushed");
    assert_eq!((m.addr.as_str(), &m.args[..]), ("/ch/01/mix/fader", &[Arg::Float(511.0 / 1023.0)][..]));
    assert!(b.quiet(Duration::from_millis(300)).is_none(), "no echo to the sender");

    // A change from elsewhere (the interface) is found and pushed to both.
    e.channel_at(3).unwrap().params.mute.store(true, Relaxed);
    for c in [&a, &b] {
        let m = c.recv().expect("pushed");
        assert_eq!((m.addr.as_str(), &m.args[..]), ("/ch/04/mix/on", &[Arg::Int(0)][..]));
    }
    e.channel_at(1).unwrap().set_name("Snare");
    for c in [&a, &b] {
        assert_eq!(c.recv().unwrap().args, vec![s("Snare")]);
    }

    // At most four: a fifth takes the place of the one closest to running out.
    let more: Vec<Client> = (0..3).map(|_| Client::new(&server)).collect();
    for c in &more {
        c.send("/xremote", vec![]);
        std::thread::sleep(Duration::from_millis(20));
    }
    let last = me(&more[2]);
    let subs = settled(&|s| s.contains(&last));
    assert_eq!(subs.len(), 4);
    assert!(!subs.contains(&me(&a)), "the oldest made way");

    // Without a renewal it ends.
    std::thread::sleep(Duration::from_millis(1800));
    assert!(server.status().xremote.is_empty());
    e.channel_at(3).unwrap().params.mute.store(false, Relaxed);
    assert!(b.quiet(Duration::from_millis(300)).is_none());
}

#[test]
fn meters() {
    let (_e, server) = start_with(Duration::from_millis(400));
    // "/meters~,si~/meters/6~~~16": channel 17's four strip meters.
    let c = Client::new(&server);
    c.send_raw(b"/meters\0,si\0/meters/6\0\0\0\0\0\0\x10");
    let m = c.recv().expect("meters");
    assert_eq!(m.addr, "/meters/6");
    let [Arg::Blob(b)] = &m.args[..] else { panic!("{m:?}") };
    assert_eq!(b.len(), 4 + 4 * 4);
    assert_eq!(i32::from_le_bytes(b[..4].try_into().unwrap()), 4, "the count is little-endian");
    // No gain reduction is a gain of 1.
    assert_eq!(f32::from_le_bytes(b[8..12].try_into().unwrap()), 1.0);
    // They keep coming (every 50 ms), then stop without a renewal.
    assert!(c.recv().is_some());
    std::thread::sleep(Duration::from_millis(600));
    while c.quiet(Duration::from_millis(10)).is_some() {}
    assert!(c.quiet(Duration::from_millis(200)).is_none());

    for (name, n) in [("/meters/0", 70), ("meters/1", 96), ("/meters/2", 49), ("/meters/13", 48)] {
        let c = Client::new(&server);
        c.send("/meters", vec![s(name), Arg::Int(0), Arg::Int(0), Arg::Int(1)]);
        let m = c.recv().unwrap_or_else(|| panic!("{name}"));
        let [Arg::Blob(b)] = &m.args[..] else { panic!("{m:?}") };
        assert_eq!(
            (m.addr.as_str(), i32::from_le_bytes(b[..4].try_into().unwrap())),
            (format!("/{}", name.trim_start_matches('/')).as_str(), n)
        );
        assert_eq!(b.len(), 4 + 4 * n as usize);
        c.send("/unsubscribe", vec![]);
    }
    // A time factor of 10: every 500 ms.
    let c = Client::new(&server);
    c.send("/meters", vec![s("/meters/6"), Arg::Int(70), Arg::Int(10)]);
    assert!(c.recv().is_some());
    assert!(c.quiet(Duration::from_millis(300)).is_none());
    // Requests not served get nothing.
    let c = Client::new(&server);
    c.send("/meters", vec![s("/meters/3")]);
    assert!(c.quiet(Duration::from_millis(200)).is_none());
}

#[test]
fn bad_requests_are_ignored() {
    let (e, server) = start();
    let c = Client::new(&server);
    for (addr, args) in [
        ("/ch/33/mix/fader", vec![]),
        ("/ch/1/mix/fader", vec![]),
        ("/ch/01/mix/02/pan", vec![]),
        ("/fxrtn/01/preamp/trim", vec![]),
        ("/ch/01/mix/fader", vec![Arg::Int(1)]),
        ("/ch/01/gate/mode", vec![Arg::Int(9)]),
        ("/ch/01/config", vec![s("x"), Arg::Int(1), Arg::Int(3), Arg::Int(1)]),
        ("/node", vec![]),
        ("/", vec![s("/ch/99/mix ON")]),
    ] {
        c.send(addr, args);
        assert!(c.quiet(Duration::from_millis(100)).is_none(), "{addr}");
    }
    let p = &e.channel_at(0).unwrap().params;
    assert_eq!(p.gate().model_spec().unwrap().token, "X32GATE");
    assert_eq!(e.channel_at(0).unwrap().name(), "");
    // Garbage doesn't stop the server.
    c.send_raw(b"not osc");
    c.send_raw(b"/ch/01/mix/fader\0\0\0\0,f\0\0\x3f");
    assert_eq!(c.get("/info").addr, "/info");
}

#[test]
fn send_types_and_positions_reach_the_audio() {
    let (engine, server) = start();
    let c = Client::new(&server);
    let ch = engine.strip_at(StripKind::Channel, 0).unwrap();
    let send = |k: usize| ch.sends.get_or_create(k).unwrap();
    // The factory type is EQ->: with GEDI (the compressor POST the EQ) the tap
    // after the EQ, the second slot's (3).
    assert_eq!(c.get_i("/ch/01/mix/01/type"), 2, "EQ->, as an X32 starts");
    assert_eq!(send(0).tap.load(Relaxed), 3);
    c.set("/ch/01/mix/01/type", vec![Arg::Int(2)]);
    assert_eq!((send(0).tap.load(Relaxed), send(1).tap.load(Relaxed)), (3, 3), "both sends of the pair");
    assert_eq!(c.get_i("/ch/01/mix/01/type"), 2);
    c.set("/ch/01/mix/01/type", vec![Arg::Int(0)]);
    assert_eq!(send(0).tap.load(Relaxed), 1, "IN/LC: after the low cut");
    c.set("/ch/01/mix/03/type", vec![Arg::Int(1)]);
    assert_eq!(send(2).tap.load(Relaxed), 2, "<-EQ: after the gate");
    c.set("/ch/01/mix/05/type", vec![Arg::Int(4)]);
    assert_eq!((send(4).mode.load(Relaxed), send(4).tap.load(Relaxed)), (1, -1), "POST");
    // The compressor PRE the EQ (GDEI): <-EQ follows to after the compressor.
    c.set("/ch/01/dyn/pos", vec![Arg::Int(0)]);
    assert_eq!(ch.params.process_order.load(Relaxed), 1);
    assert_eq!(c.get_i("/ch/01/dyn/pos"), 0);
    assert_eq!(send(2).tap.load(Relaxed), 3, "<-EQ is now after the second slot");
    assert_eq!(c.get_i("/ch/01/mix/03/type"), 1);
    // The insert PRE as well (GIDE).
    c.set("/ch/01/insert/pos", vec![Arg::Int(0)]);
    assert_eq!(ch.params.process_order.load(Relaxed), 3);
    assert_eq!(c.get_i("/ch/01/insert/pos"), 0);
}

#[test]
fn linked_pairs_share_what_the_link_config_says() {
    let (engine, server) = start();
    let c = Client::new(&server);
    let ch = |i: usize| engine.strip_at(StripKind::Channel, i).unwrap();
    // Unlinked: a set stays on its channel.
    c.set("/ch/01/mix/fader", vec![Arg::Float(0.75)]);
    assert!(ch(1).params.fader_db.load() < -100.0);
    // Linked 1-2: the fader, the EQ and the dynamics follow; the pan doesn't.
    c.set("/config/chlink/1-2", vec![Arg::Int(1)]);
    c.set("/ch/02/mix/fader", vec![Arg::Float(0.5)]);
    assert_eq!(ch(0).params.fader_db.load(), ch(1).params.fader_db.load());
    assert!((ch(0).params.fader_db.load() + 10.0).abs() < 0.05, "-10 dB, on the fader's step");
    c.set("/ch/01/eq/2/g", vec![Arg::Float(0.75)]);
    assert_eq!(ch(1).params.eq().param("2g").unwrap().load(), 7.5);
    c.set("/ch/01/dyn/on", vec![Arg::Int(1)]);
    assert!(ch(1).params.dynamics().on.load(Relaxed));
    c.set("/ch/01/mix/pan", vec![Arg::Float(0.0)]);
    assert_eq!((ch(0).params.pan.load(), ch(1).params.pan.load()), (-100.0, 0.0));
    // linkcfg: without EQ sharing, the EQ stays on its channel.
    c.set("/config/linkcfg/eq", vec![Arg::Int(0)]);
    c.set("/ch/02/eq/2/g", vec![Arg::Float(0.5)]);
    assert_eq!((ch(0).params.eq().param("2g").unwrap().load(), ch(1).params.eq().param("2g").unwrap().load()), (7.5, 0.0));
    // Channels 3-4 aren't linked.
    c.set("/ch/03/mix/fader", vec![Arg::Float(0.75)]);
    assert!(ch(3).params.fader_db.load() < -100.0);
}

#[test]
fn linked_pairs_follow_changes_made_around_the_server() {
    let (engine, server) = start();
    let c = Client::new(&server);
    let ch = |i: usize| engine.strip_at(StripKind::Channel, i).unwrap();
    let mut links = livedaw_x32::LinkFollower::default();
    ch(2).params.fader_db.store(-10.0);
    server.shared().console().follow_links(&mut links);
    assert!(ch(3).params.fader_db.load() < -100.0, "3-4 not linked");
    // Linking 3-4: channel 4 takes channel 3's values.
    c.set("/config/chlink/3-4", vec![Arg::Int(1)]);
    server.shared().console().follow_links(&mut links);
    assert!((ch(3).params.fader_db.load() + 10.0).abs() < 0.05);
    // Then a change on either side goes to the other; the pan stays its own.
    ch(3).params.fader_db.store(-20.0);
    ch(3).params.pan.store(50.0);
    server.shared().console().follow_links(&mut links);
    assert!((ch(2).params.fader_db.load() + 20.0).abs() < 0.05);
    assert_ne!(ch(2).params.pan.load(), 50.0);
    ch(2).params.fader_db.store(-30.0);
    server.shared().console().follow_links(&mut links);
    assert!((ch(3).params.fader_db.load() + 30.0).abs() < 0.05);
}

#[test]
fn the_fx_rack_answers_its_models_and_parameters() {
    let (engine, server) = start();
    let c = Client::new(&server);
    let model = |slot: usize| {
        let fx = engine.fx_models();
        fx[engine.controls.fx[slot].model_index_in(fx)].token
    };
    // The factory rack: FX 1-4 VRM, HALL, DLY, CRS on buses 13-16, FX 5-8 the GEQs.
    assert_eq!(c.node("fx/1").trim_end(), "/fx/1 VRM");
    assert_eq!(c.node("fx/5").trim_end(), "/fx/5 GEQ2");
    assert_eq!(c.get_i("/fx/2/type"), 0);
    assert_eq!(c.get_i("/fx/8/type"), 1, "FX 5-8 count their own models");
    // A type by number or name selects the model, on its defaults.
    c.set("/fx/1/type", vec![Arg::Int(0)]);
    assert_eq!(model(0), "X32HALL");
    c.set("/fx/5/type", vec![s("LIM")]);
    assert_eq!(model(4), "X32LIM");
    c.set("/fx/5/type", vec![s("HALL")]);
    assert_eq!(model(4), "X32LIM", "a reverb isn't an insert model: FX 5 keeps its own");
    // Parameters take the model's ranges: HALL's decay is logf 0.2..5 s.
    c.set("/fx/1/par/02", vec![Arg::Float(1.0)]);
    assert!((engine.controls.fx[0].values[1].load() - 5.0).abs() < 1e-3);
    c.set_text("/fx/1/par 50 2.50 60");
    assert_eq!(engine.controls.fx[0].values[0].load(), 50.0);
    assert!(c.node("fx/1/par").starts_with("/fx/1/par 50 2.50 60 "));
    // Beyond the model's parameters: 0.
    assert_eq!(c.get_f("/fx/1/par/40"), 0.0);
    // SOURCE: buses 13-16 feed FX 1-4; INS makes one an insert, M/C feeds it from the mono main.
    assert_eq!(c.node("fx/2/source").trim_end(), "/fx/2/source MIX14 MIX14");
    assert!(engine.controls.fx[1].is_send());
    c.set_text("/fx/2/source/l INS");
    assert!(!engine.controls.fx[1].is_send());
    assert_eq!(c.node("fx/2/source").trim_end(), "/fx/2/source INS INS");
    c.set("/fx/2/source/r", vec![Arg::Int(17)]);
    assert_eq!(c.node("fx/2/source").trim_end(), "/fx/2/source M/C M/C", "L follows a send's first side");
    c.set_text("/fx/2/source/l MIX3");
    assert_eq!(c.node("fx/2/source").trim_end(), "/fx/2/source MIX3 M/C");
}

#[test]
fn the_routing_blocks_patch_the_channels_and_the_head_amps_are_the_sources() {
    let (engine, server) = start();
    let c = Client::new(&server);
    let input = |kind: StripKind, i: usize| engine.strips(kind)[i].params.input_left.load(Relaxed);
    // Sidecar's factory: inputs 1-32 from the card, the computer's interface.
    use livedaw_engine::profile::x32_ports::CARD;
    assert_eq!(CARD, livedaw_engine::sources::INTERFACE_SOURCE_BASE);
    assert_eq!(c.node("config/routing/IN").trim_end(), "/config/routing/IN CARD1-8 CARD9-16 CARD17-24 CARD25-32 AUX1-4");
    assert_eq!((input(StripKind::Channel, 0), input(StripKind::Channel, 16)), (CARD, CARD + 16));
    assert_eq!(c.get_i("/ch/17/config/source"), 17);
    // Aux in 1-6 the aux inputs, 7-8 the USB player.
    assert_eq!(input(StripKind::Aux, 0), 160);
    assert_eq!(input(StripKind::Aux, 6), livedaw_engine::USB_PLAYER_SOURCE_BASE);
    assert_eq!(c.get_i("/auxin/01/config/source"), 33);
    // A block moved: the channels keep their source, now from AES50 B 1-8.
    c.set_text("/config/routing/IN/1-8 B1-8");
    assert_eq!(input(StripKind::Channel, 2), 82);
    assert_eq!(c.get_i("/ch/03/config/source"), 3);
    // A channel's source through the blocks; buses and FX returns are signals.
    c.set_text("/config/routing/IN/17-24 A1-8");
    c.set("/ch/05/config/source", vec![Arg::Int(20)]);
    assert_eq!(input(StripKind::Channel, 4), 35, "In 20 is AES50 A 4");
    assert_eq!(input(StripKind::Channel, 16), 32, "channel 17 follows its block");
    c.set("/ch/05/config/source", vec![Arg::Int(49)]);
    assert_eq!(c.get_i("/ch/05/config/source"), 49, "Bus 1");
    // PLAY: the playback blocks (the card) feed the inputs instead.
    c.set_text("/config/routing/routswitch PLAY");
    assert_eq!(input(StripKind::Channel, 0), CARD);
    c.set_text("/config/routing/routswitch REC");
    assert_eq!(input(StripKind::Channel, 0), 80);
    // Head amps: the interface inputs' gain and phantom power.
    c.set_text("/headamp/080 +30.0 ON");
    let src = &engine.sources().params()[80];
    assert!((src.gain_db.load() - 30.0).abs() < 1e-3 && src.phantom.load(Relaxed));
    assert_eq!(c.node("headamp/080").trim_end(), "/headamp/080 +30.0 ON");
    assert_eq!(c.get_i("/-ha/00/index"), 80, "channel 1's head amp");
    assert_eq!(c.get_i("/-ha/04/index"), -1, "a bus has none");
}

#[test]
fn the_outputs_are_the_x32s_signals_through_its_output_blocks() {
    use livedaw_engine::profile::x32_ports::*;
    use livedaw_engine::routing::{strip_source_input, DirectSource};
    let (engine, server) = start();
    let c = Client::new(&server);
    let patch = |port: i32| engine.output_patch().get(port);
    let bus = |k: usize| strip_source_input(StripKind::Bus, k, 0);
    let main = |side: usize| strip_source_input(StripKind::Main, 0, side);
    // A full-size X32's factory: outputs 1-14 MixBus 1-14, 15-16 Main L / R, on the
    // local outputs and AES50 A and B; and on the card's 1-16 (the computer's
    // interface), whose 25-32 carry the local inputs 25-32.
    assert_eq!(c.node("outputs/main/15").trim_end(), "/outputs/main/15 1 POST OFF");
    assert_eq!((patch(LOCAL_OUT), patch(LOCAL_OUT + 13)), (bus(0), bus(13)));
    assert_eq!((patch(LOCAL_OUT + 14), patch(LOCAL_OUT + 15)), (main(0), main(1)));
    assert_eq!((patch(AES50_A + 16), patch(AES50_B + 15)), (bus(0), main(1)));
    assert_eq!((patch(CARD), patch(CARD + 15), patch(CARD + 16), patch(CARD + 31)), (bus(0), main(1), -1, 31));
    let mains = &engine.strips(StripKind::Main)[0].params;
    assert_eq!(mains.output_left.load(Relaxed), -1, "the main plays through the patch");
    // The map's routing gives the engine's factory patch, port for port.
    let ports: Vec<i32> = (0..176).chain(CARD..CARD + 32).collect();
    let factory: Vec<i32> = ports.iter().map(|&p| patch(p)).collect();
    c.set_text("/config/routing/OUT/1-4 OUT1-4");
    assert_eq!(ports.iter().map(|&p| patch(p)).collect::<Vec<_>>(), factory);
    // A signal: matrix 2; a channel's direct out before its fader; OFF.
    c.set_text("/outputs/main/03 21 POST OFF");
    assert_eq!(patch(LOCAL_OUT + 2), strip_source_input(StripKind::Matrix, 1, 0));
    assert_eq!(patch(AES50_A + 2), patch(LOCAL_OUT + 2), "AES50 A 1-8 carry outputs 1-8 too");
    c.set_text("/outputs/main/04 26 PRE OFF");
    let ch1_pre = DirectSource { kind: StripKind::Channel, number: 1, side: 0, post: false }.code();
    assert_eq!(patch(LOCAL_OUT + 3), ch1_pre);
    c.set_text("/outputs/main/04 0");
    assert_eq!(patch(LOCAL_OUT + 3), -1);
    // A block: local outputs 5-8 take inputs 5-8 (AN5-8); the card AES50 B's.
    c.set_text("/config/routing/OUT/5-8 AN5-8");
    assert_eq!(patch(LOCAL_OUT + 4), 4);
    c.set_text("/config/routing/CARD/1-8 B1-8");
    assert_eq!(patch(CARD + 7), AES50_B + 7);
    // Aux out and P16 take their own signals.
    c.set_text("/outputs/aux/02 5 POST OFF");
    c.set_text("/outputs/p16/01 2 POST OFF");
    assert_eq!((patch(AUX_OUT + 1), patch(P16)), (bus(1), main(1)));
    assert_eq!(patch(AES50_A + 32), main(1), "AES50 A 33-40 carry P16 1-8");
}

/// The server keeps the routing blocks and shows don't save them: when a show
/// (or the app's routing pages) changes what they decide, they read it back.
#[test]
fn the_routing_blocks_read_back_what_a_show_loaded() {
    use livedaw_engine::profile::{x32_output_signal, x32_ports::CARD, X32_FACTORY_OUTPUTS};
    let (engine, server) = start();
    let c = Client::new(&server);
    let ch = |i: usize| engine.strips(StripKind::Channel)[i].params.input_left.load(Relaxed);
    assert_eq!(ch(9), CARD + 9, "Sidecar's factory: channel 10 from the card's 10");
    assert_eq!(c.node("config/routing/CARD").trim_end(), "/config/routing/CARD OUT1-8 OUT9-16 AUX1-6/Mon AN25-32");
    // A show loads: channels 9-16 on the local inputs 9-16, channel 17 alone on
    // AES50 B 3 (one channel doesn't move its block), the card's 1-8 the output
    // signals 9-16.
    for k in 0..8 {
        engine.strips(StripKind::Channel)[8 + k].params.input_left.store(8 + k as i32, Relaxed);
        engine.output_patch().set(CARD + k as i32, x32_output_signal(X32_FACTORY_OUTPUTS[8 + k]));
    }
    engine.strips(StripKind::Channel)[16].params.input_left.store(82, Relaxed);
    assert_eq!(c.node("config/routing/IN").trim_end(), "/config/routing/IN CARD1-8 AN9-16 CARD17-24 CARD25-32 AUX1-4");
    assert_eq!(c.node("config/routing/CARD").trim_end(), "/config/routing/CARD OUT9-16 OUT9-16 AUX1-6/Mon AN25-32");
    assert_eq!(c.get_i("/ch/10/config/source"), 10, "input 10 is local 10 now");
    assert_eq!(c.get_i("/ch/01/config/source"), 1);
    // The map's own changes stand: a block moved keeps its choice.
    c.set_text("/config/routing/IN/25-32 A1-8");
    assert_eq!(ch(24), 32);
    assert_eq!(c.node("config/routing/IN").trim_end(), "/config/routing/IN CARD1-8 AN9-16 CARD17-24 A1-8 AUX1-4");
}

#[test]
fn an_output_signals_invert_and_delay_reach_every_output_that_plays_it() {
    use livedaw_engine::profile::x32_ports::*;
    let (engine, server) = start();
    let c = Client::new(&server);
    let io = &engine.console_io;
    // Output 3 turned over: local output 3 and AES50 A 3 carry it; output 4 doesn't turn.
    c.set_text("/outputs/main/03/invert ON");
    assert!(io.output_inverted(LOCAL_OUT + 2) && io.output_inverted(AES50_A + 2));
    assert!(!io.output_inverted(LOCAL_OUT + 3) && !io.output_inverted(AES50_A + 3));
    // Its delay counts while on.
    c.set_text("/outputs/main/03/delay/time 12.5");
    assert_eq!(io.output_delay(LOCAL_OUT + 2), 0.0, "off: no delay");
    c.set_text("/outputs/main/03/delay/on ON");
    // On the console's 0.1 ms steps (as a float, not exactly 12.5).
    assert!((io.output_delay(LOCAL_OUT + 2) - 12.5).abs() < 0.01, "{}", io.output_delay(LOCAL_OUT + 2));
    assert_eq!(io.output_delay(AES50_A + 2), io.output_delay(LOCAL_OUT + 2));
    assert!(c.node("outputs/main/03/delay").ends_with("ON  12.5\n"), "{}", c.node("outputs/main/03/delay"));
    // Local outputs 1-4 moved to inputs 1-4: they play the inputs, not output 3.
    c.set_text("/config/routing/OUT/1-4 AN1-4");
    assert!(!io.output_inverted(LOCAL_OUT + 2));
    assert_eq!(io.output_delay(LOCAL_OUT + 2), 0.0);
    assert!(io.output_inverted(AES50_A + 2), "AES50 A still plays it");
    // Aux out and P16 turn over too; the longest delay is the console's 500 ms.
    c.set_text("/outputs/aux/06/invert ON");
    c.set_text("/outputs/p16/05/invert ON");
    assert!(io.output_inverted(AUX_OUT + 5) && io.output_inverted(P16 + 4));
    c.set_text("/outputs/main/03/delay/time 500");
    assert!((io.output_delay(AES50_A + 2) - 500.0).abs() < 0.01);
    c.set_text("/outputs/main/03/invert OFF");
    c.set_text("/outputs/main/03/delay/on OFF");
    assert!(!io.output_inverted(AES50_A + 2));
    assert_eq!(io.output_delay(AES50_A + 2), 0.0);
}

#[test]
fn key_sources_are_the_engines_side_chains() {
    use livedaw_engine::keytap::KeySource;
    use livedaw_engine::params::DynSlotParams;
    let (e, server) = start();
    let c = Client::new(&server);
    let key = |d: &DynSlotParams| KeySource::from_code(d.sc_source.load(Relaxed));
    let ch1 = e.channel_at(0).unwrap();
    let bus3 = e.strips(StripKind::Bus)[2].clone();
    assert_eq!(c.get_i("/ch/01/gate/keysrc"), 0, "the strip itself");
    // In05: channel 5's input; Bus 02; Fx 1L (aux slot 9); USB L (aux 7).
    c.set("/ch/01/gate/keysrc", vec![Arg::Int(5)]);
    assert_eq!(key(ch1.params.gate()), KeySource::Channel(4));
    c.set("/ch/01/dyn/keysrc", vec![Arg::Int(50)]);
    assert_eq!(key(ch1.params.dynamics()), KeySource::Strip(StripKind::Bus, 1));
    c.set("/bus/03/dyn/keysrc", vec![Arg::Int(41)]);
    assert_eq!(key(bus3.params.dynamics()), KeySource::Strip(StripKind::Aux, 8));
    assert_eq!(bus3.params.dynamics().sc_tap.load(Relaxed), 0, "at the source's input");
    // Set around the server: read back; what an X32 can't name answers 0.
    ch1.params.gate().sc_source.store(KeySource::Strip(StripKind::Aux, 6).code(), Relaxed);
    assert_eq!(c.get_i("/ch/01/gate/keysrc"), 39, "USB L");
    ch1.params.gate().sc_source.store(KeySource::Strip(StripKind::Matrix, 0).code(), Relaxed);
    assert_eq!(c.get_i("/ch/01/gate/keysrc"), 0);
    c.set("/ch/01/gate/keysrc", vec![Arg::Int(0)]);
    assert_eq!(key(ch1.params.gate()), KeySource::SelfKey);
    for k in 0..=64 {
        assert_eq!(livedaw_x32::map::key_from_x32(k).map(livedaw_x32::map::key_to_x32), Some(k), "{k} round trips");
    }
    assert_eq!(livedaw_x32::map::key_from_x32(65), None);
}

#[test]
fn the_monitors_level_mute_dim_and_mono_are_the_engines() {
    let (e, server) = start();
    let c = Client::new(&server);
    let m = &e.controls;
    c.set_text("/config/solo/level -10");
    assert!((m.monitor_level_db.load() + 10.0).abs() < 0.3, "{}", m.monitor_level_db.load());
    c.set_text("/config/solo/mute ON");
    c.set_text("/config/solo/dim ON");
    c.set_text("/config/solo/mono ON");
    assert!(m.monitor_mute.load(Relaxed) && m.monitor_dim.load(Relaxed) && m.monitor_mono.load(Relaxed));
    c.set_text("/config/solo/dimatt -12");
    assert_eq!(m.monitor_dim_db.load(), 12.0);
    // Set around the server (the screen's MONITOR page): read back.
    m.monitor_dim_db.store(30.0);
    m.monitor_mute.store(false, Relaxed);
    assert_eq!(c.get_i("/config/solo/mute"), 0);
    assert!((c.get_f("/config/solo/dimatt") - 0.25).abs() < 0.01, "-30 dB on -40..0");
    // The rest is kept.
    c.set_text("/config/solo/exclusive ON");
    assert_eq!(c.get_i("/config/solo/exclusive"), 1);
}

#[test]
fn the_clock_rate_is_the_interfaces() {
    let (e, server) = start();
    let c = Client::new(&server);
    let map: Vec<i32> = (0..8).collect();
    unsafe { e.prepare(44100.0, 64, &map, &map) };
    assert_eq!(c.get_i("/-prefs/clockrate"), 1, "44K1");
    c.set_text("/-prefs/clockrate 48K");
    assert_eq!(c.get_i("/-prefs/clockrate"), 1, "a remote can't change the interface's rate");
    unsafe { e.prepare(96000.0, 64, &map, &map) };
    assert_eq!(c.get_i("/-prefs/clockrate"), 0, "48K for any other rate");
}

#[test]
fn the_assign_sections_sets_are_kept() {
    let (_engine, server) = start();
    let c = Client::new(&server);
    assert_eq!(c.node("config/userctrl/A").trim_end(), "/config/userctrl/A CY");
    c.set_text("/config/userctrl/C/btn/5 MN05003");
    assert_eq!(c.node("config/userctrl/C/btn/5").trim_end(), "/config/userctrl/C/btn/5 \"MN05003\"");
    c.set("/config/userctrl/B/enc/2", vec![s("F05")]);
    assert!(c.node("config/userctrl/B/enc").contains("\"F05\""));
}
