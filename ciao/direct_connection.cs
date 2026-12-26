// SPDX-License-Identifier: GPL-3.0-or-later
// Compiled in memory by Windows PowerShell; no SDK or .NET download required.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.ServiceProcess;
using System.Text;
using Microsoft.Win32;
using System.Threading;
using System.Windows.Forms;
using Windows.Devices.WiFiDirect;
using Windows.Foundation;
using Windows.Security.Credentials;
using Size=System.Drawing.Size;

namespace CiaoDirect {
    sealed class WifiCredentials {
        public readonly string Ssid, Password;
        public WifiCredentials(string ssid,string password) { Ssid=ssid; Password=password; }
    }

    sealed class CredentialStore {
        public const string UserKey=@"Software\Ciao\DirectConnection";
        const string Value="CredentialsV1";
        readonly string path;
        public CredentialStore(string path) { this.path=path; }

        public WifiCredentials LoadOrCreate() {
            using(var key=Registry.CurrentUser.OpenSubKey(path)) {
                if(key!=null) {
                    var saved=key.GetValue(Value,null,RegistryValueOptions.DoNotExpandEnvironmentNames);
                    if(saved!=null) {
                        try {
                            var encrypted=(byte[])saved;
                            if(encrypted.Length>1024) throw new FormatException();
                            var clear=ProtectedData.Unprotect(encrypted,null,DataProtectionScope.CurrentUser);
                            try {
                                var fields=Encoding.ASCII.GetString(clear).Split('\n');
                                if(fields.Length!=2 || !fields[0].StartsWith("Ciao-",StringComparison.Ordinal) ||
                                   !IsHex(fields[0].Substring(5),12) || !IsHex(fields[1],32)) throw new FormatException();
                                return new WifiCredentials(fields[0],fields[1]);
                            } finally { Array.Clear(clear,0,clear.Length); }
                        } catch(Exception ex) {
                            throw new DirectFailure("Saved Wi-Fi credentials could not be read. Choose Reset Wi-Fi to create a new name and password.",ex);
                        }
                    }
                }
            }
            return Reset();
        }

        public WifiCredentials Reset() {
            var random=new byte[22];
            using(var rng=RandomNumberGenerator.Create()) rng.GetBytes(random);
            var credentials=new WifiCredentials("Ciao-"+BitConverter.ToString(random,0,6).Replace("-",""),
                BitConverter.ToString(random,6,16).Replace("-",""));
            Array.Clear(random,0,random.Length);
            var clear=Encoding.ASCII.GetBytes(credentials.Ssid+"\n"+credentials.Password);
            try {
                var encrypted=ProtectedData.Protect(clear,null,DataProtectionScope.CurrentUser);
                using(var key=Registry.CurrentUser.CreateSubKey(path)) key.SetValue(Value,encrypted,RegistryValueKind.Binary);
            } finally { Array.Clear(clear,0,clear.Length); }
            return credentials;
        }

        static bool IsHex(string value,int length) {
            if(value.Length!=length) return false;
            foreach(char ch in value) if(!Uri.IsHexDigit(ch)) return false;
            return true;
        }
    }

    sealed class DirectFailure : Exception {
        public DirectFailure(string message,Exception inner=null) : base(message,inner) { }
    }

    static class Diagnostics {
        const int EndpointUnavailable=unchecked((int)0x800706D9);
        const int AccessDenied=unchecked((int)0x80070005);
        const string LogValue="Diagnostics";
        const string WindowsServices="Open Services (services.msc) or ask your Windows administrator to check ";
        static readonly string Session=Guid.NewGuid().ToString("N");

        public static string[] Read() {
            using(var key=Registry.CurrentUser.OpenSubKey(CredentialStore.UserKey))
                return key==null ? new string[0] : key.GetValue(LogValue) as string[] ?? new string[0];
        }

        public static void Write(string stage,string result) {
            // Only fixed stage names, status enums and error codes reach the log.
            try {
                var log=new List<string>(Read());
                log.Add(DateTime.UtcNow.ToString("o")+" session="+Session+" stage="+stage+" result="+result);
                if(log.Count>64) log.RemoveRange(0,log.Count-64);
                using(var key=Registry.CurrentUser.CreateSubKey(CredentialStore.UserKey))
                    key.SetValue(LogValue,log.ToArray(),RegistryValueKind.MultiString);
            } catch(Exception) { }
        }

