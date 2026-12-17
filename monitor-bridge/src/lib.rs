//! Personal monitor core. The HTTP adapter never accepts raw hardware registers.
#[path = "../../src/wire.rs"]
#[allow(dead_code)]
pub mod wire;
pub mod hardware;

use serde::Deserialize;
use serde_json::{json, Value};
use std::collections::{BTreeMap, HashSet};
use std::net::{IpAddr, Ipv4Addr};
use std::sync::{atomic::{AtomicBool, Ordering}, Mutex};
use std::time::{Duration, Instant};
use hardware::Hardware;

pub const AUXS: [u8; 8] = [1,2,3,4,5,6,7,8];
pub type ApiResult<T> = Result<T, ApiError>;
#[derive(Debug)]
pub struct ApiError { pub status: u16, pub message: &'static str }
fn err(status: u16, message: &'static str) -> ApiError { ApiError { status, message } }
#[derive(Clone)]
pub struct Config { pub port: u16, pub lan: Option<Ipv4Addr>, pub simulate: bool }
pub struct Context { pub method: String, pub url: String, pub peer: IpAddr, pub headers: BTreeMap<String,String> }
impl Context {
    pub fn header(&self, name: &str) -> &str { self.headers.get(name).map(String::as_str).unwrap_or("") }
}
pub struct Reply { pub status: u16, pub body: Vec<u8>, pub content_type: &'static str }
impl Reply {
    fn json(status: u16, value: Value) -> Self { Self { status, body: serde_json::to_vec(&value).unwrap(), content_type: "application/json; charset=utf-8" } }
    fn asset(data: &'static [u8], content_type: &'static str) -> Self { Self { status: 200, body: data.to_vec(), content_type } }
}
#[derive(Clone)]
struct Session { id: String, name: String, aux: u8, own: u8, token: String, expires: Instant, revoked: bool }
struct Identity { id: String, name: String, aux: u8, own: u8 }
struct Snapshot { channels: Vec<Value>, updated: Option<Instant> }
#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct WriteBody { channel: u8, aux: u8, db: f64 }
#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct NewBody { name: String, aux: u8, #[serde(rename="ownChannel")] own: u8 }
#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct RevokeBody { id: String }
#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
pub struct ImportedSession { id: String, name: String, aux: u8, #[serde(rename="ownChannel")] own: u8, token: String, remaining_seconds: u64 }

pub struct App {
    pub config: Config,
    token: String,
    sessions: Mutex<BTreeMap<String,Session>>,
    cache: Mutex<BTreeMap<u8,Snapshot>>,
    names: Mutex<BTreeMap<u8,String>>,
    hardware: Mutex<Box<dyn Hardware>>,
    writing: AtomicBool,
}
fn random_hex(count: usize) -> Result<String, String> {
    let mut bytes=vec![0;count];
    getrandom::fill(&mut bytes).map_err(|_| "Falha na fonte segura de aleatoriedade".to_string())?;
    Ok(bytes.iter().map(|b|format!("{b:02x}")).collect())
}
fn secret_eq(a: &str, b: &str) -> bool { constant_time_eq::constant_time_eq(a.as_bytes(),b.as_bytes()) }
fn valid_aux(aux: u8) -> ApiResult<()> { if AUXS.contains(&aux) { Ok(()) } else { Err(err(400,"AUX não habilitado")) } }
fn validate_write(body: &WriteBody) -> ApiResult<()> {
    valid_aux(body.aux)?;
    if body.channel>=26 || !body.db.is_finite() || !(-120.0..=0.0).contains(&body.db) { return Err(err(400,"Canal ou volume inválido")); }
    Ok(())
}
fn validate_name(name: &str, own: u8, aux: u8) -> ApiResult<()> {
    valid_aux(aux)?;
    if name.trim().is_empty() || name.trim().chars().count()>60 || own>=26 { return Err(err(400,"Nome ou canal próprio inválido")); }
    Ok(())
}
fn params(url: &str, max: usize) -> ApiResult<BTreeMap<String,String>> {
    let mut out=BTreeMap::new();
    if let Some((_,query))=url.split_once('?') {
        for (i,(key,value)) in form_urlencoded::parse(query.as_bytes()).enumerate() {
            if i>=max || out.insert(key.into_owned(),value.into_owned()).is_some() { return Err(err(400,"Parâmetros duplicados ou inválidos")); }
        }
    }
    Ok(out)
}
impl App {
    pub fn new(config: Config, hardware: Box<dyn Hardware>) -> Result<Self,String> {
        let cache=AUXS.iter().map(|&aux|(aux,Snapshot{channels:Vec::new(),updated:None})).collect();
        Ok(Self { config, token:random_hex(32)?, sessions:Mutex::new(BTreeMap::new()), cache:Mutex::new(cache), names:Mutex::new(BTreeMap::new()), hardware:Mutex::new(hardware), writing:AtomicBool::new(false) })
    }
    pub fn poll_once(&self) {
        let mut device=self.hardware.lock().unwrap();
        if let Ok(values)=device.snapshot() {
            *self.names.lock().unwrap()=device.names();
            let mut cache=self.cache.lock().unwrap();
            for aux in AUXS {
                let registers: Vec<_>=(0..26).map(|ch|hardware::register(ch,aux).unwrap()).collect();
                if !registers.iter().all(|reg|values.contains_key(reg)) { continue; }
                let channels=registers.iter().enumerate().map(|(id,reg)|json!({"id":id,"db":hardware::decode_db(values[reg])})).collect();
                cache.insert(aux,Snapshot{channels,updated:Some(Instant::now())});
            }
        }
    }
    fn fresh(&self, aux: u8) -> bool { self.cache.lock().unwrap().get(&aux).and_then(|s|s.updated).is_some_and(|t|t.elapsed()<Duration::from_secs(3)) }
    fn local_admin(&self, ctx: &Context) -> bool {
        ctx.peer==IpAddr::V4(Ipv4Addr::LOCALHOST) && [format!("127.0.0.1:{}",self.config.port),format!("localhost:{}",self.config.port)].contains(&ctx.header("host").to_string())
    }
    fn valid_host(&self, ctx: &Context) -> bool {
        let host=ctx.header("host");
        host==format!("127.0.0.1:{}",self.config.port) || host==format!("localhost:{}",self.config.port) || self.config.lan.is_some_and(|ip|host==format!("{ip}:{}",self.config.port))
    }
    fn require_admin(&self, ctx: &Context, token: bool) -> ApiResult<()> {
        if !self.local_admin(ctx) || (token && !secret_eq(ctx.header("x-axios-token"),&self.token)) { return Err(err(403,"Administrador local necessário")); }
        Ok(())
    }
    fn identity(&self, ctx: &Context, requested: Option<u8>) -> ApiResult<Identity> {
        let auth=ctx.header("authorization");
        if !auth.is_empty() {
            let token=auth.strip_prefix("Bearer ").ok_or_else(||err(403,"Acesso inválido"))?;
            let sessions=self.sessions.lock().unwrap();
            let session=sessions.values().find(|s|!s.revoked && s.expires>Instant::now() && secret_eq(token,&s.token)).ok_or_else(||err(403,"Acesso expirado ou revogado"))?;
            if requested.is_some_and(|aux|aux!=session.aux) { return Err(err(403,"AUX não autorizado")); }
            return Ok(Identity{id:session.id.clone(),name:session.name.clone(),aux:session.aux,own:session.own});
        }
        if self.local_admin(ctx) {
            let aux=requested.unwrap_or(4);valid_aux(aux)?;
            return Ok(Identity{id:"operator".into(),name:"Operador".into(),aux,own:0});
        }
        Err(err(403,"Abra seu link individual"))
    }
    fn invite(&self, session: &Session) -> Value {
        let host=self.config.lan.unwrap_or(Ipv4Addr::LOCALHOST);
        json!({"id":session.id,"name":session.name,"aux":session.aux,"ownChannel":session.own,"expiresInSeconds":session.expires.saturating_duration_since(Instant::now()).as_secs(),"link":format!("http://{host}:{}/?live=1#session={}",self.config.port,session.token)})
    }
    pub fn import_sessions(&self, bytes: &[u8]) -> ApiResult<usize> {
        if bytes.len()>65536 { return Err(err(400,"Transferência de acessos muito grande")); }
        let imports: Vec<ImportedSession>=serde_json::from_slice(bytes).map_err(|_|err(400,"Transferência de acessos inválida"))?;
        if imports.len()>64 { return Err(err(400,"Limite de acessos excedido")); }
        let mut ids=HashSet::new();let mut tokens=HashSet::new();let mut prepared=BTreeMap::new();
        for data in imports {
            validate_name(&data.name,data.own,data.aux)?;
            if data.id.len()!=24 || !data.id.bytes().all(|b|b.is_ascii_hexdigit()) || !(32..=128).contains(&data.token.len()) || !data.token.bytes().all(|b|b.is_ascii_alphanumeric()||b==b'-'||b==b'_') || data.remaining_seconds==0 || data.remaining_seconds>28800 || !ids.insert(data.id.clone()) || !tokens.insert(data.token.clone()) { return Err(err(400,"Credencial transferida inválida")); }
            prepared.insert(data.id.clone(),Session{id:data.id,name:data.name,aux:data.aux,own:data.own,token:data.token,expires:Instant::now()+Duration::from_secs(data.remaining_seconds),revoked:false});
        }
        let mut sessions=self.sessions.lock().unwrap();
        if !sessions.is_empty() { return Err(err(400,"A transferência requer uma instância nova")); }
        let count=prepared.len();*sessions=prepared;Ok(count)
    }
    pub fn dispatch(&self, ctx: &Context, body: &[u8]) -> Reply {
        match self.route(ctx,body) { Ok(reply)=>reply,Err(error)=>Reply::json(error.status,json!({"error":error.message})) }
    }
    fn route(&self, ctx: &Context, bytes: &[u8]) -> ApiResult<Reply> {
        if !self.valid_host(ctx) { return Err(err(403,"Host inválido")); }
        if ctx.url.len()>2048 || !ctx.url.starts_with('/') { return Err(err(400,"Endereço inválido")); }
        let path=ctx.url.split('?').next().unwrap();
        if ctx.method=="GET" {
            match path {
                "/api/state"=>{
                    let query=params(&ctx.url,4)?;
                    if query.keys().any(|k|k!="aux") { return Err(err(400,"Parâmetro inválido")); }
                    let requested=query.get("aux").map(|a|a.parse::<u8>().map_err(|_|err(400,"AUX inválido"))).transpose()?;
                    let identity=self.identity(ctx,requested)?;
                    let connected=self.fresh(identity.aux);
                    let cache=self.cache.lock().unwrap();
                    let names=self.names.lock().unwrap();
                    let channels:Vec<_>=cache[&identity.aux].channels.iter().map(|source|{let mut source=source.clone();let id=source["id"].as_u64().unwrap() as u8;if let Some(name)=names.get(&id){source["name"]=json!(name);}source}).collect();
                    let mut state=json!({"connected":connected,"aux":identity.aux,"channels":channels,"writableChannels":(0..26).collect::<Vec<_>>(),"ownChannel":identity.own,"musician":identity.name,"isOperator":identity.id=="operator","simulation":self.config.simulate,"backend":"rust"});
                    if identity.id=="operator" { state["writeToken"]=json!(self.token); }
                    Ok(Reply::json(200,state))
                },
                "/api/admin"=>{
                    self.require_admin(ctx,false)?;
                    let sessions: Vec<_>=self.sessions.lock().unwrap().values().filter(|s|s.expires>Instant::now()).map(|s|json!({"id":s.id,"name":s.name,"aux":s.aux,"ownChannel":s.own,"revoked":s.revoked})).collect();
                    Ok(Reply::json(200,json!({"token":self.token,"sessions":sessions,"lanAddress":self.config.lan.map(|ip|ip.to_string()),"connected":AUXS.iter().any(|&a|self.fresh(a)),"availableAux":AUXS,"channelNames":self.names.lock().unwrap().clone(),"simulation":self.config.simulate,"backend":"rust"})))
                },
                "/api/admin/invite"=>{
                    self.require_admin(ctx,true)?;
                    let query=params(&ctx.url,2)?;
                    if query.len()!=1 || !query.contains_key("id") { return Err(err(400,"Identificador inválido")); }
                    let sessions=self.sessions.lock().unwrap();
                    let session=sessions.get(&query["id"]).filter(|s|!s.revoked && s.expires>Instant::now()).ok_or_else(||err(404,"Acesso expirado ou revogado"))?;
                    Ok(Reply::json(200,self.invite(session)))
                },
                _=>self.asset(ctx,path),
            }
        } else if ctx.method=="POST" {
            if ctx.header("origin")!=format!("http://{}",ctx.header("host")) { return Err(err(403,"Origem inválida")); }
            if ctx.header("content-type")!="application/json" || bytes.is_empty() || bytes.len()>1024 { return Err(err(400,"Corpo inválido")); }
            match path {
                "/api/admin/create"=>{
                    self.require_admin(ctx,true)?;
                    let body:NewBody=serde_json::from_slice(bytes).map_err(|_|err(400,"Cadastro inválido"))?;
                    validate_name(&body.name,body.own,body.aux)?;
                    let session=Session{id:random_hex(12).map_err(|_|err(500,"Falha ao gerar acesso"))?,token:random_hex(32).map_err(|_|err(500,"Falha ao gerar acesso"))?,name:body.name.trim().into(),aux:body.aux,own:body.own,expires:Instant::now()+Duration::from_secs(28800),revoked:false};
                    let mut sessions=self.sessions.lock().unwrap();
                    sessions.retain(|_,s|!s.revoked && s.expires>Instant::now());
                    if sessions.len()>=64 { return Err(err(400,"Limite de acessos atingido")); }
                    let invite=self.invite(&session);sessions.insert(session.id.clone(),session);Ok(Reply::json(201,invite))
                },
                "/api/admin/revoke"=>{
                    self.require_admin(ctx,true)?;
                    let body:RevokeBody=serde_json::from_slice(bytes).map_err(|_|err(400,"Revogação inválida"))?;
                    let _device=self.hardware.lock().unwrap();
                    let mut sessions=self.sessions.lock().unwrap();
                    sessions.get_mut(&body.id).ok_or_else(||err(400,"Acesso não encontrado"))?.revoked=true;
                    Ok(Reply::json(200,json!({"revoked":true})))
                },
                "/api/send"=>{
                    let body:WriteBody=serde_json::from_slice(bytes).map_err(|_|err(400,"Comando inválido"))?;validate_write(&body)?;
                    let identity=self.identity(ctx,Some(body.aux))?;
                    if identity.id=="operator" { self.require_admin(ctx,true)?; }
                    if self.writing.compare_exchange(false,true,Ordering::AcqRel,Ordering::Acquire).is_err() { return Err(err(409,"Outra alteração está sendo confirmada; tente novamente")); }
                    struct Permit<'a>(&'a AtomicBool);impl Drop for Permit<'_>{fn drop(&mut self){self.0.store(false,Ordering::Release);}}
                    let _permit=Permit(&self.writing);
                    let mut device=self.hardware.lock().unwrap();
                    self.identity(ctx,Some(body.aux))?;
                    if !self.fresh(body.aux) { return Err(err(503,"Mesa sem resposta recente")); }
                    let db=device.write(body.channel,body.aux,body.db).map_err(|_|err(503,"Sem confirmação da mesa; confira o valor atual antes de tentar novamente"))?;
                    let mut cache=self.cache.lock().unwrap();
                    if let Some(source)=cache.get_mut(&body.aux).unwrap().channels.get_mut(body.channel as usize) { source["db"]=json!(db); }
                    Ok(Reply::json(200,json!({"confirmed":true,"channel":body.channel,"aux":body.aux,"db":db})))
                },
                _=>Err(err(404,"Não encontrado")),
            }
        } else { Err(err(405,"Método não permitido")) }
    }
    fn asset(&self, ctx:&Context, path:&str)->ApiResult<Reply>{
        if ["/admin.html","/admin.js","/vendor/qrcode-generator.js"].contains(&path) { self.require_admin(ctx,false)?; }
        let (data,content_type):(&'static [u8],&'static str)=match path {
            "/"|"/index.html"=>(include_bytes!("../../monitor-web/index.html"),"text/html; charset=utf-8"),
            "/admin.html"=>(include_bytes!("../../monitor-web/admin.html"),"text/html; charset=utf-8"),
            "/monitor.js"=>(include_bytes!("../../monitor-web/monitor.js"),"text/javascript; charset=utf-8"),
            "/admin.js"=>(include_bytes!("../../monitor-web/admin.js"),"text/javascript; charset=utf-8"),
            "/monitor.css"=>(include_bytes!("../../monitor-web/monitor.css"),"text/css; charset=utf-8"),
            "/vendor/qrcode-generator.js"=>(include_bytes!("../../monitor-web/vendor/qrcode-generator.js"),"text/javascript; charset=utf-8"),
            _=>return Err(err(404,"Não encontrado")),
        };
        Ok(Reply::asset(data,content_type))
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    use crate::hardware::{SimHardware,Hardware};
    fn app()->App{let app=App::new(Config{port:8768,lan:Some("192.168.0.18".parse().unwrap()),simulate:true},Box::<SimHardware>::default()).unwrap();app.poll_once();app}
    fn context(app:&App,method:&str,url:&str,token:Option<&str>,admin:bool)->Context{
        let host=if admin{"127.0.0.1:8768"}else{"192.168.0.18:8768"};
        let mut headers=BTreeMap::from([("host".into(),host.into()),("origin".into(),format!("http://{host}")),("content-type".into(),"application/json".into())]);
        if admin{headers.insert("x-axios-token".into(),app.token.clone());}
        if let Some(token)=token{headers.insert("authorization".into(),format!("Bearer {token}"));}
        Context{method:method.into(),url:url.into(),peer:if admin{"127.0.0.1"}else{"192.168.0.50"}.parse().unwrap(),headers}
    }
    fn call(app:&App,ctx:Context,body:Value)->(u16,Value){let reply=app.dispatch(&ctx,&serde_json::to_vec(&body).unwrap());(reply.status,serde_json::from_slice(&reply.body).unwrap())}
    fn create(app:&App,aux:u8)->Value{let (status,value)=call(app,context(app,"POST","/api/admin/create",None,true),json!({"name":"Ana","aux":aux,"ownChannel":21}));assert_eq!(status,201);value}
    fn token(invite:&Value)->&str{invite["link"].as_str().unwrap().split("#session=").nth(1).unwrap()}
    #[test]
    fn mapping_all_channels_and_flag_preservation(){for aux in AUXS{for ch in 0..26{assert_eq!(hardware::register(ch,aux),Some(0x40+ch as u16*0x3e+0x0d+aux as u16-1));assert_eq!(hardware::encode_db(0xc000,-60.0).unwrap(),0xc258);}}assert!(hardware::register(26,3).is_none());assert!(hardware::register(0,9).is_none());assert!(hardware::encode_db(0,f64::NAN).is_err());}
    #[test]
    fn crc_length_and_unrelated_register_rejection(){let frame=wire::build_frame(6,&[0,0x4f,2,0x58,0x0f,0xff,4,0xb0]);assert_eq!(hardware::parse_registers(&frame),BTreeMap::from([(0x4f,600)]));let mut corrupt=frame.clone();corrupt[4]^=1;assert!(hardware::parse_registers(&corrupt).is_empty());let mut trailing=frame;trailing.push(0);assert!(hardware::parse_registers(&trailing).is_empty());}
    #[test]
    fn simulator_never_changes_another_send(){let mut sim=SimHardware::default();let before=sim.snapshot().unwrap();sim.write(25,3,-32.0).unwrap();let after=sim.snapshot().unwrap();let changes:Vec<_>=after.iter().filter(|(r,v)|before[r]!=**v).map(|(r,_)|*r).collect();assert_eq!(changes,vec![hardware::register(25,3).unwrap()]);}
    #[test]
    fn cross_aux_read_and_write_are_denied(){let app=app();for aux in [3,4]{let invite=create(&app,aux);let other=7-aux;assert_eq!(call(&app,context(&app,"GET",&format!("/api/state?aux={other}"),Some(token(&invite)),false),json!(null)).0,403);assert_eq!(call(&app,context(&app,"POST","/api/send",Some(token(&invite)),false),json!({"channel":0,"aux":other,"db":-40})).0,403);let (status,state)=call(&app,context(&app,"GET","/api/state",Some(token(&invite)),false),json!(null));assert_eq!(status,200);assert_eq!(state["aux"],aux);assert!(state.get("writeToken").is_none());}}
    #[test]
    fn revoking_one_access_keeps_the_other_active(){let app=app();let a=create(&app,3);let b=create(&app,4);assert_eq!(call(&app,context(&app,"POST","/api/admin/revoke",None,true),json!({"id":a["id"]})).0,200);assert_eq!(call(&app,context(&app,"GET","/api/state",Some(token(&a)),false),json!(null)).0,403);assert_eq!(call(&app,context(&app,"POST","/api/send",Some(token(&a)),false),json!({"channel":0,"aux":3,"db":-40})).0,403);assert_eq!(call(&app,context(&app,"GET","/api/state",Some(token(&b)),false),json!(null)).0,200);}
    #[test]
    fn links_are_stable_and_admin_only(){let app=app();let invite=create(&app,3);create(&app,4);let url=format!("/api/admin/invite?id={}",invite["id"].as_str().unwrap());let (status,recovered)=call(&app,context(&app,"GET",&url,None,true),json!(null));assert_eq!(status,200);assert_eq!(recovered["link"],invite["link"]);assert_eq!(call(&app,context(&app,"GET",&url,Some(token(&invite)),false),json!(null)).0,403);assert_eq!(call(&app,context(&app,"GET","/api/admin",Some(token(&invite)),false),json!(null)).0,403);let ctx=context(&app,"GET","/admin.html",None,false);assert_eq!(app.dispatch(&ctx,&[]).status,403);}
    #[test]
    fn stale_connection_and_concurrent_write_are_blocked(){let app=app();let invite=create(&app,3);app.writing.store(true,Ordering::Release);let body=json!({"channel":0,"aux":3,"db":-20});assert_eq!(call(&app,context(&app,"POST","/api/send",Some(token(&invite)),false),body.clone()).0,409);app.writing.store(false,Ordering::Release);app.cache.lock().unwrap().get_mut(&3).unwrap().updated=None;assert_eq!(call(&app,context(&app,"POST","/api/send",Some(token(&invite)),false),body).0,503);}
    #[test]
    fn write_updates_only_its_aux(){let app=app();let invite=create(&app,3);let (status,reply)=call(&app,context(&app,"POST","/api/send",Some(token(&invite)),false),json!({"channel":0,"aux":3,"db":-22}));assert_eq!(status,200);assert_eq!(reply["confirmed"],true);app.poll_once();let cache=app.cache.lock().unwrap();assert_eq!(cache[&3].channels[0]["db"],-22.0);assert_eq!(cache[&4].channels[0]["db"],-120.0);}
    #[test]
    fn malformed_duplicate_and_extra_write_fields_are_rejected(){let app=app();let ctx=context(&app,"POST","/api/send",None,true);for body in [r#"{"channel":false,"aux":3,"db":-20}"#,r#"{"channel":0,"aux":3,"db":-20,"reg":80}"#,r#"{"channel":0,"aux":3,"aux":4,"db":-20}"#,r#"{"channel":0,"aux":3,"db":NaN}"#]{assert_eq!(app.dispatch(&ctx,body.as_bytes()).status,400);}}
    #[test]
    fn origin_host_and_unknown_endpoints_are_rejected(){let app=app();let mut ctx=context(&app,"POST","/api/send",None,true);ctx.headers.remove("origin");assert_eq!(app.dispatch(&ctx,b"{}").status,403);ctx=context(&app,"GET","/api/admin",None,true);ctx.headers.insert("host".into(),"evil.example".into());assert_eq!(app.dispatch(&ctx,&[]).status,403);assert_eq!(app.dispatch(&context(&app,"GET","/bridge.py",None,true),&[]).status,404);}
    #[test]
    fn imported_credentials_keep_existing_links_without_disk_storage(){let app=app();let old="existing_secure_token_from_python_0123456789";let data=json!([{"id":"0123456789abcdef01234567","name":"Ana","aux":3,"ownChannel":23,"token":old,"remaining_seconds":60}]);assert_eq!(app.import_sessions(&serde_json::to_vec(&data).unwrap()).unwrap(),1);let (status,reply)=call(&app,context(&app,"GET","/api/state",Some(old),false),json!(null));assert_eq!(status,200);assert_eq!(reply["ownChannel"],23);let recovered=call(&app,context(&app,"GET","/api/admin/invite?id=0123456789abcdef01234567",None,true),json!(null)).1;assert!(recovered["link"].as_str().unwrap().ends_with(old));}
    #[test]
    fn expired_and_revoked_invites_cannot_be_recovered(){let app=app();let invite=create(&app,3);app.sessions.lock().unwrap().get_mut(invite["id"].as_str().unwrap()).unwrap().expires=Instant::now()-Duration::from_secs(1);let url=format!("/api/admin/invite?id={}",invite["id"].as_str().unwrap());assert_eq!(call(&app,context(&app,"GET",&url,None,true),json!(null)).0,404);assert_eq!(call(&app,context(&app,"GET","/api/state",Some(token(&invite)),false),json!(null)).0,403);}
    #[test]
    fn all_eight_aux_are_isolated_for_every_session(){
        let app=app();
        for aux in AUXS{
            let invite=create(&app,aux);
            let (status,state)=call(&app,context(&app,"GET","/api/state",Some(token(&invite)),false),json!(null));
            assert_eq!(status,200);assert_eq!(state["aux"],aux);assert_eq!(state["channels"][0]["name"],"Voz");
            for other in AUXS{if other==aux{continue;}
                assert_eq!(call(&app,context(&app,"GET",&format!("/api/state?aux={other}"),Some(token(&invite)),false),json!(null)).0,403);
                assert_eq!(call(&app,context(&app,"POST","/api/send",Some(token(&invite)),false),json!({"channel":0,"aux":other,"db":-40})).0,403);
            }
            assert_eq!(call(&app,context(&app,"POST","/api/send",Some(token(&invite)),false),json!({"channel":0,"aux":aux,"db":-40})).0,200);
        }
    }
    #[test]
    fn names_are_read_only_validated_and_not_markup(){
        let name=wire::build_frame(0x2e,b"\x17Guitarra\0");
        assert_eq!(hardware::parse_name(&name),Some((23,"Guitarra".into())));
        assert!(hardware::parse_name(&wire::build_frame(0x2f,b"\x17write")).is_none());
        assert!(hardware::parse_name(&wire::build_frame(0x2e,b"\x3cUnknown")).is_none());
        assert!(hardware::parse_name(&wire::build_frame(0x2e,b"\x17bad\nname")).is_none());
        assert!(hardware::parse_name(&wire::build_frame(0x2e,b"\x17\xff")).is_none());
        assert_eq!(hardware::parse_name(&wire::build_frame(0x2e,b"\x17\0")),Some((23,String::new())));
    }

}
