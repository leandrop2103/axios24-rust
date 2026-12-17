"""Black-box contract tests. Starts only the Rust simulator, never a physical mixer."""
import argparse
import concurrent.futures
import http.client
import json
import pathlib
import socket
import subprocess
import time
import unittest

BINARY = None
class Contract(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with socket.socket() as sock:
            sock.bind(('127.0.0.1',0));cls.port=sock.getsockname()[1]
        cls.process=subprocess.Popen([str(BINARY),'--simulate','--port',str(cls.port)],stdout=subprocess.DEVNULL,stderr=subprocess.PIPE)
        cls.base='http://127.0.0.1:'+str(cls.port)
        for _ in range(100):
            if cls.process.poll() is not None:
                raise RuntimeError('Rust simulator exited: '+cls.process.stderr.read().decode(errors='replace'))
            try:
                status,state=cls.request('/api/admin')
                if status==200 and state['connected']:
                    cls.admin=state['token'];break
            except OSError:pass
            time.sleep(.05)
        else:cls.process.terminate();raise RuntimeError('Rust simulator did not become ready')
    @classmethod
    def tearDownClass(cls):
        cls.process.terminate();cls.process.wait(timeout=5);cls.process.stderr.close()
    @classmethod
    def request(cls,path,body=None,token=None,admin=False,origin=True,raw=None):
        conn=http.client.HTTPConnection('127.0.0.1',cls.port,timeout=8)
        headers={}
        if token:headers['Authorization']='Bearer '+token
        if admin:headers['X-Axios-Token']=cls.admin
        if body is not None or raw is not None:
            headers['Content-Type']='application/json'
            if origin:headers['Origin']=cls.base
        conn.request('POST' if body is not None or raw is not None else 'GET',path,body=raw if raw is not None else json.dumps(body) if body is not None else None,headers=headers)
        response=conn.getresponse();status=response.status;data=response.read();response_headers=dict(response.getheaders());conn.close()
        if response_headers.get('Content-Type','').startswith('application/json'):data=json.loads(data)
        return status,data
    def create(self,aux):
        status,invite=self.request('/api/admin/create',{'name':'Ana' if aux==3 else 'Cris','aux':aux,'ownChannel':(aux+18)%26},admin=True)
        self.assertEqual(status,201);return invite,invite['link'].split('#session=')[1]
    def test_assets_and_offline_qr_are_embedded(self):
        for path,marker in [('/admin.html',b'invite-qr'),('/monitor.js',b'auxNumber'),('/monitor.css',b'session-select'),('/vendor/qrcode-generator.js',b'createDataURL')]:
            status,data=self.request(path);self.assertEqual(status,200);self.assertIn(marker,data)
        self.assertEqual(self.request('/../Cargo.toml')[0],404)
    def test_two_musicians_can_read_in_parallel_but_never_cross_aux(self):
        a,ta=self.create(3);b,tb=self.create(4)
        try:
            with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:
                reads=list(pool.map(lambda token:self.request('/api/state',token=token),(ta,tb)))
            self.assertEqual([r[1]['aux'] for r in reads],[3,4])
            self.assertTrue(all(r[1]['simulation'] and r[1]['backend']=='rust' for r in reads))
            for token,aux in [(ta,3),(tb,4)]:
                self.assertNotIn('writeToken',self.request('/api/state',token=token)[1])
                self.assertEqual(self.request('/api/state?aux='+str(7-aux),token=token)[0],403)
                self.assertEqual(self.request('/api/send',{'channel':0,'aux':7-aux,'db':-40},token=token)[0],403)
            self.assertEqual(self.request('/api/send',{'channel':1,'aux':3,'db':-24},token=ta)[0],200)
            self.assertEqual(self.request('/api/state',token=ta)[1]['channels'][1]['db'],-24)
            self.assertEqual(self.request('/api/state',token=tb)[1]['channels'][1]['db'],-120)
        finally:
            for access in (a,b):self.request('/api/admin/revoke',{'id':access['id']},admin=True)
    def test_original_invite_is_recoverable_and_revocation_is_enforced(self):
        invite,token=self.create(3)
        path='/api/admin/invite?id='+invite['id']
        self.assertEqual(self.request(path,admin=True)[1]['link'],invite['link'])
        self.assertEqual(self.request(path)[0],403)
        self.assertEqual(self.request('/api/admin/revoke',{'id':invite['id']},admin=True)[0],200)
        self.assertEqual(self.request('/api/state',token=token)[0],403)
        self.assertEqual(self.request(path,admin=True)[0],404)
        self.assertEqual(self.request('/api/send',{'channel':0,'aux':3,'db':-10},token=token)[0],403)
    def test_origin_schema_and_unsupported_aux(self):
        self.assertEqual(self.request('/api/send',{'channel':0,'aux':3,'db':-10},admin=True,origin=False)[0],403)
        for body in ({'channel':0,'aux':9,'db':-10},{'channel':True,'aux':3,'db':-10},{'channel':0,'aux':3,'db':float('nan')},{'channel':0,'aux':3,'db':-10,'reg':80}):
            self.assertEqual(self.request('/api/send',body,admin=True)[0],400)
        self.assertEqual(self.request('/api/send',raw='{"channel":0,"aux":3,"aux":4,"db":-10}',admin=True)[0],400)

    def test_stdin_handoff_keeps_an_existing_musician_credential(self):
        with socket.socket() as sock:
            sock.bind(('127.0.0.1',0));port=sock.getsockname()[1]
        token='existing_python_credential_0123456789abcdef'
        transfer=[{'id':'0123456789abcdef01234567','name':'Ana','aux':3,'ownChannel':23,'token':token,'remaining_seconds':60}]
        process=subprocess.Popen([str(BINARY),'--simulate','--port',str(port),'--import-sessions-stdin'],stdin=subprocess.PIPE,stdout=subprocess.DEVNULL,stderr=subprocess.PIPE)
        try:
            process.stdin.write(json.dumps(transfer).encode());process.stdin.close()
            for _ in range(100):
                if process.poll() is not None:raise RuntimeError('Handoff process exited')
                try:
                    conn=http.client.HTTPConnection('127.0.0.1',port,timeout=2)
                    conn.request('GET','/api/state',headers={'Authorization':'Bearer '+token})
                    response=conn.getresponse();state=json.loads(response.read());conn.close()
                    if response.status==200:
                        self.assertEqual(state['aux'],3);self.assertEqual(state['ownChannel'],23)
                        self.assertEqual(state['backend'],'rust');break
                except OSError:pass
                time.sleep(.05)
            else:self.fail('Existing credential was not transferred')
        finally:
            process.terminate();process.wait(timeout=5);process.stderr.close()

    def test_all_aux_are_available_and_names_follow_the_hardware(self):
        state=self.request('/api/admin')[1]
        self.assertEqual(state['availableAux'],list(range(1,9)))
        self.assertEqual(state['channelNames']['23'],'Guitarra')
        accesses=[]
        try:
            for aux in range(1,9):
                invite,token=self.create(aux);accesses.append(invite)
                status,state=self.request('/api/state',token=token)
                self.assertEqual(status,200);self.assertEqual(state['aux'],aux)
                self.assertEqual(len(state['channels']),26)
                self.assertEqual(state['channels'][23]['name'],'Guitarra')
                for other in range(1,9):
                    if other==aux:continue
                    self.assertEqual(self.request('/api/state?aux='+str(other),token=token)[0],403)
                    self.assertEqual(self.request('/api/send',{'channel':0,'aux':other,'db':-40},token=token)[0],403)
        finally:
            for access in accesses:self.request('/api/admin/revoke',{'id':access['id']},admin=True)

if __name__=='__main__':
    parser=argparse.ArgumentParser();parser.add_argument('--binary',required=True)
    args=parser.parse_args();BINARY=pathlib.Path(args.binary).resolve()
    unittest.main(argv=['http_contract.py'])