        public static string Code(Exception ex) { return "0x"+ex.GetBaseException().HResult.ToString("X8"); }

        public static string Explain(string stage,Exception ex) {
            if(ex is DirectFailure) return ex.Message;
            int hr=ex.GetBaseException().HResult;
            bool firewall=stage.StartsWith("firewall.",StringComparison.Ordinal);
            if(hr==EndpointUnavailable) {
                if(firewall)
                    return "Windows Firewall is unavailable (0x800706D9). "+WindowsServices+
                        "Windows Defender Firewall, Base Filtering Engine and RPC.";
                return "A Windows service required for local Wi-Fi is unavailable (0x800706D9). "+WindowsServices+
                    "WLAN AutoConfig and RPC.";
            }
            if(firewall && hr==AccessDenied)
                return "Windows blocked Ciao's temporary firewall rule. Allow the administrator prompt or ask your administrator to check firewall policy.";
            if(firewall)
                return "Ciao could not update its temporary firewall rule. Ask your administrator to check Windows Firewall, then try again.";
            if(stage.StartsWith("credentials.",StringComparison.Ordinal))
                return "Ciao could not access its saved Wi-Fi credentials. Use the same Windows account that approved the administrator prompt and try again.";
            return "Ciao could not start or check local Wi-Fi. Turn Wi-Fi on and Mobile hotspot off, then check your Wi-Fi driver.";
        }

        public static string PublisherFailure(WiFiDirectError error) {
            if(error==WiFiDirectError.RadioNotAvailable)
                return "The Wi-Fi Direct radio is unavailable. Turn on Wi-Fi, turn off airplane mode, and check that the adapter supports Wi-Fi Direct.";
            if(error==WiFiDirectError.ResourceInUse)
                return "Windows Wi-Fi Direct is busy. Turn off Mobile hotspot in Windows Settings and disconnect any wireless display, then try again.";
            return "Windows stopped Wi-Fi Direct. Turn Wi-Fi on and Mobile hotspot off, then try again.";
        }

        public static void CheckServices(bool wifiOnly) {
            if(wifiOnly) CheckService("WlanSvc","WLAN AutoConfig");
            else {
                CheckService("RpcSs","Remote Procedure Call (RPC)");
                CheckService("RpcEptMapper","RPC Endpoint Mapper");
                CheckService("BFE","Base Filtering Engine");
                CheckService("MpsSvc","Windows Defender Firewall");
            }
        }

        static void CheckService(string name,string label) {
            ServiceControllerStatus status;
            try {
                using(var service=new ServiceController(name)) status=service.Status;
            } catch(Exception ex) {
                Write("preflight.service."+name,Code(ex));
                return; // The underlying API still checks availability and permissions.
            }
            Write("preflight.service."+name,status.ToString());
            if(status!=ServiceControllerStatus.Running)
                throw new DirectFailure(label+" is "+status.ToString().ToLowerInvariant()+". "+WindowsServices+label+", then try again.");
        }

        public static void CheckAdapters() {
            bool hasWifi=false, activeDirect=false;
            foreach(var nic in NetworkInterface.GetAllNetworkInterfaces()) {
                hasWifi|=nic.NetworkInterfaceType==NetworkInterfaceType.Wireless80211;
                activeDirect|=nic.OperationalStatus==OperationalStatus.Up && Network.IsDirectAdapter(nic);
            }
            Write("preflight.wifi-adapter",hasWifi?"present":"not-detected");
            Write("preflight.wifi-direct-adapter",activeDirect?"already-active":"inactive");
            // An active virtual adapter can also be a wireless display. Use the
            // publisher's ResourceInUse result to confirm a resource conflict.
            if(!hasWifi)
                throw new DirectFailure("Windows did not report a Wi-Fi adapter. Enable the adapter or install its Windows driver, then try again.");
        }

