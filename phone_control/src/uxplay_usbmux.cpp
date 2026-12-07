// SPDX-License-Identifier: GPL-3.0-or-later
module;

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <windns.h>
#include <wincrypt.h>

module uxplay_usbmux;

import std;
import uxplay_status;
import uxplay_property_list;

namespace uxplay
{
    namespace
    {
        constexpr std::uint16_t usbmuxd_port = 27015;
        constexpr std::uint32_t protocol_version = 1;
        constexpr std::uint32_t message_property_list = 8;
        constexpr std::size_t header_bytes = 16;
        // a reply larger than this is not one of usbmuxd's
        constexpr std::uint32_t longest_reply = 4 * 1024 * 1024;
        constexpr DWORD socket_timeout_ms = 8000;

        [[nodiscard]] failure socket_failure(std::string_view stage)
        {
            return make_win32_failure(stage, static_cast<unsigned long>(WSAGetLastError()));
        }

        void put_le32(std::uint8_t *target, std::uint32_t value)
        {
            target[0] = static_cast<std::uint8_t>(value);
            target[1] = static_cast<std::uint8_t>(value >> 8);
            target[2] = static_cast<std::uint8_t>(value >> 16);
            target[3] = static_cast<std::uint8_t>(value >> 24);
        }

        [[nodiscard]] std::uint32_t get_le32(std::uint8_t const *source)
        {
            return static_cast<std::uint32_t>(source[0]) | (static_cast<std::uint32_t>(source[1]) << 8) |
                   (static_cast<std::uint32_t>(source[2]) << 16) | (static_cast<std::uint32_t>(source[3]) << 24);
        }

        [[nodiscard]] status send_all(SOCKET socket, std::span<std::uint8_t const> data)
        {
            std::size_t sent = 0;
            while (sent < data.size())
            {
                int const count = send(socket, reinterpret_cast<char const *>(data.data() + sent),
                                       static_cast<int>(std::min<std::size_t>(data.size() - sent, 1 << 20)), 0);
                if (count <= 0)
                {
                    return std::unexpected(socket_failure("send(usbmuxd)"));
                }
                sent += static_cast<std::size_t>(count);
            }
            return {};
        }

        [[nodiscard]] status receive_all(SOCKET socket, std::span<std::uint8_t> buffer)
        {
            std::size_t filled = 0;
            while (filled < buffer.size())
            {
                int const count = recv(socket, reinterpret_cast<char *>(buffer.data() + filled),
                                       static_cast<int>(std::min<std::size_t>(buffer.size() - filled, 1 << 20)), 0);
                if (count == 0)
                {
                    return std::unexpected(make_failure("recv(usbmuxd)", 0, "usbmuxd closed the connection"));
                }
                if (count < 0)
                {
                    return std::unexpected(socket_failure("recv(usbmuxd)"));
                }
                filled += static_cast<std::size_t>(count);
            }
            return {};
        }

        // a connection to usbmuxd itself
        [[nodiscard]] outcome<device_socket> open_usbmuxd()
        {
            SOCKET const raw = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            if (raw == INVALID_SOCKET)
            {
                return std::unexpected(socket_failure("socket(usbmuxd)"));
            }
            device_socket owned{raw};
            // replies to the control messages come at once; a hung service must not hang the caller
            setsockopt(raw, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<char const *>(&socket_timeout_ms),
                       sizeof(socket_timeout_ms));
            setsockopt(raw, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<char const *>(&socket_timeout_ms),
                       sizeof(socket_timeout_ms));
            sockaddr_in address{};
            address.sin_family = AF_INET;
            address.sin_port = htons(usbmuxd_port);
            address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            if (connect(raw, reinterpret_cast<sockaddr const *>(&address), sizeof(address)) != 0)
            {
                failure cause = socket_failure("connect(usbmuxd)");
                cause.message += " (is Apple's driver package installed and its service running?)";
                return std::unexpected(std::move(cause));
            }
            return owned;
        }

