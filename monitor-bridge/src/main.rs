use axios24_monitor::{App,Config,Context,Reply,hardware::{Hardware,SimHardware,UdpHardware}};
use std::collections::BTreeMap;
use std::io::{self,Read};
use std::net::{Ipv4Addr,SocketAddr};
use std::sync::Arc;
use std::thread;
use std::time::{Duration,Instant};
use tiny_http::{Header,Request,Response,Server,StatusCode};

fn respond(request:Request,reply:Reply){
    let mut response=Response::from_data(reply.body).with_status_code(StatusCode(reply.status));
    for (key,value) in [
        ("Content-Type",reply.content_type),
        ("Cache-Control","no-store"),
        ("X-Content-Type-Options","nosniff"),
        ("Referrer-Policy","no-referrer"),
        ("Content-Security-Policy","default-src 'self'; style-src 'self' 'unsafe-inline'; script-src 'self'; connect-src 'self'; img-src 'self' data:; frame-ancestors 'none'")
    ]{response.add_header(Header::from_bytes(key,value).unwrap());}
    let _=request.respond(response);
}
fn reject(request:Request,status:u16,message:&str){respond(request,Reply{status,body:serde_json::to_vec(&serde_json::json!({"error":message})).unwrap(),content_type:"application/json; charset=utf-8"});}
fn serve(app:Arc<App>,server:Arc<Server>){
    while let Ok(mut request)=server.recv(){
        let Some(peer)=request.remote_addr().map(|a|a.ip()) else {reject(request,403,"Origem inválida");continue;};
        let mut headers=BTreeMap::new();let mut duplicate=false;
        for header in request.headers(){
            let key=header.field.as_str().as_str().to_ascii_lowercase();
            if headers.contains_key(&key) && ["host","origin","content-length","transfer-encoding","authorization","x-axios-token","content-type"].contains(&key.as_str()){duplicate=true;}
            headers.insert(key,header.value.as_str().to_string());
        }
        if duplicate{reject(request,400,"Cabeçalhos duplicados");continue;}
        let ctx=Context{method:request.method().as_str().to_string(),url:request.url().to_string(),peer,headers};
        let mut body=Vec::new();
        if ctx.method=="POST"{
            let Some(length)=request.body_length().filter(|&length|length>0&&length<=1024) else{reject(request,400,"Corpo inválido");continue;};
            if request.as_reader().take(length as u64).read_to_end(&mut body).is_err() || body.len()!=length{reject(request,400,"Corpo incompleto");continue;}
        }
        respond(request,app.dispatch(&ctx,&body));
    }
}
fn run()->Result<(),String>{
    let mut port=8768;let mut lan=None;let mut mixer:Option<SocketAddr>=None;let mut simulate=false;let mut import=false;
    let mut args=std::env::args().skip(1);
    while let Some(arg)=args.next(){match arg.as_str(){
        "--port"=>port=args.next().ok_or("Falta porta")?.parse::<u16>().map_err(|_|"Porta inválida")?,
        "--lan"=>{let ip=args.next().ok_or("Falta IPv4")?.parse::<Ipv4Addr>().map_err(|_|"IPv4 inválido")?;if !ip.is_private()||ip.is_loopback()||ip.is_unspecified(){return Err("Use um IPv4 privado deste computador".into());}lan=Some(ip);},
        "--mixer"=>{mixer=Some(args.next().ok_or("Falta destino")?.parse::<SocketAddr>().map_err(|_|"Use IPv4:porta para a mesa")?);if !mixer.unwrap().is_ipv4(){return Err("A mesa requer IPv4".into());}},
        "--simulate"=>simulate=true,
        "--import-sessions-stdin"=>import=true,
        "--help"=>{println!("axios24-monitor [--lan IPv4] [--mixer IPv4:porta] [--port 8768] [--simulate] [--import-sessions-stdin]");return Ok(());},
        _=>return Err(format!("Argumento desconhecido: {arg}")),
    }}
    if port==0{return Err("Porta inválida".into());}
    let mixer=if simulate{mixer.unwrap_or("127.0.0.1:8086".parse().unwrap())}else{mixer.ok_or("Informe --mixer IPv4:porta para conectar a mesa")?};
    // Bind listeners before acquiring any device state or starting a worker.
    let local=Arc::new(Server::http((Ipv4Addr::LOCALHOST,port)).map_err(|_|"Não foi possível abrir a porta local; feche a ponte anterior")?);
    let network=if let Some(ip)=lan{Some(Arc::new(Server::http((ip,port)).map_err(|_|"Não foi possível abrir o endereço LAN")?))}else{None};
    let hardware:Box<dyn Hardware>=if simulate{Box::<SimHardware>::default()}else{Box::new(UdpHardware::new(mixer).map_err(|_|"Falha ao abrir UDP")?)};
    let app=Arc::new(App::new(Config{port,lan,simulate},hardware)?);
    if import{
        let mut bytes=Vec::new();io::stdin().take(65537).read_to_end(&mut bytes).map_err(|_|"Falha na transferência dos acessos")?;
        let count=app.import_sessions(&bytes).map_err(|_|"Transferência de acessos recusada")?;
        println!("Acessos transferidos: {count}");
        bytes.fill(0);
    }
    let poller=app.clone();thread::spawn(move||loop{let start=Instant::now();poller.poll_once();thread::sleep(Duration::from_secs(1).saturating_sub(start.elapsed()));});
    let mut workers=Vec::new();
    for server in [Some(local),network].into_iter().flatten(){for _ in 0..8{let app=app.clone();let server=server.clone();workers.push(thread::spawn(move||serve(app,server)));}}
    println!("Monitor Rust iniciado{}",if simulate{" em SIMULACAO"}else{""});
    println!("Administrador: http://127.0.0.1:{port}/admin.html");
    for worker in workers{let _=worker.join();}Ok(())
}
fn main(){if let Err(error)=run(){eprintln!("{error}");std::process::exit(1);}}