        public static bool Cleanup(Action stop,Action removeRule,Action<string,string> log) {
            bool success=TryCleanup("wifi.stop",stop,log);
            return TryCleanup("firewall.remove",removeRule,log) && success;
        }

        static bool TryCleanup(string stage,Action action,Action<string,string> log) {
            if(action==null) return true;
            try { action(); return true; }
            catch(Exception ex) { log(stage,Code(ex)); return false; }
        }
    }

    public sealed class Network : IDisposable {
        readonly object gate=new object();
        readonly List<WiFiDirectDevice> peers=new List<WiFiDirectDevice>();
        WiFiDirectAdvertisementPublisher publisher;
        WiFiDirectConnectionListener listener;
        TypedEventHandler<WiFiDirectAdvertisementPublisher,WiFiDirectAdvertisementPublisherStatusChangedEventArgs> statusChanged;
        TypedEventHandler<WiFiDirectConnectionListener,WiFiDirectConnectionRequestedEventArgs> connectionRequested;
        HashSet<string> previous;
        int generation, pending;
        string status="Stopped";
        WiFiDirectError error;
        bool startAttempted;
        string[] publishedLink;
        public string Status { get { lock(gate) return status; } }
        public WiFiDirectError Error { get { lock(gate) return error; } }

        internal void Start(WifiCredentials credentials) {
            previous=new HashSet<string>();
            foreach(var nic in NetworkInterface.GetAllNetworkInterfaces())
                if(nic.OperationalStatus==OperationalStatus.Up)
                    foreach(var ip in nic.GetIPProperties().UnicastAddresses)
                        previous.Add(nic.Id+"/"+ip.Address);
            var next=new WiFiDirectAdvertisementPublisher();
            int session;
            lock(gate) {
                session=++generation; publisher=next; status="Starting"; error=WiFiDirectError.Success;
            }
            Configure(next,credentials);
            statusChanged=(sender,args)=> {
                lock(gate) {
                    if(session!=generation) return;
                    error=args.Error;
                    status=args.Status.ToString();
                }
            };
            next.StatusChanged+=statusChanged;
            var incoming=new WiFiDirectConnectionListener();
            connectionRequested=(sender,args)=> {
                var request=args.GetConnectionRequest();
                lock(gate) {
                    if(session!=generation || pending>=8) { request.Dispose(); return; }
                    ++pending;
                }
                ThreadPool.QueueUserWorkItem(ignored=> {
                    try {
                        var operation=WiFiDirectDevice.FromIdAsync(request.DeviceInformation.Id);
                        var info=(IAsyncInfo)operation;
                        var deadline=DateTime.UtcNow.AddSeconds(30);
                        while(info.Status==AsyncStatus.Started && DateTime.UtcNow<deadline) {
                            lock(gate) { if(session!=generation) break; }
                            Thread.Sleep(100);
                        }
                        if(info.Status==AsyncStatus.Completed) {
                            var peer=operation.GetResults();
                            lock(gate) {
                                if(peer!=null && session==generation) peers.Add(peer);
                                else if(peer!=null) peer.Dispose();
                            }
                        } else info.Cancel();
                        info.Close();
                    } catch(Exception) {
                        // A cancelled/failed phone join must not end the access point.
                    } finally { request.Dispose(); lock(gate) --pending; }
                });
            };
            listener=incoming;
            incoming.ConnectionRequested+=connectionRequested;
            startAttempted=true;
            next.Start();
        }

        internal static void Configure(WiFiDirectAdvertisementPublisher target,WifiCredentials credentials) {
            target.Advertisement.IsAutonomousGroupOwnerEnabled=true;
            var legacy=target.Advertisement.LegacySettings;
            legacy.IsEnabled=true;
            legacy.Ssid=credentials.Ssid;
            legacy.Passphrase=new PasswordCredential { Password=credentials.Password };
            if(legacy.Ssid!=credentials.Ssid || legacy.Passphrase.Password!=credentials.Password)
                throw new DirectFailure("Windows did not accept the saved Wi-Fi credentials. Check your Wi-Fi driver, then try again.");
        }