        // one request and its reply
        [[nodiscard]] outcome<property_list> exchange(SOCKET socket, property_list const &request)
        {
            outcome<std::string> const body = request.to_xml();
            if (!body)
            {
                return std::unexpected(body.error());
            }
            std::vector<std::uint8_t> message(header_bytes + body->size());
            put_le32(message.data(), static_cast<std::uint32_t>(message.size()));
            put_le32(message.data() + 4, protocol_version);
            put_le32(message.data() + 8, message_property_list);
            put_le32(message.data() + 12, 1); // tag: one exchange at a time
            std::memcpy(message.data() + header_bytes, body->data(), body->size());
            if (status const sent = send_all(socket, message); !sent)
            {
                return std::unexpected(sent.error());
            }
            std::array<std::uint8_t, header_bytes> header{};
            if (status const got = receive_all(socket, header); !got)
            {
                return std::unexpected(got.error());
            }
            std::uint32_t const length = get_le32(header.data());
            if (length < header_bytes || length > longest_reply)
            {
                return std::unexpected(make_failure("usbmuxd reply", length, "implausible length"));
            }
            std::vector<std::uint8_t> reply(length - header_bytes);
            if (status const got = receive_all(socket, reply); !got)
            {
                return std::unexpected(got.error());
            }
            return property_list::parse(reply);
        }

        [[nodiscard]] property_list new_request(std::string_view type)
        {
            property_list request;
            request.set_text("MessageType", type);
            request.set_text("ClientVersionString", "mirror_dock");
            request.set_text("ProgName", "mirror_dock");
            request.set_number("kLibUSBMuxVersion", 3);
            return request;
        }
    }

    device_socket::device_socket(std::uintptr_t adopted)
        : handle{adopted}
    {
    }

    device_socket::~device_socket()
    {
        if (valid())
        {
            closesocket(static_cast<SOCKET>(handle));
        }
    }

    device_socket::device_socket(device_socket &&other) noexcept
        : handle{std::exchange(other.handle, ~std::uintptr_t{0})}
    {
    }

    device_socket &device_socket::operator=(device_socket &&other) noexcept
    {
        if (this != &other)
        {
            if (valid())
            {
                closesocket(static_cast<SOCKET>(handle));
            }
            handle = std::exchange(other.handle, ~std::uintptr_t{0});
        }
        return *this;
    }

    bool device_socket::valid() const
    {
        return handle != ~std::uintptr_t{0};
    }

    std::uintptr_t device_socket::native() const
    {
        return handle;
    }

    outcome<std::vector<usbmux_device>> usbmux_devices()
    {
        outcome<device_socket> service = open_usbmuxd();
        if (!service)
        {
            return std::unexpected(service.error());
        }
        outcome<property_list> const reply = exchange(static_cast<SOCKET>(service->native()), new_request("ListDevices"));
        if (!reply)
        {
            return std::unexpected(reply.error());
        }
        std::vector<usbmux_device> devices;
        property_node const list = reply->root().item("DeviceList");
        for (std::size_t index = 0; index < list.size(); ++index)
        {
            property_node const entry = list.element(index);
            property_node const properties = entry.item("Properties");
            usbmux_device device;
            device.identifier = static_cast<std::uint32_t>(
                entry.item("DeviceID").number().value_or(properties.item("DeviceID").number().value_or(0)));
            device.serial = properties.item("SerialNumber").text().value_or("");
            device.over_cable = properties.item("ConnectionType").text().value_or("") == "USB";
            if (device.identifier != 0 && !device.serial.empty())
            {
                devices.push_back(std::move(device));
            }
        }
        return devices;
    }

    outcome<device_socket> usbmux_connect(std::uint32_t device_identifier, std::uint16_t port)
    {
        outcome<device_socket> service = open_usbmuxd();
        if (!service)
        {
            return std::unexpected(service.error());
        }
        property_list request = new_request("Connect");
        request.set_number("DeviceID", device_identifier);
        // the port travels in network byte order inside a plain number
        request.set_number("PortNumber", htons(port));
        outcome<property_list> const reply = exchange(static_cast<SOCKET>(service->native()), request);
        if (!reply)
        {
            return std::unexpected(reply.error());
        }
        std::uint64_t const result = reply->root().item("Number").number().value_or(~std::uint64_t{0});
        if (result != 0)
        {
            // 2: no such device, 3: the phone refused the connection (port closed), 6: bad version
            return std::unexpected(make_failure("usbmuxd Connect", static_cast<std::int64_t>(result),
                                                std::format("the connection to port {} of the phone was refused", port)));
        }
        // from here on the socket is the connection: no timeouts of the control exchange
        DWORD const no_timeout = 0;
        SOCKET const raw = static_cast<SOCKET>(service->native());
        setsockopt(raw, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<char const *>(&no_timeout), sizeof(no_timeout));
        setsockopt(raw, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<char const *>(&no_timeout), sizeof(no_timeout));
        BOOL const no_delay = TRUE;
        setsockopt(raw, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<char const *>(&no_delay), sizeof(no_delay));
        return std::move(*service);
    }

