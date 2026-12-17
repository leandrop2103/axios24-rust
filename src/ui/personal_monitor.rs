//! Local musician view. This UI lock is not multi-user/server authorization.
use crate::model::{Axios24State, SelectedChannel};
use crate::protocol::ConnectionMode;
use super::widgets::{draw_console_fader_and_meter, format_fader_db, STRIP_PALETTE};
use egui::{Color32, CornerRadius, Frame, Margin, RichText, ScrollArea, Stroke, Ui, Vec2};

const CYAN: Color32 = Color32::from_rgb(25, 218, 217);
const PANEL: Color32 = Color32::from_rgb(16, 25, 39);

pub fn source(id: usize) -> Option<SelectedChannel> {
    match id { 0..=24 => Some(SelectedChannel::Input(id)), 25..=26 => Some(SelectedChannel::Fx(id-25)), _ => None }
}

pub fn send_db(state: &Axios24State, id: usize, aux: usize) -> Option<f32> {
    if aux >= 8 { return None; }
    match source(id)? {
        SelectedChannel::Input(ch) => Some(state.input_aux_send_db(ch, aux)),
        SelectedChannel::Fx(fx) => Some(state.fx_aux_send_db(fx, aux)), _ => None,
    }
}

pub fn set_send(state: &mut Axios24State, id: usize, aux: usize, db: f32) -> bool {
    if aux >= 8 || !db.is_finite() { return false; }
    match source(id) {
        Some(SelectedChannel::Input(ch)) => state.set_input_aux_send_db(ch, aux, db.clamp(-120.0,0.0)),
        Some(SelectedChannel::Fx(fx)) => state.set_fx_aux_send_db(fx, aux, db.clamp(-120.0,0.0)),
        _ => return false,
    }
    true
}

pub fn pause_send(state: &mut Axios24State, id: usize, aux: usize) {
    let Some(db) = send_db(state,id,aux) else { return; };
    if db > -115.0 {
        if set_send(state,id,aux,-120.0) { state.monitor_paused_db[aux][id]=Some(db); }
    } else if let Some(saved) = state.monitor_paused_db[aux][id] {
        if set_send(state,id,aux,saved) { state.monitor_paused_db[aux][id]=None; }
    }
}