        internal static bool IsDirectAdapter(NetworkInterface nic) {
            return nic.Description.IndexOf("Wi-Fi Direct",StringComparison.OrdinalIgnoreCase)>=0;
        }

        public string[] FindAddress() {
            if(previous==null) return null;
            foreach(var nic in NetworkInterface.GetAllNetworkInterfaces()) {
                if(nic.OperationalStatus!=OperationalStatus.Up ||
                    !IsDirectAdapter(nic)) continue;
                foreach(var ip in nic.GetIPProperties().UnicastAddresses) {
                    var bytes=ip.Address.GetAddressBytes();
                    if(ip.Address.AddressFamily!=AddressFamily.InterNetwork ||
                        ip.DuplicateAddressDetectionState!=DuplicateAddressDetectionState.Preferred ||
                        bytes[0]==0 || bytes[0]==127 || (bytes[0]==169 && bytes[1]==254) ||
                        previous.Contains(nic.Id+"/"+ip.Address)) continue;
                    return new[]{ip.Address.ToString(),Subnet(ip.Address,ip.IPv4Mask)};
                }
            }
            return null;
        }

        public static string Subnet(IPAddress address,IPAddress mask) {
            var a=address.GetAddressBytes(); var m=mask.GetAddressBytes();
            if(a.Length!=4 || m.Length!=4) throw new ArgumentException("IPv4 required");
            int bits=0; bool zero=false;
            for(int i=0;i<4;++i) for(int bit=7;bit>=0;--bit) {
                if((m[i]&(1<<bit))!=0) { if(zero) throw new ArgumentException("Invalid subnet mask"); ++bits; }
                else zero=true;
            }
            if(bits==0) throw new ArgumentException("Missing local subnet");
            for(int i=0;i<4;++i) a[i]=(byte)(a[i]&m[i]);
            return new IPAddress(a)+"/"+bits;
        }

        public void Stop() {
            lock(gate) {
                ++generation;
                foreach(var peer in peers) { try { peer.Dispose(); } catch(Exception) { } }
                peers.Clear(); status="Stopped";
            }
            if(listener!=null && connectionRequested!=null) {
                try { listener.ConnectionRequested-=connectionRequested; }
                catch(Exception ex) { Diagnostics.Write("wifi.listener.detach",Diagnostics.Code(ex)); }
            }
            listener=null; connectionRequested=null;
            if(publisher==null) return;
            if(statusChanged!=null) {
                try { publisher.StatusChanged-=statusChanged; }
                catch(Exception ex) { Diagnostics.Write("wifi.publisher.detach",Diagnostics.Code(ex)); }
                statusChanged=null;
            }
            if(startAttempted) {
                var current=publisher.Status;
                if(current==WiFiDirectAdvertisementPublisherStatus.Started ||
                   current==WiFiDirectAdvertisementPublisherStatus.Created) publisher.Stop();
                var deadline=Stopwatch.StartNew();
                while(IsStillPublished() && deadline.ElapsedMilliseconds<1500) Thread.Sleep(50);
                if(IsStillPublished()) throw new DirectFailure("Windows is still stopping local Wi-Fi. Try Stop again.");
            }
            publisher=null; startAttempted=false; publishedLink=null;
        }
        internal bool ConfirmLink(string[] link) {
            if(publishedLink==null) publishedLink=link;
            return SameLink(publishedLink,link);
        }

        bool IsStillPublished() {
            return publisher.Status==WiFiDirectAdvertisementPublisherStatus.Started ||
                (publishedLink!=null && SameLink(publishedLink,FindAddress()));
        }

        static bool SameLink(string[] left,string[] right) {
            return right!=null && left[0]==right[0] && left[1]==right[1];
        }

        public void Dispose() { Stop(); }
    }

    sealed class ConnectionWindow : Form {
        readonly Network network=new Network();
        readonly Label state=new Label();
        readonly TextBox details=new TextBox();
        readonly PictureBox qr=new PictureBox();
        readonly Label scan=new Label();
        readonly Button start=new Button(), stop=new Button(), reset=new Button(), copy=new Button();
        readonly CredentialStore store=new CredentialStore(CredentialStore.UserKey);
        WifiCredentials credentials;
        readonly System.Windows.Forms.Timer timer=new System.Windows.Forms.Timer();
        readonly Process parent;
        readonly string receiver, rule;
        bool waiting, active, firewall, cleanupPending;
        readonly Stopwatch starting=new Stopwatch();

