// SPDX-License-Identifier: GPL-3.0-or-later
// Compiled by the Windows PowerShell helper. No external runtime is required.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Imaging;
using System.Globalization;
using System.IO;
using System.IO.MemoryMappedFiles;
using System.Runtime.InteropServices;
using System.Text;
using System.Runtime.Serialization;
using System.Runtime.Serialization.Json;
using System.Security.AccessControl;
using System.Security.Cryptography;
using System.Security.Principal;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;
using Microsoft.Win32;
using Windows.Devices.Bluetooth;
using Windows.Devices.Bluetooth.GenericAttributeProfile;
using Windows.Devices.Enumeration;
using Windows.Foundation;
using Windows.Media;
using Windows.Media.Control;
using Windows.Media.Playback;
using Windows.Storage.Streams;
using Size=System.Drawing.Size;

namespace CiaoNowPlaying {
    static class WinRt {
        // The built-in .NET Framework compiler reads the Windows metadata
        // directly. Use the WinRT completion handler with those same types.
        public static Task<T> AsManagedTask<T>(this IAsyncOperation<T> operation) {
            var completion=new TaskCompletionSource<T>(TaskCreationOptions.RunContinuationsAsynchronously);
            operation.Completed=(completed,status)=> {
                try {
                    if(status==AsyncStatus.Canceled) completion.TrySetCanceled();
                    else completion.TrySetResult(completed.GetResults());
                } catch(Exception ex) { completion.TrySetException(ex); }
            };
            return completion.Task;
        }
    }

    sealed class Track {
        public string Title="", Artist="", Album="";
        public double Position=-1, Duration=-1, Rate;
        public long Reported=Stopwatch.GetTimestamp();
        public MediaPlaybackStatus State=MediaPlaybackStatus.Changing;
        public byte[] Art;
        public int ArtStatus,ArtKind,AirPlayState;

        public double CurrentPosition {
            get {
                if(Position<0) return -1;
                double now=Position+(Stopwatch.GetTimestamp()-Reported)*Rate/Stopwatch.Frequency;
                return Math.Max(0,Duration>0?Math.Min(now,Duration):now);
            }
        }
    }

    sealed class AirPlayReader : IDisposable {
        internal const int ArtOffset=3116, MaxArt=6*1024*1024;
        readonly MemoryMappedFile file;
        readonly MemoryMappedViewAccessor view;
        int artRevision=-1, revision=-1;
        byte[] art;
        uint lastTick;
        Track last;

        public AirPlayReader(string channel) {
            try {
                file=MemoryMappedFile.OpenExisting(channel,MemoryMappedFileRights.Read);
                view=file.CreateViewAccessor(0,ArtOffset+MaxArt,MemoryMappedFileAccess.Read);
            } catch {
                if(file!=null) file.Dispose();
                throw;
            }
        }

        public Track Read() {
            int update=view.ReadInt32(4);
            if((update&1)==0 && update!=revision) {
                Thread.MemoryBarrier();
                bool active=view.ReadInt32(0)==2 && view.ReadInt32(8)==1;
                uint tick=view.ReadUInt32(12);
                int imageUpdate=view.ReadInt32(28);
                byte[] nextArt=art;
                Track next=null;
                if(active) {
                    if(imageUpdate!=artRevision) {
                        int size=view.ReadInt32(24);
                        nextArt=size>0 && size<=MaxArt?new byte[size]:null;
                        if(nextArt!=null) view.ReadArray(ArtOffset,nextArt,0,nextArt.Length);
                    }
                    int elapsed=view.ReadInt32(16),duration=view.ReadInt32(20);
                    next=new Track {
                        Title=ReadText(44),Artist=ReadText(1068),Album=ReadText(2092),
                        ArtStatus=view.ReadInt32(32),ArtKind=view.ReadInt32(36),AirPlayState=view.ReadInt32(40),
                        Position=elapsed>=0?elapsed/1000.0:-1,Duration=duration>0?duration/1000.0:-1,Art=nextArt
                    };
                }
                Thread.MemoryBarrier();
                if(view.ReadInt32(4)==update) {
                    revision=update;
                    art=active?nextArt:null;
                    artRevision=active?imageUpdate:-1;
                    lastTick=tick;
                    last=next;
                }
            }
            if(last!=null) {
                switch(last.AirPlayState) {
                    case 1: last.State=MediaPlaybackStatus.Playing; break;
                    case 2: last.State=MediaPlaybackStatus.Paused; break;
                    case 3: last.State=MediaPlaybackStatus.Stopped; break;
                    default:
                        last.State=lastTick!=0 && unchecked((uint)Environment.TickCount-lastTick)<1800
                            ?MediaPlaybackStatus.Playing:MediaPlaybackStatus.Changing;
                        break;
                }
            }
            return last;
        }

        string ReadText(int offset) {
            var data=new byte[1024];
            view.ReadArray(offset,data,0,data.Length);
            int length=Array.IndexOf(data,(byte)0);
            return Encoding.UTF8.GetString(data,0,length<0?data.Length:length);
        }

        public void Dispose() { view.Dispose(); file.Dispose(); }
    }

    static class Artwork {
        const int MaxEdge=4096;

        static bool DimensionsAllowed(int width,int height) {
            return width>0 && height>0 && width<=MaxEdge && height<=MaxEdge;
        }

        internal static bool ValidHeader(byte[] bytes) {
            if(bytes==null || bytes.Length<24 || bytes.Length>AirPlayReader.MaxArt) return false;
            if(bytes[0]==137 && bytes[1]==80 && bytes[2]==78 && bytes[3]==71 &&
               bytes[4]==13 && bytes[5]==10 && bytes[6]==26 && bytes[7]==10) {
                if(bytes[8]!=0 || bytes[9]!=0 || bytes[10]!=0 || bytes[11]!=13 ||
                   bytes[12]!=73 || bytes[13]!=72 || bytes[14]!=68 || bytes[15]!=82) return false;
                int width=bytes[16]<<24|bytes[17]<<16|bytes[18]<<8|bytes[19];
                int height=bytes[20]<<24|bytes[21]<<16|bytes[22]<<8|bytes[23];
                return DimensionsAllowed(width,height);
            }
            if(bytes[0]!=255 || bytes[1]!=216) return false;
            for(int offset=2; offset+3<bytes.Length;) {
                if(bytes[offset++]!=255) return false;
                while(offset<bytes.Length && bytes[offset]==255) ++offset;
                if(offset+2>=bytes.Length) return false;
                int marker=bytes[offset++];
                if(marker==218 || marker==217) return false;
                int size=bytes[offset]<<8|bytes[offset+1];
                if(size<2 || size>bytes.Length-offset) return false;
                if(marker>=192 && marker<=207 && marker!=196 && marker!=200 && marker!=204) {
                    if(size<7) return false;
                    return DimensionsAllowed(bytes[offset+5]<<8|bytes[offset+6],bytes[offset+3]<<8|bytes[offset+4]);
                }
                offset+=size;
            }
            return false;
        }

        public static Bitmap Decode(byte[] bytes) {
            if(!ValidHeader(bytes)) return null;
            try {
                using(var stream=new MemoryStream(bytes,false))
                using(var image=Image.FromStream(stream,false,true)) {
                    if(!DimensionsAllowed(image.Width,image.Height)) return null;
                    double scale=Math.Min(1,384.0/Math.Max(image.Width,image.Height));
                    return new Bitmap(image,Math.Max(1,(int)(image.Width*scale)),Math.Max(1,(int)(image.Height*scale)));
                }
            } catch(ArgumentException) { return null; }
              catch(ExternalException) { return null; }
              catch(OutOfMemoryException) { return null; }
        }
    }

    [DataContract]
    sealed class RememberedCover {
        [DataMember] public string TrackKey;
        [DataMember] public double Duration;
        [DataMember] public string PngBase64; // Null records conflicting source covers.
    }

    sealed class CoverCache {
        const int MaxEntries=12,MaxCoverBytes=640*1024,MaxFileBytes=12*1024*1024;
        readonly string path;
        readonly DataContractJsonSerializer serializer=new DataContractJsonSerializer(typeof(List<RememberedCover>));
        List<RememberedCover> entries=new List<RememberedCover>();
        DateTime lastWrite;
        public bool Enabled { get { return File.Exists(path); } }

        public CoverCache(string path) { this.path=path; }

        static bool Complete(string value) {
            return !String.IsNullOrWhiteSpace(value) && value.Length<=1024;
        }

        internal static string Key(Track track) {
            if(track==null || track.Duration<=0 || track.Duration>43200 || Double.IsNaN(track.Duration) ||
               !Complete(track.Title) || !Complete(track.Artist) || !Complete(track.Album)) return null;
            var key=new StringBuilder();
            foreach(string field in new[]{track.Title,track.Artist,track.Album}) {
                string value=field.Trim().Normalize(NormalizationForm.FormC);
                key.Append(value.Length).Append(':').Append(value);
            }
            return key.ToString();
        }

        internal static bool MatchingDuration(double left,double right) { return Math.Abs(left-right)<=1; }

