/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Run the actual selector against adapter fixtures without touching the network. */
#include "../../lib/compat.h"
#include <stdio.h>
#include <string.h>

static IP_ADAPTER_ADDRESSES adapters[8];
static IP_ADAPTER_UNICAST_ADDRESS addresses[8];
static IP_ADAPTER_GATEWAY_ADDRESS gateways[8];
static struct sockaddr_in sockets[8];
static size_t count;
static ULONG WINAPI fixture_adapters(ULONG family, ULONG flags, PVOID reserved,
                                    PIP_ADAPTER_ADDRESSES output, PULONG size);
#define GetAdaptersAddresses fixture_adapters
#include "../../lib/mdnsd/mdnsd.c"
#undef GetAdaptersAddresses

static ULONG WINAPI fixture_adapters(ULONG family, ULONG flags, PVOID reserved,
                                    PIP_ADAPTER_ADDRESSES output, PULONG size)
{
    (void) family; (void) flags; (void) reserved;
    if (!count) return ERROR_NO_DATA;
    if (*size < sizeof(*output)) { *size = sizeof(*output); return ERROR_BUFFER_OVERFLOW; }
    *output = adapters[0];
    return NO_ERROR;
}

static void reset(void)
{
    memset(adapters, 0, sizeof(adapters));
    memset(addresses, 0, sizeof(addresses));
    memset(sockets, 0, sizeof(sockets));
    count = 0;
}

static void add(const wchar_t *description, ULONG type, const char *ip, ULONG metric, int gateway)
{
    size_t i = count++;
    if (i) adapters[i - 1].Next = &adapters[i];
    adapters[i].Description = (PWCHAR) description;
    adapters[i].IfType = type;
    adapters[i].OperStatus = IfOperStatusUp;
    adapters[i].Ipv4Metric = metric;
    adapters[i].FirstUnicastAddress = &addresses[i];
    if (gateway) adapters[i].FirstGatewayAddress = &gateways[i];
    sockets[i].sin_family = AF_INET;
    sockets[i].sin_addr.s_addr = inet_addr(ip);
    addresses[i].Address.lpSockaddr = (struct sockaddr *) &sockets[i];
    addresses[i].Address.iSockaddrLength = sizeof(sockets[i]);
    addresses[i].DadState = IpDadStatePreferred;
    addresses[i].OnLinkPrefixLength = 24;
}

static void expect(const char *ip, int usb, const char *name)
{
    int held = 0;
    unsigned int prefix = 0;
    uint32_t chosen = mdns_pick_ipv4(0, &held, usb, &prefix);
    uint32_t expected = ip ? inet_addr(ip) : 0;
    if (chosen != expected || prefix != (ip ? 24U : 0U)) {
        fprintf(stderr, "FAIL: %s\n", name);
        exit(1);
    }
}

int main(void)
{
    reset(); expect(NULL, 0, "no adapters");
    add(L"Intel Wi-Fi", IF_TYPE_IEEE80211, "10.0.0.8", 20, 1);
    expect("10.0.0.8", 0, "ordinary router");
    add(L"Microsoft Wi-Fi Direct Virtual Adapter #2", IF_TYPE_IEEE80211, "192.168.137.1", 100, 0);
    expect("192.168.137.1", 0, "local access point wins without a gateway");
    adapters[1].OperStatus = IfOperStatusDown;
    expect("10.0.0.8", 0, "stopping hotspot restores router");
    adapters[1].OperStatus = IfOperStatusUp;
    addresses[1].DadState = IpDadStateTentative;
    expect("10.0.0.8", 0, "tentative hotspot address ignored");
    reset(); add(L"Intel Wi-Fi", IF_TYPE_IEEE80211, "192.168.49.2", 20, 0);
    expect("192.168.49.2", 0, "offline physical Wi-Fi");
    add(L"Hyper-V Virtual Ethernet Adapter", IF_TYPE_ETHERNET_CSMACD, "172.30.0.1", 1, 1);
    expect("192.168.49.2", 0, "unrelated virtual network stays excluded");
    add(L"Apple Mobile Device Ethernet", IF_TYPE_ETHERNET_CSMACD, "172.20.10.2", 5, 1);
    expect("192.168.49.2", 0, "USB excluded in Wi-Fi-only mode");
    expect("172.20.10.2", 1, "USB preference retained when allowed");
    reset(); add(L"Microsoft Wi-Fi Direct Virtual Adapter", IF_TYPE_IEEE80211, "169.254.1.2", 10, 0);
    expect(NULL, 0, "unconfigured APIPA network ignored");
    reset(); add(L"Microsoft Wi-Fi Direct Virtual Adapter", IF_TYPE_IEEE80211, "192.168.137.1", 10, 0);
    adapters[0].Flags = IP_ADAPTER_NO_MULTICAST;
    expect(NULL, 0, "multicast required");
    puts("PASS: router, local hotspot, offline LAN, virtual filtering, USB policy and address readiness");
    return 0;
}