        public ConnectionWindow(string executable,int parentId,string sid) {
            receiver=executable; rule="Ciao direct connection ("+sid+")";
            if(parentId>0) parent=Process.GetProcessById(parentId);
            Text="Ciao direct connection"; ClientSize=new Size(800,355);
            AutoScaleMode=AutoScaleMode.Font;
            FormBorderStyle=FormBorderStyle.FixedDialog; MaximizeBox=false;
            StartPosition=FormStartPosition.CenterScreen;
            Font=new Font("Segoe UI",10);
            var instructions=new Label { Left=20,Top=18,Width=460,Height=65,
                Text="Create local Wi-Fi for your iPhone. No router or internet is needed.\nKeep this window open while using the connection." };
            state.SetBounds(20,88,460,82); state.Text="Ready to start";
            details.SetBounds(20,174,460,82); details.Multiline=true; details.ReadOnly=true;
            details.Text="After starting, join the network in iPhone Settings > Wi-Fi, then choose Screen Mirroring > Ciao.";
            scan.SetBounds(500,40,280,28); scan.Text="Scan with iPhone Camera to join"; scan.Visible=false;
            qr.SetBounds(500,70,270,270); qr.SizeMode=PictureBoxSizeMode.CenterImage; qr.Visible=false;
            start.SetBounds(20,266,220,34); start.Text="Start local Wi-Fi";
            stop.SetBounds(260,266,220,34); stop.Text="Stop"; stop.Enabled=false;
            reset.SetBounds(20,307,220,34); reset.Text="Reset Wi-Fi...";
            copy.SetBounds(260,307,220,34); copy.Text="Copy diagnostics";
            Controls.AddRange(new Control[]{instructions,state,details,start,stop,reset,copy,scan,qr});
            start.Click+=(sender,args)=>StartNetwork();
            stop.Click+=(sender,args)=>StopNetwork();
            reset.Click+=(sender,args)=>ResetCredentials();
            copy.Click+=(sender,args)=>CopyDiagnostics();
            timer.Interval=500; timer.Tick+=(sender,args)=>Tick(); timer.Start();
            FormClosed+=(sender,args)=> { timer.Dispose(); StopNetwork(); if(parent!=null) parent.Dispose(); };
        }

        void StartNetwork() {
            string stage="preflight.firewall";
            try {
                Diagnostics.CheckServices(false);
                stage="firewall.remove-stale";
                // Clear a previous helper's rule before advertising any network.
                Firewall(false,null);
                stage="preflight.wifi";
                Diagnostics.CheckServices(true);
                Diagnostics.CheckAdapters();
                stage="credentials.load";
                credentials=store.LoadOrCreate();
                stage="wifi.start";
                network.Start(credentials);
                waiting=true; starting.Restart();
                start.Enabled=false; stop.Enabled=true; state.Text="Starting local Wi-Fi...";
                details.Clear();
                Diagnostics.Write(stage,"requested");
            } catch(Exception ex) { Fail(stage,ex); }
        }

