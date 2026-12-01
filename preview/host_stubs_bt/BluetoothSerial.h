// A BluetoothSerial do core 3.3.12 reduzida ao que o gateway usa, inclusive a
// regra que travava a busca: discoverAsync recusa enquanto houver nome guardado
// (connect por nome que falhou) ou endereco resolvido (connect que deu certo).
#pragma once
#include <string>
#include "Arduino.h"
struct BTAddressStub {
    std::string a;
    String toString() const { return String(a.c_str()); }
};
struct BTAdvertisedDevice {
    std::string name, addr;
    int rssi = -50;
    std::string getName() { return name; }
    BTAddressStub getAddress() { return BTAddressStub{addr}; }
    int getRSSI() { return rssi; }
};
typedef void (*BTAdvertisedDeviceCb)(BTAdvertisedDevice *);
struct BluetoothSerial {
    bool remote_name_set = false, remote_addr_set = false, link = false;
    bool scanning = false;
    int scans = 0, connects = 0, by_name = 0;
    std::string reachable;                /* endereco do dongle ligado; vazio = desligado */
    std::string last_connect;
    BTAdvertisedDeviceCb cb = nullptr;
    bool begin(const char *, bool, bool) { return true; }
    void setPin(const char *, int) {}
    bool connect(uint8_t a[6]) {
        char s[18];
        snprintf(s, sizeof(s), "%02x:%02x:%02x:%02x:%02x:%02x", a[0], a[1], a[2], a[3], a[4], a[5]);
        connects++;
        last_connect = s;
        remote_name_set = false;
        remote_addr_set = reachable == s;
        link = reachable == s;
        return link;
    }
    bool connect(String) { by_name++; remote_name_set = true; return false; }
    bool discoverAsync(BTAdvertisedDeviceCb c, int) {
        if (remote_name_set || remote_addr_set) return false;
        cb = c; scanning = true; scans++;
        return true;
    }
    void discoverAsyncStop() { scanning = false; cb = nullptr; }
    void disconnect() { link = false; }
    bool connected() { return link; }
    int available() { return 0; }
    int read() { return -1; }
    void print(const char *) {}
};