        void Reload() {
            if(!Enabled) { entries.Clear(); lastWrite=DateTime.MinValue; return; }
            var timestamp=File.GetLastWriteTimeUtc(path);
            if(timestamp==lastWrite) return;
            long size=new FileInfo(path).Length;
            if(size<=0 || size>MaxFileBytes) throw new InvalidDataException("Cover cache size is invalid.");
            var encrypted=File.ReadAllBytes(path);
            if(encrypted.Length>MaxFileBytes) throw new InvalidDataException("Cover cache size is invalid.");
            byte[] clear=ProtectedData.Unprotect(encrypted,null,DataProtectionScope.CurrentUser);
            try {
                using(var stream=new MemoryStream(clear,false))
                    entries=(List<RememberedCover>)serializer.ReadObject(stream);
                if(entries==null || entries.Count>MaxEntries)
                    throw new InvalidDataException("Cover cache entries are invalid.");
                lastWrite=timestamp;
            } finally { Array.Clear(clear,0,clear.Length); }
        }

        void Write() {
            byte[] clear;
            using(var stream=new MemoryStream()) {
                serializer.WriteObject(stream,entries);
                clear=stream.ToArray();
            }
            byte[] encrypted;
            try { encrypted=ProtectedData.Protect(clear,null,DataProtectionScope.CurrentUser); }
            finally { Array.Clear(clear,0,clear.Length); }
            if(encrypted.Length>MaxFileBytes) throw new InvalidDataException("Cover cache size is invalid.");
            Directory.CreateDirectory(Path.GetDirectoryName(path));
            string staging=path+"."+Guid.NewGuid().ToString("N")+".tmp";
            try {
                using(var file=new FileStream(staging,FileMode.CreateNew,FileAccess.Write,FileShare.None))
                    file.Write(encrypted,0,encrypted.Length);
                if(Enabled) File.Replace(staging,path,null);
                else File.Move(staging,path);
                lastWrite=File.GetLastWriteTimeUtc(path);
            } finally { if(File.Exists(staging)) File.Delete(staging); }
        }

        void Change(Action change) {
            SecurityIdentifier sid;
            using(var identity=WindowsIdentity.GetCurrent()) sid=identity.User;
            using(var mutex=new Mutex(false,@"Global\Tiwa.Ciao.CoverCache.v1."+sid.Value)) {
                try {
                    if(!mutex.WaitOne(250)) throw new IOException("Cover cache is busy.");
                } catch(AbandonedMutexException) { }
                try {
                    change();
                } finally { mutex.ReleaseMutex(); }
            }
        }

        public void SetEnabled(bool enabled) {
            Change(delegate {
                if(enabled) {
                    if(!Enabled) { entries.Clear(); Write(); }
                } else {
                    File.Delete(path);
                    entries.Clear(); lastWrite=DateTime.MinValue;
                }
            });
        }

        public void Remember(string key,double duration,Bitmap source) {
            if(key==null || source==null || !Enabled) return;
            string png;
            using(var stream=new MemoryStream()) {
                source.Save(stream,ImageFormat.Png);
                if(stream.Length>MaxCoverBytes) return;
                png=Convert.ToBase64String(stream.ToArray());
            }
            Change(delegate {
                if(!Enabled) return;
                lastWrite=DateTime.MinValue;
                Reload();
                var existing=entries.Find(item=>item!=null && item.TrackKey==key);
                if(existing!=null) {
                    if(existing.PngBase64==null) return;
                    if(existing.PngBase64==png && MatchingDuration(existing.Duration,duration)) return;
                    existing.PngBase64=null;
                } else {
                    entries.Add(new RememberedCover {TrackKey=key,Duration=duration,PngBase64=png});
                    if(entries.Count>MaxEntries) entries.RemoveAt(0);
                }
                Write();
            });
        }

        public byte[] Match(string key,double duration) {
            if(key==null || !Enabled) return null;
            Reload();
            var entry=entries.Find(item=>item!=null && item.TrackKey==key);
            if(entry==null || entry.PngBase64==null || !MatchingDuration(entry.Duration,duration)) return null;
            if(entry.PngBase64.Length>((MaxCoverBytes+2)/3)*4) return null;
            byte[] data=Convert.FromBase64String(entry.PngBase64);
            return Artwork.ValidHeader(data)?data:null;
        }
    }

    [DataContract]
    sealed class WallpaperTrack {
        [DataMember(Name="version")] public int Version=1;
        [DataMember(Name="source")] public string Source;
        [DataMember(Name="title")] public string Title;
        [DataMember(Name="artist")] public string Artist;
        [DataMember(Name="album")] public string Album;
        [DataMember(Name="playbackState")] public string PlaybackState;
        [DataMember(Name="positionSeconds")] public double? PositionSeconds;
        [DataMember(Name="durationSeconds")] public double? DurationSeconds;
        [DataMember(Name="observedAtUnixMs")] public long ObservedAtUnixMs;
        [DataMember(Name="artworkPngBase64")] public string ArtworkPngBase64;
        [DataMember(Name="artworkSource",EmitDefaultValue=false)] public string ArtworkSource;
    }

    sealed class WallpaperFeed : IDisposable {
        internal const int Capacity=1024*1024, HeaderSize=8;
        static readonly DateTime UnixEpoch=new DateTime(1970,1,1,0,0,0,DateTimeKind.Utc);
        readonly MemoryMappedFile mapping;
        readonly MemoryMappedViewAccessor view;
        readonly DataContractJsonSerializer serializer=new DataContractJsonSerializer(typeof(WallpaperTrack));
        int revision;
        Bitmap lastImage;
        string thumbnail;

        public WallpaperFeed(string suffix=null) {
            SecurityIdentifier sid;
            using(var identity=WindowsIdentity.GetCurrent()) sid=identity.User;
            var security=new MemoryMappedFileSecurity();
            security.SetAccessRuleProtection(true,false);
            security.AddAccessRule(new AccessRule<MemoryMappedFileRights>(sid,MemoryMappedFileRights.FullControl,AccessControlType.Allow));
            mapping=MemoryMappedFile.CreateNew(@"Local\Tiwa.Ciao.NowPlaying.v1."+sid+suffix,Capacity,
                MemoryMappedFileAccess.ReadWrite,MemoryMappedFileOptions.None,security,HandleInheritability.None);
            try {
                view=mapping.CreateViewAccessor(0,Capacity,MemoryMappedFileAccess.ReadWrite);
                security.SetAccessRule(new AccessRule<MemoryMappedFileRights>(sid,MemoryMappedFileRights.Read,AccessControlType.Allow));
                mapping.SetAccessControl(security); // Only the already-open publisher view can write.
            } catch {
                if(view!=null) view.Dispose();
                mapping.Dispose();
                throw;
            }
        }

        public void Publish(Track track,Bitmap image,string source,string artworkSource) {
            if(lastImage!=image) {
                thumbnail=null;
                if(image!=null) using(var png=new MemoryStream()) {
                    image.Save(png,ImageFormat.Png);
                    thumbnail=Convert.ToBase64String(png.ToArray());
                }
                lastImage=image;
            }
            double position=track.CurrentPosition;
            var data=new WallpaperTrack {
                Source=source,Title=track.Title,Artist=track.Artist,Album=track.Album,
                PositionSeconds=position>=0?(double?)position:null,
                DurationSeconds=track.Duration>0?(double?)track.Duration:null,
                PlaybackState=track.State==MediaPlaybackStatus.Playing?"playing":
                    track.State==MediaPlaybackStatus.Paused?"paused":"unknown",
                ObservedAtUnixMs=(long)(DateTime.UtcNow-UnixEpoch).TotalMilliseconds,
                ArtworkPngBase64=thumbnail,ArtworkSource=thumbnail!=null?artworkSource:null
            };
            byte[] bytes;
            using(var output=new MemoryStream()) {
                serializer.WriteObject(output,data);
                bytes=output.ToArray();
            }
            if(bytes.Length>Capacity-HeaderSize) throw new InvalidOperationException("The wallpaper snapshot is too large.");
            Write(bytes);
        }

        void Write(byte[] data) {
            view.Write(0,++revision);
            Thread.MemoryBarrier();
            view.Write(4,data.Length);
            if(data.Length!=0) view.WriteArray(HeaderSize,data,0,data.Length);
            Thread.MemoryBarrier();
            view.Write(0,++revision);
        }

        bool disposed;
        public void Dispose() {
            if(disposed) return;
            disposed=true;
            try { Write(new byte[0]); }
            finally { view.Dispose(); mapping.Dispose(); }
        }
    }

    [ComImport]
    [Guid("DDB0472D-C911-4A1F-86D9-DC3D71A95F5A")]
    [InterfaceType(ComInterfaceType.InterfaceIsIInspectable)]
    interface IDesktopMediaControls {
        [PreserveSig]
        int GetForWindow(IntPtr window,[In] ref Guid interfaceId,[MarshalAs(UnmanagedType.IInspectable)] out object instance);
    }

    sealed class SystemPlayback : IDisposable {
        [DllImport("combase.dll",CharSet=CharSet.Unicode,ExactSpelling=true)]
        static extern int WindowsCreateString(string value,uint length,out IntPtr handle);
        [DllImport("combase.dll",ExactSpelling=true)]
        static extern int WindowsDeleteString(IntPtr handle);
        [DllImport("combase.dll",ExactSpelling=true)]
        static extern int RoGetActivationFactory(IntPtr name,ref Guid iid,out IntPtr factory);

