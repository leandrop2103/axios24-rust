//! Regression tests assert the intended behavior, replacing diagnostic reproducers.
use crate::model::{Axios24State, ChannelPreset, SelectedChannel, map_reg};
use crate::protocol::*;
use crate::default_scene::DEFAULT_REGS;

#[test]
fn corrupted_binary_scene_is_rejected() {
    let mut block = encode_scene_block(&DEFAULT_REGS);
    block[128] ^= 0xFF;
    assert!(decode_scene_block(&block).is_none());
    assert!(decode_scene_block(&vec![0u8; SCENE_BLOCK_SIZE]).is_none());
    let mut trailing = encode_scene_block(&DEFAULT_REGS); trailing.push(0);
    assert!(decode_scene_block(&trailing).is_none());
}

#[test]
fn output_copy_is_confined_to_destination() {
    for source in 0..10 {
        for dest in 0..10 {
            let mut st = Axios24State::new();
            for ch in 0..10 {
                for p in 0..0x6D { st.regs[map_reg(3,ch,p)] = (ch * 100 + p) as u16; }
            }
            let before = st.regs;
            st.paste_channel_from(SelectedChannel::Output(source), SelectedChannel::Output(dest));
            let start = map_reg(3,dest,0);
            for reg in 0..st.regs.len() {
                if (start..start+0x6D).contains(&reg) {
                    assert_eq!(st.regs[reg], before[map_reg(3,source,reg-start)]);
                } else { assert_eq!(st.regs[reg],before[reg], "unexpected write to {reg:#x}"); }
            }
        }
    }
}

#[test]
fn dca_presets_never_touch_aux_or_input() {
    let mut st = Axios24State::new();
    for dca in 0..4 {
        for preset in ChannelPreset::ALL {
            let before = st.regs;
            st.apply_channel_preset(SelectedChannel::Dca(dca), preset);
            assert_eq!(st.regs,before);
        }
        st.apply_anti_feedback_notch(4,dca);
    }
}

#[test]
fn unsupported_dynamics_never_touch_input1() {
    let mut st=Axios24State::new();
    for sel in [SelectedChannel::Fx(0),SelectedChannel::Fx(1),SelectedChannel::Dca(0)] {
        for preset in 0..4 {
            let before=st.regs;
            st.apply_dynamics_preset(sel,preset);
            assert_eq!(st.regs,before);
        }
    }
    // Supported destinations must remain functional.
    st.set_comp_threshold_db(1,0,-40.0);
    st.apply_dynamics_preset(SelectedChannel::Input(0),0);
    assert!((st.comp_threshold_db(1,0)+18.0).abs()<0.2);
}

#[test]
fn antifeedback_requires_signal_and_can_be_undone() {
    let mut st=Axios24State::new();
    st.demo_running=false;st.rta_bins_db=[-85.0;64];
    let before=st.regs;
    st.apply_anti_feedback_notch(1,0);
    st.run_afs2_feedback_hunt();
    assert_eq!(st.regs,before);
    st.rta_bins_db[20]=-20.0;
    st.rta_last_rx=Some(std::time::Instant::now()-std::time::Duration::from_secs(2));
    st.apply_anti_feedback_notch(1,0);
    assert_eq!(st.regs,before,"stale RTA must not change EQ");
    st.demo_running=true;
    st.apply_anti_feedback_notch(1,0);
    assert!((st.peq_band(1,0,3).gain_db+9.0).abs()<0.5);
    st.undo();assert_eq!(st.regs,before);
}

#[test]
fn automix_attenuates_local_audio_without_rewriting_base_gain() {
    let mut st=Axios24State::new();st.demo_running=false;st.automix_enabled=true;
    for ch in 0..2 { st.automix_channels[ch]=true; st.set_channel_muted(SelectedChannel::Input(ch),false);
        st.set_channel_fader_db(SelectedChannel::Input(ch),-6.0); }
    st.channel_meters_db[0]=-10.0;st.channel_meters_db[1]=-30.0;
    let before=st.regs;st.tick(0.1);
    assert!(st.automix_atten_db[1]<st.automix_atten_db[0]);
    assert_eq!(st.regs,before);
    st.sync_multitrack_dsp();
    let snap=st.multitrack.snapshot.lock().unwrap().clone();
    assert!(snap.channels[1].fader_db < snap.channels[0].fader_db);
    assert!(snap.channels[1].fader_db < -6.0);
    assert!(st.effective_fader_db(SelectedChannel::Input(1)) < -6.0);
    st.automix_enabled=false;st.tick(0.1);st.sync_multitrack_dsp();
    assert!((st.multitrack.snapshot.lock().unwrap().channels[1].fader_db+6.0).abs()<0.2);
    let (link,_out,_in)=HardwareLink::test_channels();st.hw_link=link;
    st.automix_enabled=true;st.tick(0.1);
    assert!(!st.automix_enabled,"physical automix must not claim unsupported control");
}

#[test]
fn zero_db_meter_reply_is_displayed() {
    let mut st=Axios24State::new();st.demo_running=false;
    let (link,_out,incoming)=HardwareLink::test_channels();st.hw_link=link;
    incoming.send(NetEvent::ParamUpdates(vec![(2,0)])).unwrap();st.tick(0.01);
    assert!(st.channel_meters_db[0]>-1.0);
    assert!(st.channel_meters_db[1]>-1.0);
    assert!(st.channel_clip_hold[0]);
}