        void Tick() {
            if(parent!=null && parent.HasExited) { Close(); return; }
            if(!waiting && !active) return;
            string stage="wifi.status";
            try {
                string current=network.Status;
                if(current=="Aborted" || current=="Stopped") {
                    var error=network.Error;
                    Diagnostics.Write(stage,current+"."+error);
                    throw new DirectFailure(Diagnostics.PublisherFailure(error));
                }
                stage="wifi.address";
                var link=network.FindAddress();
                if(active) {
                    if(!network.ConfirmLink(link))
                        throw new DirectFailure("The local Wi-Fi address changed or disappeared. Check Wi-Fi and Mobile hotspot, then start again.");
                    return;
                }
                if(current=="Started" && link!=null) {
                    network.ConfirmLink(link);
                    stage="firewall.add";
                    firewall=true; // Clean up even if the rule was added before COM reported a failure.
                    Firewall(true,link);
                    waiting=false; active=true;
                    Diagnostics.Write(stage,"installed");
                    state.Text="Local Wi-Fi is on. Join it from the iPhone.";
                    details.Text="Network: "+credentials.Ssid+Environment.NewLine+"Password: "+credentials.Password+
                        Environment.NewLine+"Scan the QR or join in Wi-Fi Settings, then Screen Mirroring > Ciao. Stay connected if iOS says No Internet.";
                    try {
                        qr.Image=WifiQr.Image(credentials.Ssid,credentials.Password);
                        qr.Visible=true; scan.Visible=true;
                    } catch(Exception) {
                        scan.Text="QR unavailable: enter the password manually";
                        scan.Visible=true;
                    }
                } else if(starting.ElapsedMilliseconds>25000) {
                    throw new DirectFailure("Windows did not provide a local Wi-Fi address. Turn Mobile hotspot off, check your Wi-Fi driver, and try again.");
                }
            } catch(Exception ex) { Fail(stage,ex); }
        }

        void Fail(string stage,Exception ex) {
            Diagnostics.Write(stage,Diagnostics.Code(ex));
            bool cleaned=StopNetwork();
            state.Text=Diagnostics.Explain(stage,ex)+(cleaned?"":" Cleanup is incomplete. Try Stop again.");
        }

        bool StopNetwork() {
            // Both operations must be attempted even when one fails.
            cleanupPending=!Diagnostics.Cleanup(network.Stop,firewall?(Action)delegate {
                Firewall(false,null);
                firewall=false;
                Diagnostics.Write("firewall.remove","removed");
            }:null,Diagnostics.Write);
            waiting=false; active=false; credentials=null;
            start.Enabled=!cleanupPending; stop.Enabled=cleanupPending;
            reset.Enabled=!cleanupPending; details.Clear();
            var old=qr.Image; qr.Image=null; if(old!=null) old.Dispose();
            qr.Visible=false; scan.Visible=false; scan.Text="Scan with iPhone Camera to join";
            state.Text=cleanupPending?"Cleanup is incomplete. Check Windows Firewall and Wi-Fi, then try Stop again.":"Stopped";
            return !cleanupPending;
        }

        void ResetCredentials() {
            if(MessageBox.Show(this,"Create a new Wi-Fi name and password? Your iPhone will need to join the new network.",
                "Reset Ciao Wi-Fi",MessageBoxButtons.YesNo,MessageBoxIcon.Warning,MessageBoxDefaultButton.Button2)!=DialogResult.Yes) return;
            bool restart=active || waiting;
            if(!StopNetwork()) return;
            try {
                store.Reset();
                Diagnostics.Write("credentials.reset","saved");
                if(restart) StartNetwork();
                else state.Text="Wi-Fi credentials reset. Start local Wi-Fi to see the new name and password.";
            } catch(Exception ex) { Fail("credentials.reset",ex); }
        }

        void CopyDiagnostics() {
            try {
                var log=Diagnostics.Read();
                Clipboard.SetText(log.Length==0?"No direct connection diagnostics are available yet.":string.Join(Environment.NewLine,log));
                MessageBox.Show(this,"Direct connection diagnostics copied.","Ciao direct connection");
            } catch(Exception) {
                MessageBox.Show(this,"Could not copy diagnostics. Try again.","Ciao direct connection");
            }
        }

        void Firewall(bool add,string[] link) {
            dynamic policy=null, rules=null, entry=null;
            try {
                policy=Activator.CreateInstance(Type.GetTypeFromProgID("HNetCfg.FwPolicy2",true));
                rules=policy.Rules;
                if(!add) { rules.Remove(rule); return; }
                entry=Program.CreateFirewallRule(rule,receiver,link);
                rules.Add(entry);
            } finally {
                if(entry!=null) Marshal.FinalReleaseComObject(entry);
                if(rules!=null) Marshal.FinalReleaseComObject(rules);
                if(policy!=null) Marshal.FinalReleaseComObject(policy);
            }
        }
    }