        static SystemMediaTransportControls ForWindow(IntPtr window) {
            const string name="Windows.Media.SystemMediaTransportControls";
            IntPtr hstring,factory=IntPtr.Zero;
            Marshal.ThrowExceptionForHR(WindowsCreateString(name,(uint)name.Length,out hstring));
            try {
                Guid interopId=typeof(IDesktopMediaControls).GUID;
                Marshal.ThrowExceptionForHR(RoGetActivationFactory(hstring,ref interopId,out factory));
                var interop=(IDesktopMediaControls)Marshal.GetObjectForIUnknown(factory);
                var controlsId=new Guid("99FA3FF4-1742-42A6-902E-087D41F965EC");
                object instance;
                Marshal.ThrowExceptionForHR(interop.GetForWindow(window,ref controlsId,out instance));
                return (SystemMediaTransportControls)instance;
            } finally {
                if(factory!=IntPtr.Zero) Marshal.Release(factory);
                WindowsDeleteString(hstring);
            }
        }

        public string Backend { get; private set; }
        readonly MediaPlayer player;
        readonly SystemMediaTransportControls controls;
        string title,artist,album;
        Bitmap priorArtwork;
        IRandomAccessStream stream;
        MediaPlaybackStatus state=MediaPlaybackStatus.Closed;
        bool active,canPlay,canPause,canPrevious,canNext,canStop,updating,disposed;
        public event Action<SystemMediaTransportControlsButton> Command;

        public SystemPlayback(IntPtr window) {
            try {
                controls=ForWindow(window);
                Backend="desktop window";
            } catch(Exception ex) {
                Backend="MediaPlayer fallback (desktop 0x"+ex.HResult.ToString("X8",CultureInfo.InvariantCulture)+")";
            }
            try {
                if(controls==null) {
                    player=new MediaPlayer();
                    player.CommandManager.IsEnabled=false;
                    controls=player.SystemMediaTransportControls;
                }
                controls.IsEnabled=false;
                controls.ButtonPressed+=Pressed;
            } catch { if(player!=null) player.Dispose(); throw; }
        }

        void Pressed(SystemMediaTransportControls sender,SystemMediaTransportControlsButtonPressedEventArgs args) {
            var handler=Command;
            if(handler!=null) handler(args.Button);
        }

        public async Task Update(Track track,Bitmap image,bool play,bool pause,bool previous,bool next,bool stop=false) {
            if(disposed || updating) return;
            updating=true;
            try { await UpdateCore(track,image,play,pause,previous,next,stop); }
            finally { updating=false; }
        }

        async Task UpdateCore(Track track,Bitmap image,bool play,bool pause,bool previous,bool next,bool stop) {
            if(track==null || String.IsNullOrWhiteSpace(track.Title)) { Clear(); return; }
            bool wasActive=active;
            if(!wasActive || play!=canPlay || pause!=canPause || previous!=canPrevious || next!=canNext || stop!=canStop) {
                controls.IsPlayEnabled=canPlay=play;
                controls.IsPauseEnabled=canPause=pause;
                controls.IsPreviousEnabled=canPrevious=previous;
                controls.IsNextEnabled=canNext=next;
                controls.IsStopEnabled=canStop=stop;
            }
            if(!active) { controls.IsEnabled=true; active=true; }
            if(!wasActive || title!=track.Title || artist!=track.Artist || album!=track.Album || priorArtwork!=image) {
                var replacement=image==null?null:await EncodeThumbnail(image);
                if(disposed) { if(replacement!=null) replacement.Dispose(); return; }
                try {
                    var updater=controls.DisplayUpdater;
                    updater.ClearAll();
                    updater.Type=MediaPlaybackType.Music;
                    updater.MusicProperties.Title=track.Title;
                    updater.MusicProperties.Artist=track.Artist;
                    updater.MusicProperties.AlbumTitle=track.Album;
                    if(replacement!=null) updater.Thumbnail=RandomAccessStreamReference.CreateFromStream(replacement);
                    updater.Update();
                } catch { if(replacement!=null) replacement.Dispose(); throw; }
                if(stream!=null) stream.Dispose();
                stream=replacement;
                title=track.Title; artist=track.Artist; album=track.Album; priorArtwork=image;
            }
            if(!wasActive || state!=track.State) controls.PlaybackStatus=state=track.State;
            double position=track.CurrentPosition;
            if(track.Duration>0 && position>=0) {
                controls.UpdateTimelineProperties(new SystemMediaTransportControlsTimelineProperties {
                    StartTime=TimeSpan.Zero,MinSeekTime=TimeSpan.Zero,MaxSeekTime=TimeSpan.FromSeconds(track.Duration),
                    EndTime=TimeSpan.FromSeconds(track.Duration),Position=TimeSpan.FromSeconds(Math.Min(position,track.Duration))
                });
            } else {
                controls.UpdateTimelineProperties(new SystemMediaTransportControlsTimelineProperties());
            }
        }

        static async Task<IRandomAccessStream> EncodeThumbnail(Bitmap image) {
            var destination=new InMemoryRandomAccessStream();
            try {
                using(var png=new MemoryStream())
                using(var writer=new DataWriter(destination.GetOutputStreamAt(0))) {
                    image.Save(png,ImageFormat.Png);
                    writer.WriteBytes(png.ToArray());
                    await writer.StoreAsync().AsManagedTask();
                    writer.DetachStream().Dispose();
                }
                destination.Seek(0);
                return destination;
            } catch { destination.Dispose(); throw; }
        }

        public void Clear() {
            if(!active) return;
            controls.IsEnabled=false;
            controls.PlaybackStatus=MediaPlaybackStatus.Closed;
            controls.DisplayUpdater.ClearAll();
            controls.DisplayUpdater.Update();
            priorArtwork=null; active=false;
            if(stream!=null) { stream.Dispose(); stream=null; }
        }

        public void Dispose() {
            disposed=true;
            try { Clear(); controls.ButtonPressed-=Pressed; }
            finally {
                if(stream!=null) stream.Dispose();
                if(player!=null) player.Dispose();
            }
        }
    }

    sealed class AmsConnection : IDisposable {
        static readonly Guid ServiceId=new Guid("89D3502B-0F36-433A-8EF4-C502AD55F8DC");
        static readonly Guid RemoteId=new Guid("9B3C81D8-57B1-4A8A-B8DF-0E56F7CA51C2");
        static readonly Guid UpdateId=new Guid("2F7CABCE-808D-411F-9A0C-BB92BA96C102");
        static readonly Guid AttributeId=new Guid("C6B2F38C-23AB-46D8-A6AB-A3A870BBD5D7");
        readonly Action<Action> post;
        readonly HashSet<byte> commands=new HashSet<byte>();
        readonly SemaphoreSlim attributeLock=new SemaphoreSlim(1);
        readonly Dictionary<int,int> updates=new Dictionary<int,int>();
        int sequence;
        BluetoothLEDevice device;
        GattDeviceService service;
        GattCharacteristic update,remote,attribute;
        bool closed,commandPending;
        public readonly Track Track=new Track();
        public event Action Lost;

        public AmsConnection(Action<Action> post) { this.post=post; }

        public static async Task<DeviceInformationCollection> PairedDevices() {
            return await DeviceInformation.FindAllAsync(BluetoothLEDevice.GetDeviceSelectorFromPairingState(true)).AsManagedTask();
        }

        public async Task Open(DeviceInformation selection) {
            if(!selection.Pairing.IsPaired) throw new InvalidOperationException("Pair this iPhone in Windows Bluetooth settings first.");
            var opened=await BluetoothLEDevice.FromIdAsync(selection.Id).AsManagedTask();
            if(closed) { if(opened!=null) opened.Dispose(); return; }
            if(opened==null) throw new InvalidOperationException("Windows could not open the selected Bluetooth LE device.");
            device=opened;
            var services=await device.GetGattServicesForUuidAsync(ServiceId,BluetoothCacheMode.Uncached).AsManagedTask();
            if(closed) { foreach(var stale in services.Services) stale.Dispose(); return; }
            if(services.Status!=GattCommunicationStatus.Success || services.Services.Count==0)
                throw new InvalidOperationException("The selected device did not expose Apple Media Service. Keep the iPhone nearby, unlock it, and check its Bluetooth pairing.");
            service=services.Services[0];
            for(int index=1; index<services.Services.Count; ++index) services.Services[index].Dispose();
            device.ConnectionStatusChanged+=StatusChanged;
            var found=await service.GetCharacteristicsAsync(BluetoothCacheMode.Uncached).AsManagedTask();
            if(closed) return;
            if(found.Status!=GattCommunicationStatus.Success)
                throw new InvalidOperationException("Windows could not access Apple Media Service on the selected device.");
            foreach(var value in found.Characteristics) {
                if(value.Uuid==UpdateId) update=value;
                else if(value.Uuid==RemoteId) remote=value;
                else if(value.Uuid==AttributeId) attribute=value;
            }
            if(update==null) throw new InvalidOperationException("This iPhone did not expose media updates over Bluetooth.");
            update.ValueChanged+=EntityChanged;
            Require(await update.WriteClientCharacteristicConfigurationDescriptorAsync(GattClientCharacteristicConfigurationDescriptorValue.Notify).AsManagedTask());
            if(closed) return;
            await Subscribe(new byte[]{0,1});
            if(closed) return;
            await Subscribe(new byte[]{2,0,1,2,3});
            if(closed || remote==null) return;
            remote.ValueChanged+=CommandsChanged;
            try {
                var status=await remote.WriteClientCharacteristicConfigurationDescriptorAsync(GattClientCharacteristicConfigurationDescriptorValue.Notify).AsManagedTask();
                if(!closed && status!=GattCommunicationStatus.Success) commands.Clear();
            } catch { if(!closed) commands.Clear(); } // Controls are optional.
        }

