// SPDX-License-Identifier: GPL-3.0-or-later
// Offline QR encoder for Ciao's temporary Wi-Fi network (QR Model 2, version 5-L).
namespace CiaoDirect {
    using System;
    using System.Collections.Generic;
    using System.Drawing;
    using System.Text;
    public static class WifiQr {
        const int Side=37, DataLength=108, ErrorLength=26;
        static string Escape(string text) {
            var result=new StringBuilder();
            foreach(char ch in text) {
                if(ch=='\\' || ch==';' || ch==',' || ch==':' || ch=='"') result.Append('\\');
                result.Append(ch);
            }
            return result.ToString();
        }
        public static string Payload(string ssid,string password) {
            if(String.IsNullOrEmpty(ssid) || String.IsNullOrEmpty(password))
                throw new ArgumentException("The local Wi-Fi credentials are not ready");
            return "WIFI:T:WPA;S:"+Escape(ssid)+";P:"+Escape(password)+";;";
        }
        static void AddBits(List<bool> bits,int value,int count) {
            for(int i=count-1;i>=0;--i) bits.Add(((value>>i)&1)!=0);
        }
        static int Multiply(int x,int y) {
            int z=0;
            for(int i=7;i>=0;--i) {
                z=(z<<1)^((z>>7)*0x11D);
                z^=((y>>i)&1)*x;
            }
            return z;
        }
        static byte[] ErrorBytes(byte[] data) {
            var divisor=new int[ErrorLength];
            divisor[ErrorLength-1]=1;
            for(int i=0;i<ErrorLength;++i) {
                int root=1;
                for(int j=0;j<i;++j) root=Multiply(root,2);
                for(int j=0;j<ErrorLength;++j) {
                    divisor[j]=Multiply(divisor[j],root);
                    if(j+1<ErrorLength) divisor[j]^=divisor[j+1];
                }
            }
            var remainder=new int[ErrorLength];
            foreach(byte value in data) {
                int factor=value^remainder[0];
                for(int i=0;i<ErrorLength-1;++i) remainder[i]=remainder[i+1];
                remainder[ErrorLength-1]=0;
                for(int i=0;i<ErrorLength;++i) remainder[i]^=Multiply(divisor[i],factor);
            }
            var result=new byte[ErrorLength];
            for(int i=0;i<result.Length;++i) result[i]=(byte)remainder[i];
            return result;
        }
        static void Function(bool[,] modules,bool[,] reserved,int x,int y,bool dark) {
            if(x<0 || y<0 || x>=Side || y>=Side) return;
            modules[y,x]=dark; reserved[y,x]=true;
        }
        static void Finder(bool[,] modules,bool[,] reserved,int cx,int cy) {
            for(int dy=-4;dy<=4;++dy)
                for(int dx=-4;dx<=4;++dx) {
                    int distance=Math.Max(Math.Abs(dx),Math.Abs(dy));
                    Function(modules,reserved,cx+dx,cy+dy,distance!=2 && distance!=4);
                }
        }
        static void Alignment(bool[,] modules,bool[,] reserved,int cx,int cy) {
            for(int dy=-2;dy<=2;++dy)
                for(int dx=-2;dx<=2;++dx)
                    Function(modules,reserved,cx+dx,cy+dy,Math.Max(Math.Abs(dx),Math.Abs(dy))!=1);
        }
        static bool Bit(int value,int index) { return ((value>>index)&1)!=0; }
        static void Format(bool[,] modules,bool[,] reserved) {
            // L error correction and mask 0.
            int data=(1<<3);
            int remainder=data;
            for(int i=0;i<10;++i) remainder=(remainder<<1)^(((remainder>>9)&1)*0x537);
            int bits=((data<<10)|remainder)^0x5412;
            for(int i=0;i<=5;++i) Function(modules,reserved,8,i,Bit(bits,i));
            Function(modules,reserved,8,7,Bit(bits,6));
            Function(modules,reserved,8,8,Bit(bits,7));
            Function(modules,reserved,7,8,Bit(bits,8));
            for(int i=9;i<15;++i) Function(modules,reserved,14-i,8,Bit(bits,i));
            for(int i=0;i<8;++i) Function(modules,reserved,Side-1-i,8,Bit(bits,i));
            for(int i=8;i<15;++i) Function(modules,reserved,8,Side-15+i,Bit(bits,i));
            Function(modules,reserved,8,Side-8,true);
        }
        public static bool[,] Encode(string value) {
            byte[] bytes=Encoding.UTF8.GetBytes(value);
            if(bytes.Length>106) throw new ArgumentException("Wi-Fi credentials are too long for the QR code");
            var bits=new List<bool>(DataLength*8);
            AddBits(bits,4,4); AddBits(bits,bytes.Length,8);
            foreach(byte b in bytes) AddBits(bits,b,8);
            for(int i=0;i<4 && bits.Count<DataLength*8;++i) bits.Add(false);
            while(bits.Count%8!=0) bits.Add(false);
            var data=new byte[DataLength];
            for(int i=0;i<bits.Count;++i) if(bits[i]) data[i>>3]|=(byte)(1<<(7-(i&7)));
            for(int i=bits.Count/8;i<DataLength;++i) data[i]=(byte)((i-bits.Count/8)%2==0?0xEC:0x11);
            byte[] errors=ErrorBytes(data);
            var all=new byte[DataLength+ErrorLength];
            Array.Copy(data,all,DataLength); Array.Copy(errors,0,all,DataLength,ErrorLength);
            var modules=new bool[Side,Side];
            var reserved=new bool[Side,Side];
            for(int i=8;i<Side-8;++i) {
                Function(modules,reserved,6,i,i%2==0);
                Function(modules,reserved,i,6,i%2==0);
            }
            Finder(modules,reserved,3,3);
            Finder(modules,reserved,Side-4,3);
            Finder(modules,reserved,3,Side-4);
            Alignment(modules,reserved,30,30);
            Format(modules,reserved);
            int bitIndex=0;
            for(int right=Side-1;right>=1;right-=2) {
                if(right==6) right=5;
                bool upward=((right+1)&2)==0;
                for(int vert=0;vert<Side;++vert) {
                    int y=upward?Side-1-vert:vert;
                    for(int j=0;j<2;++j) {
                        int x=right-j;
                        if(reserved[y,x]) continue;
                        bool dark=bitIndex<all.Length*8 && Bit(all[bitIndex>>3],7-(bitIndex&7));
                        ++bitIndex;
                        modules[y,x]=dark^((x+y)%2==0);
                    }
                }
            }
            if(bitIndex<all.Length*8) throw new InvalidOperationException("QR symbol is incomplete");
            return modules;
        }
        public static Bitmap Image(string ssid,string password) {
            bool[,] qr=Encode(Payload(ssid,password));
            const int scale=6, border=4;
            var image=new Bitmap((Side+2*border)*scale,(Side+2*border)*scale);
            using(var g=Graphics.FromImage(image)) {
                g.Clear(Color.White);
                using(var brush=new SolidBrush(Color.Black))
                    for(int y=0;y<Side;++y)
                        for(int x=0;x<Side;++x)
                            if(qr[y,x]) g.FillRectangle(brush,(x+border)*scale,(y+border)*scale,scale,scale);
            }
            return image;
        }
    }
}