    public static class Program {
        public static object CreateFirewallRule(string name,string receiver,string[] link) {
            dynamic entry=Activator.CreateInstance(Type.GetTypeFromProgID("HNetCfg.FWRule",true));
            try {
                entry.Name=name; entry.Description="Ciao on its local Wi-Fi access point";
                entry.ApplicationName=receiver; entry.Direction=1; entry.Action=1;
                entry.Protocol=256; entry.Profiles=0x7fffffff; entry.InterfaceTypes="Wireless";
                entry.LocalAddresses=link[0]; entry.RemoteAddresses=link[1]; entry.Enabled=true;
                return entry;
            } catch { Marshal.FinalReleaseComObject(entry); throw; }
        }
        [System.Runtime.InteropServices.DllImport("user32.dll",CharSet=System.Runtime.InteropServices.CharSet.Unicode)]
        static extern IntPtr FindWindow(string name,string title);
        [System.Runtime.InteropServices.DllImport("user32.dll")]
        static extern bool SetForegroundWindow(IntPtr window);

        public static void Run(string receiver,int parent,string sid) {
            bool created;
            using(var mutex=new Mutex(true,"Global\\Ciao.DirectConnection."+sid,out created)) {
                if(!created) { SetForegroundWindow(FindWindow(null,"Ciao direct connection")); return; }
                try {
                    Application.EnableVisualStyles();
                    using(var form=new ConnectionWindow(receiver,parent,sid)) Application.Run(form);
                } finally { mutex.ReleaseMutex(); }
            }
        }

        public static string DescribeLaunchError(Exception ex) {
            Diagnostics.Write("helper.launch",Diagnostics.Code(ex));
            return "Ciao could not open its direct connection helper. Reinstall Ciao if the error continues. ("+Diagnostics.Code(ex)+")";
        }

        static void ValidateCredentials() {
            string path=@"Software\Ciao.DirectConnection.Test-"+Guid.NewGuid().ToString("N");
            try {
                var store=new CredentialStore(path);
                var first=store.LoadOrCreate();
                var reopened=new CredentialStore(path).LoadOrCreate();
                if(first.Ssid!=reopened.Ssid || first.Password!=reopened.Password)
                    throw new InvalidOperationException("Credentials changed after reopening the store");
                var replacement=store.Reset();
                reopened=new CredentialStore(path).LoadOrCreate();
                if(first.Ssid==replacement.Ssid || first.Password==replacement.Password ||
                   replacement.Ssid!=reopened.Ssid || replacement.Password!=reopened.Password)
                    throw new InvalidOperationException("Credential reset did not persist both new values");
                using(var key=Registry.CurrentUser.OpenSubKey(path,true)) key.SetValue("CredentialsV1",new byte[]{1,2,3});
                bool rejected=false;
                try { store.LoadOrCreate(); }
                catch(DirectFailure) { rejected=true; }
                if(!rejected) throw new InvalidOperationException("Corrupt credentials were silently replaced");
                store.Reset();
                reopened=store.LoadOrCreate();
                if(reopened.Ssid==replacement.Ssid || reopened.Password==replacement.Password)
                    throw new InvalidOperationException("Reset did not recover corrupt credentials");
            } finally { Registry.CurrentUser.DeleteSubKeyTree(path,false); }
        }

        static void ValidateErrorsAndCleanup() {
            var endpoint=new COMException("Unmapped",unchecked((int)0x800706D9));
            if(!Diagnostics.Explain("firewall.remove-stale",endpoint).Contains("Windows Defender Firewall") ||
               !Diagnostics.Explain("wifi.start",endpoint).Contains("WLAN AutoConfig") ||
               !Diagnostics.PublisherFailure(WiFiDirectError.ResourceInUse).Contains("Mobile hotspot") ||
               !Diagnostics.PublisherFailure(WiFiDirectError.RadioNotAvailable).Contains("airplane mode"))
                throw new InvalidOperationException("Unexpected direct connection error mapping");
            bool removed=false;
            string failedStage=null;
            if(Diagnostics.Cleanup(delegate { throw endpoint; },delegate { removed=true; },
                (stage,result)=>failedStage=stage) || !removed || failedStage!="wifi.stop")
                throw new InvalidOperationException("Failed publisher cleanup skipped firewall rule removal");
            bool stopped=false;
            if(Diagnostics.Cleanup(delegate { stopped=true; },delegate { throw endpoint; },
                (stage,result)=>failedStage=stage) || !stopped || failedStage!="firewall.remove")
                throw new InvalidOperationException("Failed firewall removal was not recorded");
        }