        async Task Subscribe(byte[] bytes) {
            var status=await update.WriteValueAsync(Buffer(bytes),GattWriteOption.WriteWithResponse).AsManagedTask();
            if(!closed) Require(status);
        }

        static void Require(GattCommunicationStatus status) {
            if(status!=GattCommunicationStatus.Success)
                throw new InvalidOperationException("The iPhone refused Bluetooth media access ("+status+"). Check the pairing and retry.");
        }

        static IBuffer Buffer(byte[] bytes) {
            using(var writer=new DataWriter()) { writer.WriteBytes(bytes); return writer.DetachBuffer(); }
        }

        static byte[] Bytes(IBuffer buffer) {
            if(buffer==null || buffer.Length>4096) return new byte[0];
            using(var reader=DataReader.FromBuffer(buffer)) {
                var bytes=new byte[reader.UnconsumedBufferLength];
                reader.ReadBytes(bytes);
                return bytes;
            }
        }

        void StatusChanged(BluetoothLEDevice sender,object args) {
            if(sender.ConnectionStatus==BluetoothConnectionStatus.Disconnected) post(delegate {
                if(!closed && Lost!=null) Lost();
            });
        }

        void CommandsChanged(GattCharacteristic sender,GattValueChangedEventArgs args) {
            var bytes=Bytes(args.CharacteristicValue);
            post(delegate {
                if(closed) return;
                commands.Clear();
                foreach(var command in bytes) commands.Add(command);
            });
        }

        void EntityChanged(GattCharacteristic sender,GattValueChangedEventArgs args) {
            var bytes=Bytes(args.CharacteristicValue);
            if(bytes.Length<3) return;
            post(async delegate {
                if(closed) return;
                byte entity=bytes[0],index=bytes[1];
                if((entity!=0 || index!=1) && (entity!=2 || index>3)) return;
                int key=entity*256+index, revision=++sequence;
                updates[key]=revision;
                if((bytes[2]&1)==0) { Apply(Track,entity,index,Text(bytes,3)); return; }
                if(attribute==null) { Apply(Track,entity,index,""); return; }
                await attributeLock.WaitAsync();
                try {
                    if(closed || updates[key]!=revision) return;
                    var status=await attribute.WriteValueAsync(Buffer(new byte[]{entity,index}),GattWriteOption.WriteWithResponse).AsManagedTask();
                    if(closed || updates[key]!=revision) return;
                    if(status!=GattCommunicationStatus.Success) { Apply(Track,entity,index,""); return; }
                    var value=await attribute.ReadValueAsync(BluetoothCacheMode.Uncached).AsManagedTask();
                    if(!closed && updates[key]==revision)
                        Apply(Track,entity,index,value.Status==GattCommunicationStatus.Success?Text(Bytes(value.Value),0):"");
                } catch { if(!closed && updates[key]==revision) Apply(Track,entity,index,""); }
                finally { attributeLock.Release(); }
            });
        }

        static string Text(byte[] bytes,int offset) {
            var text=new StringBuilder();
            foreach(char character in Encoding.UTF8.GetString(bytes,offset,bytes.Length-offset)) {
                if(!Char.IsControl(character)) text.Append(character);
            }
            return text.ToString().Trim();
        }

        static bool Number(string text,out double result) {
            return Double.TryParse(text,NumberStyles.Float,CultureInfo.InvariantCulture,out result) &&
                !Double.IsNaN(result) && !Double.IsInfinity(result);
        }

        internal static void Apply(Track track,int entity,int index,string value) {
            double duration;
            if(entity==2) {
                switch(index) {
                    case 0: track.Artist=value; break;
                    case 1: track.Album=value; break;
                    case 2: track.Title=value; break;
                    case 3: track.Duration=Number(value,out duration) && duration>0 && duration<=43200?duration:-1; break;
                }
                return;
            }
            if(entity!=0 || index!=1) return;
            var parts=value.Split(',');
            int state;
            double rate,position;
            if(parts.Length!=3 || !Int32.TryParse(parts[0],NumberStyles.None,CultureInfo.InvariantCulture,out state) ||
               !Number(parts[1],out rate) || !Number(parts[2],out position) || position<0 || position>43200 ||
               state<0 || state>3 || Math.Abs(rate)>64) {
                track.State=MediaPlaybackStatus.Changing;
                track.Position=-1; track.Rate=0;
                return;
            }
            track.State=state==0?MediaPlaybackStatus.Paused:MediaPlaybackStatus.Playing;
            track.Position=position; track.Rate=state==0?0:rate;
            track.Reported=Stopwatch.GetTimestamp();
        }

        public bool Can(byte command) { return !closed && remote!=null && (commands.Contains(command) ||
            (command<=1 && commands.Contains(2) && Track.State==(command==0?MediaPlaybackStatus.Paused:MediaPlaybackStatus.Playing))); }

        public async Task Send(byte command) {
            if(!Can(command) || commandPending) return;
            commandPending=true;
            try {
                byte value=commands.Contains(command)?command:(byte)2;
                var properties=remote.CharacteristicProperties;
                var option=(properties&GattCharacteristicProperties.Write)!=0?GattWriteOption.WriteWithResponse:GattWriteOption.WriteWithoutResponse;
                var result=await remote.WriteValueAsync(Buffer(new byte[]{value}),option).AsManagedTask();
                if(!closed) Require(result);
            } finally { commandPending=false; }
        }

        public void Dispose() {
            if(closed) return;
            closed=true;
            try {
                if(device!=null) device.ConnectionStatusChanged-=StatusChanged;
                if(update!=null) update.ValueChanged-=EntityChanged;
                if(remote!=null) remote.ValueChanged-=CommandsChanged;
            } finally {
                try { if(service!=null) service.Dispose(); }
                finally { if(device!=null) device.Dispose(); }
            }
        }
    }

    sealed class NowPlayingWindow : Form {
        readonly Process parent;
        readonly EventWaitHandle showSettings;
        readonly Label status=new Label(), title=new Label(), artist=new Label(), album=new Label(), time=new Label(), placeholder=new Label();
        readonly PictureBox cover=new PictureBox();
        readonly Button airplay=new Button(), bluetooth=new Button(), connect=new Button(), disconnect=new Button(), diagnostics=new Button();
        readonly Button play=new Button(), pause=new Button(), previous=new Button(), next=new Button();
        readonly ComboBox devices=new ComboBox();
        readonly CheckBox publish=new CheckBox(),rememberCover=new CheckBox();
        readonly Label coverSource=new Label();
        readonly CoverCache coverCache=new CoverCache(Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"Ciao","NowPlayingCovers.v1"));
        byte[] lastSavedAirPlayCover,matchedCover;
        string lastSavedKey,matchKey;
        double lastSavedDuration,matchDuration;
        long matchSince;
        bool matched,updatingCoverOption;
        readonly System.Windows.Forms.Timer timer=new System.Windows.Forms.Timer();
        AirPlayReader reader;
        AmsConnection ams;
        SystemPlayback systemPlayback;
        WallpaperFeed wallpaper;
        bool systemUnavailable,wallpaperUnavailable;
        byte[] sourceArt;
        Bitmap image;
        int mode,generation;
        bool connected,allowClose;
        string pendingError,mediaDiagnostics="No active Windows session",artDiagnostics="No AirPlay track";
        long nextMediaCheck;
        const string SettingsKey=@"Software\Ciao\Playback";
        long nextTimeline;
        readonly Color muted=Color.FromArgb(188,185,185);