    outcome<property_list> usbmux_pair_record(std::string_view serial)
    {
        outcome<device_socket> service = open_usbmuxd();
        if (!service)
        {
            return std::unexpected(service.error());
        }
        property_list request = new_request("ReadPairRecord");
        request.set_text("PairRecordID", serial);
        outcome<property_list> const reply = exchange(static_cast<SOCKET>(service->native()), request);
        if (!reply)
        {
            return std::unexpected(reply.error());
        }
        std::optional<std::vector<std::uint8_t>> const record = reply->root().item("PairRecordData").data();
        if (!record)
        {
            return std::unexpected(make_failure(
                "usbmuxd ReadPairRecord", static_cast<std::int64_t>(reply->root().item("Number").number().value_or(0)),
                "this PC is not paired with the phone (unlock it and tap \"Trust\")"));
        }
        return property_list::parse(*record);
    }

    outcome<device_socket> device_connect(usbmux_device const &device,std::uint16_t port) {
        if(device.network_host.empty())return usbmux_connect(device.identifier,port);
        addrinfo hints{};hints.ai_family=AF_UNSPEC;hints.ai_socktype=SOCK_STREAM;
        addrinfo *addresses=nullptr;auto service=std::to_string(port);
        int error=getaddrinfo(device.network_host.c_str(),service.c_str(),&hints,&addresses);
        if(error)return std::unexpected(make_failure("Wi-Fi device lookup",error,"the paired iPhone's address could not be resolved"));
        SOCKET connected=INVALID_SOCKET;
        for(auto *address=addresses;address;address=address->ai_next) {
            SOCKET socket=::socket(address->ai_family,SOCK_STREAM,IPPROTO_TCP);
            if(socket==INVALID_SOCKET)continue;
            u_long nonblocking=1;ioctlsocket(socket,FIONBIO,&nonblocking);
            int result=::connect(socket,address->ai_addr,static_cast<int>(address->ai_addrlen));
            if(result==SOCKET_ERROR && WSAGetLastError()==WSAEWOULDBLOCK) {
                fd_set write,failed;FD_ZERO(&write);FD_ZERO(&failed);FD_SET(socket,&write);FD_SET(socket,&failed);
                timeval timeout{3,0};result=select(0,nullptr,&write,&failed,&timeout);
                int failure=0;int length=sizeof(failure);getsockopt(socket,SOL_SOCKET,SO_ERROR,reinterpret_cast<char*>(&failure),&length);
                result=result>0 && !failure && FD_ISSET(socket,&write)?0:SOCKET_ERROR;
            }
            if(result==0){nonblocking=0;ioctlsocket(socket,FIONBIO,&nonblocking);BOOL quick=TRUE;setsockopt(socket,IPPROTO_TCP,TCP_NODELAY,reinterpret_cast<char*>(&quick),sizeof(quick));connected=socket;break;}
            closesocket(socket);
        }
        freeaddrinfo(addresses);
        if(connected==INVALID_SOCKET)return std::unexpected(make_failure("Wi-Fi device connection",0,"the paired iPhone is not reachable over Wi-Fi"));
        return device_socket{static_cast<std::uintptr_t>(connected)};
    }