        public static string Validate() {
            ValidateCredentials();
            ValidateErrorsAndCleanup();
            if(WifiQr.Payload("Ciao-123","pa;ss")!="WIFI:T:WPA;S:Ciao-123;P:pa\\;ss;;")
                throw new InvalidOperationException("Wi-Fi QR escaping failed");
            using(var image=WifiQr.Image("Ciao-0123456789AB","0123456789ABCDEF0123456789ABCDEF"))
                if(image.Width!=270 || image.Height!=270) throw new InvalidOperationException("Wi-Fi QR size failed");
            if(Network.Subnet(IPAddress.Parse("192.168.137.1"),IPAddress.Parse("255.255.255.0"))!="192.168.137.0/24" ||
               Network.Subnet(IPAddress.Parse("10.32.5.9"),IPAddress.Parse("255.255.0.0"))!="10.32.0.0/16")
                throw new InvalidOperationException("Subnet check failed");
            bool rejected=false;
            try { Network.Subnet(IPAddress.Parse("10.0.0.1"),IPAddress.Parse("0.0.0.0")); }
            catch(ArgumentException) { rejected=true; }
            if(!rejected) throw new InvalidOperationException("Unsafe subnet mask accepted");
            dynamic rule=CreateFirewallRule("Ciao probe (not installed)",Process.GetCurrentProcess().MainModule.FileName,
                new[]{"192.168.137.1","192.168.137.0/24"});
            try {
                if(rule.InterfaceTypes!="Wireless" || rule.Protocol!=256 || !rule.Enabled ||
                   rule.LocalAddresses!="192.168.137.1/255.255.255.255" ||
                   rule.RemoteAddresses!="192.168.137.0/255.255.255.0")
                    throw new InvalidOperationException("Firewall rule scope check failed");
            } finally { Marshal.FinalReleaseComObject(rule); }
            return "PASS: helper compilation, Wi-Fi QR, credential persistence/reset, error handling, subnet checks and firewall rule construction.";
        }

        public static string Probe() {
            Validate();
            var publisher=new WiFiDirectAdvertisementPublisher();
            Network.Configure(publisher,new WifiCredentials("Ciao-0123456789AB",Guid.NewGuid().ToString("N")));
            publisher.StatusChanged+=(sender,args)=> { };
            var listener=new WiFiDirectConnectionListener();
            listener.ConnectionRequested+=(sender,args)=> { using(var request=args.GetConnectionRequest()) { } };
            return "PASS: WinRT activation, event registration, access-point configuration, subnet checks and firewall rule construction. Radio/firewall unchanged.";
        }

        public static string Smoke(int seconds) {
            using(var network=new Network()) {
                Diagnostics.CheckServices(true);
                Diagnostics.CheckAdapters();
                network.Start(new WifiCredentials("Ciao-Smoke-"+Guid.NewGuid().ToString("N").Substring(0,8),Guid.NewGuid().ToString("N")));
                Thread.Sleep(seconds*1000);
                string status=network.Status;
                var address=network.FindAddress();
                if(status!="Started" || address==null) throw new InvalidOperationException(status+"; local address "+(address==null?"missing":"present"));
                network.ConfirmLink(address);
                network.Stop();
                var deadline=DateTime.UtcNow.AddSeconds(5);
                while(network.FindAddress()!=null && DateTime.UtcNow<deadline) Thread.Sleep(100);
                if(network.FindAddress()!=null) throw new InvalidOperationException("The local Wi-Fi address remained after Stop");
                return "PASS: local Wi-Fi started with a new IPv4 address, then stopped. Phone discovery has not been tested.";
            }
        }
    }
}
