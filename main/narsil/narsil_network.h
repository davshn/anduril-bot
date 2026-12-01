#ifndef NARSIL_NARSIL_NETWORK_H_
#define NARSIL_NARSIL_NETWORK_H_

#include <cstdint>

// True once the default network interface exists, is up and has an IPv4 address.
// Safe to call before esp_netif_init(): lwIP is only touched once an interface exists.
bool NarsilNetworkReady();

// The directed broadcast address of the default interface's subnet, in network byte
// order (for example 192.168.1.255), or 0 when the network is not ready.
uint32_t NarsilSubnetBroadcast();

// Blocks the calling task until NarsilNetworkReady(). The narsil tasks start in
// app_main, before the network stack exists, so they call this before any socket.
void NarsilWaitForNetwork();

#endif  // NARSIL_NARSIL_NETWORK_H_
