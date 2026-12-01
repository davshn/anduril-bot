#ifndef NARSIL_NARSIL_NETWORK_H_
#define NARSIL_NARSIL_NETWORK_H_

// True once the default network interface exists, is up and has an IPv4 address.
// Safe to call before esp_netif_init(): lwIP is only touched once an interface exists.
bool NarsilNetworkReady();

// Blocks the calling task until NarsilNetworkReady(). The narsil tasks start in
// app_main, before the network stack exists, so they call this before any socket.
void NarsilWaitForNetwork();

#endif  // NARSIL_NARSIL_NETWORK_H_