    status remember_wifi_device(std::filesystem::path const &cache,std::string_view serial) {
        if(cache.empty())return std::unexpected(make_failure("Wi-Fi pairing",0,"no pairing cache directory"));
        DATA_BLOB plain{static_cast<DWORD>(serial.size()),reinterpret_cast<BYTE*>(const_cast<char*>(serial.data()))},encrypted{};
        if(!CryptProtectData(&plain,L"Ciao trusted Wi-Fi device",nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&encrypted))return std::unexpected(make_win32_failure("Protect Wi-Fi pairing",GetLastError()));
        std::error_code error;std::filesystem::create_directories(cache,error);
        std::ofstream file(cache/L"wifi-device.bin",std::ios::binary|std::ios::trunc);
        file.write(reinterpret_cast<char const*>(encrypted.pbData),encrypted.cbData);LocalFree(encrypted.pbData);
        if(!file)return std::unexpected(make_failure("Save Wi-Fi pairing",0,"the trusted-device record could not be saved"));
        return {};
    }

    namespace {
        // The caller and the outstanding Windows request each own a reference.
        // Cancellation can complete after the bounded wait: the callback then
        // releases the final reference, keeping its request/context valid.
        struct service_query {
            std::atomic<unsigned> references{2};
            std::mutex mutex;
            std::condition_variable changed;
            bool done=false;
            DWORD status=ERROR_SUCCESS;
            std::vector<std::wstring> names;
            std::vector<std::string> addresses;
            std::wstring query;
            DNS_SERVICE_CANCEL cancel{};
            DNS_SERVICE_BROWSE_REQUEST browse{};
            DNS_SERVICE_RESOLVE_REQUEST resolve{};
            void release(){if(references.fetch_sub(1)==1)delete this;}
        };
        struct query_owner {
            service_query *query;
            ~query_owner(){query->release();}
        };
        void WINAPI browse_phone_services(DWORD status,void *context,PDNS_RECORD records) {
            auto *query=static_cast<service_query*>(context);
            {
                std::scoped_lock lock{query->mutex};
                if(status==ERROR_CANCELLED)query->done=true;
                else if(status!=ERROR_SUCCESS)query->status=status;
                else for(auto *record=reinterpret_cast<DNS_RECORDW*>(records);record;record=record->pNext) {
                    if(record->wType!=DNS_TYPE_PTR || !record->dwTtl || !record->Data.PTR.pNameHost)continue;
                    std::wstring name{record->Data.PTR.pNameHost};
                    if(query->names.size()<4 && std::ranges::find(query->names,name)==query->names.end())
                        query->names.push_back(std::move(name));
                }
                query->changed.notify_all();
            }
            if(records)DnsRecordListFree(records,DnsFreeRecordList);
            if(status==ERROR_CANCELLED)query->release();
        }
        void WINAPI resolve_phone_service(DWORD status,void *context,PDNS_SERVICE_INSTANCE instance) {
            auto *query=static_cast<service_query*>(context);
            {
                std::scoped_lock lock{query->mutex};query->status=status;
                if(status==ERROR_SUCCESS && instance) {
                    // Connect only to numeric addresses returned by DNS-SD;
                    // preserve the interface scope of link-local IPv6.
                    if(instance->ip4Address) {
                        char text[INET_ADDRSTRLEN]{};
                        if(InetNtopA(AF_INET,instance->ip4Address,text,sizeof(text)))query->addresses.emplace_back(text);
                    }
                    if(instance->ip6Address) {
                        char text[INET6_ADDRSTRLEN]{};
                        if(InetNtopA(AF_INET6,instance->ip6Address,text,sizeof(text))) {
                            std::string address{text};
                            auto *ip=reinterpret_cast<IN6_ADDR*>(instance->ip6Address);
                            if(IN6_IS_ADDR_LINKLOCAL(ip) && instance->dwInterfaceIndex)
                                address+=std::format("%{}",instance->dwInterfaceIndex);
                            query->addresses.push_back(std::move(address));
                        }
                    }
                }
                query->done=true;query->changed.notify_all();
            }
            if(instance)DnsServiceFreeInstance(instance);
            query->release();
        }
        outcome<std::vector<std::wstring>> browse_phone_names() {
            auto *query=new service_query;query_owner owner{query};
            query->browse.Version=DNS_QUERY_REQUEST_VERSION1;
            query->browse.QueryName=L"_apple-mobdev2._tcp.local";
            query->browse.pBrowseCallback=browse_phone_services;query->browse.pQueryContext=query;
            auto status=DnsServiceBrowse(&query->browse,&query->cancel);
            if(status!=DNS_REQUEST_PENDING){query->release();return std::unexpected(make_win32_failure("Wi-Fi DNS-SD browse",status));}
            {
                std::unique_lock lock{query->mutex};
                query->changed.wait_for(lock,std::chrono::seconds(3),[&]{return !query->names.empty() || query->status!=ERROR_SUCCESS;});
            }
            auto cancelled=DnsServiceBrowseCancel(&query->cancel);
            std::unique_lock lock{query->mutex};
            if(cancelled!=ERROR_SUCCESS)return std::unexpected(make_win32_failure("Cancel Wi-Fi DNS-SD browse",cancelled));
            if(!query->changed.wait_for(lock,std::chrono::seconds(3),[&]{return query->done;}))
                return std::unexpected(make_failure("Wi-Fi DNS-SD browse",WAIT_TIMEOUT,"Windows did not finish cancelling discovery"));
            if(query->status!=ERROR_SUCCESS)return std::unexpected(make_win32_failure("Wi-Fi DNS-SD browse",query->status));
            return query->names;
        }
        outcome<std::vector<std::string>> resolve_phone_addresses(std::wstring name) {
            auto *query=new service_query;query_owner owner{query};query->query=std::move(name);
            query->resolve.Version=DNS_QUERY_REQUEST_VERSION1;query->resolve.QueryName=query->query.data();
            query->resolve.pResolveCompletionCallback=resolve_phone_service;query->resolve.pQueryContext=query;
            auto status=DnsServiceResolve(&query->resolve,&query->cancel);
            if(status!=DNS_REQUEST_PENDING){query->release();return std::unexpected(make_win32_failure("Wi-Fi DNS-SD resolve",status));}
            std::unique_lock lock{query->mutex};
            if(!query->changed.wait_for(lock,std::chrono::seconds(3),[&]{return query->done;})) {
                lock.unlock();auto cancelled=DnsServiceResolveCancel(&query->cancel);lock.lock();
                if(cancelled!=ERROR_SUCCESS)return std::unexpected(make_win32_failure("Cancel Wi-Fi DNS-SD resolve",cancelled));
                query->changed.wait_for(lock,std::chrono::seconds(3),[&]{return query->done;});
                return std::unexpected(make_failure("Wi-Fi DNS-SD resolve",WAIT_TIMEOUT,"the phone service did not resolve to an address"));
            }
            if(query->status!=ERROR_SUCCESS)return std::unexpected(make_win32_failure("Wi-Fi DNS-SD resolve",query->status));
            return query->addresses;
        }
    }
    outcome<std::vector<usbmux_device>> wifi_devices(std::filesystem::path const &cache) {
        std::vector<usbmux_device> result;
        std::ifstream file(cache/L"wifi-device.bin",std::ios::binary);
        std::vector<BYTE> bytes{std::istreambuf_iterator<char>{file},std::istreambuf_iterator<char>{}};
        if(bytes.empty())return result; // Wi-Fi setup has not been performed.
        if(bytes.size()>16384)return std::unexpected(make_failure("Wi-Fi pairing cache",0,"the saved pairing identifier is invalid; set up Wi-Fi control again"));
        DATA_BLOB encrypted{static_cast<DWORD>(bytes.size()),bytes.data()},plain{};
        if(!CryptUnprotectData(&encrypted,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&plain))return std::unexpected(make_win32_failure("Read Wi-Fi pairing cache",GetLastError()));
        std::string serial(reinterpret_cast<char const*>(plain.pbData),plain.cbData);LocalFree(plain.pbData);
        auto names=browse_phone_names();if(!names)return std::unexpected(names.error());
        std::optional<failure> failed;
        for(auto const &name:*names) {
            auto addresses=resolve_phone_addresses(name);
            if(!addresses){failed=addresses.error();continue;}
            for(auto const &address:*addresses) {
                usbmux_device device;device.serial=serial;device.network_host=address;
                result.push_back(std::move(device));
            }
        }
        if(result.empty() && failed)return std::unexpected(*failed);
        return result;
    }

}
