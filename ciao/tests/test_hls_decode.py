# SPDX-License-Identifier: MIT
"""Decode synthetic HLS with production FFmpeg, including extensionless URLs."""
from pathlib import Path
import http.server
import subprocess
import sys
import tempfile
import threading


def main():
    probe, encoder = sys.argv[1:3]
    with tempfile.TemporaryDirectory(prefix='ciao-hls-decode-') as folder:
        segment = Path(folder) / 'sample.ts'
        subprocess.run([encoder, '-hide_banner', '-loglevel', 'error', '-y',
                        '-f', 'lavfi', '-i', 'testsrc2=size=320x180:rate=24',
                        '-f', 'lavfi', '-i', 'sine=frequency=440:sample_rate=48000',
                        '-t', '2', '-c:v', 'libx264', '-threads', '1', '-preset', 'ultrafast',
                        '-pix_fmt', 'yuv420p', '-g', '24', '-c:a', 'aac', '-b:a', '96k',
                        '-f', 'mpegts', str(segment)], check=True)
        media = segment.read_bytes()

        class Fixture(http.server.BaseHTTPRequestHandler):
            def log_message(self, *args):
                pass

            def do_GET(self):
                path = self.path.split('?', 1)[0]
                if path in ['/normal.m3u8', '/youtube.m3u8']:
                    location = '/sample.ts' if path == '/normal.m3u8' else '/videoplayback/govp/0/gosq/0'
                    data = ('#EXTM3U\n#EXT-X-VERSION:3\n#EXT-X-TARGETDURATION:2\n'
                            '#EXT-X-MEDIA-SEQUENCE:0\n#EXT-X-PLAYLIST-TYPE:VOD\n'
                            f'#EXTINF:2,\nhttp://127.0.0.1:{self.server.server_port}{location}\n'
                            '#EXT-X-ENDLIST\n').encode()
                    kind = 'application/vnd.apple.mpegurl'
                elif path in ['/sample.ts', '/videoplayback/govp/0/gosq/0']:
                    data, kind = media, 'application/octet-stream'
                else:
                    self.send_error(404)
                    return
                self.send_response(200)
                self.send_header('Content-Type', kind)
                self.send_header('Content-Length', str(len(data)))
                self.end_headers()
                try:
                    self.wfile.write(data)
                except (BrokenPipeError, ConnectionResetError):
                    pass

        server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Fixture)
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try:
            def run(path, picky=None):
                command = [probe, f'http://127.0.0.1:{server.server_port}/{path}']
                if picky is not None:
                    command.append(picky)
                return subprocess.run(command,
                                      capture_output=True, text=True, timeout=30)

            normal = run('normal.m3u8', '1')
            assert normal.returncode == 0, normal.stdout + normal.stderr
            print('PASS conventional HLS decoded video and audio frames')
            old = run('youtube.m3u8', '1')
            assert old.returncode != 0, 'Previous extension policy did not reproduce rejection'
            assert 'streams=0' in old.stdout or 'FAIL open input' in old.stdout, old.stdout + old.stderr
            print('PASS reproduced previous rejection of extensionless YouTube-style segments')
            fixed = run('youtube.m3u8')
            assert fixed.returncode == 0, fixed.stdout + fixed.stderr
            assert 'DECODE video_frames=' in fixed.stdout, fixed.stdout
            print('PASS production HLS options decoded extensionless video and audio frames')
        finally:
            server.shutdown()
            server.server_close()


if __name__ == '__main__':
    main()