        public NowPlayingWindow(int parentId,string channel) {
            parent=Process.GetProcessById(parentId);
            showSettings=EventWaitHandle.OpenExisting(channel+".ShowSettings");
            Text="Ciao Playback Settings"; ClientSize=new Size(640,470);
            StartPosition=FormStartPosition.CenterScreen; AutoScaleMode=AutoScaleMode.Font;
            FormBorderStyle=FormBorderStyle.FixedDialog; MaximizeBox=false;
            BackColor=Color.FromArgb(25,24,30); ForeColor=Color.White;
            Font=new Font("Segoe UI",10);
            var heading=new Label { Text="Playback settings",Font=new Font("Segoe UI",20,FontStyle.Bold) };
            heading.SetBounds(24,15,580,45);
            AddButton(airplay,"Back to playback settings",24,67,287);
            AddButton(bluetooth,"Keep audio on iPhone",329,67,287);
            devices.SetBounds(24,115,350,30);
            devices.DropDownStyle=ComboBoxStyle.DropDownList;
            devices.DisplayMember="Name";
            devices.SelectedIndexChanged+=delegate { connect.Enabled=mode==2 && ams==null && devices.SelectedItem!=null; };
            AddButton(connect,"Connect",385,114,111);
            AddButton(disconnect,"Disconnect",506,114,110);
            status.SetBounds(24,153,592,48); status.ForeColor=muted;
            cover.SetBounds(24,205,150,150); cover.SizeMode=PictureBoxSizeMode.Zoom;
            cover.BackColor=Color.FromArgb(49,46,55);
            placeholder.SetBounds(24,205,150,150); placeholder.Text="Artwork\nunavailable";
            placeholder.TextAlign=ContentAlignment.MiddleCenter; placeholder.BackColor=cover.BackColor; placeholder.ForeColor=muted;
            title.SetBounds(195,205,419,35); title.Font=new Font("Segoe UI",16,FontStyle.Bold);
            artist.SetBounds(197,245,415,25); album.SetBounds(197,274,415,25); time.SetBounds(197,310,419,30);
            title.AutoEllipsis=artist.AutoEllipsis=album.AutoEllipsis=true;
            artist.ForeColor=album.ForeColor=time.ForeColor=muted;
            AddButton(previous,"Previous",24,373,139);
            AddButton(play,"Play",173,373,139);
            AddButton(pause,"Pause",322,373,139);
            AddButton(next,"Next",471,373,144);
            publish.SetBounds(24,411,590,26); publish.Text="Share with Windows media controls and local wallpapers";
            coverSource.SetBounds(24,356,152,18);
            coverSource.Font=new Font("Segoe UI",8);
            coverSource.ForeColor=muted; coverSource.AutoEllipsis=true;
            rememberCover.SetBounds(24,439,590,26);
            rememberCover.Text="Save AirPlay covers on this PC for Bluetooth (turn off to forget)";
            rememberCover.Checked=coverCache.Enabled;
            rememberCover.CheckedChanged+=delegate {
                if(updatingCoverOption) return;
                try { coverCache.SetEnabled(rememberCover.Checked); pendingError=null; }
                catch(Exception) {
                    updatingCoverOption=true;
                    rememberCover.Checked=coverCache.Enabled;
                    updatingCoverOption=false;
                    pendingError="Ciao could not change the saved covers setting.";
                }
                ResetCoverLookup();
                Tick();
            };
            AddButton(diagnostics,"Copy playback diagnostics",24,207,263);
            diagnostics.Click+=delegate {
                try {
                    Clipboard.SetText("Ciao Now Playing\r\nArtwork: "+artDiagnostics+"\r\nWindows media: "+mediaDiagnostics+
                        "\r\nLocal wallpaper feed: "+(wallpaper!=null?"published":"inactive"));
                } catch(ExternalException) { status.Text="Ciao could not access the clipboard. Try again."; }
            };
            Controls.AddRange(new Control[]{heading,devices,status,cover,placeholder,title,artist,album,time,publish,coverSource,rememberCover});
            placeholder.BringToFront();
            try {
                using(var key=Registry.CurrentUser.OpenSubKey(SettingsKey))
                    publish.Checked=key==null || !Object.Equals(key.GetValue("ShareNowPlaying"),0);
            } catch(Exception) { publish.Checked=true; }
            airplay.Click+=delegate { ChooseAirPlay(); };
            bluetooth.Click+=async delegate { await ChooseBluetooth(); };
            connect.Click+=async delegate { await Connect(); };
            disconnect.Click+=delegate { ChooseAirPlay(); };
            previous.Click+=async delegate { await Send(4); };
            play.Click+=async delegate { await Send(0); };
            pause.Click+=async delegate { await Send(1); };
            next.Click+=async delegate { await Send(3); };
            publish.CheckedChanged+=delegate {
                ClearSharing();
                pendingError=null;
                try {
                    using(var key=Registry.CurrentUser.CreateSubKey(SettingsKey))
                        key.SetValue("ShareNowPlaying",publish.Checked?1:0,RegistryValueKind.DWord);
                } catch(Exception) { pendingError="Ciao could not save this sharing preference."; }
            };
            try { reader=new AirPlayReader(channel); }
            catch(Exception) { pendingError="The AirPlay details channel is unavailable."; }
            mode=1;
            LayoutPlaybackSettings(false);
            // Initialize and publish on the first UI tick, after the dispatcher
            // and the desktop window are ready for WinRT registration.
            timer.Interval=250;
            timer.Tick+=delegate { Tick(); };
            timer.Start();
        }

        void AddButton(Button button,string caption,int left,int top,int width) {
            button.Text=caption;
            button.SetBounds(left,top,width,34);
            button.FlatStyle=FlatStyle.Flat; button.UseVisualStyleBackColor=false;
            button.BackColor=Color.FromArgb(57,51,63); button.ForeColor=Color.White;
            button.FlatAppearance.BorderColor=Color.FromArgb(98,83,104);
            Controls.Add(button);
        }

        void Post(Action action) {
            if(IsDisposed || !IsHandleCreated) return;
            try { BeginInvoke(action); }
            catch(InvalidOperationException) { }
        }

        void LayoutPlaybackSettings(bool showBluetooth) {
            ClientSize=new Size(640,showBluetooth?470:256);
            airplay.Visible=devices.Visible=connect.Visible=disconnect.Visible=showBluetooth;
            play.Visible=pause.Visible=previous.Visible=next.Visible=showBluetooth;
            cover.Visible=title.Visible=artist.Visible=album.Visible=time.Visible=coverSource.Visible=showBluetooth;
            placeholder.Visible=showBluetooth && image==null;
            publish.Top=showBluetooth?411:106;
            rememberCover.Top=showBluetooth?439:135;
            status.Top=showBluetooth?153:161;
            diagnostics.Visible=!showBluetooth;
        }

        public void OpenSettings() {
            Show();
            WindowState=FormWindowState.Normal;
            Activate();
        }

        protected override void OnFormClosing(FormClosingEventArgs args) {
            if(!allowClose && args.CloseReason==CloseReason.UserClosing) {
                args.Cancel=true;
                Hide();
            }
            base.OnFormClosing(args);
        }

        void EndSource() {
            ++generation;
            ResetCoverLookup();
            connected=false; pendingError=null;
            var previousConnection=ams;
            ams=null;
            ClearSharing();
            if(previousConnection!=null) DisposeBluetooth(previousConnection);
        }

        static void DisposeBluetooth(AmsConnection connection) {
            try { connection.Dispose(); }
            catch(Exception) { } // Windows can invalidate GATT objects before disconnect notification.
        }

        void ChooseAirPlay() {
            EndSource();
            mode=1;
            LayoutPlaybackSettings(false);
            Tick();
        }

        async Task ChooseBluetooth() {
            EndSource();
            mode=2;
            LayoutPlaybackSettings(true);
            devices.Items.Clear(); devices.Enabled=true; devices.Visible=connect.Visible=true;
            connect.Enabled=false; disconnect.Enabled=true;
            int selectionGeneration=generation;
            status.Text="Checking paired Bluetooth LE devices...";
            Display(null);
            try {
                var paired=await AmsConnection.PairedDevices();
                if(generation!=selectionGeneration || IsDisposed) return;
                foreach(var device in paired) if(device.Pairing.IsPaired) devices.Items.Add(device);
                status.Text=devices.Items.Count==0
                    ?"No paired Bluetooth LE devices. Pair your iPhone in Windows Bluetooth settings, then choose Keep audio on iPhone again."
                    :"Select your paired iPhone, then choose Connect. Audio stays on the iPhone.";
            } catch(Exception) {
                if(generation==selectionGeneration && !IsDisposed)
                    status.Text="Windows Bluetooth LE is unavailable. Check Bluetooth and your adapter, then try again.";
            }
        }

        async Task Connect() {
            var device=devices.SelectedItem as DeviceInformation;
            if(mode!=2 || device==null || ams!=null) return;
            pendingError=null;
            var connection=new AmsConnection(Post);
            ams=connection;
            connection.Lost+=delegate { DropBluetooth(connection,"Bluetooth disconnected. Reconnect your iPhone to resume."); };
            devices.Enabled=connect.Enabled=false;
            status.Text="Connecting to the selected iPhone...";
            try {
                await connection.Open(device);
                if(ams!=connection || IsDisposed) return;
                connected=true;
                status.Text="Bluetooth connected. Play something on the iPhone to see details.";
            } catch(InvalidOperationException ex) { DropBluetooth(connection,ex.Message); }
              catch(Exception) { DropBluetooth(connection,"Could not connect to Apple Media Service. Check Bluetooth pairing and try again."); }
        }

        void DropBluetooth(AmsConnection connection,string message) {
            if(ams!=connection || IsDisposed) return;
            ams=null; connected=false; pendingError=null;
            ClearSharing();
            DisposeBluetooth(connection);
            devices.Enabled=true; connect.Enabled=devices.SelectedItem!=null;
            status.Text=message;
            Display(null);
        }

        async Task Send(byte command) {
            var connection=ams;
            if(!connected || connection==null) return;
            pendingError=null;
            try { await connection.Send(command); }
            catch(Exception) {
                if(ams==connection) pendingError="The iPhone did not accept this playback command.";
            }
        }

        void SystemCommand(SystemMediaTransportControlsButton button) {
            var connection=ams;
            Post(async delegate {
                if(!publish.Checked) return;
                if(mode==1 && button==SystemMediaTransportControlsButton.Stop && systemPlayback!=null) {
                    try {
                        if(!parent.HasExited) {
                            string receiver=parent.MainModule.FileName;
                            if(String.Equals(Path.GetFileName(receiver),"Ciao.exe",StringComparison.OrdinalIgnoreCase)) {
                                var info=new ProcessStartInfo(receiver,"--disconnect") { UseShellExecute=false };
                                using(var command=Process.Start(info)) { }
                            }
                        }
                    } catch(Exception) { pendingError="Ciao could not disconnect this AirPlay session."; }
                    return;
                }
                if(connection!=ams || mode!=2) return;
                switch(button) {
                    case SystemMediaTransportControlsButton.Play: await Send(0); break;
                    case SystemMediaTransportControlsButton.Pause: await Send(1); break;
                    case SystemMediaTransportControlsButton.Next: await Send(3); break;
                    case SystemMediaTransportControlsButton.Previous: await Send(4); break;
                }
            });
        }

