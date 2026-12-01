// Stub minimo para compilar bt_gateway.cpp no PC (preview/test_bt.cpp).
#pragma once
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <cstdarg>
#include <string>
unsigned long millis(void);
void delay(unsigned long ms);
struct SerialStub {
    int printf(const char *fmt, ...) { va_list a; va_start(a, fmt); int n = vprintf(fmt, a); va_end(a); return n; }
    void println(const char *s) { puts(s); }
};
extern SerialStub Serial;
/* A parte da String do Arduino que o gateway usa. */
struct String : std::string {
    String(const char *s = "") : std::string(s ? s : "") {}
    size_t length() const { return size(); }
    bool operator!=(const char *o) const { return std::string(*this) != o; }
};
