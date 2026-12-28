<p align="center"><img src="ciao/assets/Ciao.png" width="112" alt="Ciao: a pizza slice in an open cardboard box"></p>
<h1 align="center">Ciao</h1>
<p align="center">Your iPhone, on Windows.</p>
<p align="center"><a href="https://github.com/overlytiwa/Ciao/releases/latest">Download for Windows 11</a> · <a href="ciao/GUIDE.txt">User guide</a> · <a href="ciao/WIFI-CONTROL.txt">Wireless control setup</a></p>

Ciao is a Windows tray app for wireless iPhone screen mirroring, supported
AirPlay video, and mouse and keyboard control. Install it once, then choose
**Ciao** on your iPhone whenever your PC is awake and you are signed in.

<!-- CIAO_SCREENSHOTS -->

## Get started

1. Download **CiaoSetup.exe** from [Releases](https://github.com/overlytiwa/Ciao/releases/latest).
2. Run Setup. Ciao starts immediately and is available at sign-in.
3. Put the PC and iPhone on the same trusted Wi-Fi. In Windows, set that
   network's profile to **Private** so Ciao's firewall rule applies.
4. On the iPhone, open **Control Center → Screen Mirroring → Ciao**.

The phone window opens when you connect. It follows rotation and preserves
the phone's proportions. Close the window to disconnect; Ciao keeps listening.
Right-click the pizza-box icon near the Windows clock for settings and **Quit**.

### Without a router

Choose **Connect without a router...** from Ciao's tray menu, allow the Windows
prompt, then click **Start local Wi-Fi**. On the iPhone, join the displayed
network by scanning the QR code with Camera, or enter its password in **Settings → Wi-Fi**. Stay connected if the
phone reports no internet, then choose **Screen Mirroring → Ciao**.

This creates a local access point on the PC. No router, internet subscription
or companion iPhone app is needed. Wi-Fi must be on and the adapter must support
Wi-Fi Direct. Turn Windows Mobile hotspot off first. Keep the connection window
open; **Stop**, closing that window, or quitting Ciao ends the access point.
Its temporary firewall rule applies only to Ciao on that local address/subnet.

The first start saves a unique Wi-Fi name and password for the Windows account
used to approve the administrator prompt. Ciao reuses them after stopping,
restarting, rebooting, and updating. Use **Reset Wi-Fi...** to replace both and
join the new network on your iPhone. Your first start after upgrading from a
version that picked credentials every time creates a new pair. If Windows
cannot read the saved pair, Ciao asks you to reset it. If the saved entry has
been deleted, the next start creates a new pair.

If Ciao shows `0x800706D9` while checking Windows Firewall, open **Services**
(`services.msc`) and check that **Windows Defender Firewall** and **Base
Filtering Engine** are running. Ask your administrator if either cannot start.
**Copy diagnostics** copies the startup stage, Windows error codes, and service
states without the Wi-Fi name or password.
Install using Ciao Setup, or keep `direct_connection.ps1`, `direct_connection.cs` and `wifi_qr_code.cs` beside
the portable executable. This is experimental: hotspot start/stop has passed
on the development PC; iPhone discovery/mirroring still needs a physical test.

**Requirements:** Windows 11 x64, a Direct3D 11 graphics device and an iPhone
with Screen Mirroring. Normal mirroring needs no companion iPhone app, Bonjour
installation, Apple Devices or developer tools. Guest Wi-Fi and networks that
isolate devices can prevent discovery.

## Three ways to use Ciao

### Mirror your screen

Use **Control Center → Screen Mirroring** on the phone. In Ciao's tray menu,
choose **Mode → Mirror**. Use this for apps, demonstrations and ordinary
screen sharing. The phone remains the source of the picture and sound.

### Play a video

Choose **Mode → AirPlay video**, then use the AirPlay button **inside the
video app** on the iPhone. Ciao supports compatible, unprotected media.
AirPlay videos from websites can play when the site supplies a reachable
HTTP or HLS stream in a supported format. A site that only provides an
encrypted stream or a phone-local `blob:` URL cannot be played from its URL.
Protected streaming titles, including FairPlay-protected Apple TV movies,
are outside this receiver's supported content.

YouTube AirPlay video and sound have been confirmed working on an iPhone
with Ciao 1.4.5.

If a compatible video has a format or color problem, enable **Prefer SDR
video (compatibility)** and stop/reconnect AirPlay. Ciao also converts tagged
HDR10/PQ and HLG video to SDR automatically. See the [HDR guide](ciao/HDR-TEST.txt).

### Control the iPhone from your PC

Control needs **iOS 27 or later**, Developer Mode and a one-time trusted USB
setup with Apple's **Apple Devices** app on Windows. After setup, control
can run over the same Wi-Fi with the cable unplugged. A USB connection is
also available as a fallback.

1. Connect and unlock the iPhone. In Apple Devices, accept Trust; confirm it
   on the phone too. Enable **Show this iPhone when on Wi-Fi** and Apply.
2. Start a live Screen Mirroring connection to Ciao.
3. Choose **Mode → Control from PC**. If asked, enable Developer Mode in
   **Settings → Privacy & Security**, restart, and confirm it after restart.
4. Reconnect the mirror after any restart. Check **PC control: Ready** at
   the top of Ciao's tray menu. First-time developer support preparation
   runs only if needed; an already-prepared phone can be ready in seconds.
5. Test a click and typing with USB connected. Then choose **Set up Wi-Fi
   control** in Ciao, wait for pairing to be saved, and unplug USB.
6. With the phone awake on the same Wi-Fi, choose **Mode → Mirror**, then
   **Mode → Control from PC**. Check Ready and try clicks/typing again.

The [complete setup guide](ciao/WIFI-CONTROL.txt) explains each step and
how to identify a failed connection stage. Wireless control has been confirmed
by a user on an iPhone 12 with iOS 27.2.1. Other iOS releases can behave differently.
This is an independent developer-service implementation, not Apple's Mac-only
iPhone Mirroring feature. Locking/restarting the phone can end the session.

## Now Playing on Windows

Right-click Ciao in the Windows notification area and choose **Now Playing…**.
This is separate from Screen Mirroring. Choose how the iPhone should play audio.

- **Play audio through Ciao** uses AirPlay audio. On the iPhone, open Control
  Center and select **Ciao** from the audio output menu. Ciao shows the title,
  artist, album and position when the sending app supplies them. Artwork appears
  when the phone supplies a cover and the matching AirPlay track timestamp.
  Ciao shows recent streaming activity. The AirPlay receiver currently leaves
  play, pause and skip on the iPhone.
- **Keep audio on iPhone** uses Bluetooth LE. Pair your iPhone in Windows
  **Settings → Bluetooth & devices**, select the paired iPhone in Ciao and
  click **Connect**. On the iPhone, choose **iPhone** as its audio output.
  This mode needs Apple Media Service on the selected device. It can show
  playback status, position and track details, and offers controls supported
  by the active iPhone app. Apple Media Service does not supply artwork.

To show previously received covers in Bluetooth mode, enable **Save AirPlay
covers on this PC for Bluetooth**, then play tracks through Ciao over AirPlay.
Ciao can reuse a cover when the Bluetooth title, artist and album match the
saved track and the duration is within one second. It labels that cover
**Saved · metadata match** because Bluetooth cannot verify the release
identity. Missing or conflicting matches show the placeholder. The cache is
off by default, encrypted for the current Windows user and holds up to twelve
records. Turn the option off to delete them. Matching stays on the PC.

Check **Share with Windows media controls and local wallpapers** to publish
Ciao’s own media session while a track is available. A wallpaper can enumerate
Windows media sessions and select Ciao instead of relying on the current player.
The helper requests the desktop app identity `Tiwa.Ciao.NowPlaying`. The
identifier reported by the Windows media-session API should be confirmed on the
target installation. The session includes a thumbnail when Ciao has source
artwork, and a timeline when the source gives Ciao position and duration. Wallpapers can also read the
[local Now Playing feed](ciao/NOW-PLAYING-FEED.md) when Windows does not list the
Ciao session. To
verify Windows publication on a test PC without an iPhone, run
`powershell -NoProfile -STA -File ciao\now_playing.ps1 -ProbeSystemMedia` from the
source checkout. It publishes and removes a short-lived synthetic session.

Closing Now Playing or clicking **Disconnect** stops sharing. In AirPlay mode
this closes the details channel and leaves audio routing to the iPhone’s audio
output menu. A Bluetooth disconnect clears the displayed track and removes
Ciao’s Windows media session. Use Ciao Setup or keep `now_playing.ps1` and
`now_playing.cs` beside the portable `Ciao.exe`.

## Mouse and keyboard

| Action | Control |
| --- | --- |
| Tap or drag | Click or click and drag in the mirrored picture |
| Scroll | Mouse wheel |
| Home | Swipe up from the very bottom, or middle click |
| Recent Apps | Swipe up from the bottom and pause before releasing |
| Type | Click a phone text field, then type |
| Toggle PC control | **F8** |
| Full screen | **F11** |
| Move/resize while controlling | Hold **Ctrl+Alt** and drag the picture/edge |

The playback window must have keyboard focus for shortcuts. The bottom edge
belongs to the phone in Control mode, so it can receive Home gestures.

## Everyday settings

- **Start at sign-in:** toggle it from the tray menu.
- **Resolution:** start with Best; try Light if your PC or Wi-Fi struggles.
- **Phone frame:** automatic model proportions, rounded screen, optional
  Dynamic Island, or a plain picture. Notched phones do not get a fake notch.
- **Disconnect:** end the current connection and keep listening.
- **Quit:** exit Ciao completely.

## Help

**Ciao is missing from the phone:** check the same Wi-Fi, Windows Private
network profile, PC awake/signed in, and Ciao's tray icon. Avoid isolated
guest networks. A VPN can also separate local devices.

**The picture works but clicks do not:** select Control mode and check the
tray's PC control status. Follow the USB test before the unplugged test.
**Open log** records discovery, trusted connection, heartbeat and developer
service failures separately. Do not publish pairing-key files.

**A Windows Ready message never appeared:** check the tray status. The
notification is shown once per app run and can be hidden by Windows.
Downloads are conditional; their absence is normal on a prepared phone.

**A protected movie will not play:** screen mirroring working does not add
licensed protected-video support. Use a supported receiver for that content.

Current downloads are unsigned. **Tiwa** is the publisher in app/installer
metadata; a publicly trusted digital signature will require a signing certificate.

## Website

The download website is in [website/](website/README.md). Import this repository
into Vercel with the repository root as Root Directory and **Other** as the
framework. `vercel.json` serves the static website. Versions and download links
come from the latest stable GitHub release automatically, without redeploying.
The site includes a code signing policy with SignPath approval marked as pending.

## Licences and credits

The application code is **GPL-3.0-or-later**, including Ciao's integrated
changes. Original Ciao artwork and user documentation are **CC BY-NC 4.0**
by Tiwa: free to share/adapt for non-commercial use with attribution.
The artwork licence does not change the GPL rights for application code.
See [licence scope](LICENSES.md), [GPL](LICENSE), and [artwork/documentation
licence](ciao/LICENSE-CIAO-ASSETS.txt). Setup includes both and the third-party notices.

Ciao builds on [MirrorDock](https://github.com/bestkakkoii/MirrorDock) at
`a9ac769a14bc65eed5b5657a706fb1a3cbd4ee5a` and [UxPlay](https://github.com/FDH2/UxPlay),
with FFmpeg, OpenSSL, libplist and the upstream contributors' work.
[Full notices](ciao/THIRD-PARTY-NOTICES.txt). Ciao is independent of Apple and Microsoft.