fn card(ui: &mut Ui, state: &mut Axios24State, id: usize, aux: usize, width: f32, height: f32, vertical: bool, own: bool) {
    let Some(sel) = source(id) else { return; };
    let name=state.channel_name(sel).to_owned();
    let color=if own { CYAN } else { STRIP_PALETTE[state.channel_color_idx(sel) as usize % STRIP_PALETTE.len()] };
    let border=if own { CYAN } else { Color32::from_rgb(43,60,79) };
    Frame::NONE.fill(PANEL).corner_radius(CornerRadius::same(10))
        .stroke(Stroke::new(if own {1.5} else {1.0},border)).inner_margin(Margin::same(10))
        .show(ui,|ui| {
            ui.set_width((width-20.0).max(40.0));
            if own { ui.label(RichText::new("MEU CANAL").size(10.0).strong().color(CYAN)); }
            let badge=match sel { SelectedChannel::Input(ch) if ch<24=>format!("CH {:02}",ch+1),
                SelectedChannel::Input(_)=>"DIGI".into(),SelectedChannel::Fx(fx)=>format!("FX {}",fx+1),_=>String::new() };
            ui.label(RichText::new(badge).size(11.0).strong().color(color));
            ui.add(egui::Label::new(RichText::new(&name).size(14.0).strong().color(Color32::WHITE)).truncate()).on_hover_text(&name);
            ui.add_space(8.0);
            let mut db=send_db(state,id,aux).unwrap_or(-120.0);
            if vertical {
                ui.vertical_centered(|ui| {
                    ui.label(RichText::new(format_fader_db(db)).monospace().size(15.0).color(color));
                    ui.add_space(8.0);
                    let meter=state.channel_meters_db[sel.flat_id()];
                    if draw_console_fader_and_meter(ui,&mut db,0.0,meter,color,width-28.0,(height-if own {198.0} else {177.0}).max(100.0)) {
                        set_send(state,id,aux,db);
                    }
                });
            } else {
                ui.horizontal(|ui| {
                    ui.spacing_mut().slider_width=(ui.available_width()-90.0).max(70.0);
                    let mut value=if db<=-115.0 {-90.0} else {db.max(-90.0)};
                    if ui.add(egui::Slider::new(&mut value,-90.0..=0.0).show_value(false)).changed() {
                        db=if value<=-89.0 {-120.0} else {value}; set_send(state,id,aux,db);
                    }
                    ui.label(RichText::new(format_fader_db(db)).monospace().size(13.0).color(color));
                });
            }
            ui.add_space(8.0);
            ui.horizontal(|ui| {
                let w=((ui.available_width()-6.0)*0.5).max(30.0);
                if ui.add_sized([w,36.0],egui::Button::new("− 1 dB")).clicked() && db>-115.0 {
                    set_send(state,id,aux,db-1.0);
                }
                if ui.add_sized([w,36.0],egui::Button::new("+ 1 dB")).clicked() {
                    set_send(state,id,aux,if db<=-115.0 {-60.0} else {db+1.0});
                }
            });
            let current=send_db(state,id,aux).unwrap_or(-120.0);
            let paused=current<=-115.0 && state.monitor_paused_db[aux][id].is_some();
            let available=current>-115.0 || paused;
            if ui.add_enabled(available,egui::Button::new(if paused {"Retomar envio"} else if available {"Pausar envio"} else {"Sem envio"})
                .min_size(Vec2::new(ui.available_width(),36.0)))
                .on_hover_text("Altera somente o nível enviado a este AUX. Não aciona o mute geral do canal.")
                .clicked() { pause_send(state,id,aux); }
        });
}

