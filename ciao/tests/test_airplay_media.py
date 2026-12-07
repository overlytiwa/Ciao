# SPDX-License-Identifier: MIT
# Build-only integration test. Does not advertise or touch installed Ciao.
from pathlib import Path
import http.client,plistlib,subprocess,time,uuid,gzip,threading,http.server,sys,argparse,shutil
parser=argparse.ArgumentParser()
parser.add_argument('--work-dir',type=Path,default=Path(__file__).resolve().parents[2]/'work')
parser.add_argument('--ffmpeg',default=shutil.which('ffmpeg'))
parser.add_argument('--fixture-dir',type=Path)
parser.add_argument('--alternate-hdr',type=Path)
parser.add_argument('--prefer-sdr',action='store_true')
parser.add_argument('--expect-video',choices=['h264','pq','hlg'])
args=parser.parse_args()
work=args.work_dir.resolve()
work.mkdir(parents=True,exist_ok=True)
fixture=args.fixture_dir.resolve() if args.fixture_dir else work/'hls-synthetic'
fixture.mkdir(exist_ok=True)
if not (fixture/'original.m3u8').exists():
    if not args.ffmpeg:raise SystemExit('Install an ffmpeg CLI on the build computer, or pass --ffmpeg.')
    subprocess.run([args.ffmpeg,'-hide_banner','-loglevel','error','-y','-f','lavfi','-i',
        'testsrc2=size=1280x720:rate=30','-f','lavfi','-i','sine=frequency=440:sample_rate=48000',
        '-t','20','-c:v','libx264','-preset','ultrafast','-tune','zerolatency','-threads','2',
        '-pix_fmt','yuv420p','-g','60','-c:a','aac','-b:a','128k','-f','hls','-hls_time','10',
        '-hls_list_size','0','-hls_segment_filename',str(fixture/'segment%d.ts'),str(fixture/'original.m3u8')],check=True)
session=str(uuid.uuid4());port=39583
fixture_server=None
variants={'sdr':fixture}
if args.alternate_hdr:variants['hdr']=args.alternate_hdr.resolve()
for folder in variants.values():
    for filename in ['original.m3u8','segment0.ts','segment1.ts']:
        if not (folder/filename).exists():raise SystemExit(f'Missing HLS fixture: {folder/filename}')
class Fixture(http.server.BaseHTTPRequestHandler):
    def log_message(self,*args):pass
    def do_GET(self):
        route=self.path.split('?',1)[0]
        compressed=False
        if route=='/sample.m3u8' and args.alternate_hdr:
            playlist='#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=8000000,RESOLUTION=1280x720,CODECS="hvc1.2.4.L93.B0,mp4a.40.2",VIDEO-RANGE=PQ\n/hdr.m3u8\n#EXT-X-STREAM-INF:BANDWIDTH=3000000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2",VIDEO-RANGE=SDR\n/sdr.m3u8\n'
            data=gzip.compress(playlist.encode());kind='application/vnd.apple.mpegurl';compressed=True
        elif route in ['/sample.m3u8','/sdr.m3u8','/hdr.m3u8']:
            name='hdr' if route=='/hdr.m3u8' else 'sdr'
            if name not in variants:self.send_error(404);return
            intervals=[line.split(':',1)[1].rstrip(',') for line in (variants[name]/'original.m3u8').read_text().splitlines() if line.startswith('#EXTINF:')][:2]
            playlist='#EXTM3U\n#EXT-X-VERSION:3\n#EXT-X-TARGETDURATION:11\n#EXT-X-MEDIA-SEQUENCE:0\n#EXT-X-PLAYLIST-TYPE:VOD\n'+''.join(f'#EXTINF:{length},\n/{name}/segment{i}.ts\n' for i,length in enumerate(intervals))+'#EXT-X-ENDLIST\n'
            data=gzip.compress(playlist.encode());kind='application/vnd.apple.mpegurl';compressed=True
        else:
            parts=route.strip('/').split('/')
            if len(parts)!=2 or parts[0] not in variants or parts[1] not in ['segment0.ts','segment1.ts']:
                self.send_error(404);return
            data=(variants[parts[0]]/parts[1]).read_bytes();kind='video/mp2t'
        self.send_response(200);self.send_header('Content-Type',kind);self.send_header('Content-Length',str(len(data)))
        if compressed:self.send_header('Content-Encoding','gzip')
        self.end_headers();self.wfile.write(data)