        void Tick() {
            if(parent.HasExited) { allowClose=true; Close(); return; }
            if(showSettings.WaitOne(0)) OpenSettings();
            Track air=null;
            if(reader!=null) {
                try { air=reader.Read(); }
                catch(Exception) {
                    reader.Dispose(); reader=null;
                    pendingError="The AirPlay details channel closed.";
                }
            }
            if(air!=null && air.State==MediaPlaybackStatus.Playing && mode==2) {
                ChooseAirPlay();
                return;
            }
            Track current=air;
            if(mode==1) {
                status.Text=air==null?"Choose Ciao in the iPhone’s AirPlay audio picker."
                    :"AirPlay audio connected. Control playback from the iPhone.";
                if(air!=null && air.State==MediaPlaybackStatus.Stopped) current=null;
                if(current!=null && String.IsNullOrWhiteSpace(current.Title)) current.Title="AirPlay audio";
            } else {
                current=connected && ams!=null?ams.Track:null;
                if(current!=null) status.Text="Bluetooth playback details. Audio stays on the iPhone.";
            }
            Display(current);
        }

        void ResetCoverLookup() {
            matchKey=null; matchedCover=null; matched=false;
            lastSavedKey=null; lastSavedAirPlayCover=null;
        }

        byte[] SelectCover(Track current,string key) {
            if(current==null || mode!=2 || !rememberCover.Checked || !coverCache.Enabled || key==null) {
                matchKey=null; matchedCover=null; matched=false;
                return current!=null?current.Art:null;
            }
            if(matchKey!=key || !CoverCache.MatchingDuration(matchDuration,current.Duration)) {
                matchKey=key; matchDuration=current.Duration;
                matchSince=Stopwatch.GetTimestamp();
                matched=false; matchedCover=null;
            }
            // AMS delivers each field separately. Wait for these updates to settle.
            if(!matched && Stopwatch.GetTimestamp()-matchSince>=Stopwatch.Frequency) {
                matched=true;
                try { matchedCover=coverCache.Match(key,current.Duration); }
                catch(Exception) { pendingError="Ciao could not read saved covers. Turn the option off and on to start fresh."; }
            }
            return matchedCover;
        }

        async void Display(Track current) {
            bool hasTrack=current!=null && !String.IsNullOrWhiteSpace(current.Title);
            title.Text=hasTrack?current.Title:"No track";
            artist.Text=hasTrack?current.Artist:"";
            album.Text=hasTrack?current.Album:"";
            time.Text=hasTrack?Progress(current):"";
            var key=rememberCover.Checked?CoverCache.Key(current):null;
            var art=SelectCover(hasTrack?current:null,key);
            if(!Object.ReferenceEquals(art,sourceArt)) {
                sourceArt=art;
                var replacement=Artwork.Decode(art);
                cover.Image=replacement;
                placeholder.Visible=mode==2 && replacement==null;
                if(image!=null) image.Dispose();
                image=replacement;
            }
            string artworkSource=image==null?null:mode==2?"airplay-cache-metadata-match":
                current.ArtKind==2?"airplay-adjacent-cover":"airplay";
            coverSource.Text=artworkSource==null?"":mode==2?"Saved · metadata match":"From AirPlay";
            artDiagnostics=current==null?"No active track":
                current.Art!=null?(image!=null?"Image decoded ("+current.Art.Length+" bytes, "+artworkSource+")":
                    "Image received ("+current.Art.Length+" bytes) but format, dimensions or decoding failed"):
                current.ArtStatus==1?"Image received without a matching track identifier":
                current.ArtStatus==2?"Sender supplied an empty cover":
                current.ArtStatus==4?"Image exceeded the size limit":"No cover received for this track";
            if(mode==1 && artworkSource=="airplay" && rememberCover.Checked && key!=null &&
               (lastSavedAirPlayCover!=art || lastSavedKey!=key || !CoverCache.MatchingDuration(lastSavedDuration,current.Duration))) {
                lastSavedAirPlayCover=art; lastSavedKey=key; lastSavedDuration=current.Duration;
                try { coverCache.Remember(key,current.Duration,image); }
                catch(Exception) { pendingError="Ciao could not save the cover on this PC."; }
            }
            bool control=hasTrack && connected && ams!=null;
            previous.Enabled=control && ams.Can(4);
            play.Enabled=control && ams.Can(0);
            pause.Enabled=control && ams.Can(1);
            next.Enabled=control && ams.Can(3);
            if(!hasTrack) {
                if(systemUnavailable || wallpaperUnavailable) pendingError=null;
                ClearSharing();
            }
            if(hasTrack && publish.Checked && Stopwatch.GetTimestamp()>=nextTimeline) {
                nextTimeline=Stopwatch.GetTimestamp()+Stopwatch.Frequency;
                if(!wallpaperUnavailable) {
                    try {
                        if(wallpaper==null) wallpaper=new WallpaperFeed();
                        wallpaper.Publish(current,image,mode==1?"airplay":"bluetooth",artworkSource);
                    } catch(Exception) {
                        ClearWallpaper();
                        wallpaperUnavailable=true;
                    }
                }
                if(!systemUnavailable) {
                    var publishing=systemPlayback;
                    try {
                        if(publishing==null) {
                            publishing=new SystemPlayback(Handle);
                            systemPlayback=publishing;
                            publishing.Command+=SystemCommand;
                        }
                        // SMTC has no artwork provenance field. Only publish live artwork there.
                        await publishing.Update(current,artworkSource=="airplay"?image:null,play.Enabled,pause.Enabled,previous.Enabled,next.Enabled,mode==1);
                        if(publishing==systemPlayback && Stopwatch.GetTimestamp()>=nextMediaCheck) {
                            nextMediaCheck=Stopwatch.GetTimestamp()+5*Stopwatch.Frequency;
                            CheckVisibility(publishing,current.Title);
                        }
                    } catch(Exception) {
                        if(systemPlayback==publishing) {
                            ClearSystem();
                            systemUnavailable=true;
                            mediaDiagnostics="Windows rejected session publication";
                        }
                    }
                }
                if(systemUnavailable && wallpaperUnavailable) pendingError="Windows and local sharing are unavailable.";
                else if(systemUnavailable) pendingError="Windows media controls are unavailable. Local wallpaper sharing is on.";
                else if(wallpaperUnavailable) pendingError="Local wallpaper sharing is unavailable. Windows media controls are still enabled.";
            }
            if(pendingError!=null) status.Text=pendingError;
        }

        async void CheckVisibility(SystemPlayback publisher,string trackTitle) {
            string result;
            try {
                var manager=await GlobalSystemMediaTransportControlsSessionManager.RequestAsync().AsManagedTask();
                result="Submitted via "+publisher.Backend+"; Windows has not listed it";
                foreach(var session in manager.GetSessions()) {
                    if(!String.Equals(session.SourceAppUserModelId,Program.AppId,StringComparison.OrdinalIgnoreCase)) continue;
                    var track=await session.TryGetMediaPropertiesAsync().AsManagedTask();
                    if(track.Title==trackTitle) { result="Listed by Windows via "+publisher.Backend; break; }
                }
            } catch(Exception ex) {
                result="Could not enumerate Windows sessions (0x"+ex.HResult.ToString("X8",CultureInfo.InvariantCulture)+")";
            }
            if(systemPlayback==publisher) mediaDiagnostics=result;
        }

        static string Progress(Track track) {
            string state=track.State==MediaPlaybackStatus.Paused?"Paused":
                track.State==MediaPlaybackStatus.Playing?"Playing":"";
            double position=track.CurrentPosition;
            if(position<0 || track.Duration<=0) return state;
            string timing=FormatTime(position)+" / "+FormatTime(track.Duration);
            return state.Length==0?timing:state+"   "+timing;
        }

        static string FormatTime(double seconds) {
            var value=TimeSpan.FromSeconds(seconds);
            return value.TotalHours>=1?value.ToString(@"h\:mm\:ss"):value.ToString(@"m\:ss");
        }

        void ClearSharing() {
            ClearSystem();
            ClearWallpaper();
            nextTimeline=0;
            systemUnavailable=wallpaperUnavailable=false;
            mediaDiagnostics="No active Windows session";
            nextMediaCheck=0;
        }

        void ClearWallpaper() {
            if(wallpaper==null) return;
            var feed=wallpaper;
            wallpaper=null;
            try { feed.Dispose(); } catch(Exception) { }
        }

        void ClearSystem() {
            if(systemPlayback==null) return;
            var previousSession=systemPlayback;
            systemPlayback=null;
            try { previousSession.Dispose(); } catch(Exception) { }
        }