pub fn render(ctx: &egui::Context,state: &mut Axios24State) {
    let aux=state.more_me_aux.min(7);let own=state.more_me_channel.min(24);
    let wide=ctx.screen_rect().width()>=780.0;
    egui::TopBottomPanel::top("musician_header").frame(Frame::NONE.fill(Color32::from_rgb(9,17,29)).inner_margin(Margin::same(16)))
        .show(ctx,|ui| {
            ui.horizontal_wrapped(|ui| {
                ui.heading(RichText::new("\u{f025} Meu retorno").color(Color32::WHITE).size(24.0));
                ui.add_space(12.0);ui.label(RichText::new(format!("AUX {}",aux+1)).strong().color(CYAN));
                let status=if matches!(state.hw_link.mode,ConnectionMode::Demo) {"PRÉVIA OFFLINE"}
                    else if state.hw_link.can_write() {"CONECTADO"} else {"AGUARDANDO A MESA"};
                ui.label(RichText::new(status).size(10.0).color(Color32::from_rgb(153,174,195)));
                if ui.add_sized([105.0,38.0],egui::Button::new("Operador")).clicked() { state.monitor_unlock_open=true; }
            });
            ui.label(RichText::new("Equilibre o que você precisa ouvir. Os controles desta tela alteram os envios deste AUX.")
                .size(12.0).color(Color32::from_rgb(151,173,195)));
        });
    egui::TopBottomPanel::bottom("musician_footer").frame(Frame::NONE.fill(Color32::from_rgb(9,17,29)).inner_margin(Margin::same(12)))
        .show(ctx,|ui| {
            if !wide { let width=ui.available_width()-4.0;card(ui,state,own,aux,width,130.0,false,true); }
            ui.label(RichText::new("Trava local de interface · o acesso por celular com permissões individuais será um recurso separado.")
                .size(10.0).color(Color32::from_rgb(134,155,178)));
        });
    egui::CentralPanel::default().frame(Frame::NONE.fill(Color32::from_rgb(7,13,23)).inner_margin(Margin::same(16)))
        .show(ctx,|ui| {
            ui.horizontal_wrapped(|ui| {
                for (i,title) in ["Canais 1–8","Canais 9–16","Canais 17–24","Digital e FX"].iter().enumerate() {
                    if ui.add_sized([126.0,42.0],egui::Button::new(*title).selected(state.monitor_bank==i)).clicked() {state.monitor_bank=i;}
                }
            });
            ui.add_space(14.0);
            let ids:Vec<_>=match state.monitor_bank.min(3) {0=>(0..8).collect(),1=>(8..16).collect(),2=>(16..24).collect(),_=>(24..27).collect()};
            let ids:Vec<_>=ids.into_iter().filter(|&id|id!=own).collect();
            let height=ui.available_height().max(250.0);
            if wide {
                let total=ui.available_width();let left=(total-174.0).max(260.0);
                ui.horizontal_top(|ui| {
                    ui.allocate_ui_with_layout(Vec2::new(left,height),egui::Layout::top_down(egui::Align::Min),|ui| {
                        ScrollArea::both().id_salt("monitor_faders").show(ui,|ui| {
                            let width=((left-12.0*(ids.len().saturating_sub(1)) as f32)/ids.len().max(1) as f32).clamp(112.0,185.0);
                            ui.horizontal_top(|ui| {ui.spacing_mut().item_spacing.x=12.0;
                                for &id in &ids {card(ui,state,id,aux,width,height-12.0,true,false);}
                            });
                        });
                    });
                    ui.add_space(12.0);
                    ui.allocate_ui_with_layout(Vec2::new(150.0,height),egui::Layout::top_down(egui::Align::Min),|ui| {
                        card(ui,state,own,aux,150.0,height-12.0,true,true);
                    });
                });
            } else {
                ScrollArea::vertical().id_salt("monitor_cards").show(ui,|ui| {
                    for id in ids { let width=ui.available_width()-4.0;card(ui,state,id,aux,width,150.0,false,false); ui.add_space(10.0); }
                });
            }
        });
    if state.monitor_unlock_open {
        let mut open=true;
        egui::Window::new("Voltar ao operador").open(&mut open).collapsible(false).resizable(false)
            .anchor(egui::Align2::CENTER_CENTER,[0.0,0.0]).show(ctx,|ui| {
                ui.label("Informe a senha configurada para sair da tela do músico.");
                ui.add(egui::TextEdit::singleline(&mut state.lock_password_input).password(true).hint_text("Senha do operador"));
                if ui.add_sized([160.0,42.0],egui::Button::new("Desbloquear")).clicked() {
                    if state.lock_password_input==state.stored_password {state.personal_monitor_locked=false;state.monitor_unlock_open=false;state.lock_password_input.clear();}
                    else {state.toast("Senha incorreta.");}
                }
            });
        if !open {state.monitor_unlock_open=false;state.lock_password_input.clear();}
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::model::map_reg;
    #[test]
    fn musician_pause_and_resume_only_change_the_assigned_aux() {
        let mut state=Axios24State::new();let aux=2;
        set_send(&mut state,0,aux,-6.0);
        let before=state.regs;pause_send(&mut state,0,aux);
        assert!(send_db(&state,0,aux).unwrap()<=-115.0);
        let permitted=map_reg(1,0,0x0D+aux);
        for r in 0..before.len() {if r!=permitted {assert_eq!(state.regs[r],before[r]);}}
        pause_send(&mut state,0,aux);assert_eq!(state.regs,before);
        assert!(!set_send(&mut state,27,aux,0.0));assert!(!set_send(&mut state,0,8,0.0));
        assert!(!set_send(&mut state,0,aux,f32::NAN));assert_eq!(state.regs,before);
    }
}
