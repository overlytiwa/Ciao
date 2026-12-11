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
using System.Threading;
using System.Windows.Forms;
using Windows.Devices.WiFiDirect;
using Windows.Foundation;
using Size=System.Drawing.Size;

namespace CiaoDirect {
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
        public string Ssid { get; private set; }
        public string Password { get; private set; }
        public string Status { get { lock(gate) return status; } }

        public void Start() {
            Stop();
            previous=new HashSet<string>();
            foreach(var nic in NetworkInterface.GetAllNetworkInterfaces())
                if(nic.OperationalStatus==OperationalStatus.Up)
                    foreach(var ip in nic.GetIPProperties().UnicastAddresses)
                        previous.Add(nic.Id+"/"+ip.Address);
            var next=new WiFiDirectAdvertisementPublisher();
            next.Advertisement.IsAutonomousGroupOwnerEnabled=true;
            next.Advertisement.LegacySettings.IsEnabled=true;
            next.Advertisement.LegacySettings.Ssid="Ciao-"+Guid.NewGuid().ToString("N").Substring(0,6);
            Ssid=next.Advertisement.LegacySettings.Ssid;
            Password=next.Advertisement.LegacySettings.Passphrase.Password;
            int session;
            lock(gate) { session=++generation; publisher=next; status="Starting"; }
            statusChanged=(sender,args)=> {
                lock(gate) {
                    if(session!=generation) return;
                    status=args.Status==WiFiDirectAdvertisementPublisherStatus.Aborted
                        ? "Could not start: "+args.Error+". Turn Wi-Fi on and turn Windows Mobile hotspot off."
                        : args.Status.ToString();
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
            incoming.ConnectionRequested+=connectionRequested;
            listener=incoming;
            try { next.Start(); }
            catch { Stop(); throw; }
        }

        public string[] FindAddress() {
            if(previous==null) return null;
            foreach(var nic in NetworkInterface.GetAllNetworkInterfaces()) {
                if(nic.OperationalStatus!=OperationalStatus.Up ||
                    nic.Description.IndexOf("Wi-Fi Direct",StringComparison.OrdinalIgnoreCase)<0) continue;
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
            WiFiDirectAdvertisementPublisher old;
            WiFiDirectConnectionListener oldListener;
            lock(gate) {
                ++generation; old=publisher; oldListener=listener; publisher=null; listener=null;
                foreach(var peer in peers) { try { peer.Dispose(); } catch(Exception) { } }
                peers.Clear(); status="Stopped";
            }
            try {
                if(oldListener!=null && connectionRequested!=null) oldListener.ConnectionRequested-=connectionRequested;
                if(old!=null && statusChanged!=null) old.StatusChanged-=statusChanged;
            } finally { if(old!=null) old.Stop(); }
            Password=null; Ssid=null;
        }
        public void Dispose() { Stop(); }
    }

    sealed class ConnectionWindow : Form {
        readonly Network network=new Network();
        readonly Label state=new Label();
        readonly TextBox details=new TextBox();
        readonly PictureBox qr=new PictureBox();
        readonly Label scan=new Label();
        readonly Button start=new Button(), stop=new Button();
        readonly System.Windows.Forms.Timer timer=new System.Windows.Forms.Timer();
        readonly Process parent;
        readonly DateTime parentStart;
        readonly string receiver, rule;
        bool waiting, firewall;
        DateTime deadline;

        public ConnectionWindow(string executable,int parentId,string sid) {
            receiver=executable; rule="Ciao direct connection ("+sid+")";
            if(parentId>0) { parent=Process.GetProcessById(parentId); parentStart=parent.StartTime; }
            Text="Ciao direct connection"; ClientSize=new Size(780,340);
            FormBorderStyle=FormBorderStyle.FixedDialog; MaximizeBox=false;
            StartPosition=FormStartPosition.CenterScreen;
            Font=new Font("Segoe UI",10);
            var instructions=new Label { Left=20,Top=18,Width=740,Height=65,
                Text="Create local Wi-Fi for your iPhone. No router or internet is needed.\nKeep this window open while using the connection." };
            state.SetBounds(20,90,440,50); state.Text="Ready to start";
            details.SetBounds(20,143,440,92); details.Multiline=true; details.ReadOnly=true;
            details.Text="After starting, join the network in iPhone Settings > Wi-Fi, then choose Screen Mirroring > Ciao.";
            scan.SetBounds(482,40,270,28); scan.Text="Scan with iPhone Camera to join"; scan.Visible=false;
            qr.SetBounds(480,70,270,270); qr.SizeMode=PictureBoxSizeMode.CenterImage; qr.Visible=false;
            start.SetBounds(20,285,210,35); start.Text="Start local Wi-Fi";
            stop.SetBounds(250,285,210,35); stop.Text="Stop"; stop.Enabled=false;
            Controls.AddRange(new Control[]{instructions,state,details,start,stop,scan,qr});
            start.Click+=(sender,args)=>StartNetwork();
            stop.Click+=(sender,args)=>StopNetwork();
            timer.Interval=500; timer.Tick+=(sender,args)=>Tick(); timer.Start();
            FormClosed+=(sender,args)=> { timer.Stop(); StopNetwork(); network.Dispose(); if(parent!=null) parent.Dispose(); };
            // Remove only a stale rule owned by this helper for this user.
            Firewall(false,null);
        }

        void StartNetwork() {
            try {
                network.Start(); waiting=true; deadline=DateTime.UtcNow.AddSeconds(25);
                start.Enabled=false; stop.Enabled=true; state.Text="Starting local Wi-Fi...";
                details.Text="";
            } catch(Exception ex) { StopNetwork(); state.Text=ex.GetBaseException().Message; }
        }

        void Tick() {
            try {
                if(parent!=null && (parent.HasExited || parent.StartTime!=parentStart)) { Close(); return; }
                if(!stop.Enabled) return;
                string current=network.Status;
                if(current.StartsWith("Could not start:") || current=="Aborted" || current=="Stopped") {
                    StopNetwork(); state.Text=current; return;
                }
                if(!waiting) {
                    if(network.FindAddress()==null) {
                        StopNetwork(); state.Text="Local Wi-Fi ended. Turn Wi-Fi on and start again.";
                    }
                    return;
                }
                var link=network.FindAddress();
                if(current=="Started" && link!=null) {
                    firewall=true; Firewall(true,link); waiting=false;
                    state.Text="Local Wi-Fi is on. Join it from the iPhone.";
                    details.Text="Network: "+network.Ssid+Environment.NewLine+"Password: "+network.Password+
                        Environment.NewLine+"Scan the QR or join in Wi-Fi Settings, then Screen Mirroring > Ciao. Stay connected if iOS says No Internet.";
                    try {
                        qr.Image=WifiQr.Image(network.Ssid,network.Password);
                        qr.Visible=true; scan.Visible=true;
                    } catch(Exception ex) {
                        scan.Text="QR unavailable: enter the password manually";
                        scan.Visible=true;
                        details.Text+=Environment.NewLine+ex.GetBaseException().Message;
                    }
                } else if(DateTime.UtcNow>deadline) {
                    StopNetwork(); state.Text="No local Wi-Fi address appeared. Turn Windows Mobile hotspot off, check your Wi-Fi driver, and try again.";
                }
            } catch(Exception ex) { StopNetwork(); state.Text=ex.GetBaseException().Message; }
        }

        void StopNetwork() {
            string failure=null;
            try { network.Stop(); } catch(Exception ex) { failure=ex.GetBaseException().Message; }
            waiting=false;
            try { if(firewall) Firewall(false,null); }
            catch(Exception ex) { failure="Firewall cleanup failed: "+ex.GetBaseException().Message; }
            finally {
                firewall=false; start.Enabled=true; stop.Enabled=false; details.Text="";
                var old=qr.Image; qr.Image=null; if(old!=null) old.Dispose();
                qr.Visible=false; scan.Visible=false;
                scan.Text="Scan with iPhone Camera to join";
            }
            state.Text=failure==null?"Stopped":failure;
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
            using(var mutex=new Mutex(true,"Local\\Ciao.DirectConnection."+sid,out created)) {
                if(!created) { SetForegroundWindow(FindWindow(null,"Ciao direct connection")); return; }
                try {
                    Application.EnableVisualStyles();
                    using(var form=new ConnectionWindow(receiver,parent,sid)) Application.Run(form);
                } finally { mutex.ReleaseMutex(); }
            }
        }

        public static string Validate() {
            if(WifiQr.Payload("Ciao-123","pa;ss")!="WIFI:T:WPA;S:Ciao-123;P:pa\\;ss;;")
                throw new InvalidOperationException("Wi-Fi QR escaping failed");
            using(var image=WifiQr.Image("Ciao-123","password"))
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
            return "PASS: helper compilation, subnet checks and firewall rule construction. No system changes.";
        }

        public static string Probe() {
            Validate();
            var publisher=new WiFiDirectAdvertisementPublisher();
            publisher.Advertisement.IsAutonomousGroupOwnerEnabled=true;
            publisher.Advertisement.LegacySettings.IsEnabled=true;
            publisher.StatusChanged+=(sender,args)=> { };
            var listener=new WiFiDirectConnectionListener();
            listener.ConnectionRequested+=(sender,args)=> { using(var request=args.GetConnectionRequest()) { } };
            return "PASS: WinRT activation, event registration, access-point configuration, subnet checks and firewall rule construction. Radio/firewall unchanged.";
        }

        public static string Smoke(int seconds) {
            using(var network=new Network()) {
                network.Start();
                Thread.Sleep(seconds*1000);
                string status=network.Status;
                var address=network.FindAddress();
                if(status!="Started" || address==null) throw new InvalidOperationException(status+"; local address "+(address==null?"missing":"present"));
                network.Stop();
                var deadline=DateTime.UtcNow.AddSeconds(5);
                while(network.FindAddress()!=null && DateTime.UtcNow<deadline) Thread.Sleep(100);
                if(network.FindAddress()!=null) throw new InvalidOperationException("The local Wi-Fi address remained after Stop");
                return "PASS: local Wi-Fi started with a new IPv4 address, then stopped. Phone discovery has not been tested.";
            }
        }
    }
}
