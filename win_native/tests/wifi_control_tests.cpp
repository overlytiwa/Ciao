// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the real Wi-Fi socket/TLS path using two local test identities.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <windows.h>
#include <openssl/ssl.h>
#include <openssl/pem.h>
import std;
import uxplay_status;
import uxplay_usbmux;
import uxplay_device_stream;
using namespace uxplay;
static void check(bool okay,char const *message){if(!okay)throw std::runtime_error(message);}
struct identity {
    EVP_PKEY *key=nullptr;X509 *certificate=nullptr;
    std::vector<std::uint8_t> pem,key_pem;
    explicit identity(int serial) {
        auto *generator=EVP_PKEY_CTX_new_id(EVP_PKEY_RSA,nullptr);check(generator!=nullptr,"Key generator");
        check(EVP_PKEY_keygen_init(generator)==1 && EVP_PKEY_CTX_set_rsa_keygen_bits(generator,2048)==1 && EVP_PKEY_keygen(generator,&key)==1,"Test key");EVP_PKEY_CTX_free(generator);
        certificate=X509_new();check(certificate!=nullptr,"Certificate");X509_set_version(certificate,2);
        ASN1_INTEGER_set(X509_get_serialNumber(certificate),serial);X509_gmtime_adj(X509_getm_notBefore(certificate),-60);X509_gmtime_adj(X509_getm_notAfter(certificate),3600);
        auto *name=X509_NAME_new();X509_NAME_add_entry_by_txt(name,"CN",MBSTRING_ASC,reinterpret_cast<unsigned char const*>("Ciao local transport test"),-1,-1,0);
        X509_set_subject_name(certificate,name);X509_set_issuer_name(certificate,name);X509_NAME_free(name);
        X509_set_pubkey(certificate,key);check(X509_sign(certificate,key,EVP_sha256())>0,"Sign test certificate");
        BIO *memory=BIO_new(BIO_s_mem());PEM_write_bio_X509(memory,certificate);char *bytes=nullptr;long length=BIO_get_mem_data(memory,&bytes);pem.assign(bytes,bytes+length);BIO_free(memory);
        memory=BIO_new(BIO_s_mem());PEM_write_bio_PrivateKey(memory,key,nullptr,nullptr,0,nullptr,nullptr);length=BIO_get_mem_data(memory,&bytes);key_pem.assign(bytes,bytes+length);BIO_free(memory);
    }
    ~identity(){X509_free(certificate);EVP_PKEY_free(key);}
};
static bool connect_with_pin(identity const &server_identity,identity const &pin) {
    SOCKET listener=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);check(listener!=INVALID_SOCKET,"Listener");
    sockaddr_in address{};address.sin_family=AF_INET;address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    check(bind(listener,reinterpret_cast<sockaddr*>(&address),sizeof(address))==0 && listen(listener,1)==0,"Local listener");
    int size=sizeof(address);getsockname(listener,reinterpret_cast<sockaddr*>(&address),&size);
    SSL_CTX *context=SSL_CTX_new(TLS_server_method());check(context!=nullptr,"Server context");
    check(SSL_CTX_use_certificate(context,server_identity.certificate)==1 && SSL_CTX_use_PrivateKey(context,server_identity.key)==1,"Server identity");
    std::thread server([&]{
        SOCKET connection=accept(listener,nullptr,nullptr);
        if(connection!=INVALID_SOCKET) {
            DWORD timeout=5000;setsockopt(connection,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<char*>(&timeout),sizeof(timeout));setsockopt(connection,SOL_SOCKET,SO_SNDTIMEO,reinterpret_cast<char*>(&timeout),sizeof(timeout));
            SSL *tls=SSL_new(context);SSL_set_fd(tls,static_cast<int>(connection));SSL_accept(tls);SSL_free(tls);closesocket(connection);
        }
    });
    bool accepted=false;
    {
        usbmux_device target;target.network_host="127.0.0.1";
        auto socket=device_connect(target,ntohs(address.sin_port));
        if(socket){device_stream stream(std::move(*socket));stream.set_read_patience(std::chrono::seconds(5));accepted=stream.start_tls(server_identity.pem,server_identity.key_pem,pin.pem).has_value();}
    }
    server.join();closesocket(listener);SSL_CTX_free(context);return accepted;
}
int main(int argc,char **argv) {
    try {
        check(argc==2,"wifi_control_tests <workspace cache directory>");
        WSADATA data{};check(WSAStartup(MAKEWORD(2,2),&data)==0,"Windows sockets");
        identity first(1),other(2);
        check(connect_with_pin(first,first),"Matching device certificate must be accepted");std::println("PASS trusted Wi-Fi TLS identity");
        check(!connect_with_pin(first,other),"A different device certificate must be rejected");std::println("PASS mismatched Wi-Fi identity rejected");
        auto cache=std::filesystem::path(argv[1]);auto saved=remember_wifi_device(cache,"Ciao-test-device-identity");check(saved.has_value(),"Protect pairing cache");
        std::ifstream file(cache/L"wifi-device.bin",std::ios::binary);std::string bytes{std::istreambuf_iterator<char>{file},std::istreambuf_iterator<char>{}};
        check(!bytes.empty() && bytes.find("Ciao-test-device-identity")==std::string::npos,"Pairing identity must be encrypted at rest");std::println("PASS Windows-protected pairing cache");
        WSACleanup();return 0;
    }catch(std::exception const &error){std::println(std::cerr,"FAIL {}",error.what());return 1;}
}