        protected override void OnFormClosed(FormClosedEventArgs args) {
            timer.Dispose();
            EndSource();
            if(reader!=null) reader.Dispose();
            cover.Image=null;
            if(image!=null) image.Dispose();
            showSettings.Dispose();
            parent.Dispose();
            base.OnFormClosed(args);
        }
    }

    public static class Program {
        [DllImport("shell32.dll",CharSet=CharSet.Unicode)]
        static extern int SetCurrentProcessExplicitAppUserModelID(string appId);

        public const string AppId="Tiwa.Ciao.NowPlaying";

        [STAThread]
        public static int Main(string[] args) {
            try {
                if(args.Length==1 && args[0]=="-ValidateOnly") { Validate(); return 0; }
                if(args.Length==2 && args[0]=="-ProbePublisher") return RunProbePublisher(args[1]);
                int parent=0;
                string channel=null;
                bool settings=false;
                for(int index=0;index<args.Length;++index) {
                    if(args[index]=="-ParentProcessId" && index+1<args.Length) Int32.TryParse(args[++index],out parent);
                    else if(args[index]=="-Channel" && index+1<args.Length) channel=args[++index];
                    else if(args[index]=="-ShowSettings") settings=true;
                    else return 2;
                }
                if(parent<=0 || String.IsNullOrEmpty(channel) ||
                   !channel.StartsWith(@"Local\Ciao.NowPlaying.",StringComparison.Ordinal)) return 2;
                Run(parent,channel,settings);
                return 0;
            } catch(Exception) { return 1; }
        }

        public static void Run(int parent,string channel,bool showSettings) {
            SetCurrentProcessExplicitAppUserModelID(AppId);
            Application.EnableVisualStyles();
            using(var window=new NowPlayingWindow(parent,channel))
            using(var context=new ApplicationContext()) {
                var handle=window.Handle; // Top-level HWND for the desktop SMTC registration.
                window.FormClosed+=delegate { context.ExitThread(); };
                if(showSettings) window.OpenSettings();
                Application.Run(context);
                GC.KeepAlive(handle);
            }
        }

        static async Task<GlobalSystemMediaTransportControlsSession> FindProbeSession(
            GlobalSystemMediaTransportControlsSessionManager manager,string title) {
            foreach(var session in manager.GetSessions()) {
                var properties=await session.TryGetMediaPropertiesAsync().AsManagedTask();
                if(properties.Title==title) return session;
            }
            return null;
        }

        static int RunProbePublisher(string title) {
            SetCurrentProcessExplicitAppUserModelID(AppId);
            int exit=1;
            using(var window=new Form { Text="Ciao media validation",ShowInTaskbar=false })
            using(var context=new ApplicationContext())
            using(var timer=new System.Windows.Forms.Timer { Interval=100 })
            using(var session=new SystemPlayback(window.Handle))
            using(var artwork=new Bitmap(12,12)) {
                timer.Tick+=async delegate {
                    timer.Stop();
                    try {
                        var track=new Track {
                            Title=title,Artist="Synthetic artist",Album="Synthetic album",
                            Position=12,Duration=85,State=MediaPlaybackStatus.Playing
                        };
                        await session.Update(track,artwork,true,true,false,false);
                        await Task.Delay(7500);
                        session.Clear();
                        exit=0;
                    } catch(Exception) { }
                    finally { context.ExitThread(); }
                };
                timer.Start();
                Application.Run(context);
            }
            return exit;
        }

        static async Task<string> CheckSystemSession(string executable) {
            var manager=await GlobalSystemMediaTransportControlsSessionManager.RequestAsync().AsManagedTask();
            string title="Ciao-Playback-Probe-"+Guid.NewGuid().ToString("N");
            using(var process=Process.Start(new ProcessStartInfo(executable,"-ProbePublisher "+title) {UseShellExecute=false})) {
                GlobalSystemMediaTransportControlsSession observed=null;
                for(int check=0;check<24 && observed==null;++check) {
                    await Task.Delay(250);
                    if(process.HasExited) throw new InvalidOperationException("The Ciao publisher exited during the media-session probe.");
                    observed=await FindProbeSession(manager,title);
                }
                if(observed==null) throw new InvalidOperationException("Windows did not enumerate the background Ciao SMTC session.");
                var media=await observed.TryGetMediaPropertiesAsync().AsManagedTask();
                var timeline=observed.GetTimelineProperties();
                if(media.Artist!="Synthetic artist" || media.AlbumTitle!="Synthetic album" || media.Thumbnail==null ||
                   observed.GetPlaybackInfo().PlaybackStatus!=GlobalSystemMediaTransportControlsSessionPlaybackStatus.Playing ||
                   Math.Abs(timeline.Position.TotalSeconds-12)>2 || Math.Abs(timeline.EndTime.TotalSeconds-85)>1)
                    throw new InvalidOperationException("Windows SMTC did not expose Ciao's metadata, thumbnail, status and timeline.");
                using(var thumbnail=await media.Thumbnail.OpenReadAsync().AsManagedTask()) {
                    if(thumbnail.Size==0) throw new InvalidOperationException("The Windows media thumbnail was empty.");
                }
                for(int check=0;check<44;++check) {
                    await Task.Delay(250);
                    if(await FindProbeSession(manager,title)==null)
                        return "PASS: Windows enumerated and cleared the background Ciao media session.";
                }
                throw new InvalidOperationException("Windows still exposed the cleared Ciao media session.");
            }
        }

        public static string ProbeSystemMedia(string executable) {
            string result=null;
            Exception failure=null;
            using(var window=new Form { ShowInTaskbar=false })
            using(var context=new ApplicationContext())
            using(var starter=new System.Windows.Forms.Timer { Interval=100 })
            using(var timeout=new System.Windows.Forms.Timer { Interval=20000 }) {
                var handle=window.Handle;
                starter.Tick+=async delegate {
                    starter.Stop();
                    try { result=await CheckSystemSession(executable); }
                    catch(Exception ex) { failure=ex; }
                    finally { context.ExitThread(); }
                };
                timeout.Tick+=delegate {
                    failure=new TimeoutException("Windows SMTC did not respond within 20 seconds.");
                    context.ExitThread();
                };
                starter.Start(); timeout.Start();
                Application.Run(context);
                GC.KeepAlive(handle);
            }
            if(failure!=null) throw failure;
            return result;
        }

        static WallpaperTrack ReadProbeFeed(string name) {
            try {
                using(var file=MemoryMappedFile.OpenExisting(name,MemoryMappedFileRights.Read))
                using(var view=file.CreateViewAccessor(0,WallpaperFeed.Capacity,MemoryMappedFileAccess.Read)) {
                    int version=view.ReadInt32(0);
                    if((version&1)!=0) return null;
                    Thread.MemoryBarrier();
                    int count=view.ReadInt32(4);
                    if(count<=0 || count>WallpaperFeed.Capacity-WallpaperFeed.HeaderSize) return null;
                    var bytes=new byte[count];
                    view.ReadArray(WallpaperFeed.HeaderSize,bytes,0,count);
                    Thread.MemoryBarrier();
                    if(version!=view.ReadInt32(0)) return null;
                    using(var json=new MemoryStream(bytes))
                        return (WallpaperTrack)new DataContractJsonSerializer(typeof(WallpaperTrack)).ReadObject(json);
                }
            } catch(FileNotFoundException) { return null; }
        }

        static async Task VerifyAutomaticSystemMedia(string title) {
            var manager=await GlobalSystemMediaTransportControlsSessionManager.RequestAsync().AsManagedTask();
            for(int check=0;check<28;++check) {
                var session=await FindProbeSession(manager,title);
                if(session!=null) {
                    var data=await session.TryGetMediaPropertiesAsync().AsManagedTask();
                    var playback=session.GetPlaybackInfo();
                    if(data.Thumbnail==null || playback.PlaybackStatus!=GlobalSystemMediaTransportControlsSessionPlaybackStatus.Playing ||
                       playback.Controls.IsPlayEnabled || playback.Controls.IsPauseEnabled || !playback.Controls.IsStopEnabled ||
                       Math.Abs(session.GetTimelineProperties().EndTime.TotalSeconds-85)>1)
                        throw new InvalidOperationException("Windows did not preserve the active AirPlay media session and its capabilities.");
                    return;
                }
                await Task.Delay(250);
            }
            throw new InvalidOperationException("Windows did not enumerate the ordinary AirPlay session with Stop enabled.");
        }

        public static string ProbeAirPlayBackground(string executable) {
            string sid;
            using(var identity=WindowsIdentity.GetCurrent()) sid=identity.User.Value;
            string feed=@"Local\Tiwa.Ciao.NowPlaying.v1."+sid;
            try {
                using(var existing=MemoryMappedFile.OpenExisting(feed,MemoryMappedFileRights.Read))
                    throw new InvalidOperationException("Stop the existing Ciao media feed before running the synthetic check.");
            } catch(FileNotFoundException) { }

            string channel=@"Local\Ciao.NowPlaying."+Guid.NewGuid().ToString("B");
            const string title="Synthetic AirPlay playback";
            using(var settings=new EventWaitHandle(false,EventResetMode.AutoReset,channel+".ShowSettings"))
            using(var map=MemoryMappedFile.CreateNew(channel,AirPlayReader.ArtOffset+AirPlayReader.MaxArt))
            using(var writer=map.CreateViewAccessor())
            using(var image=new Bitmap(20,20))
            using(var png=new MemoryStream()) {
                image.SetPixel(3,3,Color.DarkOrange);
                image.Save(png,ImageFormat.Png);
                byte[] art=png.ToArray();
                writer.Write(0,2); writer.Write(4,2); writer.Write(8,1);
                writer.Write(16,12000); writer.Write(20,85000); writer.Write(24,art.Length); writer.Write(28,1);
                writer.Write(32,3); writer.Write(36,3); writer.Write(40,1);
                byte[] text=Encoding.UTF8.GetBytes(title);
                writer.WriteArray(44,text,0,text.Length);
                writer.WriteArray(AirPlayReader.ArtOffset,art,0,art.Length);
                int parent;
                using(var self=Process.GetCurrentProcess()) parent=self.Id;
                using(var worker=Process.Start(new ProcessStartInfo(executable,
                    "-ParentProcessId "+parent+" -Channel \""+channel+"\"") {UseShellExecute=false})) {
                    try {
                        WallpaperTrack observed=null;
                        for(int check=0;check<80 && observed==null;++check) {
                            Thread.Sleep(125);
                            if(worker.HasExited) throw new InvalidOperationException("The installed AirPlay worker exited.");
                            observed=ReadProbeFeed(feed);
                        }
                        if(observed==null) throw new InvalidOperationException("The installed worker did not publish the AirPlay feed.");
                        worker.Refresh();
                        if(worker.MainWindowHandle!=IntPtr.Zero)
                            throw new InvalidOperationException("The AirPlay worker opened a visible window.");
                        if(observed.Title!=title || observed.Source!="airplay" || observed.PlaybackState!="playing" ||
                           observed.PositionSeconds!=12 || observed.DurationSeconds!=85)
                            throw new InvalidOperationException("The AirPlay feed did not preserve title, playback state and timeline.");
                        if(observed.ArtworkSource!="airplay" || !Artwork.ValidHeader(Convert.FromBase64String(observed.ArtworkPngBase64)))
                            throw new InvalidOperationException("The AirPlay feed did not preserve the matching cover.");
                        Task.Run(delegate { return VerifyAutomaticSystemMedia(title); }).GetAwaiter().GetResult();
                        writer.Write(4,3);
                        Thread.MemoryBarrier();
                        writer.Write(8,0);
                        Thread.MemoryBarrier();
                        writer.Write(4,4);
                        for(int check=0;check<24;++check) {
                            Thread.Sleep(125);
                            if(ReadProbeFeed(feed)==null && !worker.HasExited)
                                return "PASS: installed AirPlay worker published artwork and timing to Windows and the wallpaper feed without opening a window, then cleared the feed.";
                        }
                        throw new InvalidOperationException("The AirPlay worker kept publishing after disconnect.");
                    } finally {
                        if(!worker.HasExited) { worker.Kill(); worker.WaitForExit(2000); }
                    }
                }
            }
        }

        static void ValidateWallpaperFeed() {
            string sid;
            using(var identity=WindowsIdentity.GetCurrent()) sid=identity.User.Value;
            string suffix=".test."+Guid.NewGuid().ToString("N");
            string name=@"Local\Tiwa.Ciao.NowPlaying.v1."+sid+suffix;
            using(var artwork=new Bitmap(8,8))
            using(var producer=new WallpaperFeed(suffix)) {
                producer.Publish(new Track {
                    Title="Local display test",Artist="Artist",Album="Album",Position=15,Duration=90,State=MediaPlaybackStatus.Paused
                },artwork,"bluetooth","airplay-cache-metadata-match");
                bool denied=false;
                try {
                    using(var writable=MemoryMappedFile.OpenExisting(name,MemoryMappedFileRights.Write)) { }
                } catch(UnauthorizedAccessException) { denied=true; }
                if(!denied) throw new InvalidOperationException("A wallpaper consumer obtained write access.");
                using(var mapping=MemoryMappedFile.OpenExisting(name,MemoryMappedFileRights.Read))
                using(var consumer=mapping.CreateViewAccessor(0,WallpaperFeed.Capacity,MemoryMappedFileAccess.Read)) {
                    int before=consumer.ReadInt32(0);
                    int size=consumer.ReadInt32(4);
                    if((before&1)!=0 || size<=0 || size>WallpaperFeed.Capacity-WallpaperFeed.HeaderSize)
                        throw new InvalidOperationException("Wallpaper snapshot header was invalid.");
                    var bytes=new byte[size];
                    consumer.ReadArray(WallpaperFeed.HeaderSize,bytes,0,size);
                    using(var stream=new MemoryStream(bytes)) {
                        var data=(WallpaperTrack)new DataContractJsonSerializer(typeof(WallpaperTrack)).ReadObject(stream);
                        if(consumer.ReadInt32(0)!=before || data.Version!=1 || data.Source!="bluetooth" || data.ArtworkSource!="airplay-cache-metadata-match" ||
                           data.Title!="Local display test" || data.PlaybackState!="paused" || data.PositionSeconds!=15 ||
                           data.DurationSeconds!=90 || !Artwork.ValidHeader(Convert.FromBase64String(data.ArtworkPngBase64)))
                            throw new InvalidOperationException("Read-only wallpaper snapshot did not round-trip.");
                    }
                    producer.Dispose();
                    if(consumer.ReadInt32(4)!=0) throw new InvalidOperationException("Wallpaper snapshot did not clear.");
                }
            }
        }

        static void ValidateCoverCache() {
            string directory=Path.Combine(Path.GetTempPath(),"Ciao-cover-test-"+Guid.NewGuid().ToString("N"));
            string path=Path.Combine(directory,"covers");
            var cache=new CoverCache(path);
            var track=new Track {Title="Synthetic title",Artist="Cafe\u0301",Album="Mock album",Duration=180};
            string key=CoverCache.Key(track);
            try {
                using(var cover=new Bitmap(16,16)) {
                    cache.Remember(key,180,cover);
                    if(File.Exists(path)) throw new InvalidOperationException("Cover caching was active without opt-in.");
                    cache.SetEnabled(true);
                    cache.Remember(key,180,cover);
                    track.Artist="Café";
                    var reopened=new CoverCache(path);
                    if(CoverCache.Key(track)!=key || reopened.Match(key,180.25)==null || reopened.Match(key,183)!=null)
                        throw new InvalidOperationException("Saved cover did not match the complete track or was used for another duration.");
                    track.Album="Other edition";
                    if(reopened.Match(CoverCache.Key(track),180)!=null)
                        throw new InvalidOperationException("A different album inherited a cover.");
                    track.Album="";
                    if(CoverCache.Key(track)!=null) throw new InvalidOperationException("Incomplete track identity was accepted.");
                    cover.SetPixel(4,4,Color.Red);
                    reopened.Remember(key,180,cover);
                    if(new CoverCache(path).Match(key,180)!=null)
                        throw new InvalidOperationException("A conflicting cover was reused.");
                    cache.SetEnabled(false);
                    if(File.Exists(path) || cache.Match(key,180)!=null)
                        throw new InvalidOperationException("Turning off cover reuse did not forget the saved cover.");
                }
            } finally {
                File.Delete(path);
                if(Directory.Exists(directory)) Directory.Delete(directory);
            }
        }

        public static string Validate() {
            ValidateCoverCache();
            ValidateWallpaperFeed();
            var track=new Track();
            AmsConnection.Apply(track,2,2,"Synthetic test title");
            AmsConnection.Apply(track,2,0,"Test artist");
            AmsConnection.Apply(track,2,1,"Test album");
            AmsConnection.Apply(track,2,3,"200.25");
            AmsConnection.Apply(track,0,1,"1,1.0,15.25");
            if(track.Title!="Synthetic test title" || track.Artist!="Test artist" || track.Album!="Test album" ||
                track.Duration!=200.25 || track.Position!=15.25 || track.State!=MediaPlaybackStatus.Playing)
                throw new InvalidOperationException("Bluetooth metadata mapping failed");
            AmsConnection.Apply(track,0,1,"0,1.0,17.5");
            if(track.State!=MediaPlaybackStatus.Paused || track.CurrentPosition!=17.5)
                throw new InvalidOperationException("Bluetooth paused position advanced");
            AmsConnection.Apply(track,0,1,"1,NaN,15");
            if(track.Position>=0 || track.State!=MediaPlaybackStatus.Changing)
                throw new InvalidOperationException("Malformed playback state was accepted");

            using(var source=new Bitmap(12,12))
            using(var png=new MemoryStream()) {
                source.Save(png,ImageFormat.Png);
                var bytes=png.ToArray();
                using(var decoded=Artwork.Decode(bytes)) {
                    if(decoded==null || decoded.Width!=12) throw new InvalidOperationException("Artwork decode failed");
                }
                bytes[16]=1;
                if(Artwork.ValidHeader(bytes)) throw new InvalidOperationException("Oversized artwork was accepted");
            }

            string name=@"Local\Ciao.NowPlaying.Test."+Guid.NewGuid().ToString("N");
            using(var file=MemoryMappedFile.CreateNew(name,AirPlayReader.ArtOffset+AirPlayReader.MaxArt))
            using(var writer=file.CreateViewAccessor())
            using(var reader=new AirPlayReader(name)) {
                writer.Write(0,2); writer.Write(4,2); writer.Write(8,1);
                writer.Write(12,Environment.TickCount);
                writer.Write(16,2000); writer.Write(20,10000);
                var nameBytes=Encoding.UTF8.GetBytes("AirPlay test");
                writer.WriteArray(44,nameBytes,0,nameBytes.Length);
                var audio=reader.Read();
                if(audio.Title!="AirPlay test" || audio.Position!=2 || audio.Duration!=10 || audio.Art!=null)
                    throw new InvalidOperationException("AirPlay snapshot could not be read");
                writer.Write(4,3); writer.Write(8,0);
                if(reader.Read()!=audio) throw new InvalidOperationException("An incomplete snapshot was published");
                writer.Write(4,4);
                if(reader.Read()!=null) throw new InvalidOperationException("Disconnected track remained visible");
            }
            return "PASS: Now Playing helper compilation, AMS playback decoding, bounded artwork, opt-in local cover matching, and AirPlay and wallpaper snapshot/clear checks.";
        }
    }
}
