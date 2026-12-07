# SPDX-License-Identifier: MIT
"""Generate synthetic 10-bit HEVC/AAC HLS for the native AirPlay test."""
from pathlib import Path
import argparse,shutil,subprocess
p=argparse.ArgumentParser()
p.add_argument('output',type=Path)
p.add_argument('--transfer',choices=['pq','hlg'],default='pq')
p.add_argument('--ffmpeg',default=shutil.which('ffmpeg'))
a=p.parse_args()
if not a.ffmpeg:raise SystemExit('Pass an ffmpeg CLI using --ffmpeg.')
a.output.mkdir(parents=True,exist_ok=True)
transfer='smpte2084' if a.transfer=='pq' else 'arib-std-b67'
subprocess.run([a.ffmpeg,'-hide_banner','-loglevel','error','-y','-f','lavfi','-i',
    'testsrc2=size=1280x720:rate=24','-f','lavfi','-i','sine=frequency=440:sample_rate=48000',
    '-t','20','-vf','format=yuv420p10le','-c:v','libx265','-preset','ultrafast',
    '-x265-params','pools=1:frame-threads=1:keyint=240:min-keyint=240:scenecut=0:aud=1:repeat-headers=1:log-level=error:colorprim=9:colormatrix=9:transfer='+('16' if a.transfer=='pq' else '18'),
    '-color_primaries','bt2020','-color_trc',transfer,'-colorspace','bt2020nc','-color_range','tv',
    '-c:a','aac','-b:a','128k','-f','hls','-hls_time','10','-hls_list_size','0',
    '-hls_segment_filename',str(a.output/'segment%d.ts'),str(a.output/'original.m3u8')],check=True)
print('Generated',a.transfer,'Main10 fixture:',a.output)