fixture_server=http.server.ThreadingHTTPServer(('127.0.0.1',0),Fixture)
threading.Thread(target=fixture_server.serve_forever,daemon=True).start()
sample=f'http://127.0.0.1:{fixture_server.server_port}/sample.m3u8'

def request(method,path,body=b'',kind=None):
    connection=http.client.HTTPConnection('127.0.0.1',port,timeout=15)
    headers={'X-Apple-Session-ID':session,'Connection':'close'}
    if kind:headers['Content-Type']=kind
    connection.request(method,path,body=body,headers=headers)
    response=connection.getresponse();data=response.read();status=response.status;connection.close()
    return status,data
log=work/'airplay-media-test.log'
with log.open('w',encoding='utf-8') as output:
    process=subprocess.Popen([str(work/'build/win_native/airplay_media_test.exe'),str(port),str(work/'airplay-test.pem'),'65','sdr' if args.prefer_sdr else 'auto'],stdout=output,stderr=subprocess.STDOUT,creationflags=subprocess.CREATE_NO_WINDOW)
    try:
        deadline=time.monotonic()+15
        while True:
            try:
                status,data=request('GET','/server-info')
                assert status==200,(status,data)
                server=plistlib.loads(data);break
            except (ConnectionError,OSError):
                if time.monotonic()>deadline:raise
                time.sleep(.2)
        print('PASS AirPlay /server-info:',server)
        status,_=request('POST','/rate?malformed')
        assert status==400,status
        status,_=request('POST','/play',b'Content-Location: file:///C:/Windows/win.ini\r\nStart-Position: 0\r\n','text/parameters')
        assert status==400,status
        body=plistlib.dumps({'uuid':str(uuid.uuid4()),'Content-Location':sample,'Start-Position-Seconds':0.0,'clientProcName':'Safari'},fmt=plistlib.FMT_BINARY)
        status,data=request('POST','/play',body,'application/x-apple-binary-plist');assert status==200,(status,data)
        deadline=time.monotonic()+45
        while True:
            status,data=request('GET','/playback-info');assert status==200,status
            info=plistlib.loads(data) if data else {}
            if info.get('readyToPlay'):break
            if time.monotonic()>deadline:raise AssertionError(('media never became ready',info))
            time.sleep(.3)
        print('PASS non-mirroring HTTP/HLS playback ready:',info)
        time.sleep(3)
        assert request('POST','/rate?value=0')[0]==200
        first=plistlib.loads(request('GET','/playback-info')[1]);time.sleep(.6)
        second=plistlib.loads(request('GET','/playback-info')[1])
        assert second['rate']==0 and abs(second['position']-first['position'])<.35,(first,second)
        print('PASS AirPlay pause')
        assert request('POST','/scrub?position=8')[0]==200
        assert request('POST','/rate?value=1')[0]==200
        time.sleep(4)
        info=plistlib.loads(request('GET','/playback-info')[1]);assert info['readyToPlay'] and info['rate']==1 and info['position']>=8,info
        print('PASS AirPlay seek/resume:',info)
        assert request('POST','/stop')[0]==200
        code=process.wait(timeout=20);assert code==0,code
        print('PASS real AirPlay HTTP play/pause/seek/stop with native video/audio playback')
    finally:
        if process.poll() is None:
            try:request('POST','/stop')
            except Exception:pass
            try:process.wait(timeout=15)
            except subprocess.TimeoutExpired:process.terminate();process.wait(timeout=5)

if fixture_server:fixture_server.shutdown();fixture_server.server_close()

if args.expect_video:
    native_log=log.read_text(encoding='utf-8')
    marker={'h264':'AirPlay media: H.264','pq':'video color: PQ/HDR10 10-bit','hlg':'video color: HLG 10-bit'}[args.expect_video]
    assert marker in native_log,('expected video path not used',marker)
    print('PASS expected video path:',args.expect_video)