#[test]
fn invalid_preset_is_never_silently_overwritten() {
    let st=Axios24State::new();let p=&st.preset_bin_path;
    let corrupt=b"truncated user data";std::fs::write(p,corrupt).unwrap();
    assert!(load_or_create_preset_bin(p).is_err());
    assert!(save_preset_bin(p,&vec![DEFAULT_REGS;16]).is_err());
    assert_eq!(std::fs::read(p).unwrap(),corrupt);
}

#[test]
fn preset_backup_and_validated_atomic_roundtrip() {
    let st=Axios24State::new();let p=&st.preset_bin_path;
    let old=std::fs::read(p).unwrap();
    let mut scenes=vec![DEFAULT_REGS;16];scenes[3][100]^=7;
    save_preset_bin(p,&scenes).unwrap();
    assert_eq!(std::fs::read(p.with_extension("bin.bak")).unwrap(),old);
    assert_eq!(load_or_create_preset_bin(p).unwrap(),scenes);
}

#[test]
fn source_image_survives_import_save_and_export() {
    let mut st=Axios24State::new();
    let original=encode_official_scn(1,"A\n\"B",&st.channel_names,&st.regs,FirmwareLayout::Ax24e2511);
    let mut source=decode_official_scn(&original).unwrap();
    source.device_regs[0xB2F]=10;source.device_regs[0xC25]=0x1234;
    source.document["custom_metadata"]=serde_json::json!({"keep":true});
    let bytes=encode_official_scn_preserving(1,&source.name,&st.channel_names,&source.regs,source.layout,Some(&source));
    let file=st.preset_bin_path.with_extension("input.scn");std::fs::write(&file,&bytes).unwrap();
    st.import_scn_file(&file);assert!(st.scene_sources[0].is_some());st.save_scene(0);
    let saved=st.preset_bin_path.with_extension("scene01.scn");
    let stored=decode_official_scn(&std::fs::read(&saved).unwrap()).unwrap();
    assert_eq!(stored.device_regs[0xB2F],10);assert_eq!(stored.device_regs[0xC25],0x1234);
    let out=st.preset_bin_path.with_extension("out.scn");st.export_scn_file(&out);
    let exported=decode_official_scn(&std::fs::read(&out).unwrap()).unwrap();
    assert_eq!(exported.device_regs[0xB2F],10);assert_eq!(exported.device_regs[0xC25],0x1234);
    assert_eq!(exported.document["custom_metadata"]["keep"],true);
    // A restart must recover the complete source from its companion file.
    let mut reloaded=Axios24State::from_preset_path(st.preset_bin_path.clone());
    reloaded.export_scn_file(&out);
    let restored=decode_official_scn(&std::fs::read(&out).unwrap()).unwrap();
    assert_eq!(restored.device_regs[0xB2F],10);
    assert_eq!(restored.device_regs[0xC25],0x1234);
    assert_eq!(restored.document["custom_metadata"]["keep"],true);
}

#[test]
fn complete_live_capture_retains_unknown_registers() {
    let mut st=Axios24State::new();st.demo_running=false;
    let names=std::array::from_fn(|i|format!("CH{i}"));
    let bytes=encode_official_scn(1,"Live",&names,&DEFAULT_REGS,FirmwareLayout::Ax24e2511);
    let mut image=decode_official_scn(&bytes).unwrap();
    image.device_regs[0xB2F]=10;image.device_regs[0xC25]=0x1234;
    let (link,_out,incoming)=HardwareLink::test_channels();st.hw_link=link;
    incoming.send(NetEvent::DeviceDiscovered(DiscoveredDevice{
        name:"AX24E".into(),ip:"127.0.0.1".into(),fw_version:"AX24E.25.11.01.001".into()
    })).unwrap();
    incoming.send(NetEvent::ParamUpdates(image.device_regs.iter().enumerate()
        .map(|(r,&v)|(r as u16,v)).collect())).unwrap();
    st.tick(0.01);
    assert!(st.live_scene_seen.iter().all(|v|*v));
    let path=st.preset_bin_path.with_extension("live.scn");st.export_scn_file(&path);
    let exported=decode_official_scn(&std::fs::read(&path).unwrap()).unwrap();
    assert_eq!(exported.device_regs[0xB2F],10);assert_eq!(exported.device_regs[0xC25],0x1234);
    st.recall_scene(1);assert!(!st.live_scene_seen.iter().all(|v|*v));
    st.save_scene(1);
    assert!(st.status_toast.as_ref().unwrap().0.contains("leitura completa"));
}

#[test]
fn autogain_preserves_silence_and_limits_each_change() {
    let mut st=Axios24State::new();st.set_input_preamp_gain_db(0,12.0);
    st.channel_meters_db[0]=-90.0;st.run_auto_gain(0);
    assert_eq!(st.input_preamp_gain_db(0),12.0);
    st.channel_meters_db[0]=-60.0;st.run_auto_gain(0);
    assert_eq!(st.input_preamp_gain_db(0),18.0);
}
