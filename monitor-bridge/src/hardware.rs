use std::collections::BTreeMap;
use std::io;
use std::net::{SocketAddr,UdpSocket};
use std::thread;
use std::time::{Duration,Instant};
use crate::wire;
use crate::AUXS;

pub trait Hardware: Send {
    fn snapshot(&mut self)->io::Result<BTreeMap<u16,u16>>;
    fn write(&mut self,channel:u8,aux:u8,db:f64)->io::Result<f64>;
    fn names(&self)->BTreeMap<u8,String>{BTreeMap::new()}
}
pub fn register(channel:u8,aux:u8)->Option<u16>{
    (channel<26 && AUXS.contains(&aux)).then(||0x40+channel as u16*0x3e+0x0d+aux as u16-1)
}
pub fn registers()->Vec<u16>{
    let mut out:Vec<_>=AUXS.iter().flat_map(|&aux|(0..26).map(move|ch|register(ch,aux).unwrap())).collect();out.sort_unstable();out
}
pub fn decode_db(raw:u16)->f64{let mag=raw&0x3fff;if mag==0{-120.0}else{((mag as f64-1200.0)/10.0).clamp(-120.0,10.0)}}
pub fn encode_db(original:u16,db:f64)->io::Result<u16>{
    if !db.is_finite() || !(-120.0..=0.0).contains(&db){return Err(io::Error::new(io::ErrorKind::InvalidInput,"invalid level"));}
    let mag=if db<=-119.5{0}else{((db*10.0).round() as i32+1200) as u16};Ok((original&0xc000)|mag)
}
pub fn verified(data:&[u8])->Option<(u8,&[u8])>{
    if data.len()<5{return None;}
    let offset=if data[1]==255&&data[2]==255{262}else{data[1] as usize};
    if data.len()!=offset+2{return None;}
    wire::parse_frame(data)
}
pub fn parse_registers(data:&[u8])->BTreeMap<u16,u16>{
    let Some((6,payload))=verified(data) else{return BTreeMap::new();};
    if payload.len()%4!=0{return BTreeMap::new();}
    let allowed=registers();
    payload.chunks_exact(4).filter_map(|p|{let reg=u16::from_be_bytes([p[0],p[1]]);let val=u16::from_be_bytes([p[2],p[3]]);allowed.contains(&reg).then_some((reg,val))}).collect()
}
pub fn parse_name(data:&[u8])->Option<(u8,String)>{
    let (0x2e,payload)=verified(data)? else{return None;};
    let (&channel,bytes)=payload.split_first()?;
    if channel>=26 || bytes.len()>128{return None;}
    let name=std::str::from_utf8(bytes).ok()?.trim_matches('\0').trim();
    if name.chars().count()>64 || name.chars().any(|c|c.is_control()){return None;}
    Some((channel,name.to_string()))
}
fn timeout()->io::Error{io::Error::new(io::ErrorKind::TimedOut,"mixer response not confirmed")}
pub struct UdpHardware { socket:UdpSocket,target:SocketAddr,names:BTreeMap<u8,String>,next_name:u8 }
impl UdpHardware {
    pub fn new(target:SocketAddr)->io::Result<Self>{
        let socket=UdpSocket::bind("0.0.0.0:0")?;socket.set_read_timeout(Some(Duration::from_millis(120)))?;Ok(Self{socket,target,names:BTreeMap::new(),next_name:0})
    }
    fn identify(&self)->io::Result<()>{
        self.socket.send_to(&wire::build_frame(0,&[0]),self.target)?;
        let end=Instant::now()+Duration::from_millis(1200);let mut buf=[0;4096];
        while Instant::now()<end {
            match self.socket.recv_from(&mut buf){
                Ok((n,peer)) if peer==self.target=>{
                    if let Some((0,p))=verified(&buf[..n]){if p.len()>=5 && p[1..3]==[0xe0,1]{return Ok(());}}
                },
                Ok(_)=>{},
                Err(e) if [io::ErrorKind::WouldBlock,io::ErrorKind::TimedOut].contains(&e.kind())=>{},
                Err(e)=>return Err(e),
            }
        }Err(timeout())
    }
    fn read(&self,reg:u16)->io::Result<u16>{
        self.socket.send_to(&wire::build_param_read_frame(&[reg]),self.target)?;
        let end=Instant::now()+Duration::from_millis(1200);let mut buf=[0;4096];
        while Instant::now()<end {
            match self.socket.recv_from(&mut buf){
                Ok((n,peer)) if peer==self.target=>{if let Some(&value)=parse_registers(&buf[..n]).get(&reg){return Ok(value);}},
                Ok(_)=>{},
                Err(e) if [io::ErrorKind::WouldBlock,io::ErrorKind::TimedOut].contains(&e.kind())=>{},
                Err(e)=>return Err(e),
            }
        }Err(timeout())
    }
}
impl Hardware for UdpHardware {
    fn snapshot(&mut self)->io::Result<BTreeMap<u16,u16>>{
        let regs=registers();let mut buf=[0;4096];let mut values=BTreeMap::new();
        // Keep replies below the short-frame length limit: 52 pairs per response.
        for chunk in regs.chunks(52){
            self.socket.send_to(&wire::build_param_read_frame(chunk),self.target)?;
            let end=Instant::now()+Duration::from_millis(180);
            while Instant::now()<end {
                match self.socket.recv_from(&mut buf){
                    Ok((n,peer)) if peer==self.target=>{
                        values.extend(parse_registers(&buf[..n]));
                        if let Some((ch,name))=parse_name(&buf[..n]){self.names.insert(ch,name);}
                        if chunk.iter().all(|reg|values.contains_key(reg)){break;}
                    },
                    Ok(_)=>{},
                    Err(e) if [io::ErrorKind::WouldBlock,io::ErrorKind::TimedOut].contains(&e.kind())=>{},
                    Err(e)=>return Err(e),
                }
            }
        }
        // Four names per cycle: bounded work, all 26 refreshed about every 7 seconds.
        let pending:Vec<_>=(0..4).map(|i|(self.next_name+i)%26).collect();
        self.next_name=(self.next_name+4)%26;
        for &ch in &pending{self.socket.send_to(&wire::build_frame(0x2e,&[ch]),self.target)?;}
        let end=Instant::now()+Duration::from_millis(120);let mut seen=std::collections::BTreeSet::new();
        while Instant::now()<end{
            match self.socket.recv_from(&mut buf){
                Ok((n,peer)) if peer==self.target=>{
                    values.extend(parse_registers(&buf[..n]));
                    if let Some((ch,name))=parse_name(&buf[..n]){self.names.insert(ch,name);seen.insert(ch);}
                    if pending.iter().all(|ch|seen.contains(ch)){break;}
                },
                Ok(_)=>{},
                Err(e) if [io::ErrorKind::WouldBlock,io::ErrorKind::TimedOut].contains(&e.kind())=>{},
                Err(e)=>return Err(e),
            }
        }
        Ok(values)
    }
    fn names(&self)->BTreeMap<u8,String>{self.names.clone()}
    fn write(&mut self,channel:u8,aux:u8,db:f64)->io::Result<f64>{
        let reg=register(channel,aux).ok_or_else(||io::Error::new(io::ErrorKind::InvalidInput,"invalid destination"))?;
        encode_db(0,db)?;self.identify()?;
        let original=self.read(reg)?;let target=encode_db(original,db)?;
        self.socket.send_to(&wire::build_param_write_frame(&[(reg,target)]),self.target)?;
        let end=Instant::now()+Duration::from_millis(1500);
        while Instant::now()<end {let actual=self.read(reg)?;if actual==target{return Ok(decode_db(actual));}thread::sleep(Duration::from_millis(50));}
        Err(timeout())
    }
}
pub struct SimHardware { pub values:BTreeMap<u16,u16> }
impl Default for SimHardware{fn default()->Self{Self{values:registers().into_iter().map(|reg|(reg,0)).collect()}}}
impl Hardware for SimHardware {
    fn names(&self)->BTreeMap<u8,String>{BTreeMap::from([(0,"Voz".into()),(23,"Guitarra".into())])}
    fn snapshot(&mut self)->io::Result<BTreeMap<u16,u16>>{Ok(self.values.clone())}
    fn write(&mut self,channel:u8,aux:u8,db:f64)->io::Result<f64>{
        let reg=register(channel,aux).ok_or_else(||io::Error::new(io::ErrorKind::InvalidInput,"invalid destination"))?;
        let target=encode_db(self.values[&reg],db)?;self.values.insert(reg,target);Ok(decode_db(target))
    }
}
