# SPDX-License-Identifier: MIT
"""Replay iOS video pairing and YouTube FCUP without external media or a GPU."""
import contextlib
from pathlib import Path
import plistlib
import socket
import subprocess
import sys
import tempfile
import time
import uuid


class Connection:
    def __init__(self, port):
        self.socket = socket.create_connection(('127.0.0.1', port), timeout=3)
        self.reader = self.socket.makefile('rb')

    def close(self):
        self.reader.close()
        self.socket.close()

    def send(self, method, path, body=b'', headers=None, protocol='HTTP/1.1'):
        fields = {'Content-Length': str(len(body)), **(headers or {})}
        head = f'{method} {path} {protocol}\r\n' + ''.join(f'{k}: {v}\r\n' for k, v in fields.items()) + '\r\n'
        self.socket.sendall(head.encode() + body)

    def receive(self):
        first = self.reader.readline().decode().strip()
        assert first, 'Connection closed before its response'
        headers = {}
        while True:
            line = self.reader.readline()
            assert line, 'Connection closed in response headers'
            if line == b'\r\n':
                break
            key, value = line.decode().split(':', 1)
            headers[key.lower()] = value.strip()
        body = self.reader.read(int(headers.get('content-length', 0)))
        return first, headers, body


def exercise(port, sender):
    session = str(uuid.uuid4())
    headers = {'X-Apple-Session-ID': session}
    with contextlib.ExitStack() as stack:
        def connect():
            connection = Connection(port)
            stack.callback(connection.close)
            return connection

        # Keep RAOP alive: video pairing must not replace or conflict with it.
        audio = connect()
        audio.send('OPTIONS', '*', headers={'CSeq': '1'}, protocol='RTSP/1.0')
        assert audio.receive()[0] == 'RTSP/1.0 200 OK'
        control = connect()
        control.send('POST', '/pair-setup', bytes(range(32)), protocol='RTSP/1.0')
        first, _, data = control.receive()
        assert first == 'RTSP/1.0 200 OK' and len(data) == 32, (first, len(data))
        # First legacy pair-verify step, with synthetic X25519/Ed25519 public keys.
        control.send('POST', '/pair-verify', b'\x01\x00\x00\x00' + bytes(range(1, 33)) * 2, protocol='RTSP/1.0')
        first, _, data = control.receive()
        assert first == 'RTSP/1.0 200 OK' and len(data) == 96, (first, len(data))
        audio.send('OPTIONS', '*', headers={'CSeq': '2'}, protocol='RTSP/1.0')
        assert audio.receive()[1]['cseq'] == '2'
        print('PASS RTSP video pairing without CSeq alongside active RAOP')

        control.send('GET', '/server-info', headers=headers, protocol='HTTP/1.0')
        first, _, data = control.receive()
        assert first == 'HTTP/1.0 200 OK' and plistlib.loads(data)['features'] & 16
        print('PASS HTTP/1.0 video discovery')

        control.send('POST', '/fp-setup2', headers=headers)
        assert control.receive()[0] == 'HTTP/1.1 421 Misdirected Request'
        print('PASS protected-video request rejected safely')

        reverse = connect()
        reverse.send('POST', '/reverse', headers={**headers, 'Connection': 'Upgrade', 'Upgrade': 'PTTH/1.0', 'X-Apple-Purpose': 'event'})
        assert reverse.receive()[0] == 'HTTP/1.1 101 Switching Protocols'
        source = 'mlhls://fixture'
        master_name = 'master.m3u8' if sender == 'YouTube' else 'playlist.m3u8?token=example'
        master_url = source + '/' + master_name
        payload = {'uuid': str(uuid.uuid4()), 'Content-Location': master_url,
                   'Start-Position-Seconds': 2.5, 'clientProcName': sender}
        kind = {**headers, 'Content-Type': 'application/x-apple-binary-plist'}
        control.send('POST', '/play', plistlib.dumps(payload, fmt=plistlib.FMT_BINARY), kind)
        assert control.receive()[0] == 'HTTP/1.1 200 OK'
        def assert_loading():
            control.send('GET', '/playback-info', headers=headers)
            first, _, data = control.receive()
            assert first == 'HTTP/1.1 200 OK' and data, 'Playback query ended the loading session'
            pending = plistlib.loads(data)
            assert not pending['readyToPlay'] and pending['duration'] >= 0, pending
        # The iPhone can poll before returning any playlist. This must use
        # the production backend's loading state and keep the session open.
        for _ in range(3):
            assert_loading()
            time.sleep(.05)
        print('PASS production backend remains loading before player creation')
        master = f'#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=1000000,RESOLUTION=640x360,CODECS="avc1.64001f,mp4a.40.2"\n{source}/media.m3u8\n'
        media = '#EXTM3U\n#EXT-X-TARGETDURATION:10\n#EXT-X-MEDIA-SEQUENCE:0\n#EXTINF:10,\nhttps://example.test/one.ts\n#EXTINF:10,\nhttps://example.test/two.ts\n#EXT-X-ENDLIST\n'
        for name, manifest in [('master', master), ('media', media)]:
            assert_loading()
            first, _, data = reverse.receive()
            assert first == 'POST /event HTTP/1.1', first
            event = plistlib.loads(data)['request']
            expected_url = master_url if name == 'master' else source + '/media.m3u8'
            assert event['FCUP_Response_URL'] == expected_url, event
            # Fragment one reply; coalesce its end with a second acknowledgement.
            ack = b'HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n'
            reverse.socket.sendall(ack[:17])
            time.sleep(.03)
            reverse.socket.sendall(ack[17:] + ack)
            response = {'type': 'unhandledURLResponse', 'params': {
                'FCUP_Response_URL': event['FCUP_Response_URL'], 'FCUP_Response_RequestID': event['FCUP_Response_RequestID'],
                'FCUP_Response_StatusCode': 200, 'FCUP_Response_Data': manifest.encode()}}
            control.send('POST', '/action', plistlib.dumps(response, fmt=plistlib.FMT_BINARY), kind)
            assert control.receive()[0] == 'HTTP/1.1 200 OK'
        print(f'PASS {sender} reverse-HTTP playlist exchange and acknowledgements')
        for path, expected in [('/master.m3u8', b'/media.m3u8'), ('/media.m3u8', b'https://example.test/one.ts')]:
            player = connect()
            player.send('GET', path, headers={'Host': 'localhost'})
            first, _, body = player.receive()
            assert first == 'HTTP/1.1 200 OK' and expected in body, (first, body)
        control.send('GET', '/playback-info', headers=headers)
        _, _, data = control.receive()
        playback = plistlib.loads(data)
        assert playback['readyToPlay'] and playback['position'] == 2.5, playback
        control.send('POST', '/stop', headers=headers)
        assert control.receive()[0] == 'HTTP/1.1 200 OK'
        print('PASS rewritten playlists reached player and playback started')


def main():
    with tempfile.TemporaryDirectory(prefix='ciao-protocol-') as folder:
        folder = Path(folder)
        for sender in ('YouTube', 'ExampleWebPlayer'):
            log = folder / f'{sender}.log'
            with log.open('w') as output:
                process = subprocess.Popen([sys.argv[1], str(folder / f'{sender}.pem')], stdout=output, stderr=subprocess.STDOUT)
                try:
                    deadline = time.monotonic() + 8
                    while True:
                        lines = log.read_text(errors='replace').splitlines()
                        ready = next((line for line in lines if line.startswith('READY ')), None)
                        if ready:
                            break
                        assert process.poll() is None and time.monotonic() < deadline, 'Protocol receiver did not start'
                        time.sleep(.05)
                    exercise(int(ready.split()[1]), sender)
                    assert process.wait(timeout=5) == 0
                except Exception:
                    print(log.read_text(errors='replace'))
                    raise
                finally:
                    if process.poll() is None:
                        process.terminate()
                        process.wait(timeout=5)


if __name__ == '__main__':
    main()
